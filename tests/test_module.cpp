// Native module test: links sim/src/module.cpp against tiny SimConnect/CommBus
// stubs so the WASM lifecycle, frame decoding, facility lookup, JSONL store and
// CommBus command handlers can be exercised without the simulator.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <new>
#include <string>
#include <vector>

#include <MSFS/MSFS.h>
#include <MSFS/MSFS_CommBus.h>
#include <MSFS/MSFS_WindowsTypes.h>
#include <SimConnect.h>

#include "la/types.h"

extern "C" void module_init(void);
extern "C" void module_deinit(void);

namespace {

constexpr DWORD kReqFrame = 1;
constexpr DWORD kReqInfo = 2;
constexpr DWORD kEvPause = 1;
constexpr DWORD kEvFlightLoaded = 2;
constexpr DWORD kEvAircraftLoaded = 3;

struct Broadcast {
  std::string event;
  std::string data;
};

struct SimStub {
  HANDLE handle = 0;
  bool open = false;
  bool closed = false;
  DispatchProc dispatch = nullptr;
  std::map<std::string, fsCommBusWasmCallback> callbacks;
  std::vector<Broadcast> broadcasts;
  DWORD lastListRequest = 0;
  DWORD lastFacilityRequest = 0;
  std::string lastFacilityIdent;
  std::string lastFacilityRegion;
  int frameRequests = 0;
  DWORD framePeriod = SIMCONNECT_PERIOD_NEVER;
  int infoRequests = 0;
  int subscribeCount = 0;
  bool recordBroadcasts = true;
};

std::size_t g_allocCount = 0;
bool g_countAllocs = false;

SimStub g_sim;

void fail(const char* what, int line) {
  std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
  std::exit(1);
}

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) fail(#cond, __LINE__);                                   \
  } while (0)

std::string stripNul(const char* buf, unsigned int size) {
  std::string s(buf ? buf : "", buf ? size : 0);
  while (!s.empty() && s.back() == '\0') s.pop_back();
  return s;
}

const Broadcast* lastEvent(const char* name) {
  for (auto it = g_sim.broadcasts.rbegin(); it != g_sim.broadcasts.rend(); ++it) {
    if (it->event == name) return &*it;
  }
  return nullptr;
}

int countEvents(const char* name) {
  int n = 0;
  for (const Broadcast& b : g_sim.broadcasts) {
    if (b.event == name) ++n;
  }
  return n;
}

void dispatchRecv(SIMCONNECT_RECV* p) {
  CHECK(g_sim.dispatch != nullptr);
  g_sim.dispatch(p, 0, nullptr);
}

void feedFrame(const la::Frame& f, bool withBeta = true) {
  alignas(8) static unsigned char buf[512];
  std::memset(buf, 0, sizeof(buf));
  auto* d = reinterpret_cast<SIMCONNECT_RECV_SIMOBJECT_DATA*>(buf);
  d->dwSize = static_cast<DWORD>(sizeof(buf));
  d->dwID = SIMCONNECT_RECV_ID_SIMOBJECT_DATA;
  d->dwRequestID = kReqFrame;
  d->dwDefineCount = withBeta ? 24 : 23;

  const double speed = 100.0;
  const double trackRad = f.trackTrueDeg * 3.14159265358979323846 / 180.0;
  const double vx = std::sin(trackRad) * speed;
  const double vz = std::cos(trackRad) * speed;
  const double v[24] = {
      f.timeSec,
      f.onGround ? 1.0 : 0.0,
      f.slew ? 1.0 : 0.0,
      f.touchdownFpm,
      f.gForce,
      f.accelBodyY,
      -f.vsFpm, // sim reports vertical speed positive up
      f.aglFt,
      -f.pitchDeg,
      -f.bankDeg,
      f.headingTrueDeg,
      vx,
      vz,
      f.iasKt,
      f.gsKt,
      f.windFromTrueDeg,
      f.windSpeedKt,
      f.latDeg,
      f.lonDeg,
      f.simRate,
      f.weightKg,
      static_cast<double>(f.flapsIndex),
      static_cast<double>(f.flapsPositions),
      f.sideslipDeg,
  };
  std::memcpy(&d->dwData, v, sizeof(v));
  dispatchRecv(reinterpret_cast<SIMCONNECT_RECV*>(d));
}

void feedInfo(const char* title, const char* model, const char* category) {
  std::vector<unsigned char> buf(sizeof(SIMCONNECT_RECV_SIMOBJECT_DATA) + 512, 0);
  auto* d = reinterpret_cast<SIMCONNECT_RECV_SIMOBJECT_DATA*>(buf.data());
  d->dwSize = static_cast<DWORD>(buf.size());
  d->dwID = SIMCONNECT_RECV_ID_SIMOBJECT_DATA;
  d->dwRequestID = kReqInfo;
  char payload[320] = {0};
  std::strncpy(payload, title, 255);
  std::strncpy(payload + 256, model, 31);
  std::strncpy(payload + 288, category, 31);
  std::memcpy(&d->dwData, payload, sizeof(payload));
  dispatchRecv(reinterpret_cast<SIMCONNECT_RECV*>(d));
}

void feedEvent(DWORD eventId, DWORD data) {
  SIMCONNECT_RECV_EVENT ev{};
  ev.dwSize = sizeof(ev);
  ev.dwID = SIMCONNECT_RECV_ID_EVENT_EX1;
  ev.uEventID = eventId;
  ev.dwData = data;
  dispatchRecv(reinterpret_cast<SIMCONNECT_RECV*>(&ev));
}

void feedAirportList(const char* ident, const char* region, double lat, double lon) {
  std::vector<unsigned char> buf(sizeof(SIMCONNECT_RECV_AIRPORT_LIST) + sizeof(SIMCONNECT_DATA_FACILITY_AIRPORT) * 2 + 64, 0);
  auto* list = reinterpret_cast<SIMCONNECT_RECV_AIRPORT_LIST*>(buf.data());
  list->dwSize = static_cast<DWORD>(buf.size());
  list->dwID = SIMCONNECT_RECV_ID_AIRPORT_LIST;
  list->dwRequestID = g_sim.lastListRequest;
  list->dwArraySize = 1;
  list->dwEntryNumber = 0;
  list->dwOutOf = 1;
  SIMCONNECT_DATA_FACILITY_AIRPORT& a = list->rgData[0];
  std::memset(&a, 0, sizeof(a));
  std::strncpy(a.Ident, ident, sizeof(a.Ident) - 1);
  std::strncpy(a.Region, region, sizeof(a.Region) - 1);
  a.Latitude = lat;
  a.Longitude = lon;
  dispatchRecv(reinterpret_cast<SIMCONNECT_RECV*>(list));
}

#pragma pack(push, 1)
struct TestFacRunway {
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
struct TestFacPavement {
  float length;
};
#pragma pack(pop)

void feedRunway(DWORD uniqueId, double lat, double lon, float heading, float lengthM, float widthM,
                int primaryNumber, int primaryDesignator, int secondaryNumber, int secondaryDesignator) {
  std::vector<unsigned char> buf(sizeof(SIMCONNECT_RECV_FACILITY_DATA) + 128, 0);
  auto* fd = reinterpret_cast<SIMCONNECT_RECV_FACILITY_DATA*>(buf.data());
  fd->dwSize = static_cast<DWORD>(buf.size());
  fd->dwID = SIMCONNECT_RECV_ID_FACILITY_DATA;
  fd->UserRequestId = g_sim.lastFacilityRequest;
  fd->UniqueRequestId = uniqueId;
  fd->ParentUniqueRequestId = 0;
  fd->Type = SIMCONNECT_FACILITY_DATA_RUNWAY;
  TestFacRunway r{lat, lon, heading, lengthM, widthM, primaryNumber, primaryDesignator, secondaryNumber,
                  secondaryDesignator};
  std::memcpy(&fd->Data, &r, sizeof(r));
  dispatchRecv(reinterpret_cast<SIMCONNECT_RECV*>(fd));
}

void feedThreshold(DWORD parentUniqueId, float lengthM) {
  std::vector<unsigned char> buf(sizeof(SIMCONNECT_RECV_FACILITY_DATA) + 32, 0);
  auto* fd = reinterpret_cast<SIMCONNECT_RECV_FACILITY_DATA*>(buf.data());
  fd->dwSize = static_cast<DWORD>(buf.size());
  fd->dwID = SIMCONNECT_RECV_ID_FACILITY_DATA;
  fd->UserRequestId = g_sim.lastFacilityRequest;
  fd->UniqueRequestId = parentUniqueId + 100;
  fd->ParentUniqueRequestId = parentUniqueId;
  fd->Type = SIMCONNECT_FACILITY_DATA_PAVEMENT;
  TestFacPavement p{lengthM};
  std::memcpy(&fd->Data, &p, sizeof(p));
  dispatchRecv(reinterpret_cast<SIMCONNECT_RECV*>(fd));
}

void feedFacilityEnd() {
  SIMCONNECT_RECV_FACILITY_DATA_END end{};
  end.dwSize = sizeof(end);
  end.dwID = SIMCONNECT_RECV_ID_FACILITY_DATA_END;
  end.RequestId = g_sim.lastFacilityRequest;
  dispatchRecv(reinterpret_cast<SIMCONNECT_RECV*>(&end));
}

void sendCommand(const char* name, const std::string& json) {
  auto it = g_sim.callbacks.find(name);
  CHECK(it != g_sim.callbacks.end());
  it->second(json.c_str(), static_cast<unsigned int>(json.size() + 1), nullptr);
}

std::string currentSnapshot() {
  const int before = countEvents("la.landing.current");
  sendCommand("la.landing.current.get", "{}");
  CHECK(countEvents("la.landing.current") == before + 1);
  return lastEvent("la.landing.current")->data;
}

constexpr char kEmptySnapshot[] = R"({"status":{"state":"idle"},"record":null})";

std::string readFile(const char* path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

la::Frame baseFrame(double t, bool onGround, double aglFt, double vsFpm) {
  la::Frame f;
  f.timeSec = t;
  f.onGround = onGround;
  f.aglFt = aglFt;
  f.vsFpm = vsFpm;
  f.simRate = 1.0;
  f.iasKt = 140.0;
  f.gsKt = 140.0;
  f.sideslipDeg = -0.25;
  f.headingTrueDeg = 340.0;
  f.trackTrueDeg = 340.0;
  f.windFromTrueDeg = 350.0;
  f.windSpeedKt = 10.0;
  f.latDeg = 31.1434;
  f.lonDeg = 121.8052;
  f.weightKg = 60000.0;
  f.flapsIndex = 3;
  f.flapsPositions = 5;
  return f;
}

void flyApproachToTouchdown(double t0, bool withBounce) {
  feedFrame(baseFrame(t0, true, 0.0, 0.0));
  feedFrame(baseFrame(t0 + 1.0, false, 100.0, -300.0));
  feedFrame(baseFrame(t0 + 4.1, false, 200.0, -300.0));
  feedFrame(baseFrame(t0 + 5.0, false, 300.0, 700.0));
  feedFrame(baseFrame(t0 + 6.0, false, 50.0, 700.0));

  la::Frame contact = baseFrame(t0 + 6.5, true, 0.0, 700.0);
  contact.gForce = 1.30;
  contact.touchdownFpm = 220.0;
  feedFrame(contact);
  contact.timeSec = t0 + 6.55;
  feedFrame(contact);
  contact.timeSec = t0 + 6.6;
  feedFrame(contact);
  if (withBounce) {
    la::Frame air = baseFrame(t0 + 7.0, false, 2.0, 300.0);
    feedFrame(air);
    air.timeSec = t0 + 7.1;
    feedFrame(air);
    la::Frame second = baseFrame(t0 + 7.5, true, 0.0, 400.0);
    second.gForce = 1.45;
    second.touchdownFpm = 320.0;
    feedFrame(second);
    second.timeSec = t0 + 7.55;
    feedFrame(second);
    second.timeSec = t0 + 7.6;
    feedFrame(second);
  }
}

}  // namespace

// Allocation probe for the module's per-frame path.
void* operator new(std::size_t size) {
  if (g_countAllocs) ++g_allocCount;
  if (void* p = std::malloc(size ? size : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void* operator new[](std::size_t size) {
  if (g_countAllocs) ++g_allocCount;
  if (void* p = std::malloc(size ? size : 1)) return p;
  throw std::bad_alloc();
}
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

// ---- SimConnect / CommBus stubs -------------------------------------------

extern "C" {

bool fsCommBusCall(const char* eventName, const char* buf, unsigned int bufSize,
                   FsCommBusBroadcastFlags) {
  if (!eventName) return false;
  if (!g_sim.recordBroadcasts) return true;
  g_sim.broadcasts.push_back(Broadcast{eventName, stripNul(buf, bufSize)});
  return true;
}

bool fsCommBusRegister(const char* eventName, fsCommBusWasmCallback callback, void*) {
  if (!eventName || !callback) return false;
  g_sim.callbacks[eventName] = callback;
  return true;
}

int fsCommBusUnregister(const char* eventName, fsCommBusWasmCallback) {
  if (!eventName) return 0;
  return static_cast<int>(g_sim.callbacks.erase(eventName));
}

HRESULT SimConnect_Open(HANDLE* phSimConnect, const char*, void*, DWORD, HANDLE, DWORD) {
  g_sim.handle = 1;
  g_sim.open = true;
  g_sim.closed = false;
  if (phSimConnect) *phSimConnect = g_sim.handle;
  return S_OK;
}

HRESULT SimConnect_Close(HANDLE) {
  g_sim.open = false;
  g_sim.closed = true;
  return S_OK;
}

HRESULT SimConnect_AddToDataDefinition(HANDLE, DWORD, const char*, const char*, DWORD) {
  return S_OK;
}

HRESULT SimConnect_AddToFacilityDefinition(HANDLE, DWORD, const char*) {
  return S_OK;
}

HRESULT SimConnect_RequestDataOnSimObject(HANDLE, DWORD RequestID, DWORD, DWORD, DWORD period, DWORD) {
  if (RequestID == kReqFrame) {
    ++g_sim.frameRequests;
    g_sim.framePeriod = period;
  }
  if (RequestID == kReqInfo) ++g_sim.infoRequests;
  return S_OK;
}

HRESULT SimConnect_SubscribeToSystemEvent(HANDLE, DWORD, const char*) {
  ++g_sim.subscribeCount;
  return S_OK;
}

HRESULT SimConnect_CallDispatch(HANDLE, DispatchProc pfcnDispatch, void*) {
  g_sim.dispatch = pfcnDispatch;
  return S_OK;
}

HRESULT SimConnect_RequestFacilitiesList_EX1(HANDLE, DWORD, DWORD RequestID) {
  g_sim.lastListRequest = RequestID;
  return S_OK;
}

HRESULT SimConnect_RequestFacilityData(HANDLE, DWORD, DWORD RequestID, const char* ICAO,
                                       const char* Region) {
  g_sim.lastFacilityRequest = RequestID;
  g_sim.lastFacilityIdent = ICAO ? ICAO : "";
  g_sim.lastFacilityRegion = Region ? Region : "";
  return S_OK;
}

}  // extern "C"

int main() {
  const char* historyPath = "module-test-landings.jsonl";
  const char* diagPath = "module-test-diagnostics.log";
  std::remove(historyPath);
  std::remove("module-test-landings.jsonl.tmp");
  std::remove("module-test-landings.jsonl.bak");
  std::remove(diagPath);
  std::remove("module-test-diagnostics.log.old");
  std::remove("module-test-config.json");

  module_init();
  CHECK(g_sim.open);
  CHECK(g_sim.dispatch != nullptr);
  CHECK(g_sim.frameRequests == 1);
  CHECK(g_sim.infoRequests == 1);
  CHECK(g_sim.subscribeCount == 3);
  CHECK(g_sim.callbacks.count("la.ping") == 1);
  CHECK(g_sim.callbacks.count("la.diag") == 1);
  CHECK(g_sim.callbacks.count("la.config.get") == 1);
  CHECK(g_sim.callbacks.count("la.config.set") == 1);
  CHECK(g_sim.callbacks.count("la.history.get") == 1);
  CHECK(g_sim.callbacks.count("la.landing.get") == 1);
  CHECK(g_sim.callbacks.count("la.landing.current.get") == 1);
  CHECK(currentSnapshot() == kEmptySnapshot);
  CHECK(g_sim.callbacks.count("la.history.clear") == 1);
  CHECK(g_sim.callbacks.count("la.history.delete") == 1);
  CHECK(g_sim.callbacks.count("la.export.csv") == 1);

  sendCommand("la.config.get", "{}");
  CHECK(lastEvent("la.config")->data.find("\"diagnosticsEnabled\":false") != std::string::npos);
  sendCommand("la.diag", "{\"msg\":\"must not create a log\"}");
  CHECK(!std::ifstream(diagPath).good());
  sendCommand("la.config.set", "{\"diagnosticsEnabled\":true}");
  CHECK(lastEvent("la.config")->data.find("\"diagnosticsEnabled\":true") != std::string::npos);
  module_deinit();
  module_init();
  CHECK(!readFile(diagPath).empty());
  feedInfo("Airbus A320neo", "A320", "Airplane");

  // Landing 1: lookup resolves while the G window is open, then a bounce.
  flyApproachToTouchdown(0.0, true);
  const Broadcast* status = lastEvent("la.status");
  CHECK(status && status->data.find("\"state\":\"touchdown\"") != std::string::npos);
  CHECK(g_sim.lastListRequest >= 1000);
  CHECK(lastEvent("la.landing.live") != nullptr);
  CHECK(lastEvent("la.landing.live")->data.find("\"runway\":null") != std::string::npos);
  CHECK(lastEvent("la.landing.live")->data.find("\"sideslipDeg\":-0.25") != std::string::npos);

  feedAirportList("ZSPD", "ZS", 31.1434, 121.8052);
  CHECK(g_sim.lastFacilityRequest == g_sim.lastListRequest);
  CHECK(g_sim.lastFacilityIdent == "ZSPD");
  CHECK(g_sim.lastFacilityRegion == "ZS");

  feedRunway(77, 31.1434, 121.8052, 340.0f, 3000.0f, 45.0f, 34, 1, 16, 1);
  feedThreshold(77, 100.0f);
  feedThreshold(77, 150.0f);
  feedFacilityEnd();
  CHECK(lastEvent("la.landing.live")->data.find("\"designator\":\"34L\"") != std::string::npos);
  const int beforePeak = countEvents("la.landing.live");
  const auto latestLive = lastEvent("la.landing.live")->data;
  CHECK(currentSnapshot() == "{\"status\":{\"state\":\"touchdown\"},\"record\":" + latestLive + "}");
  CHECK(countEvents("la.landing.live") == beforePeak);

  // Closing the G window revises the provisional record.
  feedFrame(baseFrame(8.6, true, 0.0, 0.0));
  CHECK(countEvents("la.landing.live") == beforePeak + 1);
  const Broadcast* live = lastEvent("la.landing.live");
  CHECK(live != nullptr);
  CHECK(live->data.find("\"stage\":\"provisional\"") != std::string::npos);
  CHECK(live->data.find("\"ident\":\"ZSPD\"") != std::string::npos);
  CHECK(live->data.find("\"designator\":\"34L\"") != std::string::npos);

  // Finalize after 8 s on the ground.
  feedFrame(baseFrame(15.6, true, 0.0, 0.0));
  const Broadcast* finalEv = lastEvent("la.landing.final");
  CHECK(finalEv != nullptr);
  // Copy before later commands append to the broadcast vector.
  const std::string finalData = finalEv->data;
  CHECK(finalData.find("\"ident\":\"ZSPD\"") != std::string::npos);
  CHECK(finalData.find("\"designator\":\"34L\"") != std::string::npos);
  CHECK(finalData.find("\"bounceCount\":1") != std::string::npos);
  CHECK(finalData.find("\"sideslipDeg\":-0.25") != std::string::npos);
  CHECK(finalData.find("\"stage\"") == std::string::npos);
  CHECK(status = lastEvent("la.status"));
  CHECK(status && status->data.find("\"state\":\"idle\"") != std::string::npos);

  // A late or reopened panel gets the exact final record without another
  // final event, append, lookup or change to the stored data.
  const auto savedHistory = readFile(historyPath);
  const std::string savedSnapshot = "{\"status\":{\"state\":\"idle\"},\"record\":" + finalData + "}";
  CHECK(currentSnapshot() == savedSnapshot);
  CHECK(currentSnapshot() == savedSnapshot);
  CHECK(countEvents("la.landing.final") == 1);
  CHECK(readFile(historyPath) == savedHistory);

  // History and detail commands.
  sendCommand("la.ping", "{}");
  CHECK(lastEvent("la.pong") != nullptr);
  const std::string versionField = std::string("\"appVersion\":\"") + la::kAppVersion + "\"";
  CHECK(lastEvent("la.pong")->data.find(versionField) != std::string::npos);
  CHECK(finalData.find(versionField) != std::string::npos);
  sendCommand("la.config.get", "{}");
  const Broadcast* cfgEv = lastEvent("la.config");
  CHECK(cfgEv != nullptr);
  CHECK(cfgEv->data.find("\"rateSmoothFpm\":120") != std::string::npos);
  CHECK(cfgEv->data.find("\"monitoringEnabled\":true") != std::string::npos);
  CHECK(cfgEv->data.find("\"approachAglFt\":1500") != std::string::npos);
  sendCommand("la.config.set",
              "{\"rating\":{\"rateSmoothFpm\":80,\"rateStableFpm\":200,"
              "\"rateFirmFpm\":400,\"gSmooth\":1.1,\"gStable\":1.3,\"gFirm\":1.6}}");
  cfgEv = lastEvent("la.config");
  CHECK(cfgEv != nullptr);
  CHECK(cfgEv->data.find("\"rateSmoothFpm\":80") != std::string::npos);
  CHECK(cfgEv->data.find("\"gFirm\":1.6") != std::string::npos);
  CHECK(!readFile("module-test-config.json").empty());
  sendCommand("la.config.set", "{\"rating\":{\"rateSmoothFpm\":300,\"rateStableFpm\":100}}");
  const Broadcast* errEv = lastEvent("la.error");
  CHECK(errEv != nullptr && errEv->data.find("invalid_thresholds") != std::string::npos);
  sendCommand("la.diag", "{\"msg\":\"module diag test\"}");
  sendCommand("la.history.get", "{\"offset\":0,\"limit\":10}");
  const Broadcast* page = lastEvent("la.history.page");
  CHECK(page != nullptr);
  CHECK(page->data.find("\"total\":1") != std::string::npos);
  CHECK(page->data.find("\"airportIdent\":\"ZSPD\"") != std::string::npos);
  CHECK(page->data.find("\"runwayDesignator\":\"34L\"") != std::string::npos);

  const std::string marker = "\"id\":\"";
  const size_t idPos = finalData.find(marker);
  CHECK(idPos != std::string::npos);
  const size_t idStart = idPos + marker.size();
  const size_t idEnd = finalData.find('"', idStart);
  CHECK(idEnd != std::string::npos && idEnd > idStart);
  const std::string id = finalData.substr(idStart, idEnd - idStart);
  sendCommand("la.landing.get", "{\"id\":\"" + id + "\"}");
  const Broadcast* detail = lastEvent("la.landing.detail");
  CHECK(detail != nullptr);
  CHECK(detail->data.find("\"designator\":\"34L\"") != std::string::npos);
  CHECK(detail->data.find("\"centerlineOffsetFt\"") != std::string::npos);

  sendCommand("la.history.delete", "{\"id\":\"missing\"}");
  CHECK(lastEvent("la.error")->data.find("not_found") != std::string::npos);
  CHECK(countEvents("la.history.deleted") == 0);
  CHECK(currentSnapshot() == savedSnapshot);
  CHECK(!readFile(historyPath).empty());
  sendCommand("la.history.delete", "{\"id\":\"" + id + "\"}");
  CHECK(lastEvent("la.history.deleted")->data.find(id) != std::string::npos);
  CHECK(lastEvent("la.history.deleted")->data.find("\"count\":0") != std::string::npos);
  CHECK(currentSnapshot() == kEmptySnapshot);
  CHECK(readFile(historyPath).empty());
  sendCommand("la.history.clear", "{}");
  CHECK(lastEvent("la.history.cleared") != nullptr);
  sendCommand("la.history.get", "{\"offset\":0,\"limit\":10}");
  CHECK(lastEvent("la.history.page")->data.find("\"total\":0") != std::string::npos);

  // Landing 2: finalize while the facility lookup is still in flight; the
  // record is held and then saved on timeout without runway data.
  feedEvent(kEvFlightLoaded, 0);
  flyApproachToTouchdown(30.0, false);
  // Do not answer the facility lookup. Finalize at contact + 8 s.
  feedFrame(baseFrame(45.6, true, 0.0, 0.0));
  const int finalsBefore = countEvents("la.landing.final");
  CHECK(finalsBefore == 1);
  CHECK(currentSnapshot().find("\"stage\":\"provisional\"") != std::string::npos);
  // Advance past the 10 s lookup timeout.
  feedFrame(baseFrame(55.7, true, 0.0, 0.0));
  CHECK(countEvents("la.landing.final") == 2);
  const Broadcast* final2 = lastEvent("la.landing.final");
  CHECK(final2 && final2->data.find("\"runway\":null") != std::string::npos);
  CHECK(currentSnapshot().find("\"runway\":null") != std::string::npos);

  // Pause/resume events do not corrupt state.
  feedEvent(kEvPause, 1);
  feedFrame(baseFrame(56.0, true, 0.0, 0.0));
  feedEvent(kEvPause, 0);

  // The next takeoff clears the card, not the saved history.
  feedFrame(baseFrame(57.0, false, 5.0, -400.0));
  feedFrame(baseFrame(60.5, false, 100.0, -400.0));
  CHECK(lastEvent("la.landing.current")->data == kEmptySnapshot);
  CHECK(currentSnapshot() == kEmptySnapshot);
  CHECK(!readFile(historyPath).empty());

  // Per-frame probe: 10,000 grounded frames must not allocate in the module.
  feedEvent(kEvFlightLoaded, 0);
  g_sim.recordBroadcasts = false;
  g_allocCount = 0;
  g_countAllocs = true;
  for (int i = 0; i < 10000; ++i) {
    feedFrame(baseFrame(200.0 + static_cast<double>(i) * 0.016, true, 0.0, 0.0));
  }
  g_countAllocs = false;
  CHECK(g_allocCount == 0);

  // Exercise the 4 Hz status encoder on a sustained approach.
  feedEvent(kEvFlightLoaded, 0);
  feedFrame(baseFrame(300.0, true, 0.0, 0.0));
  feedFrame(baseFrame(301.0, false, 100.0, -300.0));
  feedFrame(baseFrame(304.1, false, 200.0, -300.0));
  feedFrame(baseFrame(305.0, false, 300.0, 700.0));
  g_allocCount = 0;
  g_countAllocs = true;
  for (int i = 0; i < 10000; ++i) {
    feedFrame(baseFrame(305.1 + static_cast<double>(i) * 0.016, false, 300.0 - static_cast<double>(i) * 0.02, 700.0));
  }
  g_countAllocs = false;
  CHECK(g_allocCount == 0);
  g_sim.recordBroadcasts = true;

  // Changing the display threshold mid-flight preserves the armed detector.
  feedEvent(kEvFlightLoaded, 0);
  feedFrame(baseFrame(400, false, 1600, 500));
  auto approach = baseFrame(403.5, false, 1500, 500);
  approach.bankDeg = -3.5;
  approach.pitchDeg = 2.5;
  approach.gForce = 1.04;
  approach.trackTrueDeg = 355.0;
  approach.gsKt = 133.0;
  feedFrame(approach);
  const std::string snapshot = lastEvent("la.status")->data;
  for (const char* field : {"\"state\":\"approach\"", "\"aglFt\":1500", "\"vsFpm\":500", "\"iasKt\":140",
                            "\"gsKt\":133", "\"gForce\":1.04", "\"headingTrueDeg\":340", "\"trackTrueDeg\":355",
                            "\"bankDeg\":-3.5", "\"pitchDeg\":2.5", "\"sideslipDeg\":-0.25",
                            "\"windFromTrueDeg\":350", "\"windSpeedKt\":10"}) {
    CHECK(snapshot.find(field) != std::string::npos);
  }
  CHECK(currentSnapshot() == "{\"status\":" + snapshot + ",\"record\":null}");
  const int beforeTick = countEvents("la.status");
  approach.timeSec += 0.125;
  feedFrame(approach);
  CHECK(countEvents("la.status") == beforeTick);
  approach.timeSec += 0.125;
  feedFrame(approach, false);
  CHECK(countEvents("la.status") == beforeTick + 1);
  CHECK(lastEvent("la.status")->data.find("sideslipDeg") == std::string::npos);
  sendCommand("la.config.set", "{\"approachAglFt\":800}");
  CHECK(lastEvent("la.status")->data.find("idle") != std::string::npos);
  CHECK(lastEvent("la.config")->data.find("\"rateSmoothFpm\":80") != std::string::npos);
  feedFrame(baseFrame(404, false, 801, 500));
  CHECK(lastEvent("la.status")->data.find("idle") != std::string::npos);
  feedFrame(baseFrame(405, false, 800, 500));
  CHECK(lastEvent("la.status")->data.find("approach") != std::string::npos);
  sendCommand("la.config.set", "{\"approachAglFt\":10001,\"monitoringEnabled\":false}");
  CHECK(lastEvent("la.error")->data.find("invalid_config") != std::string::npos);
  CHECK(g_sim.framePeriod == SIMCONNECT_PERIOD_SIM_FRAME);
  feedFrame(baseFrame(406, true, 0, 0));
  feedFrame(baseFrame(406.1, true, 0, 0));
  CHECK(lastEvent("la.status")->data.find("touchdown") != std::string::npos);
  sendCommand("la.config.set", "{\"monitoringEnabled\":false}");
  CHECK(lastEvent("la.landing.discard")->data.find("disabled") != std::string::npos);
  CHECK(currentSnapshot() == kEmptySnapshot);
  CHECK(g_sim.framePeriod == SIMCONNECT_PERIOD_NEVER);
  const int statuses = countEvents("la.status");
  flyApproachToTouchdown(420, false);
  feedFrame(baseFrame(440, true, 0, 0));
  CHECK(countEvents("la.status") == statuses);
  CHECK(countEvents("la.landing.final") == 2);
  const int frameRequests = g_sim.frameRequests;
  module_deinit();
  module_init();
  CHECK(g_sim.frameRequests == frameRequests);
  sendCommand("la.config.get", "{}");
  CHECK(lastEvent("la.config")->data.find("\"monitoringEnabled\":false") != std::string::npos);
  CHECK(lastEvent("la.config")->data.find("\"approachAglFt\":800") != std::string::npos);
  sendCommand("la.config.set", "{\"monitoringEnabled\":true}");
  CHECK(g_sim.framePeriod == SIMCONNECT_PERIOD_SIM_FRAME);
  feedFrame(baseFrame(450, false, 900, 500));
  feedFrame(baseFrame(454, false, 800, 500));
  CHECK(lastEvent("la.status")->data.find("approach") != std::string::npos);

  sendCommand("la.config.set", "{\"diagnosticsEnabled\":false}");
  const std::string before = readFile(diagPath);
  sendCommand("la.diag", "{\"msg\":\"must not append\"}");
  sendCommand("la.ping", "{}");
  module_deinit();
  module_init();
  sendCommand("la.config.get", "{}");
  CHECK(lastEvent("la.config")->data.find("\"diagnosticsEnabled\":false") != std::string::npos);
  CHECK(lastEvent("la.config")->data.find("\"approachAglFt\":800") != std::string::npos);
  CHECK(readFile(diagPath) == before);

  // Fly with no listeners. Both provisional and final results must survive
  // missed broadcasts, but neither history nor a module restart seeds a card.
  CHECK(currentSnapshot() == kEmptySnapshot);
  g_sim.recordBroadcasts = false;
  flyApproachToTouchdown(500, false);
  g_sim.recordBroadcasts = true;
  CHECK(currentSnapshot().find("\"stage\":\"provisional\"") != std::string::npos);
  g_sim.recordBroadcasts = false;
  feedFrame(baseFrame(519, true, 0, 0));
  g_sim.recordBroadcasts = true;
  CHECK(currentSnapshot().find("\"record\":{") != std::string::npos);
  CHECK(currentSnapshot().find("\"state\":\"idle\"") != std::string::npos);
  feedEvent(kEvFlightLoaded, 0);
  CHECK(currentSnapshot() == kEmptySnapshot);
  CHECK(!readFile(historyPath).empty());
  flyApproachToTouchdown(530, false);
  feedFrame(baseFrame(549, true, 0, 0));
  CHECK(currentSnapshot() != kEmptySnapshot);
  sendCommand("la.history.clear", "{}");
  CHECK(currentSnapshot() == kEmptySnapshot);

  // Older files have only rating thresholds. Keep them and default logs off.
  module_deinit();
  {
    std::ofstream legacy("module-test-config.json");
    legacy << R"({"rating":{"rateSmoothFpm":98,"gSmooth":1.18}})";
  }
  module_init();
  sendCommand("la.config.get", "{}");
  CHECK(lastEvent("la.config")->data.find("\"rateSmoothFpm\":98") != std::string::npos);
  CHECK(lastEvent("la.config")->data.find("\"monitoringEnabled\":true") != std::string::npos);
  CHECK(lastEvent("la.config")->data.find("\"diagnosticsEnabled\":false") != std::string::npos);
  CHECK(lastEvent("la.config")->data.find("\"approachAglFt\":1500") != std::string::npos);
  CHECK(readFile(diagPath) == before);

  // Deinit must close SimConnect, unregister CommBus handlers and free state.
  module_deinit();
  CHECK(g_sim.closed);
  CHECK(g_sim.callbacks.empty());

  const std::string diag = readFile(diagPath);
  CHECK(diag.find("module_init version=") != std::string::npos);
  CHECK(diag.find("SimConnect_Open ok") != std::string::npos);
  CHECK(diag.find("commbus register la.ping: ok") != std::string::npos);
  CHECK(diag.find("history loaded total=0") != std::string::npos);
  CHECK(diag.find("history load failed") == std::string::npos);
  CHECK(diag.find("first frame") != std::string::npos);
  CHECK(diag.find("airport candidates=1") != std::string::npos);
  CHECK(diag.find("runway matched") != std::string::npos);
  CHECK(diag.find("finalize id=") != std::string::npos);
  CHECK(diag.find("final_json:") != std::string::npos);
  CHECK(diag.find("cmd ping -> pong") != std::string::npos);
  CHECK(diag.find("cmd history.get") != std::string::npos);
  CHECK(diag.find("cmd landing.get") != std::string::npos);
  CHECK(diag.find("cmd history.clear") != std::string::npos);
  CHECK(diag.find("cmd config.get") != std::string::npos);
  CHECK(diag.find("cmd config.set") != std::string::npos);
  CHECK(diag.find("ui: module diag test") != std::string::npos);
  CHECK(diag.find("config load") != std::string::npos);
  CHECK(diag.find("finalize deferred until lookup resolves") != std::string::npos);
  CHECK(diag.find("module_deinit done") != std::string::npos);

  std::remove(historyPath);
  std::remove("module-test-landings.jsonl.tmp");
  std::remove("module-test-landings.jsonl.bak");
  std::remove(diagPath);
  std::remove("module-test-diagnostics.log.old");
  std::remove("module-test-config.json");
  std::printf("module tests passed\n");
  return 0;
}
