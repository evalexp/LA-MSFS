// LA-MSFS standalone WASM module for MSFS 2024.
//
// Performance notes (hard requirements for this module):
//  * The per-frame path (onFrame -> Detector::step -> status throttle) performs
//    no heap allocation and no file I/O. History and runway data are only
//    touched on landing events or explicit UI commands.
//  * All buffers holding per-frame or facility data are fixed-size members of
//    Module/Lookup; nothing grows without bound.
//  * SimConnect facility queries run only at first contact, are generation-
//    checked, and are abandoned after kLookupTimeoutSec.
//  * All memory owned here is released in module_deinit (Module destructor and
//    explicit deletes); only string/vector operations on rare event paths may
//    allocate.

#include <MSFS/MSFS.h>
#include <MSFS/MSFS_CommBus.h>
#include <MSFS/MSFS_WindowsTypes.h>
#include <SimConnect.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <new>
#include <string>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include "la/detector.h"
#include "la/json.h"
#include "la/record.h"
#include "la/runway.h"
#include "la/store.h"

using namespace la;

namespace {

#ifndef LA_HISTORY_PATH
#define LA_HISTORY_PATH "\\work\\landings.jsonl"
#endif
#ifndef LA_DIAG_PATH
#define LA_DIAG_PATH "\\work\\la-diagnostics.log"
#endif
#ifndef LA_CONFIG_PATH
#define LA_CONFIG_PATH "\\work\\la-config.json"
#endif
constexpr char kHistoryPath[] = LA_HISTORY_PATH;
constexpr char kDiagPath[] = LA_DIAG_PATH;
constexpr char kConfigPath[] = LA_CONFIG_PATH;
constexpr long kDiagMaxBytes = 512L * 1024L;
constexpr int kMaxHistory = 500;
constexpr double kNearestAirportFt = 5.0 * 6076.12; // 5 NM around the airport reference point
constexpr double kLookupTimeoutSec = 10.0;
constexpr double kStatusIntervalSec = 0.25;
constexpr int kMaxCandidates = 4;
constexpr int kMaxFacilityRunways = 64;
constexpr int kMaxDirectionalRunways = kMaxFacilityRunways * 2;
constexpr int kMaxRawRunways = kMaxFacilityRunways;
constexpr unsigned int kMaxCommandBytes = 1024;
constexpr double kPi = 3.14159265358979323846;
constexpr double kMetersPerDegLat = 111320.0;
constexpr double kFeetPerMeter = 3.280839895013123;

enum : DWORD {
  DEF_FRAME = 1,
  DEF_INFO,
  REQ_FRAME = 1,
  REQ_INFO,
  FAC_DEF = 1,
};

enum : DWORD { EV_PAUSE = 1, EV_FLIGHT_LOADED, EV_AIRCRAFT_LOADED };

constexpr DWORD kLookupBase = 1000;

struct Var {
  const char* name;
  const char* unit;
};

enum V {
  V_TIME,
  V_ON_GROUND,
  V_SLEW,
  V_TD_FPM,
  V_G,
  V_ACCEL_Y,
  V_VS,
  V_AGL,
  V_PITCH,
  V_BANK,
  V_HDG,
  V_VEL_X,
  V_VEL_Z,
  V_IAS,
  V_GS,
  V_WIND_DIR,
  V_WIND_KT,
  V_LAT,
  V_LON,
  V_SIM_RATE,
  V_WEIGHT,
  V_FLAPS_IDX,
  V_FLAPS_POS,
  V_BETA, // Optional trailing field. Keep all previous offsets unchanged.
  V_COUNT
};

// Units are converted by SimConnect; the decoder receives canonical values.
const Var kVars[V_COUNT] = {
    {"ABSOLUTE TIME", "seconds"},
    {"SIM ON GROUND", "bool"},
    {"IS SLEW ACTIVE", "bool"},
    {"PLANE TOUCHDOWN NORMAL VELOCITY", "feet per minute"},
    {"G FORCE", "GForce"},
    {"ACCELERATION BODY Y", "feet per second squared"},
    {"VERTICAL SPEED", "feet per minute"},
    {"PLANE ALT ABOVE GROUND", "feet"},
    {"PLANE PITCH DEGREES", "degrees"},
    {"PLANE BANK DEGREES", "degrees"},
    {"PLANE HEADING DEGREES TRUE", "degrees"},
    {"VELOCITY WORLD X", "feet per second"},
    {"VELOCITY WORLD Z", "feet per second"},
    {"AIRSPEED INDICATED", "knots"},
    {"GROUND VELOCITY", "knots"},
    {"AMBIENT WIND DIRECTION", "degrees"},
    {"AMBIENT WIND VELOCITY", "knots"},
    {"PLANE LATITUDE", "degrees"},
    {"PLANE LONGITUDE", "degrees"},
    {"SIMULATION RATE", "number"},
    {"TOTAL WEIGHT", "kilograms"},
    {"FLAPS HANDLE INDEX", "number"},
    {"FLAPS NUM HANDLE POSITIONS", "number"},
    {"INCIDENCE BETA", "degrees"},
};

#pragma pack(push, 1)
struct Info {
  char title[256];
  char atcModel[32];
  char category[32];
};

struct FacRunway {
  double lat;
  double lon;
  float heading;
  float length;
  float width;
  int primaryNumber;
  int primaryDesignator;
  int secondaryNumber;
  int secondaryDesignator;
};

struct FacPavement {
  float length;
};
#pragma pack(pop)

struct Candidate {
  char ident[16];
  char region[8];
  double ft;
};

struct RawRunway {
  double lat = 0.0;
  double lon = 0.0;
  float heading = 0.0f;
  float lengthM = 0.0f;
  float widthM = 0.0f;
  int primaryNumber = 0;
  int primaryDesignator = 0;
  int secondaryNumber = 0;
  int secondaryDesignator = 0;
  float primaryThresholdM = 0.0f;
  float secondaryThresholdM = 0.0f;
  int thresholdsSeen = 0;
  DWORD uid = 0;
};

enum class LookupState { None, Listing, Requesting, Done };

struct Lookup {
  LookupState state = LookupState::None;
  DWORD id = 0;
  DWORD generation = 0;
  double startSimTime = 0.0;
  double lat = 0.0;
  double lon = 0.0;
  double heading = 0.0;

  Candidate candidates[kMaxCandidates]{};
  int candidateCount = 0;
  int candidateAt = 0;
  char airportIdent[16]{};
  char airportRegion[8]{};

  RawRunway raw[kMaxRawRunways]{};
  int rawCount = 0;
  RunwayInfo dirs[kMaxDirectionalRunways]{};
  int dirsCount = 0;
  RunwayMatch match;
};

struct UserConfig {
  RatingThresholds rating;
  bool monitoringEnabled = true;
  bool diagnosticsEnabled = false;
  double approachAglFt = Config{}.approachAglFt;
};

struct Module {
  HANDLE sim = 0;
  Detector detector;
  LandingStore* store = nullptr;
  Lookup lookup;
  UserConfig config;

  bool frameLayoutValid = true;
  bool paused = false;
  bool airplane = true;
  Info info{};

  // Current active landing (from first contact to finalization/discard).
  bool hasActive = false;
  bool activeLiveEmitted = false;
  int liveRevision = 0;
  RecordMeta activeMeta;

  // Retain only this flight's last published payload. Never seed it from disk.
  std::string currentLandingJson;
  char approachJson[512]{};

  // Runway match for the active landing or for a finalized landing waiting for
  // its facility lookup.
  bool currentMatchValid = false;
  RunwayMatch currentMatch;

  // A landing that finalized while its facility lookup was still in flight.
  bool savePending = false;
  LandingResult pendingResult;
  RecordMeta pendingMeta;
  double pendingSince = 0.0;

  double lastApproachStatusT = -1.0;
  bool firstFrameLogged = false;
  State lastLoggedState = State::Grounded;

  Module() {
    store = new (std::nothrow) LandingStore(kHistoryPath, kMaxHistory);
  }
  ~Module() {
    delete store;
    store = nullptr;
  }
};

Module* g = nullptr;
FILE* g_log = nullptr;

void utcNow(char out[32]);

void openDiagLog() {
  if (g_log) return;
  FILE* probe = std::fopen(kDiagPath, "rb");
  if (probe) {
    if (std::fseek(probe, 0, SEEK_END) == 0) {
      const long size = std::ftell(probe);
      if (size > kDiagMaxBytes) {
        std::fclose(probe);
        probe = nullptr;
        const std::string oldPath = std::string(kDiagPath) + ".old";
        std::remove(oldPath.c_str());
        std::rename(kDiagPath, oldPath.c_str());
      }
    }
    if (probe) std::fclose(probe);
  }
  g_log = std::fopen(kDiagPath, "ab");
  if (!g_log) {
    std::fprintf(stderr, "[LA-MSFS] cannot open diagnostics log %s\n", kDiagPath);
  }
}

void closeDiagLog() {
  if (g_log) {
    std::fclose(g_log);
    g_log = nullptr;
  }
}

void diagf(const char* fmt, ...) {
  if (!g_log) return;
  char msg[2048];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(msg, sizeof(msg), fmt, args);
  va_end(args);
  msg[sizeof(msg) - 1] = '\0';
  char stamp[32];
  utcNow(stamp);
  std::fprintf(g_log, "[%s] %s\n", stamp, msg);
  std::fflush(g_log);
}

void diagJson(const char* label, const std::string& json) {
  if (!g_log) return;
  char stamp[32];
  utcNow(stamp);
  std::fprintf(g_log, "[%s] %s: %s\n", stamp, label, json.c_str());
  std::fflush(g_log);
}

double norm360(double deg) {
  double v = std::fmod(deg, 360.0);
  if (v < 0.0) v += 360.0;
  return v;
}

// Bounded copy into a fixed buffer, always NUL terminated.
void copyFixed(char* dst, std::size_t cap, const char* src) {
  if (!dst || cap == 0) return;
  std::size_t i = 0;
  if (src) {
    for (; i + 1 < cap && src[i] != '\0'; ++i) dst[i] = src[i];
  }
  dst[i] = '\0';
}

void copyFixedN(char* dst, std::size_t cap, const char* src, std::size_t srcCap) {
  if (!dst || cap == 0) return;
  std::size_t i = 0;
  if (src) {
    for (; i + 1 < cap && i < srcCap && src[i] != '\0'; ++i) dst[i] = src[i];
  }
  dst[i] = '\0';
}

std::string fixedToString(const char* src, std::size_t cap) {
  std::size_t n = 0;
  while (n < cap && src[n] != '\0') ++n;
  return std::string(src, n);
}

void utcNow(char out[32]) {
  const std::time_t t = std::time(nullptr);
  const std::tm* tm = std::gmtime(&t);
  if (tm) {
    std::strftime(out, 32, "%Y-%m-%dT%H:%M:%SZ", tm);
  } else {
    copyFixed(out, 32, "1970-01-01T00:00:00Z");
  }
}

std::string utcNowString() {
  char buf[32];
  utcNow(buf);
  return std::string(buf);
}

unsigned g_recordCounter = 0;

std::string makeRecordId() {
  const std::time_t t = std::time(nullptr);
  const std::tm* tm = std::gmtime(&t);
  char stamp[24];
  if (tm) {
    std::strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%SZ", tm);
  } else {
    copyFixed(stamp, sizeof(stamp), "19700101T000000Z");
  }
  ++g_recordCounter;
  if (g_recordCounter > 9999) g_recordCounter = 1;
  char id[48];
  std::snprintf(id, sizeof(id), "%s-%04u", stamp, g_recordCounter);
  return std::string(id);
}

AircraftInfo currentAircraft(const Module& m) {
  AircraftInfo a;
  a.title = fixedToString(m.info.title, sizeof(m.info.title));
  a.atcModel = fixedToString(m.info.atcModel, sizeof(m.info.atcModel));
  a.category = fixedToString(m.info.category, sizeof(m.info.category));
  if (a.category.empty()) a.category = "Airplane";
  return a;
}

void sendToJs(const char* eventName, const char* data, unsigned int sizeWithNull) {
  fsCommBusCall(eventName, data, sizeWithNull, FsCommBusBroadcast_JS);
}

void sendToJs(const std::string& eventName, const std::string& json) {
  sendToJs(eventName.c_str(), json.c_str(), static_cast<unsigned int>(json.size()) + 1);
}

void sendStatusLiteral(const char* jsonLiteral) {
  sendToJs("la.status", jsonLiteral, static_cast<unsigned int>(std::strlen(jsonLiteral)) + 1);
}

void sendApproachStatus(Module& m, const Frame& f, bool validTrack) {
  // Write straight into the snapshot buffer, including when the panel is closed.
  auto& buf = m.approachJson;
  static constexpr char prefix[] = "{\"state\":\"approach\"";
  std::memcpy(buf, prefix, sizeof(prefix));
  std::size_t used = sizeof(prefix) - 1;
  const auto number = [&](const char* key, double value) {
    if (!std::isfinite(value)) return;
    const int n = std::snprintf(buf + used, sizeof(buf) - used, ",\"%s\":%.9g", key, value);
    if (n > 0 && static_cast<std::size_t>(n) < sizeof(buf) - used) used += static_cast<std::size_t>(n);
  };
  number("aglFt", f.aglFt);
  number("vsFpm", f.vsFpm);
  number("iasKt", f.iasKt);
  number("gsKt", f.gsKt);
  number("gForce", f.gForce);
  number("windFromTrueDeg", f.windFromTrueDeg);
  number("windSpeedKt", f.windSpeedKt);
  number("headingTrueDeg", f.headingTrueDeg);
  if (validTrack && f.gsKt > 1.0) number("trackTrueDeg", f.trackTrueDeg);
  number("sideslipDeg", f.sideslipDeg);
  number("bankDeg", f.bankDeg);
  number("pitchDeg", f.pitchDeg);
  if (used + 2 > sizeof(buf)) return;
  buf[used++] = '}';
  buf[used++] = '\0';
  sendToJs("la.status", buf, static_cast<unsigned int>(used));
}

void sendErrorCode(const char* code) {
  diagf("error code=%s", code ? code : "unknown");
  char buf[96];
  const int n = std::snprintf(buf, sizeof(buf), "{\"code\":\"%s\"}", code ? code : "unknown");
  if (n > 0) {
    const int len = n < static_cast<int>(sizeof(buf)) ? n : static_cast<int>(sizeof(buf)) - 1;
    sendToJs("la.error", buf, static_cast<unsigned int>(len) + 1);
  }
}

// ---------------------------------------------------------------------------
// Runway facility lookup
// ---------------------------------------------------------------------------

void finishLookup(Module& m, bool matched);

void flushPending(Module& m);
void emitLive(Module& m);

void startLookup(Module& m, double lat, double lon, double heading, double simTime) {
  Lookup& q = m.lookup;
  ++q.generation;
  q.id = kLookupBase + (q.generation % 100000);
  q.state = LookupState::Listing;
  q.startSimTime = simTime;
  q.lat = lat;
  q.lon = lon;
  q.heading = heading;
  q.candidateCount = 0;
  q.candidateAt = 0;
  q.rawCount = 0;
  q.dirsCount = 0;
  q.match = RunwayMatch{};
  diagf("lookup start gen=%u req=%u t=%.3f lat=%.6f lon=%.6f hdg=%.1f", q.generation, q.id,
        simTime, lat, lon, heading);
  if (FAILED(SimConnect_RequestFacilitiesList_EX1(m.sim, SIMCONNECT_FACILITY_LIST_TYPE_AIRPORT, q.id))) {
    diagf("lookup request airport list failed req=%u", q.id);
    finishLookup(m, false);
  }
}

void requestCandidate(Module& m, int index) {
  Lookup& q = m.lookup;
  if (index >= q.candidateCount) {
    finishLookup(m, false);
    return;
  }
  q.candidateAt = index;
  q.rawCount = 0;
  q.dirsCount = 0;
  const Candidate& c = q.candidates[index];
  copyFixedN(q.airportIdent, sizeof(q.airportIdent), c.ident, sizeof(c.ident));
  copyFixedN(q.airportRegion, sizeof(q.airportRegion), c.region, sizeof(c.region));
  q.state = LookupState::Requesting;
  diagf("lookup request candidate index=%d/%d ident=%s region=%s req=%u", index, q.candidateCount,
        q.airportIdent, q.airportRegion, q.id);
  if (FAILED(SimConnect_RequestFacilityData(m.sim, FAC_DEF, q.id, q.airportIdent, q.airportRegion))) {
    diagf("lookup request facility data failed ident=%s", q.airportIdent);
    requestCandidate(m, index + 1);
  }
}

void runwayIdent(int number, int designator, char out[4]) {
  static const char* kCompass[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  static const char* kDesig[] = {"", "L", "R", "C", "W", "A", "B"};
  const char* d = (designator >= 0 && designator < 7) ? kDesig[designator] : "";
  if (number >= 1 && number <= 36) {
    std::snprintf(out, 4, "%02d%s", number, d);
  } else if (number >= 37 && number <= 44) {
    copyFixed(out, 4, kCompass[number - 37]);
  } else {
    out[0] = '\0';
  }
}

// Converts a runway reference point + along-track distance (metres along
// primaryHeadingDeg) into threshold coordinates using a local flat projection.
void thresholdCoord(const RawRunway& r, double alongM, double primaryHeadingDeg, double* lat,
                    double* lon) {
  const double hdg = primaryHeadingDeg * kPi / 180.0;
  const double northM = alongM * std::cos(hdg);
  const double eastM = alongM * std::sin(hdg);
  *lat = r.lat + northM / kMetersPerDegLat;
  const double cosLat = std::cos(r.lat * kPi / 180.0);
  *lon = r.lon + (std::fabs(cosLat) > 1e-6 ? eastM / (kMetersPerDegLat * cosLat) : 0.0);
}

void fillDirectionalRunway(Module& m, RunwayInfo& out, const RawRunway& r, bool primary,
                           const char* ident, float thresholdM) {
  const double lengthM = std::fabs(static_cast<double>(r.lengthM));
  float thM = thresholdM;
  if (thM < 0.0f) thM = 0.0f;
  if (thM > lengthM) thM = static_cast<float>(lengthM);

  const double baseHeading = norm360(static_cast<double>(r.heading));
  const double heading = primary ? baseHeading : norm360(baseHeading + 180.0);
  const double along = primary ? (-lengthM * 0.5 + thM) : (lengthM * 0.5 - thM);

  out = RunwayInfo{};
  double lat = 0.0, lon = 0.0;
  thresholdCoord(r, along, baseHeading, &lat, &lon);
  out.airportIdent = m.lookup.airportIdent;
  out.airportName = "";
  out.designator = ident;
  out.thresholdLatDeg = lat;
  out.thresholdLonDeg = lon;
  out.headingTrueDeg = heading;
  out.lengthFt = lengthM * kFeetPerMeter;
  out.widthFt = std::fabs(static_cast<double>(r.widthM)) * kFeetPerMeter;
}

void buildDirectionalRunways(Module& m) {
  Lookup& q = m.lookup;
  q.dirsCount = 0;
  for (int i = 0; i < q.rawCount && q.dirsCount + 2 <= kMaxDirectionalRunways; ++i) {
    const RawRunway& r = q.raw[i];
    if (static_cast<double>(r.lengthM) <= 0.0 || static_cast<double>(r.widthM) <= 0.0) continue;

    char pId[4] = {0, 0, 0, 0};
    char sId[4] = {0, 0, 0, 0};
    runwayIdent(r.primaryNumber, r.primaryDesignator, pId);
    runwayIdent(r.secondaryNumber, r.secondaryDesignator, sId);

    if (pId[0] != '\0') {
      fillDirectionalRunway(m, q.dirs[q.dirsCount], r, true, pId, r.primaryThresholdM);
      ++q.dirsCount;
    }
    if (sId[0] != '\0' && q.dirsCount < kMaxDirectionalRunways) {
      fillDirectionalRunway(m, q.dirs[q.dirsCount], r, false, sId, r.secondaryThresholdM);
      ++q.dirsCount;
    }
  }
}

void finishLookup(Module& m, bool matched) {
  Lookup& q = m.lookup;
  q.state = LookupState::Done;
  m.currentMatchValid = matched && q.match.matched;
  if (m.currentMatchValid) m.currentMatch = q.match;
  diagf("lookup finish matched=%d currentMatchValid=%d hasActive=%d savePending=%d liveEmitted=%d",
        matched ? 1 : 0, m.currentMatchValid ? 1 : 0, m.hasActive ? 1 : 0, m.savePending ? 1 : 0,
        m.activeLiveEmitted ? 1 : 0);

  if (m.savePending) {
    flushPending(m);
    return;
  }
  // If a provisional card was already sent, refresh it so the runway diagram
  // and wind components appear as soon as the lookup resolves.
  if (m.hasActive && m.activeLiveEmitted && matched) {
    emitLive(m);
  }
}

void onAirportList(Module& m, SIMCONNECT_RECV_AIRPORT_LIST* list) {
  Lookup& q = m.lookup;
  if (q.state != LookupState::Listing) {
    diagf("airport list ignored: state=%d req=%u", static_cast<int>(q.state), list->dwRequestID);
    return;
  }
  if (list->dwRequestID != q.id) {
    diagf("airport list ignored: req=%u expected=%u", list->dwRequestID, q.id);
    return;
  }
  if (list->dwEntryNumber == 0 || list->dwEntryNumber + 1 >= list->dwOutOf) {
    diagf("airport list packet req=%u array=%u entry=%u/%u", list->dwRequestID,
          list->dwArraySize, list->dwEntryNumber, list->dwOutOf);
  }

  for (DWORD i = 0; i < list->dwArraySize; ++i) {
    const SIMCONNECT_DATA_FACILITY_AIRPORT& a = list->rgData[i];
    const double d = distanceFt(q.lat, q.lon, a.Latitude, a.Longitude);
    if (d > kNearestAirportFt) continue;

    int pos;
    if (q.candidateCount < kMaxCandidates) {
      pos = q.candidateCount;
      ++q.candidateCount;
    } else {
      if (d >= q.candidates[kMaxCandidates - 1].ft) continue;
      pos = kMaxCandidates - 1;
    }
    while (pos > 0 && q.candidates[pos - 1].ft > d) {
      q.candidates[pos] = q.candidates[pos - 1];
      --pos;
    }
    Candidate& c = q.candidates[pos];
    copyFixedN(c.ident, sizeof(c.ident), a.Ident, sizeof(a.Ident));
    copyFixedN(c.region, sizeof(c.region), a.Region, sizeof(a.Region));
    c.ft = d;
  }

  if (list->dwEntryNumber + 1 < list->dwOutOf) return; // more packets to come (0-based)
  diagf("airport candidates=%d", q.candidateCount);
  for (int i = 0; i < q.candidateCount; ++i) {
    diagf("  candidate[%d]=%s/%s distFt=%.1f", i, q.candidates[i].ident, q.candidates[i].region,
          q.candidates[i].ft);
  }
  if (q.candidateCount > 0) {
    requestCandidate(m, 0);
  } else {
    diagf("airport list: no airport within 5 NM");
    finishLookup(m, false);
  }
}

void onFacility(Module& m, SIMCONNECT_RECV_FACILITY_DATA* fd) {
  Lookup& q = m.lookup;
  if (q.state != LookupState::Requesting) {
    diagf("facility data ignored: state=%d req=%u type=%u", static_cast<int>(q.state),
          fd->UserRequestId, fd->Type);
    return;
  }
  if (fd->UserRequestId != q.id) {
    diagf("facility data ignored: req=%u expected=%u type=%u", fd->UserRequestId, q.id, fd->Type);
    return;
  }

  if (fd->Type == SIMCONNECT_FACILITY_DATA_RUNWAY) {
    if (q.rawCount >= kMaxRawRunways) {
      diagf("facility runway ignored: raw runway limit %d reached", kMaxRawRunways);
      return;
    }
    FacRunway srcBuf{};
    std::memcpy(&srcBuf, &fd->Data, sizeof(srcBuf));
    const FacRunway* src = &srcBuf;
    RawRunway& dst = q.raw[q.rawCount];
    dst = RawRunway{};
    dst.lat = src->lat;
    dst.lon = src->lon;
    dst.heading = src->heading;
    dst.lengthM = src->length;
    dst.widthM = src->width;
    dst.primaryNumber = src->primaryNumber;
    dst.primaryDesignator = src->primaryDesignator;
    dst.secondaryNumber = src->secondaryNumber;
    dst.secondaryDesignator = src->secondaryDesignator;
    dst.primaryThresholdM = 0.0f;
    dst.secondaryThresholdM = 0.0f;
    dst.thresholdsSeen = 0;
    dst.uid = fd->UniqueRequestId;
    ++q.rawCount;
    diagf("facility runway #%d uid=%u lat=%.6f lon=%.6f hdg=%.1f lenM=%.1f widM=%.1f prim=%d/%d sec=%d/%d",
          q.rawCount, dst.uid, dst.lat, dst.lon, dst.heading, dst.lengthM, dst.widthM,
          dst.primaryNumber, dst.primaryDesignator, dst.secondaryNumber, dst.secondaryDesignator);
  } else if (fd->Type == SIMCONNECT_FACILITY_DATA_PAVEMENT) {
    // Threshold children follow their runway, primary first, then secondary.
    FacPavement pavement{};
    std::memcpy(&pavement, &fd->Data, sizeof(pavement));
    const float len = pavement.length;
    bool foundParent = false;
    for (int i = 0; i < q.rawCount; ++i) {
      if (q.raw[i].uid != fd->ParentUniqueRequestId) continue;
      if (q.raw[i].thresholdsSeen == 0) q.raw[i].primaryThresholdM = len;
      else if (q.raw[i].thresholdsSeen == 1) q.raw[i].secondaryThresholdM = len;
      ++q.raw[i].thresholdsSeen;
      foundParent = true;
      diagf("facility threshold parentUid=%u lenM=%.1f seen=%d", fd->ParentUniqueRequestId, len,
            q.raw[i].thresholdsSeen);
      break;
    }
    if (!foundParent) {
      diagf("facility threshold parentUid=%u not found (raw=%d)", fd->ParentUniqueRequestId,
            q.rawCount);
    }
  } else {
    diagf("facility data type=%u ignored", fd->Type);
  }
}

void onFacilityDone(Module& m, DWORD requestId) {
  Lookup& q = m.lookup;
  if (q.state != LookupState::Requesting) {
    diagf("facility done ignored: state=%d req=%u", static_cast<int>(q.state), requestId);
    return;
  }
  if (requestId != q.id) {
    diagf("facility done ignored: req=%u expected=%u", requestId, q.id);
    return;
  }

  buildDirectionalRunways(m);
  diagf("facility done req=%u ident=%s raw=%d directional=%d", requestId, q.airportIdent,
        q.rawCount, q.dirsCount);
  if (q.dirsCount > 0) {
    const RunwayMatch match =
        matchRunway(q.dirs, q.dirsCount, q.lat, q.lon, RunwayMatchConfig{}, q.heading);
    if (match.matched) {
      diagf("runway matched airport=%s rwy=%s hdg=%.1f fromThresholdFt=%.1f centerlineOffsetFt=%.1f percent=%.4f",
            match.runway.airportIdent.c_str(), match.runway.designator.c_str(),
            match.runway.headingTrueDeg, match.position.fromThresholdFt,
            match.position.centerlineOffsetFt, match.position.percentAlong);
      q.match = match;
      finishLookup(m, true);
      return;
    }
    diagf("runway not matched among %d directional runways (td lat=%.6f lon=%.6f hdg=%.1f)",
          q.dirsCount, q.lat, q.lon, q.heading);
  } else {
    diagf("no usable runway data for airport=%s", q.airportIdent);
  }
  requestCandidate(m, q.candidateAt + 1);
}

void checkLookupTimeout(Module& m, double simTime) {
  Lookup& q = m.lookup;
  if (q.state != LookupState::Listing && q.state != LookupState::Requesting) return;
  const double elapsed = simTime - q.startSimTime;
  if (elapsed >= kLookupTimeoutSec || elapsed < -0.5) {
    diagf("lookup timeout elapsed=%.2f state=%d req=%u", elapsed, static_cast<int>(q.state), q.id);
    finishLookup(m, false);
  }
}

// ---------------------------------------------------------------------------
// Landing lifecycle
// ---------------------------------------------------------------------------

void clearCurrentLanding(Module& m) {
  if (m.currentLandingJson.empty()) return;
  m.currentLandingJson.clear();
  static constexpr char empty[] = R"({"status":{"state":"idle"},"record":null})";
  sendToJs("la.landing.current", empty, sizeof(empty));
}

void sendFinalAndSave(Module& m, const LandingResult& result, const RecordMeta& meta) {
  LandingRecord rec = buildRecord(result, meta, m.currentMatchValid ? m.currentMatch : RunwayMatch{});
  diagf("finalize id=%s contacts=%d bounces=%d rate=%.1f g=%.2f rating=%s airport=%s rwy=%s hasRunway=%d hasAirport=%d",
        rec.id.c_str(), result.contactCount, rec.bounceCount, rec.touchdown.rateFpm,
        rec.touchdown.peakG, ratingName(rec.rating), rec.airport.ident.c_str(),
        rec.runway.designator.c_str(), rec.hasRunway ? 1 : 0, rec.hasAirport ? 1 : 0);
  if (m.store) {
    std::string err;
    if (!m.store->append(rec, &err)) {
      diagf("history append failed: %s", err.c_str());
      sendErrorCode("save_failed");
    } else {
      diagf("history append ok total=%d", m.store->total());
    }
  } else {
    diagf("history store unavailable; landing not saved");
  }
  m.currentLandingJson = recordToJson(rec, false);
  diagJson("final_json", m.currentLandingJson);
  sendToJs("la.landing.final", m.currentLandingJson);
  sendStatusLiteral("{\"state\":\"idle\"}");
  if (!m.hasActive) {
    m.currentMatchValid = false;
    m.currentMatch = RunwayMatch{};
  }
}

void flushPending(Module& m) {
  if (!m.savePending) return;
  diagf("flushPending id=%s lookupState=%d currentMatchValid=%d", m.pendingMeta.id.c_str(),
        static_cast<int>(m.lookup.state), m.currentMatchValid ? 1 : 0);
  m.savePending = false;
  const LandingResult result = m.pendingResult;
  const RecordMeta meta = m.pendingMeta;
  sendFinalAndSave(m, result, meta);
}

void emitLive(Module& m) {
  if (!m.hasActive) return;
  RecordMeta meta = m.activeMeta;
  meta.savedAtUtc = utcNowString();
  meta.hasAirport = false;
  LandingRecord rec =
      buildRecord(m.detector.result(), meta, m.currentMatchValid ? m.currentMatch : RunwayMatch{});
  ++m.liveRevision;
  m.activeLiveEmitted = true;
  diagf("live id=%s rev=%d contacts=%d hasRunway=%d airport=%s rwy=%s rate=%.1f g=%.2f",
        rec.id.c_str(), m.liveRevision, m.detector.result().contactCount, rec.hasRunway ? 1 : 0,
        rec.airport.ident.c_str(), rec.runway.designator.c_str(), rec.touchdown.rateFpm,
        rec.touchdown.peakG);
  m.currentLandingJson = recordToJson(rec, false, "provisional", m.liveRevision);
  sendToJs("la.landing.live", m.currentLandingJson);
}

void beginActive(Module& m, double simTime) {
  if (!m.hasActive) {
    // A previous finalized landing may still be waiting for its runway lookup.
    if (m.savePending) flushPending(m);
  }
  const LandingResult& res = m.detector.result();
  if (res.contactCount <= 0) return;
  const Contact& first = res.contacts[0];

  m.hasActive = true;
  m.activeLiveEmitted = false;
  m.liveRevision = 0;
  m.currentMatchValid = false;
  m.currentMatch = RunwayMatch{};

  m.activeMeta = RecordMeta{};
  m.activeMeta.id = makeRecordId();
  m.activeMeta.appVersion = kAppVersion;
  m.activeMeta.touchdownUtc = utcNowString();
  m.activeMeta.savedAtUtc = m.activeMeta.touchdownUtc;
  m.activeMeta.aircraft = currentAircraft(m);
  m.activeMeta.hasAirport = false;

  // Note: PLANE LATITUDE/LONGITUDE is the aircraft reference datum. If one
  // main gear touches first, the datum is shifted from the tyre patch by the
  // gear geometry; SimConnect does not expose contact-point lateral positions,
  // so we report the measured datum offset rather than fudging an estimate.
  diagf("first contact id=%s t=%.3f rate=%.1f source=%s peakG=%.2f ias=%.1f gs=%.1f lat=%.6f lon=%.6f hdg=%.1f track=%.1f windFrom=%.1f windKt=%.1f",
        m.activeMeta.id.c_str(), first.tSec, first.rateFpm, rateSourceName(first.rateSource),
        first.peakG, first.iasKt, first.gsKt, first.latDeg, first.lonDeg, first.headingTrueDeg,
        first.trackTrueDeg, first.windFromTrueDeg, first.windSpeedKt);
  startLookup(m, first.latDeg, first.lonDeg, first.headingTrueDeg, simTime);
  sendStatusLiteral("{\"state\":\"touchdown\"}");
}

void finalizeActive(Module& m, double simTime) {
  if (!m.hasActive) return;
  diagf("finalizeActive id=%s t=%.3f lookupState=%d currentMatchValid=%d", m.activeMeta.id.c_str(),
        simTime, static_cast<int>(m.lookup.state), m.currentMatchValid ? 1 : 0);
  m.hasActive = false;
  m.activeLiveEmitted = false;
  m.liveRevision = 0;

  RecordMeta meta = m.activeMeta;
  meta.savedAtUtc = utcNowString();
  const LandingResult result = m.detector.result();

  if (m.lookup.state == LookupState::Done || m.lookup.state == LookupState::None) {
    sendFinalAndSave(m, result, meta);
    return;
  }

  // Facility lookup still in flight: keep the finalized landing and wait for
  // the lookup result (or timeout) before writing history.
  m.savePending = true;
  m.pendingResult = result;
  m.pendingMeta = meta;
  m.pendingSince = simTime;
  diagf("finalize deferred until lookup resolves: id=%s since=%.3f", meta.id.c_str(), simTime);
}

void handleDiscard(Module& m, const char* reason) {
  const bool hadActive = m.hasActive;
  std::string id = m.activeMeta.id;
  diagf("discard reason=%s id=%s hadActive=%d lookupState=%d", reason ? reason : "discarded",
        id.c_str(), hadActive ? 1 : 0, static_cast<int>(m.lookup.state));
  m.hasActive = false;
  m.activeLiveEmitted = false;
  m.liveRevision = 0;
  m.currentLandingJson.clear();
  m.lookup.state = LookupState::Done; // ignore late facility callbacks
  m.currentMatchValid = false;
  m.currentMatch = RunwayMatch{};

  sendStatusLiteral("{\"state\":\"idle\"}");
  if (hadActive) {
    char buf[160];
    const int n = std::snprintf(buf, sizeof(buf), "{\"reason\":\"%s\",\"id\":\"%s\"}",
                                reason ? reason : "discarded", id.c_str());
    if (n > 0) {
      const int len = n < static_cast<int>(sizeof(buf)) ? n : static_cast<int>(sizeof(buf)) - 1;
      sendToJs("la.landing.discard", buf, static_cast<unsigned int>(len) + 1);
    }
  }
}

void resetFlight(Module& m, const char* reason, bool flightChanged = true) {
  diagf("resetFlight reason=%s savePending=%d hasActive=%d lookupState=%d", reason ? reason : "reset",
        m.savePending ? 1 : 0, m.hasActive ? 1 : 0, static_cast<int>(m.lookup.state));
  if (m.savePending) flushPending(m);
  if (flightChanged || m.hasActive) clearCurrentLanding(m);
  const Events ev = m.detector.reset(reason);
  if (ev.discarded) {
    char buf[128];
    const int n = std::snprintf(buf, sizeof(buf), "{\"reason\":\"%s\"}", reason ? reason : "reset");
    if (n > 0) {
      const int len = n < static_cast<int>(sizeof(buf)) ? n : static_cast<int>(sizeof(buf)) - 1;
      sendToJs("la.landing.discard", buf, static_cast<unsigned int>(len) + 1);
    }
  }
  m.hasActive = false;
  m.activeLiveEmitted = false;
  m.liveRevision = 0;
  m.lookup.state = LookupState::Done;
  m.currentMatchValid = false;
  m.currentMatch = RunwayMatch{};
  m.lastApproachStatusT = -1.0;
  m.lastLoggedState = State::Grounded;
  sendStatusLiteral("{\"state\":\"idle\"}");
}

// ---------------------------------------------------------------------------
// Per-frame path
// ---------------------------------------------------------------------------

Frame decodeFrame(const double* v, bool airplane) {
  Frame f;
  f.timeSec = v[V_TIME];
  f.onGround = v[V_ON_GROUND] != 0.0;
  f.slew = v[V_SLEW] != 0.0;
  f.airplane = airplane;
  f.simRate = v[V_SIM_RATE];

  f.touchdownFpm = std::fabs(v[V_TD_FPM]);
  f.gForce = v[V_G];
  f.accelBodyY = v[V_ACCEL_Y];
  // MSFS VERTICAL SPEED is positive up; the core uses positive down.
  f.vsFpm = -v[V_VS];
  f.aglFt = v[V_AGL];

  // MSFS reports nose-up and right-wing-down as negative; flip once here.
  f.pitchDeg = -v[V_PITCH];
  f.bankDeg = -v[V_BANK];
  f.sideslipDeg = v[V_BETA];
  f.headingTrueDeg = norm360(v[V_HDG]);

  const double vx = v[V_VEL_X];
  const double vz = v[V_VEL_Z];
  if (vx * vx + vz * vz > 1.0) {
    f.trackTrueDeg = norm360(std::atan2(vx, vz) * 180.0 / kPi);
  } else {
    f.trackTrueDeg = f.headingTrueDeg;
  }

  f.iasKt = v[V_IAS];
  f.gsKt = v[V_GS];
  f.windFromTrueDeg = norm360(v[V_WIND_DIR]);
  f.windSpeedKt = v[V_WIND_KT] < 0.0 ? 0.0 : v[V_WIND_KT];
  f.latDeg = v[V_LAT];
  f.lonDeg = v[V_LON];
  f.weightKg = v[V_WEIGHT];
  f.flapsIndex = static_cast<int>(v[V_FLAPS_IDX]);
  f.flapsPositions = static_cast<int>(v[V_FLAPS_POS]);
  return f;
}

void onFrame(Module& m, const double* v) {
  if (!m.config.monitoringEnabled || m.paused) return;
  Frame f = decodeFrame(v, m.airplane);

  if (!m.firstFrameLogged) {
    m.firstFrameLogged = true;
    diagf("first frame t=%.3f onGround=%d slew=%d simRate=%.2f aglFt=%.1f vsFpm=%.1f ias=%.1f gs=%.1f g=%.2f tdFpm=%.1f lat=%.6f lon=%.6f hdg=%.1f track=%.1f windFrom=%.1f windKt=%.1f airplane=%d",
          f.timeSec, f.onGround ? 1 : 0, f.slew ? 1 : 0, f.simRate, f.aglFt, f.vsFpm, f.iasKt,
          f.gsKt, f.gForce, f.touchdownFpm, f.latDeg, f.lonDeg, f.headingTrueDeg, f.trackTrueDeg,
          f.windFromTrueDeg, f.windSpeedKt, f.airplane ? 1 : 0);
  }

  checkLookupTimeout(m, f.timeSec);
  if (m.savePending) {
    const double elapsed = f.timeSec - m.pendingSince;
    if (elapsed >= kLookupTimeoutSec || elapsed < -0.5) flushPending(m);
  }

  const Events ev = m.detector.step(f);
  const State newState = m.detector.state();
  if (newState != m.lastLoggedState) {
    // A new airborne leg can start without a FlightLoaded event. Do not clear
    // on wheel hops or an idle status immediately following a saved landing.
    if (newState == State::Armed || newState == State::Approach) clearCurrentLanding(m);
    diagf("detector state %s -> %s t=%.3f aglFt=%.1f vsFpm=%.1f ias=%.1f onGround=%d",
          stateName(m.lastLoggedState), stateName(newState), f.timeSec, f.aglFt, f.vsFpm, f.iasKt,
          f.onGround ? 1 : 0);
    m.lastLoggedState = newState;
  }

  if (ev.approachStarted) {
    diagf("approach started t=%.3f aglFt=%.1f vsFpm=%.1f ias=%.1f", f.timeSec, f.aglFt, f.vsFpm,
          f.iasKt);
  }
  if (ev.approachEnded) {
    diagf("approach ended t=%.3f aglFt=%.1f vsFpm=%.1f ias=%.1f", f.timeSec, f.aglFt, f.vsFpm,
          f.iasKt);
  }
  if (ev.bounce) {
    const LandingResult& r = m.detector.result();
    const int idx = r.contactCount - 1;
    if (idx >= 0) {
      const Contact& c = r.contacts[idx];
      diagf("bounce contact #%d t=%.3f airBefore=%.2f rate=%.1f source=%s peakG=%.2f lat=%.6f lon=%.6f",
            idx + 1, c.tSec, c.airBeforeSec, c.rateFpm, rateSourceName(c.rateSource), c.peakG,
            c.latDeg, c.lonDeg);
    }
  }

  if (m.detector.state() == State::Approach) {
    const bool periodic = m.lastApproachStatusT < 0.0 ||
                          f.timeSec - m.lastApproachStatusT >= kStatusIntervalSec ||
                          f.timeSec < m.lastApproachStatusT;
    if (ev.approachStarted || periodic) {
      // A heading fallback is not a measured ground track.
      const double vx = v[V_VEL_X], vz = v[V_VEL_Z];
      sendApproachStatus(m, f, std::isfinite(vx) && std::isfinite(vz) && vx * vx + vz * vz > 1.0);
      m.lastApproachStatusT = f.timeSec;
    }
  } else {
    m.lastApproachStatusT = -1.0;
  }

  if (ev.approachEnded) sendStatusLiteral("{\"state\":\"idle\"}");
  if (ev.firstContact) beginActive(m, f.timeSec);
  // Replace the airborne values at confirmed contact, then revise the
  // provisional result when runway matching and the peak-G window finish.
  if ((ev.firstContact || ev.liveUpdate) && m.hasActive) emitLive(m);
  if (ev.finalized) finalizeActive(m, f.timeSec);
  if (ev.discarded) handleDiscard(m, ev.discardReason);
}

// ---------------------------------------------------------------------------
// CommBus commands (rare paths; small JSON payloads)
// ---------------------------------------------------------------------------

unsigned int trimmedSize(const char* buf, unsigned int size) {
  unsigned int n = size;
  while (n > 0 && (buf[n - 1] == '\0' || buf[n - 1] == '\n' || buf[n - 1] == '\r')) --n;
  return n;
}

bool parseSmallJson(const char* buf, unsigned int size, rapidjson::Document* doc) {
  if (!buf || !doc) return false;
  const unsigned int n = trimmedSize(buf, size);
  if (n == 0 || n > kMaxCommandBytes) return false;
  doc->Parse(buf, n);
  return !doc->HasParseError() && doc->IsObject();
}

int jsonInt(const rapidjson::Document& doc, const char* key, int fallback) {
  auto it = doc.FindMember(key);
  if (it == doc.MemberEnd() || !it->value.IsInt()) return fallback;
  return it->value.GetInt();
}

std::string jsonString(const rapidjson::Document& doc, const char* key) {
  auto it = doc.FindMember(key);
  if (it == doc.MemberEnd() || !it->value.IsString()) return {};
  return std::string(it->value.GetString(), it->value.GetStringLength());
}

bool readRatingThresholds(const rapidjson::Document& doc, const RatingThresholds& base,
                          RatingThresholds* out) {
  if (!doc.IsObject() || !out) return false;
  auto rit = doc.FindMember("rating");
  if (rit == doc.MemberEnd() || !rit->value.IsObject()) return false;
  const rapidjson::Value& r = rit->value;
  RatingThresholds t = base;
  const struct {
    const char* key;
    double* dst;
  } fields[] = {
      {"rateSmoothFpm", &t.rateSmoothFpm}, {"rateStableFpm", &t.rateStableFpm},
      {"rateFirmFpm", &t.rateFirmFpm},     {"gSmooth", &t.gSmooth},
      {"gStable", &t.gStable},             {"gFirm", &t.gFirm},
  };
  for (const auto& f : fields) {
    auto it = r.FindMember(f.key);
    if (it == r.MemberEnd()) continue;
    if (!it->value.IsNumber()) return false;
    *f.dst = it->value.GetDouble();
  }
  if (!validRatingThresholds(t)) return false;
  *out = t;
  return true;
}

// Both old rating-only files and partial updates are valid. Reject an invalid
// patch as a whole so changing one control never overwrites unrelated settings.
const char* readConfig(const rapidjson::Document& doc, UserConfig& next) {
  if (!doc.IsObject()) return "invalid_config";
  if (doc.HasMember("rating") && !readRatingThresholds(doc, next.rating, &next.rating))
    return "invalid_thresholds";
  if (doc.HasMember("monitoringEnabled")) {
    if (!doc["monitoringEnabled"].IsBool()) return "invalid_config";
    next.monitoringEnabled = doc["monitoringEnabled"].GetBool();
  }
  if (doc.HasMember("diagnosticsEnabled")) {
    if (!doc["diagnosticsEnabled"].IsBool()) return "invalid_config";
    next.diagnosticsEnabled = doc["diagnosticsEnabled"].GetBool();
  }
  if (doc.HasMember("approachAglFt")) {
    if (!doc["approachAglFt"].IsNumber()) return "invalid_config";
    next.approachAglFt = doc["approachAglFt"].GetDouble();
    if (!(next.approachAglFt >= 50.0 && next.approachAglFt <= 10000.0)) return "invalid_config";
  }
  if (doc.HasMember("rating") || doc.HasMember("monitoringEnabled") ||
      doc.HasMember("approachAglFt") || doc.HasMember("diagnosticsEnabled")) return nullptr;
  return "invalid_config";
}

std::string configJson(const UserConfig& c) {
  rapidjson::StringBuffer buf;
  rapidjson::Writer<rapidjson::StringBuffer> w(buf);
  w.StartObject();
  w.Key("monitoringEnabled"); w.Bool(c.monitoringEnabled);
  w.Key("diagnosticsEnabled"); w.Bool(c.diagnosticsEnabled);
  w.Key("approachAglFt"); w.Double(c.approachAglFt);
  w.Key("rating"); w.StartObject();
  w.Key("rateSmoothFpm"); w.Double(c.rating.rateSmoothFpm);
  w.Key("rateStableFpm"); w.Double(c.rating.rateStableFpm);
  w.Key("rateFirmFpm"); w.Double(c.rating.rateFirmFpm);
  w.Key("gSmooth"); w.Double(c.rating.gSmooth);
  w.Key("gStable"); w.Double(c.rating.gStable);
  w.Key("gFirm"); w.Double(c.rating.gFirm);
  w.EndObject();
  w.EndObject();
  return std::string(buf.GetString(), buf.GetSize());
}

bool saveConfig(const UserConfig& c) {
  const std::string json = configJson(c);
  FILE* f = std::fopen(kConfigPath, "wb");
  if (!f) return false;
  const bool ok = std::fwrite(json.data(), 1, json.size(), f) == json.size();
  return std::fclose(f) == 0 && ok;
}

void loadConfig(Module& m) {
  FILE* f = std::fopen(kConfigPath, "rb");
  if (!f) return;
  char buf[1024];
  const std::size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
  std::fclose(f);
  buf[n] = '\0';
  rapidjson::Document doc;
  doc.Parse(buf, n);
  UserConfig loaded;
  if (!doc.HasParseError() && !readConfig(doc, loaded)) m.config = loaded;
}

void onPing(const char*, unsigned int, void*) {
  if (!g) {
    diagf("cmd ping ignored: module state missing");
    return;
  }
  diagf("cmd ping -> pong");
  static const char kPong[] = "{\"appVersion\":\"0.1.1\",\"protocol\":1}";
  sendToJs("la.pong", kPong, static_cast<unsigned int>(sizeof(kPong))); // sizeof includes NUL
}

void onDiag(const char* buf, unsigned int size, void*) {
  if (!g_log) return;
  rapidjson::Document doc;
  if (!parseSmallJson(buf, size, &doc)) return;
  const std::string msg = jsonString(doc, "msg");
  if (!msg.empty()) diagf("ui: %s", msg.c_str());
}

void onConfigGet(const char*, unsigned int, void*) {
  if (!g) {
    sendErrorCode("offline");
    return;
  }
  diagf("cmd config.get enabled=%d approachAglFt=%.1f", g->config.monitoringEnabled, g->config.approachAglFt);
  sendToJs("la.config", configJson(g->config));
}

bool requestFrames(Module& m, bool enabled) {
  return !FAILED(SimConnect_RequestDataOnSimObject(m.sim, REQ_FRAME, DEF_FRAME,
      SIMCONNECT_OBJECT_ID_USER, enabled ? SIMCONNECT_PERIOD_SIM_FRAME : SIMCONNECT_PERIOD_NEVER));
}

void onConfigSet(const char* buf, unsigned int size, void*) {
  if (!g) {
    sendErrorCode("offline");
    return;
  }
  rapidjson::Document doc;
  UserConfig next = g->config;
  const char* error = parseSmallJson(buf, size, &doc) ? readConfig(doc, next) : "invalid_config";
  if (error) {
    sendErrorCode(error);
    return;
  }
  const bool toggle = next.monitoringEnabled != g->config.monitoringEnabled;
  if (toggle && !requestFrames(*g, next.monitoringEnabled)) {
    sendErrorCode("monitor_failed");
    return;
  }
  const bool startLog = next.diagnosticsEnabled && !g_log;
  if (startLog) openDiagLog();
  if ((startLog && !g_log) || !saveConfig(next)) {
    if (startLog) closeDiagLog();
    if (toggle) requestFrames(*g, g->config.monitoringEnabled);
    sendErrorCode("config_save_failed");
    return;
  }
  g->config = next;
  if (!next.diagnosticsEnabled) closeDiagLog();
  if (toggle) resetFlight(*g, next.monitoringEnabled ? "enabled" : "disabled", false);
  if (g->detector.setApproachAglFt(next.approachAglFt)) {
    g->lastApproachStatusT = -1.0;
    sendStatusLiteral("{\"state\":\"idle\"}");
  }
  g->detector.setRatingThresholds(next.rating);
  diagf("cmd config.set enabled=%d approachAglFt=%.1f", next.monitoringEnabled, next.approachAglFt);
  sendToJs("la.config", configJson(next));
  if (doc.HasMember("rating") && g->hasActive && g->activeLiveEmitted) emitLive(*g);
}

void onHistoryGet(const char* buf, unsigned int size, void*) {
  if (!g || !g->store) {
    sendErrorCode("offline");
    return;
  }
  rapidjson::Document doc;
  int offset = 0;
  int limit = 10;
  if (parseSmallJson(buf, size, &doc)) {
    offset = jsonInt(doc, "offset", 0);
    limit = jsonInt(doc, "limit", 10);
  } else {
    diagf("cmd history.get invalid payload; using defaults");
  }
  if (offset < 0) offset = 0;
  if (limit < 1) limit = 10;
  if (limit > LandingStore::kMaxPageLimit) limit = LandingStore::kMaxPageLimit;
  const HistoryPage page = g->store->getPage(offset, limit);
  diagf("cmd history.get offset=%d limit=%d -> total=%d items=%d", offset, limit, page.total,
        static_cast<int>(page.items.size()));
  sendToJs("la.history.page", historyPageToJson(page));
}

// A read-only resync is not a new landing. In particular it must not append
// history, increment the provisional revision or restart a facility lookup.
void onLandingCurrentGet(const char*, unsigned int, void*) {
  if (!g) return;
  const bool approaching = g->detector.state() == State::Approach;
  const bool recording = g->hasActive || g->savePending;
  const char* status = approaching ? g->approachJson :
      (recording ? R"({"state":"touchdown"})" : R"({"state":"idle"})");
  const char* record = approaching || g->currentLandingJson.empty() ? "null" : g->currentLandingJson.c_str();
  std::string response = "{\"status\":";
  response += status;
  response += ",\"record\":";
  response += record;
  response += '}';
  diagf("cmd landing.current.get state=%s recording=%d bytes=%zu", stateName(g->detector.state()),
        recording ? 1 : 0, g->currentLandingJson.size());
  sendToJs("la.landing.current", response);
}

void onLandingGet(const char* buf, unsigned int size, void*) {
  if (!g || !g->store) {
    sendErrorCode("offline");
    return;
  }
  rapidjson::Document doc;
  if (!parseSmallJson(buf, size, &doc)) {
    diagf("cmd landing.get invalid payload");
    sendErrorCode("not_found");
    return;
  }
  const std::string id = jsonString(doc, "id");
  if (id.size() > 64) {
    diagf("cmd landing.get id too long (%zu)", id.size());
    sendErrorCode("not_found");
    return;
  }
  std::string raw;
  if (g->store->getRecordJson(id, &raw)) {
    diagf("cmd landing.get id=%s -> found (%zu bytes)", id.c_str(), raw.size());
    sendToJs("la.landing.detail", raw);
  } else {
    diagf("cmd landing.get id=%s -> not found", id.c_str());
    sendErrorCode("not_found");
  }
}

void onHistoryDelete(const char* buf, unsigned int size, void*) {
  if (!g || !g->store) {
    sendErrorCode("offline");
    return;
  }
  rapidjson::Document doc;
  const std::string id = parseSmallJson(buf, size, &doc) ? jsonString(doc, "id") : std::string{};
  if (id.empty() || id.size() > 64) {
    sendErrorCode("not_found");
    return;
  }
  std::string error;
  if (!g->store->removeById(id, &error)) {
    diagf("history delete failed: %s", error.c_str());
    sendErrorCode(error == "record not found" ? "not_found" : "delete_failed");
    return;
  }
  if (!g->hasActive && !g->savePending && g->activeMeta.id == id) clearCurrentLanding(*g);
  const HistoryStats& stats = g->store->stats();
  rapidjson::StringBuffer response;
  rapidjson::Writer<rapidjson::StringBuffer> w(response);
  w.StartObject();
  w.Key("id"); w.String(id.data(), static_cast<rapidjson::SizeType>(id.size()));
  w.Key("stats"); w.StartObject();
  w.Key("count"); w.Int(stats.count);
  w.Key("avgRateFpm"); w.Double(stats.avgRateFpm);
  w.Key("avgPeakG"); w.Double(stats.avgPeakG);
  w.EndObject();
  w.EndObject();
  diagf("cmd history.delete ok total=%d", stats.count);
  sendToJs("la.history.deleted", response.GetString(), static_cast<unsigned int>(response.GetSize()) + 1);
}

void onHistoryClear(const char*, unsigned int, void*) {
  if (!g || !g->store) {
    sendErrorCode("offline");
    return;
  }
  std::string err;
  if (g->store->clear(&err)) {
    if (!g->hasActive && !g->savePending) clearCurrentLanding(*g);
    diagf("cmd history.clear -> ok");
    static const char kCleared[] = "{\"ok\":true}";
    sendToJs("la.history.cleared", kCleared, static_cast<unsigned int>(sizeof(kCleared)));
  } else {
    diagf("history clear failed: %s", err.c_str());
    sendErrorCode("clear_failed");
  }
}

void onExportCsv(const char*, unsigned int, void*) {
  if (!g || !g->store) {
    sendErrorCode("offline");
    return;
  }
  const std::time_t t = std::time(nullptr);
  const std::tm* tm = std::gmtime(&t);
  char stamp[24];
  if (tm) std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", tm);
  else copyFixed(stamp, sizeof(stamp), "export");
  const std::string path = std::string("\\work\\la-export-") + stamp + ".csv";
  std::string err;
  if (g->store->exportCsv(path, &err)) {
    diagf("cmd export.csv -> ok path=%s", path.c_str());
    std::string json = "{\"ok\":true,\"path\":\"\\\\work\\\\la-export-" + std::string(stamp) + ".csv\"}";
    sendToJs("la.export.done", json);
  } else {
    diagf("CSV export failed: %s", err.c_str());
    static const char kFailed[] = "{\"ok\":false,\"error\":\"export_failed\"}";
    sendToJs("la.export.done", kFailed, static_cast<unsigned int>(sizeof(kFailed)));
  }
}

// ---------------------------------------------------------------------------
// SimConnect dispatch and module entry points
// ---------------------------------------------------------------------------

void onSimObjectData(Module& m, SIMCONNECT_RECV_SIMOBJECT_DATA* d) {
  if (d->dwRequestID == REQ_FRAME) {
    if (!m.frameLayoutValid || d->dwDefineCount < V_BETA) return;
    // Copy the payload into an aligned local array; the packed SimConnect
    // header only guarantees 4-byte alignment for dwData.
    double values[V_COUNT];
    values[V_BETA] = std::numeric_limits<double>::quiet_NaN();
    const std::size_t count = d->dwDefineCount >= V_COUNT ? V_COUNT : V_BETA;
    std::memcpy(values, &d->dwData, count * sizeof(double));
    onFrame(m, values);
  } else if (d->dwRequestID == REQ_INFO) {
    Info info{};
    std::memcpy(&info, &d->dwData, sizeof(info));
    m.info = info;
    m.info.title[sizeof(m.info.title) - 1] = '\0';
    m.info.atcModel[sizeof(m.info.atcModel) - 1] = '\0';
    m.info.category[sizeof(m.info.category) - 1] = '\0';
    m.airplane = std::strcmp(m.info.category, "Airplane") == 0;
    diagf("aircraft info title=\"%s\" atcModel=\"%s\" category=\"%s\" airplane=%d",
          m.info.title, m.info.atcModel, m.info.category, m.airplane ? 1 : 0);
  }
}

void onSystemEvent(Module& m, SIMCONNECT_RECV_EVENT* ev) {
  if (ev->uEventID == EV_PAUSE) {
    m.paused = ev->dwData != 0;
    diagf("event pause paused=%d", m.paused ? 1 : 0);
    return;
  }
  if (ev->uEventID == EV_FLIGHT_LOADED) {
    diagf("event FlightLoaded");
    resetFlight(m, "flight_reload");
  } else if (ev->uEventID == EV_AIRCRAFT_LOADED) {
    diagf("event AircraftLoaded");
    resetFlight(m, "aircraft_reload");
  }
}

void CALLBACK dispatchProc(SIMCONNECT_RECV* pData, DWORD, void*) {
  if (!g || !pData) return;
  Module& m = *g;
  switch (pData->dwID) {
    case SIMCONNECT_RECV_ID_SIMOBJECT_DATA:
      onSimObjectData(m, reinterpret_cast<SIMCONNECT_RECV_SIMOBJECT_DATA*>(pData));
      break;
    case SIMCONNECT_RECV_ID_EVENT_EX1:
    case SIMCONNECT_RECV_ID_EVENT:
      onSystemEvent(m, reinterpret_cast<SIMCONNECT_RECV_EVENT*>(pData));
      break;
    case SIMCONNECT_RECV_ID_EVENT_FILENAME:
      diagf("event FlightFilename");
      resetFlight(m, "flight_reload");
      break;
    case SIMCONNECT_RECV_ID_AIRPORT_LIST: {
      const DWORD req = reinterpret_cast<SIMCONNECT_RECV_FACILITIES_LIST*>(pData)->dwRequestID;
      if (req == m.lookup.id) {
        onAirportList(m, reinterpret_cast<SIMCONNECT_RECV_AIRPORT_LIST*>(pData));
      } else {
        diagf("airport list ignored: req=%u expected=%u", req, m.lookup.id);
      }
      break;
    }
    case SIMCONNECT_RECV_ID_FACILITY_DATA:
      onFacility(m, reinterpret_cast<SIMCONNECT_RECV_FACILITY_DATA*>(pData));
      break;
    case SIMCONNECT_RECV_ID_FACILITY_DATA_END: {
      const DWORD req = reinterpret_cast<SIMCONNECT_RECV_FACILITY_DATA_END*>(pData)->RequestId;
      if (req == m.lookup.id) {
        onFacilityDone(m, m.lookup.id);
      } else {
        diagf("facility done ignored: req=%u expected=%u", req, m.lookup.id);
      }
      break;
    }
    case SIMCONNECT_RECV_ID_EXCEPTION: {
      const SIMCONNECT_RECV_EXCEPTION* ex = reinterpret_cast<SIMCONNECT_RECV_EXCEPTION*>(pData);
      diagf("SimConnect exception %u on packet %u", static_cast<unsigned>(ex->dwException),
            static_cast<unsigned>(ex->dwSendID));
      break;
    }
    default:
      break;
  }
}

void addFacilityFields(HANDLE sim) {
  const char* fields[] = {
      "OPEN AIRPORT", "N_RUNWAYS", "OPEN RUNWAY",
      "LATITUDE", "LONGITUDE", "HEADING", "LENGTH", "WIDTH",
      "PRIMARY_NUMBER", "PRIMARY_DESIGNATOR", "SECONDARY_NUMBER", "SECONDARY_DESIGNATOR",
      "OPEN PRIMARY_THRESHOLD", "LENGTH", "CLOSE PRIMARY_THRESHOLD",
      "OPEN SECONDARY_THRESHOLD", "LENGTH", "CLOSE SECONDARY_THRESHOLD",
      "CLOSE RUNWAY", "CLOSE AIRPORT",
  };
  for (const char* field : fields) {
    if (FAILED(SimConnect_AddToFacilityDefinition(sim, FAC_DEF, field))) {
      diagf("SimConnect_AddToFacilityDefinition failed: %s", field);
    }
  }
}

bool setupSimConnect(Module& m) {
  if (FAILED(SimConnect_Open(&m.sim, "LA-MSFS", nullptr, 0, 0, 0))) {
    diagf("SimConnect_Open failed");
    m.sim = 0;
    return false;
  }
  diagf("SimConnect_Open ok handle=%llu", static_cast<unsigned long long>(m.sim));

  bool ok = true;
  int dataDefs = 0;
  for (const Var& var : kVars) {
    if (FAILED(SimConnect_AddToDataDefinition(m.sim, DEF_FRAME, var.name, var.unit,
                                              SIMCONNECT_DATATYPE_FLOAT64))) {
      // Only the last variable can be omitted without shifting later values.
      if (&var != &kVars[V_BETA]) {
        m.frameLayoutValid = false;
        ok = false;
      }
      diagf("AddToDataDefinition failed: %s (%s)", var.name, var.unit);
    } else {
      ++dataDefs;
    }
  }
  diagf("frame data definitions added=%d/%d", dataDefs, static_cast<int>(V_COUNT));
  const struct {
    const char* name;
    SIMCONNECT_DATATYPE type;
  } infoFields[] = {
      {"TITLE", SIMCONNECT_DATATYPE_STRING256},
      {"ATC MODEL", SIMCONNECT_DATATYPE_STRING32},
      {"CATEGORY", SIMCONNECT_DATATYPE_STRING32},
  };
  for (const auto& f : infoFields) {
    if (FAILED(SimConnect_AddToDataDefinition(m.sim, DEF_INFO, f.name, nullptr, f.type))) {
      ok = false;
      diagf("info data definition failed: %s", f.name);
    }
  }
  addFacilityFields(m.sim);

  if (m.config.monitoringEnabled && !requestFrames(m, true)) {
    ok = false;
    m.config.monitoringEnabled = false;
    diagf("RequestDataOnSimObject REQ_FRAME failed");
  }
  if (FAILED(SimConnect_RequestDataOnSimObject(m.sim, REQ_INFO, DEF_INFO, SIMCONNECT_OBJECT_ID_USER,
                                               SIMCONNECT_PERIOD_SECOND,
                                               SIMCONNECT_DATA_REQUEST_FLAG_CHANGED))) {
    ok = false;
    diagf("RequestDataOnSimObject REQ_INFO failed");
  }
  const struct {
    DWORD id;
    const char* name;
  } events[] = {
      {EV_PAUSE, "Pause_EX1"},
      {EV_FLIGHT_LOADED, "FlightLoaded"},
      {EV_AIRCRAFT_LOADED, "AircraftLoaded"},
  };
  for (const auto& e : events) {
    if (FAILED(SimConnect_SubscribeToSystemEvent(m.sim, e.id, e.name))) {
      ok = false;
      diagf("SubscribeToSystemEvent failed: %s", e.name);
    }
  }
  if (FAILED(SimConnect_CallDispatch(m.sim, dispatchProc, nullptr))) {
    ok = false;
    diagf("SimConnect_CallDispatch failed");
  }
  diagf("simconnect setup %s", ok ? "ok" : "completed with failures");
  return true;
}

}  // namespace

extern "C" MSFS_CALLBACK void module_init(void) {
  if (g) {
    diagf("module_init ignored: already initialized");
    return;
  }
  g = new (std::nothrow) Module();
  if (!g) {
    diagf("out of memory allocating module state");
    closeDiagLog();
    return;
  }
  loadConfig(*g);
  if (g->config.diagnosticsEnabled) {
    openDiagLog();
    if (!g_log) g->config.diagnosticsEnabled = false;
  }
  diagf("module_init version=%s history=%s diag=%s", kAppVersion, kHistoryPath, kDiagPath);
  diagf("config loaded enabled=%d approachAglFt=%.1f", g->config.monitoringEnabled, g->config.approachAglFt);
  g->detector.setRatingThresholds(g->config.rating);
  g->detector.setApproachAglFt(g->config.approachAglFt);
  if (!setupSimConnect(*g)) {
    diagf("module_init failed: SimConnect_Open failed");
    delete g;
    g = nullptr;
    closeDiagLog();
    return;
  }

  if (g->store) {
    std::string err;
    if (!g->store->load(&err)) {
      diagf("history load failed: %s", err.c_str());
    } else {
      diagf("history loaded total=%d max=%d path=%s", g->store->total(), g->store->maxRecords(),
            g->store->path().c_str());
    }
  } else {
    diagf("history store allocation failed");
  }

  const struct {
    const char* name;
    fsCommBusWasmCallback cb;
  } commands[] = {
      {"la.ping", onPing},
      {"la.diag", onDiag},
      {"la.config.get", onConfigGet},
      {"la.config.set", onConfigSet},
      {"la.history.get", onHistoryGet},
      {"la.landing.get", onLandingGet},
      {"la.history.delete", onHistoryDelete},
      {"la.history.clear", onHistoryClear},
      {"la.export.csv", onExportCsv},
      {"la.landing.current.get", onLandingCurrentGet},
  };
  for (const auto& c : commands) {
    const bool registered = fsCommBusRegister(c.name, c.cb);
    diagf("commbus register %s: %s", c.name, registered ? "ok" : "failed");
  }
  diagf("module_init done");
}

extern "C" MSFS_CALLBACK void module_deinit(void) {
  if (!g) {
    diagf("module_deinit ignored: not initialized");
    closeDiagLog();
    return;
  }
  diagf("module_deinit savePending=%d hasActive=%d lookupState=%d", g->savePending ? 1 : 0,
        g->hasActive ? 1 : 0, static_cast<int>(g->lookup.state));
  // Do not lose a landing that finalized while its facility lookup was in flight.
  if (g->savePending) flushPending(*g);
  const struct {
    const char* name;
    fsCommBusWasmCallback cb;
  } commands[] = {
      {"la.ping", onPing},
      {"la.diag", onDiag},
      {"la.config.get", onConfigGet},
      {"la.config.set", onConfigSet},
      {"la.history.get", onHistoryGet},
      {"la.landing.get", onLandingGet},
      {"la.history.delete", onHistoryDelete},
      {"la.history.clear", onHistoryClear},
      {"la.export.csv", onExportCsv},
      {"la.landing.current.get", onLandingCurrentGet},
  };
  for (const auto& c : commands) {
    fsCommBusUnregister(c.name, c.cb);
  }
  if (g->sim) {
    SimConnect_Close(g->sim);
    diagf("SimConnect_Close ok");
    g->sim = 0;
  }
  delete g;
  g = nullptr;
  diagf("module_deinit done");
  closeDiagLog();
}
