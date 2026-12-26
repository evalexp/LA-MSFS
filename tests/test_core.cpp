#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <string>
#include <vector>

#include <rapidjson/document.h>

#include "la/detector.h"
#include "la/json.h"
#include "la/rating.h"
#include "la/record.h"
#include "la/runway.h"
#include "la/store.h"

// ---------------------------------------------------------------------------
// Allocation probe: lets tests assert that Detector::step does not allocate.
// ---------------------------------------------------------------------------
namespace {
thread_local bool g_countAllocs = false;
std::atomic<long long> g_allocCount{0};
}  // namespace

void* operator new(std::size_t size) {
  if (g_countAllocs) g_allocCount.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  if (g_countAllocs) g_allocCount.fetch_add(1, std::memory_order_relaxed);
  return std::malloc(size == 0 ? 1 : size);
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  return ::operator new(size, std::nothrow);
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {

using namespace la;

constexpr double kDt = 1.0 / 60.0;

struct Harness {
  Detector det;
  double t = 0.0;
  Frame f;
  Events ev;
  int firsts = 0;
  int bounces = 0;
  int lives = 0;
  int finals = 0;
  int discards = 0;
  int starts = 0;
  int ends = 0;
  int touchAndGoes = 0;
  const char* lastReason = nullptr;
  LandingResult lastFinal;

  explicit Harness(Config cfg = {}) : det(cfg) {
    f.onGround = true;
    f.aglFt = 0.0;
    f.vsFpm = 0.0;
    f.iasKt = 0.0;
    f.gsKt = 0.0;
    f.gForce = 1.0;
    f.touchdownFpm = 0.0;
  }

  Events tick() {
    t += kDt;
    f.timeSec = t;
    ev = det.step(f);
    if (ev.firstContact) ++firsts;
    if (ev.bounce) ++bounces;
    if (ev.liveUpdate) ++lives;
    if (ev.finalized) {
      ++finals;
      lastFinal = det.result();
    }
    if (ev.discarded) {
      ++discards;
      lastReason = ev.discardReason;
    }
    if (ev.approachStarted) ++starts;
    if (ev.approachEnded) ++ends;
    if (ev.touchAndGo) ++touchAndGoes;
    return ev;
  }

  void run(int frames) {
    for (int i = 0; i < frames; ++i) tick();
  }

  void flyAirborne(double seconds, double agl = 600.0, double vsDown = 500.0, double ias = 140.0) {
    f.onGround = false;
    f.aglFt = agl;
    f.vsFpm = vsDown;
    f.iasKt = ias;
    f.gsKt = ias;
    f.gForce = 1.0;
    run(static_cast<int>(std::ceil(seconds / kDt)));
  }

  void startApproach() {
    f.onGround = false;
    f.aglFt = 300.0;
    f.vsFpm = 700.0;
    f.iasKt = 145.0;
    f.gsKt = 140.0;
    f.gForce = 1.0;
    tick();
  }

  // Sets the first on-ground frame. The caller ticks the remaining debounce frames.
  void touchGround(double latchFpm, double gPeak, double gsKt = 120.0) {
    f.onGround = true;
    f.aglFt = 0.0;
    f.vsFpm = 0.0;
    f.iasKt = 100.0;
    f.gsKt = gsKt;
    f.touchdownFpm = latchFpm;
    f.gForce = gPeak;
    f.accelBodyY = 0.0;
  }

  // Ticks the first four on-ground frames (~67 ms) so the contact debounce
  // completes. Leaves gForce at afterG for the remainder of the rollout.
  void settleContact(double peakG, double afterG = 1.05) {
    f.gForce = peakG;
    for (int i = 0; i < 4; ++i) tick();
    f.gForce = afterG;
  }

  void flyBounce(double seconds, double latchBefore, double agl = 6.0) {
    f.onGround = false;
    f.aglFt = agl;
    f.vsFpm = 200.0;
    f.iasKt = 90.0;
    f.gsKt = 100.0;
    f.gForce = 1.0;
    f.touchdownFpm = latchBefore;
    run(static_cast<int>(std::ceil(seconds / kDt)));
  }
};

// Completes a standard landing and returns the touchdown time.
double flyStandardLanding(Harness& h, double rateFpm = 180.0, double peakG = 1.21) {
  h.flyAirborne(3.2);
  h.startApproach();
  REQUIRE(h.det.state() == State::Approach);
  h.touchGround(rateFpm, peakG, 151.0);
  h.settleContact(peakG);
  const double touchT = h.det.result().firstContactTimeSec;
  h.run(520);
  return touchT;
}

RunwayInfo northRunway() {
  RunwayInfo r;
  r.airportIdent = "ZSPD";
  r.airportName = "Shanghai Pudong Intl";
  r.designator = "36";
  r.thresholdLatDeg = 0.0;
  r.thresholdLonDeg = 0.0;
  r.headingTrueDeg = 0.0;
  r.lengthFt = 10000.0;
  r.widthFt = 200.0;
  return r;
}

// Offset a point relative to a threshold using the same local projection as the core.
void offsetPoint(double thLat, double thLon, double headingDeg, double alongFt, double rightFt,
                 double* latDeg, double* lonDeg) {
  const double hdg = headingDeg * 3.14159265358979323846 / 180.0;
  const double fwdN = std::cos(hdg), fwdE = std::sin(hdg);
  const double rightN = -std::sin(hdg), rightE = std::cos(hdg);
  const double northFt = alongFt * fwdN + rightFt * rightN;
  const double eastFt = alongFt * fwdE + rightFt * rightE;
  const double metersPerDeg = 111320.0;
  const double feetPerMeter = 3.280839895013123;
  *latDeg = thLat + northFt / (metersPerDeg * feetPerMeter);
  *lonDeg = thLon + eastFt / (metersPerDeg * feetPerMeter * std::cos(thLat * 3.14159265358979323846 / 180.0));
}

LandingRecord sampleRecord(const std::string& id, double rate, double g, const std::string& title) {
  LandingRecord r;
  r.id = id;
  r.savedAtUtc = "2026-01-15T14:32:18Z";
  r.touchdownUtc = "2026-01-15T14:32:08Z";
  r.aircraft.title = title;
  r.aircraft.atcModel = "A20N";
  r.aircraft.category = "Airplane";
  r.hasAirport = true;
  r.airport = {"ZSPD", "Shanghai Pudong Intl"};
  r.hasRunway = true;
  r.runway = northRunway();
  r.runway.designator = "34L";
  r.runwayMatch.matched = true;
  r.runwayMatch.runway = r.runway;
  offsetPoint(0.0, 0.0, 0.0, 1000.0, 4.2, &r.touchdown.latDeg, &r.touchdown.lonDeg);
  r.runwayMatch.position = evaluateRunwayPosition(r.runway, r.touchdown.latDeg, r.touchdown.lonDeg);
  r.touchdown.rateFpm = rate;
  r.touchdown.peakG = g;
  r.touchdown.iasKt = 148.0;
  r.touchdown.gsKt = 151.0;
  r.touchdown.windFromTrueDeg = 356.0;
  r.touchdown.windSpeedKt = 12.0;
  r.touchdown.hasWindComponents = true;
  r.touchdown.headwindKt = 11.6;
  r.touchdown.crosswindKt = 2.9;
  r.touchdown.crabDeg = -0.4;
  r.worstRateFpm = rate;
  r.worstPeakG = g;
  r.rating = overallRating(rate, g, RatingThresholds{});
  return r;
}

struct TempDir {
  std::filesystem::path path;
  TempDir() {
    const auto base = std::filesystem::temp_directory_path();
    const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int i = 0; i < 1000; ++i) {
      auto candidate = base / ("la_msfs_test_" + std::to_string(seed) + "_" + std::to_string(i));
      std::error_code ec;
      if (std::filesystem::create_directory(candidate, ec)) {
        path = candidate;
        return;
      }
    }
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

std::string readFile(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

}  // namespace

// ===========================================================================
// Rating
// ===========================================================================

TEST_CASE("rating uses the worse of rate and G") {
  const RatingThresholds def;
  CHECK(rateRating(0.0, def) == Rating::Smooth);
  CHECK(rateRating(120.0, def) == Rating::Smooth);
  CHECK(rateRating(120.01, def) == Rating::Stable);
  CHECK(rateRating(300.0, def) == Rating::Stable);
  CHECK(rateRating(300.01, def) == Rating::Firm);
  CHECK(rateRating(600.0, def) == Rating::Firm);
  CHECK(rateRating(600.01, def) == Rating::Hard);

  CHECK(gRating(1.0, def) == Rating::Smooth);
  CHECK(gRating(1.25, def) == Rating::Smooth);
  CHECK(gRating(1.26, def) == Rating::Stable);
  CHECK(gRating(1.50, def) == Rating::Stable);
  CHECK(gRating(1.51, def) == Rating::Firm);
  CHECK(gRating(2.00, def) == Rating::Firm);
  CHECK(gRating(2.01, def) == Rating::Hard);

  CHECK(overallRating(180.0, 1.21, def) == Rating::Stable);
  CHECK(overallRating(180.0, 1.80, def) == Rating::Firm);
  CHECK(overallRating(700.0, 1.10, def) == Rating::Hard);
  CHECK(overallRating(100.0, 1.20, def) == Rating::Smooth);
  CHECK(std::string(ratingName(Rating::Smooth)) == "smooth");
  CHECK(std::string(ratingName(Rating::Hard)) == "hard");

  RatingThresholds custom;
  custom.rateSmoothFpm = 50.0;
  custom.rateStableFpm = 100.0;
  custom.rateFirmFpm = 200.0;
  custom.gSmooth = 1.10;
  custom.gStable = 1.20;
  custom.gFirm = 1.30;
  CHECK(validRatingThresholds(custom));
  CHECK(rateRating(60.0, custom) == Rating::Stable);
  CHECK(gRating(1.15, custom) == Rating::Stable);
  CHECK(overallRating(60.0, 1.15, custom) == Rating::Stable);
  CHECK(overallRating(60.0, 1.35, custom) == Rating::Hard);

  RatingThresholds bad = custom;
  bad.rateStableFpm = 40.0;
  CHECK_FALSE(validRatingThresholds(bad));
}

// ===========================================================================
// Runway geometry
// ===========================================================================

TEST_CASE("wrap180") {
  CHECK(wrap180(0.0) == doctest::Approx(0.0));
  CHECK(wrap180(180.0) == doctest::Approx(180.0));
  CHECK(wrap180(-180.0) == doctest::Approx(180.0));
  CHECK(wrap180(190.0) == doctest::Approx(-170.0));
  CHECK(wrap180(-190.0) == doctest::Approx(170.0));
  CHECK(wrap180(360.0) == doctest::Approx(0.0));
}

TEST_CASE("runway position: heading north, right of centreline") {
  const RunwayInfo rwy = northRunway();
  double lat = 0.0, lon = 0.0;
  offsetPoint(0.0, 0.0, 0.0, 1000.0, 50.0, &lat, &lon);
  const RunwayPosition p = evaluateRunwayPosition(rwy, lat, lon);
  REQUIRE(p.valid);
  CHECK(p.fromThresholdFt == doctest::Approx(1000.0).epsilon(1e-4));
  CHECK(p.centerlineOffsetFt == doctest::Approx(50.0).epsilon(1e-4));
  CHECK(p.percentAlong == doctest::Approx(0.1).epsilon(1e-4));
  CHECK_FALSE(p.beforeThreshold);
  CHECK_FALSE(p.overrun);

  offsetPoint(0.0, 0.0, 0.0, 1000.0, -50.0, &lat, &lon);
  const RunwayPosition left = evaluateRunwayPosition(rwy, lat, lon);
  CHECK(left.centerlineOffsetFt == doctest::Approx(-50.0).epsilon(1e-4));
}

TEST_CASE("runway position: LFMN 04R regression from a real landing") {
  // Threshold computed from the facility runway (center 43.656179, 7.215474,
  // heading 44.940002 true, length 2959.3 m) and touchdown from the diagnostic
  // log. Independent spherical/equirectangular checks agree on roughly 20.6 ft
  // right of the centreline; this guards the projection and sign.
  RunwayInfo rwy;
  rwy.airportIdent = "LFMN";
  rwy.designator = "04R";
  rwy.thresholdLatDeg = 43.64677035352348;
  rwy.thresholdLonDeg = 7.202497053197806;
  rwy.headingTrueDeg = 44.94000244140625;
  rwy.lengthFt = 9709.123426222111;
  rwy.widthFt = 146.91322807251937;
  const RunwayPosition p =
      evaluateRunwayPosition(rwy, 43.65098660876029, 7.2084218735891298);
  REQUIRE(p.valid);
  CHECK(p.fromThresholdFt == doctest::Approx(2195.99).epsilon(1e-4));
  CHECK(p.centerlineOffsetFt == doctest::Approx(20.60).epsilon(1e-3));
  CHECK(p.centerlineOffsetFt > 0.0);
  CHECK(p.percentAlong == doctest::Approx(0.2262).epsilon(1e-3));
}

TEST_CASE("runway position: heading east, right is south") {
  RunwayInfo rwy = northRunway();
  rwy.headingTrueDeg = 90.0;
  rwy.designator = "09";
  double lat = 0.0, lon = 0.0;
  offsetPoint(0.0, 0.0, 90.0, 2000.0, 60.0, &lat, &lon);
  const RunwayPosition p = evaluateRunwayPosition(rwy, lat, lon);
  REQUIRE(p.valid);
  CHECK(p.fromThresholdFt == doctest::Approx(2000.0).epsilon(1e-4));
  CHECK(p.centerlineOffsetFt == doctest::Approx(60.0).epsilon(1e-4));
  CHECK(lat < 0.0); // right of an eastbound runway is south
}

TEST_CASE("matchRunway selects the right runway and reports tolerances") {
  const RunwayInfo rwy36 = northRunway();
  RunwayInfo rwy09 = northRunway();
  rwy09.designator = "09";
  rwy09.headingTrueDeg = 90.0;
  const std::vector<RunwayInfo> runways{rwy36, rwy09};

  double lat = 0.0, lon = 0.0;
  offsetPoint(0.0, 0.0, 0.0, 500.0, 10.0, &lat, &lon);
  RunwayMatch m = matchRunway(runways, lat, lon);
  REQUIRE(m.matched);
  CHECK(m.runway.designator == "36");
  CHECK(m.position.centerlineOffsetFt == doctest::Approx(10.0).epsilon(1e-4));

  // Tolerance checks use only runway 36: at the shared origin, crossing
  // runway 09 would legitimately claim points that are before runway 36.
  const std::vector<RunwayInfo> only36{rwy36};

  // Lateral tolerance: half width (100 ft) + 15 m (49.2 ft). 149 ft is in, 152 ft is out.
  offsetPoint(0.0, 0.0, 0.0, 500.0, 149.0, &lat, &lon);
  CHECK(matchRunway(only36, lat, lon).matched);
  offsetPoint(0.0, 0.0, 0.0, 500.0, 152.0, &lat, &lon);
  CHECK_FALSE(matchRunway(only36, lat, lon).matched);

  // Before threshold: -30 m (~98.4 ft) is in, -120 ft is out.
  offsetPoint(0.0, 0.0, 0.0, -95.0, 0.0, &lat, &lon);
  m = matchRunway(only36, lat, lon);
  REQUIRE(m.matched);
  CHECK(m.position.beforeThreshold);
  offsetPoint(0.0, 0.0, 0.0, -120.0, 0.0, &lat, &lon);
  CHECK_FALSE(matchRunway(only36, lat, lon).matched);

  // Overrun: +150 m (~492 ft) is in, +600 ft is out.
  offsetPoint(0.0, 0.0, 0.0, 10450.0, 0.0, &lat, &lon);
  m = matchRunway(only36, lat, lon);
  REQUIRE(m.matched);
  CHECK(m.position.overrun);
  offsetPoint(0.0, 0.0, 0.0, 10600.0, 0.0, &lat, &lon);
  CHECK_FALSE(matchRunway(only36, lat, lon).matched);

  // Far from runway 36.
  offsetPoint(0.0, 0.0, 0.0, 500.0, 5000.0, &lat, &lon);
  CHECK_FALSE(matchRunway(only36, lat, lon).matched);

  // Empty list.
  CHECK_FALSE(matchRunway({}, 0.0, 0.0).matched);
}

TEST_CASE("runway matching can filter by touchdown heading") {
  const RunwayInfo rwy36 = northRunway();
  RunwayInfo rwy18 = northRunway();
  rwy18.designator = "18";
  rwy18.thresholdLatDeg = 0.0;
  // Put the runway 18 threshold at the far end of runway 36 by offsetting its
  // threshold north of the origin with the same (southbound) length.
  offsetPoint(0.0, 0.0, 0.0, 10000.0, 0.0, &rwy18.thresholdLatDeg, &rwy18.thresholdLonDeg);
  rwy18.headingTrueDeg = 180.0;
  rwy18.lengthFt = 10000.0;
  const std::vector<RunwayInfo> both{rwy36, rwy18};

  double lat = 0.0, lon = 0.0;
  offsetPoint(0.0, 0.0, 0.0, 1000.0, 3.0, &lat, &lon);

  RunwayMatch m36 = matchRunway(both, lat, lon, RunwayMatchConfig{}, 360.0);
  REQUIRE(m36.matched);
  CHECK(m36.runway.designator == "36");
  CHECK(m36.position.centerlineOffsetFt == doctest::Approx(3.0).epsilon(1e-3));

  RunwayMatch m18 = matchRunway(both, lat, lon, RunwayMatchConfig{}, 180.0);
  REQUIRE(m18.matched);
  CHECK(m18.runway.designator == "18");
  CHECK(m18.position.fromThresholdFt == doctest::Approx(9000.0).epsilon(1e-3));

  // A heading that does not align with either direction yields no match.
  CHECK_FALSE(matchRunway(both, lat, lon, RunwayMatchConfig{}, 90.0).matched);

  // Without a heading the geometric matching still works (first qualifying runway wins ties).
  CHECK(matchRunway(both, lat, lon).matched);
}

TEST_CASE("wind components relative to runway heading") {
  double head = 0.0, cross = 0.0;
  windComponents(360.0, 12.0, 360.0, &head, &cross);
  CHECK(head == doctest::Approx(12.0));
  CHECK(cross == doctest::Approx(0.0).epsilon(1e-9));

  windComponents(090.0, 10.0, 360.0, &head, &cross);
  CHECK(head == doctest::Approx(0.0).epsilon(1e-9));
  CHECK(cross == doctest::Approx(10.0)); // from the right

  windComponents(270.0, 10.0, 360.0, &head, &cross);
  CHECK(cross == doctest::Approx(-10.0)); // from the left

  windComponents(180.0, 10.0, 360.0, &head, &cross);
  CHECK(head == doctest::Approx(-10.0)); // tailwind

  windComponents(356.0, 12.0, 342.0, &head, &cross);
  CHECK(head == doctest::Approx(11.645).epsilon(1e-3));
  CHECK(cross == doctest::Approx(2.903).epsilon(1e-3));
}

// ===========================================================================
// Detector
// ===========================================================================

TEST_CASE("arming requires 3 s airborne and 50 ft AGL") {
  {
    Harness h;
    h.flyAirborne(2.0, 40.0); // too short and too low
    h.touchGround(200.0, 1.2);
    h.run(20);
    CHECK(h.firsts == 0);
    CHECK(h.det.state() == State::Grounded);
  }
  {
    Harness h;
    h.flyAirborne(2.5, 600.0);
    h.flyAirborne(1.0, 40.0); // 3.5 s airborne, max AGL 600
    // Already below 500 ft and descending, so arming transitions straight to Approach.
    CHECK(h.det.state() == State::Approach);
    h.touchGround(200.0, 1.2);
    h.settleContact(1.2);
    CHECK(h.firsts == 1);
    CHECK(h.det.state() == State::Touchdown);
  }
  {
    Harness h;
    h.flyAirborne(4.0, 40.0); // never reached 50 ft
    h.touchGround(200.0, 1.2);
    h.run(20);
    CHECK(h.firsts == 0);
  }
}

TEST_CASE("detector applies configured rating thresholds") {
  Harness h;
  Config cfg;
  cfg.rating.rateSmoothFpm = 250.0;
  cfg.rating.rateStableFpm = 350.0;
  cfg.rating.rateFirmFpm = 500.0;
  cfg.rating.gSmooth = 1.30;
  cfg.rating.gStable = 1.70;
  cfg.rating.gFirm = 1.90;
  h.det = Detector(cfg);
  flyStandardLanding(h, 180.0, 1.15);
  CHECK(h.lastFinal.rating == Rating::Smooth);
}

TEST_CASE("approach uses the configured AGL while descending and ends on go-around") {
  Harness h;
  h.det.setApproachAglFt(500.0);
  h.flyAirborne(3.2);
  CHECK(h.det.state() == State::Armed);

  // Level flight below 500 ft does not start the approach.
  h.f.aglFt = 300.0;
  h.f.vsFpm = 0.0;
  h.f.iasKt = 140.0;
  h.tick();
  CHECK(h.starts == 0);
  CHECK(h.det.state() == State::Armed);

  // Climbing does not start it either.
  h.f.vsFpm = -500.0;
  h.tick();
  CHECK(h.starts == 0);

  // Descending starts it.
  h.f.vsFpm = 700.0;
  h.tick();
  CHECK(h.starts == 1);
  CHECK(h.det.state() == State::Approach);

  // Go-around: climbing above 100 ft AGL.
  h.f.vsFpm = -400.0;
  h.f.aglFt = 150.0;
  h.tick();
  CHECK(h.ends == 1);
  CHECK(h.det.state() == State::Armed);

  // Coming back down re-enters the approach state.
  h.f.vsFpm = 600.0;
  h.f.aglFt = 250.0;
  h.tick();
  CHECK(h.starts == 2);
  CHECK(h.det.state() == State::Approach);
}

TEST_CASE("standard landing: latch rate, peak G, live update and final record") {
  Harness h;
  Config cfg;
  h.det = Detector(cfg);
  const double touchT = flyStandardLanding(h, 180.0, 1.21);

  CHECK(h.firsts == 1);
  CHECK(h.finals == 1);
  CHECK(h.lives >= 1);
  CHECK(h.det.state() == State::Grounded);
  CHECK_FALSE(h.det.hasActiveLanding());

  const LandingResult& r = h.lastFinal;
  REQUIRE(r.contactCount == 1);
  CHECK(r.contacts[0].rateFpm == doctest::Approx(180.0));
  CHECK(r.contacts[0].rateSource == RateSource::Latch);
  CHECK(r.contacts[0].peakG == doctest::Approx(1.21));
  CHECK(r.contacts[0].relativeTimeSec == doctest::Approx(0.0));
  CHECK(r.contacts[0].airBeforeSec == doctest::Approx(-1.0));
  CHECK(r.firstContactTimeSec == doctest::Approx(touchT));
  CHECK(r.lastContactTimeSec == doctest::Approx(touchT));
  CHECK(r.worstContactIndex == 0);
  CHECK(r.worstRateFpm == doctest::Approx(180.0));
  CHECK(r.worstPeakG == doctest::Approx(1.21));
  CHECK(r.rating == Rating::Stable);
  CHECK(r.bounceCount() == 0);
}

TEST_CASE("touchdown rate falls back to vertical speed when the latch is stale") {
  Harness h;
  h.flyAirborne(3.2);
  h.startApproach();

  // Last 0.4 s before contact: vertical speed (positive down) ramps up to 740.
  h.f.aglFt = 80.0;
  h.f.vsFpm = 500.0;
  h.run(12);
  h.f.aglFt = 20.0;
  h.f.vsFpm = 650.0;
  h.run(6);
  h.f.vsFpm = 740.0;
  h.run(4);

  // Latch does not change from its stale value (0).
  h.touchGround(0.0, 1.1);
  h.settleContact(1.1);
  h.run(520);

  REQUIRE(h.finals == 1);
  const LandingResult& r = h.lastFinal;
  REQUIRE(r.contactCount == 1);
  CHECK(r.contacts[0].rateSource == RateSource::VsFallback);
  CHECK(r.contacts[0].rateFpm == doctest::Approx(740.0));
}

TEST_CASE("contact shorter than the debounce window is ignored") {
  Harness h;
  h.flyAirborne(3.2);
  h.startApproach();
  h.touchGround(200.0, 1.1);
  h.tick(); // 16.7 ms on ground, below the 40 ms debounce
  CHECK(h.firsts == 0);
  h.f.onGround = false;
  h.f.aglFt = 30.0;
  h.f.vsFpm = 600.0;
  h.run(5);
  CHECK(h.firsts == 0);
  CHECK(h.det.state() == State::Approach);
}

TEST_CASE("bounce is merged into the landing and tracked separately") {
  Harness h;
  h.flyAirborne(3.2);
  h.startApproach();

  h.touchGround(180.0, 1.10, 130.0);
  h.settleContact(1.21);
  CHECK(h.firsts == 1);
  const double touchT = h.det.result().firstContactTimeSec;

  // Let the peak-G window close and roll out briefly.
  h.run(62);

  // Bounce: 0.5 s airborne, then a second contact at 420 fpm / 1.86 G.
  h.flyBounce(0.5, 180.0);
  h.touchGround(420.0, 1.86, 110.0);
  h.settleContact(1.86);
  CHECK(h.bounces == 1);

  const int livesBeforeFinal = h.lives;
  h.run(520);

  CHECK(h.finals == 1);
  CHECK(h.bounces == 1);
  CHECK(h.lives > livesBeforeFinal);

  const LandingResult& r = h.lastFinal;
  REQUIRE(r.contactCount == 2);
  CHECK(r.contacts[0].rateFpm == doctest::Approx(180.0));
  CHECK(r.contacts[1].rateFpm == doctest::Approx(420.0));
  CHECK(r.contacts[1].peakG == doctest::Approx(1.86));
  CHECK(r.contacts[1].airBeforeSec > 0.45);
  CHECK(r.contacts[1].airBeforeSec < 0.60);
  CHECK(r.contacts[1].relativeTimeSec > 1.0);
  CHECK(r.worstContactIndex == 1);
  CHECK(r.worstRateFpm == doctest::Approx(420.0));
  CHECK(r.worstPeakG == doctest::Approx(1.86));
  CHECK(r.rating == Rating::Stable); // rating always uses the first touchdown
  CHECK(r.bounceCount() == 1);
  CHECK(r.firstContactTimeSec == doctest::Approx(touchT));
}

TEST_CASE("sub-threshold wheel hop is not a bounce") {
  Harness h;
  h.flyAirborne(3.2);
  h.startApproach();

  h.touchGround(160.0, 1.1);
  h.settleContact(1.1);
  REQUIRE(h.firsts == 1);

  // 0.1 s off the ground, below bounceMinAirSec.
  h.flyBounce(0.1, 160.0);
  h.touchGround(160.0, 1.3);
  h.settleContact(1.3);
  CHECK(h.bounces == 0);
  h.run(520);

  REQUIRE(h.finals == 1);
  CHECK(h.lastFinal.contactCount == 1);
  CHECK(h.lastFinal.worstContactIndex == 0);
}

TEST_CASE("three bounces are all recorded in order") {
  Harness h;
  h.flyAirborne(3.2);
  h.startApproach();
  h.touchGround(150.0, 1.1);
  h.settleContact(1.1);
  REQUIRE(h.firsts == 1);

  const double rates[3] = {260.0, 360.0, 300.0};
  const double gs[3] = {1.4, 1.7, 1.5};
  for (int i = 0; i < 3; ++i) {
    h.run(70);
    h.flyBounce(0.45, h.f.touchdownFpm);
    h.touchGround(rates[i], gs[i]);
    h.settleContact(gs[i]);
  }
  h.run(520);

  REQUIRE(h.finals == 1);
  const LandingResult& r = h.lastFinal;
  REQUIRE(r.contactCount == 4);
  CHECK(r.contacts[1].rateFpm == doctest::Approx(260.0));
  CHECK(r.contacts[2].rateFpm == doctest::Approx(360.0));
  CHECK(r.contacts[3].rateFpm == doctest::Approx(300.0));
  CHECK(r.contacts[1].relativeTimeSec < r.contacts[2].relativeTimeSec);
  CHECK(r.contacts[2].relativeTimeSec < r.contacts[3].relativeTimeSec);
  CHECK(r.worstContactIndex == 2);
  CHECK(r.worstRateFpm == doctest::Approx(360.0));
  CHECK(r.worstPeakG == doctest::Approx(1.7));
  CHECK(r.rating == Rating::Stable); // first contact is 150 fpm / 1.1 G
}

TEST_CASE("touch and go discards the landing and re-arms") {
  Harness h;
  h.flyAirborne(3.2);
  h.startApproach();
  h.touchGround(190.0, 1.15);
  h.settleContact(1.15);
  REQUIRE(h.firsts == 1);

  // Go around after the touch: 5 s airborne while climbing.
  h.f.onGround = false;
  h.f.touchdownFpm = 190.0;
  h.f.vsFpm = -700.0;
  h.f.iasKt = 130.0;
  h.f.gsKt = 120.0;
  h.f.gForce = 1.0;
  for (int i = 0; i < 330; ++i) {
    h.f.aglFt = 10.0 + i * 0.5; // 10 ft -> ~175 ft
    h.tick();
    if (h.discards > 0) break;
  }
  CHECK(h.discards == 1);
  CHECK(h.touchAndGoes == 1);
  CHECK(std::string(h.lastReason) == "touch_and_go");
  CHECK(h.finals == 0);
  CHECK(h.det.state() == State::Armed);
  CHECK(h.det.result().contactCount == 0);
  CHECK_FALSE(h.det.hasActiveLanding());
}

TEST_CASE("prolonged airborne float after contact becomes a go-around") {
  Harness h;
  h.flyAirborne(3.2);
  h.startApproach();
  h.touchGround(180.0, 1.1);
  h.settleContact(1.1);

  // Off the ground for 8+ seconds but neither climbing nor gaining height.
  h.f.onGround = false;
  h.f.touchdownFpm = 180.0;
  h.f.aglFt = 10.0;
  h.f.vsFpm = 0.0;
  h.f.iasKt = 100.0;
  h.f.gsKt = 90.0;
  h.f.gForce = 1.0;
  h.run(500);

  CHECK(h.discards == 1);
  CHECK(h.touchAndGoes == 0);
  CHECK(std::string(h.lastReason) == "go_around");
  CHECK(h.finals == 0);
  CHECK(h.det.state() == State::Armed);
}

TEST_CASE("invalid states discard an active landing and reset detection") {
  SUBCASE("slew mid-rollout") {
    Harness h;
    h.flyAirborne(3.2);
    h.startApproach();
    h.touchGround(180.0, 1.1);
    h.settleContact(1.1);
    h.run(30);
    h.f.slew = true;
    h.tick();
    CHECK(h.discards == 1);
    CHECK(std::string(h.lastReason) == "slew");
    CHECK(h.finals == 0);
    CHECK(h.det.state() == State::Grounded);
    h.f.slew = false;
    h.run(30);
    CHECK(h.finals == 0);
  }

  SUBCASE("sim rate above 2x during approach") {
    Harness h;
    h.flyAirborne(3.2);
    h.startApproach();
    REQUIRE(h.det.state() == State::Approach);
    h.f.simRate = 4.0;
    h.tick();
    CHECK(h.ends == 1);
    CHECK(h.discards == 0);
    CHECK(h.det.state() == State::Grounded);
  }

  SUBCASE("sim rate above 2x after contact") {
    Harness h;
    h.flyAirborne(3.2);
    h.startApproach();
    h.touchGround(180.0, 1.1);
    h.settleContact(1.1);
    h.f.simRate = 2.5;
    h.tick();
    CHECK(h.discards == 1);
    CHECK(std::string(h.lastReason) == "sim_rate");
    CHECK(h.finals == 0);
  }

  SUBCASE("airplane flag false") {
    Harness h;
    h.flyAirborne(3.2);
    h.startApproach();
    h.touchGround(180.0, 1.1);
    h.settleContact(1.1);
    h.f.airplane = false;
    h.tick();
    CHECK(h.discards == 1);
    CHECK(std::string(h.lastReason) == "not_airplane");
    CHECK(h.finals == 0);
  }

  SUBCASE("time jumps backwards") {
    Harness h;
    h.flyAirborne(3.2);
    h.startApproach();
    h.touchGround(180.0, 1.1);
    h.settleContact(1.1);
    h.t -= 5.0;
    h.tick();
    CHECK(h.discards == 1);
    CHECK(std::string(h.lastReason) == "time_jump");
    CHECK(h.finals == 0);
  }

  SUBCASE("hard reset") {
    Harness h;
    h.flyAirborne(3.2);
    h.startApproach();
    h.touchGround(180.0, 1.1);
    h.settleContact(1.1);
    const Events e = h.det.reset("flight_reload");
    CHECK(e.discarded);
    CHECK(std::string(e.discardReason) == "flight_reload");
    CHECK(h.det.state() == State::Grounded);
    CHECK_FALSE(h.det.hasActiveLanding());
    CHECK(h.det.result().contactCount == 0);
  }
}

TEST_CASE("a second landing after the first one is tracked independently") {
  Harness h;
  flyStandardLanding(h, 180.0, 1.21);
  REQUIRE(h.finals == 1);
  CHECK(h.lastFinal.contactCount == 1);

  // Take off again: leave the ground for 4 s, then approach and land.
  h.flyAirborne(4.0, 600.0);
  h.startApproach();
  h.touchGround(260.0, 1.35);
  h.settleContact(1.35);
  h.run(520);

  CHECK(h.finals == 2);
  CHECK(h.firsts == 2);
  CHECK(h.lastFinal.contactCount == 1);
  CHECK(h.lastFinal.contacts[0].rateFpm == doctest::Approx(260.0));
  CHECK(h.lastFinal.rating == Rating::Stable);
}

TEST_CASE("Detector::step performs zero heap allocations in the hot path") {
  Detector det;
  Frame f;
  f.timeSec = 0.0;
  f.onGround = true;
  f.aglFt = 0.0;
  f.iasKt = 0.0;
  f.gsKt = 0.0;

  double t = 0.0;
  auto advance = [&](int frames) {
    for (int i = 0; i < frames; ++i) {
      t += kDt;
      f.timeSec = t;
      (void)det.step(f);
    }
  };

  // Warm up strings/vectors owned by the test, then start counting.
  advance(10);

  g_allocCount.store(0, std::memory_order_relaxed);
  g_countAllocs = true;

  // 6 s on the ground, 4 s airborne (armed), approach, landing with a bounce,
  // rollout and finalization. No allocation may happen inside step().
  advance(360);

  f.onGround = false;
  f.aglFt = 600.0;
  f.vsFpm = 500.0;
  f.iasKt = 140.0;
  f.gsKt = 140.0;
  advance(200);

  f.aglFt = 300.0;
  f.vsFpm = 700.0;
  advance(30);

  // Contact (latch changes, then stays).
  f.onGround = true;
  f.aglFt = 0.0;
  f.vsFpm = 0.0;
  f.touchdownFpm = 180.0;
  f.gForce = 1.15;
  advance(4);
  f.gForce = 1.05;
  advance(60);

  // Bounce.
  f.onGround = false;
  f.aglFt = 5.0;
  f.vsFpm = 200.0;
  f.iasKt = 90.0;
  f.gsKt = 90.0;
  advance(30);
  f.onGround = true;
  f.aglFt = 0.0;
  f.vsFpm = 0.0;
  f.touchdownFpm = 410.0;
  f.gForce = 1.7;
  advance(4);
  f.gForce = 1.05;
  advance(620);

  g_countAllocs = false;
  CHECK(g_allocCount.load(std::memory_order_relaxed) == 0);
  CHECK(det.state() == State::Grounded);
  CHECK(det.result().contactCount == 2);
}

// ===========================================================================
// Record building + JSON
// ===========================================================================

TEST_CASE("buildRecord attaches runway, wind components and bounce centreline offsets") {
  Harness h;
  h.flyAirborne(3.2);
  h.startApproach();
  h.f.latDeg = 0.0;
  h.f.lonDeg = 0.0;
  h.f.headingTrueDeg = 356.0; // 34L is 342 true; sample 34L-ish
  h.f.trackTrueDeg = 356.4;   // crab = -0.4 (nose left of track)
  h.f.windFromTrueDeg = 356.0;
  h.f.windSpeedKt = 12.0;
  h.touchGround(184.0, 1.21);
  h.settleContact(1.21);
  REQUIRE(h.firsts == 1);
  h.run(65);

  // Bounce 10 ft right of the centreline (runway heading 342).
  RunwayInfo rwy;
  rwy.airportIdent = "ZSPD";
  rwy.airportName = "Shanghai Pudong Intl";
  rwy.designator = "34L";
  rwy.thresholdLatDeg = 0.0;
  rwy.thresholdLonDeg = 0.0;
  rwy.headingTrueDeg = 342.0;
  rwy.lengthFt = 12467.0;
  rwy.widthFt = 197.0;

  double bLat = 0.0, bLon = 0.0, tLat = 0.0, tLon = 0.0;
  offsetPoint(0.0, 0.0, 342.0, 1024.0, 4.2, &tLat, &tLon);
  offsetPoint(0.0, 0.0, 342.0, 1300.0, 10.0, &bLat, &bLon);

  h.flyBounce(0.45, 184.0);
  h.f.latDeg = bLat;
  h.f.lonDeg = bLon;
  h.touchGround(420.0, 1.86, 110.0);
  h.settleContact(1.86);
  h.run(520);
  REQUIRE(h.finals == 1);

  // First contact was at the threshold; build the runway match against tLat/tLon.
  RunwayMatch match = matchRunway({rwy}, tLat, tLon);
  REQUIRE(match.matched);

  RecordMeta meta;
  meta.id = "20260115T143208Z-0007";
  meta.savedAtUtc = "2026-01-15T14:32:18Z";
  meta.touchdownUtc = "2026-01-15T14:32:08Z";
  meta.aircraft.title = "Airbus \"A320neo\" 中文";
  meta.aircraft.atcModel = "A20N";
  meta.hasAirport = true;
  meta.airport = {"ZSPD", "Shanghai Pudong Intl"};

  LandingRecord rec = buildRecord(h.lastFinal, meta, match);
  CHECK(rec.hasRunway);
  CHECK(rec.touchdown.hasWindComponents);
  CHECK(rec.touchdown.headwindKt == doctest::Approx(12.0 * std::cos(14.0 * 3.14159265358979323846 / 180.0)).epsilon(1e-6));
  CHECK(rec.touchdown.crosswindKt == doctest::Approx(12.0 * std::sin(14.0 * 3.14159265358979323846 / 180.0)).epsilon(1e-6));
  CHECK(rec.touchdown.crabDeg == doctest::Approx(-0.4).epsilon(1e-6));
  REQUIRE(rec.bounces.size() == 1);
  CHECK(rec.bounces[0].hasCenterline);
  CHECK(rec.bounces[0].centerlineOffsetFt == doctest::Approx(10.0).epsilon(1e-3));
  CHECK(rec.runwayMatch.position.centerlineOffsetFt == doctest::Approx(4.2).epsilon(1e-3));
  CHECK(rec.worstRateFpm == doctest::Approx(420.0));
  CHECK(rec.rating == Rating::Stable);

  const std::string json = recordToJson(rec);
  CHECK(json.find('\n') == std::string::npos);
  rapidjson::Document doc;
  doc.Parse(json.c_str(), json.size());
  REQUIRE_FALSE(doc.HasParseError());
  REQUIRE(doc.IsObject());
  CHECK(doc["schema"].GetInt() == 1);
  CHECK(std::string(doc["id"].GetString()) == "20260115T143208Z-0007");
  CHECK(std::string(doc["aircraft"]["title"].GetString()) == "Airbus \"A320neo\" 中文");
  CHECK(std::string(doc["runway"]["designator"].GetString()) == "34L");
  CHECK(doc["runway"]["touchdown"]["centerlineOffsetFt"].GetDouble() == doctest::Approx(4.2).epsilon(1e-3));
  CHECK(doc["touchdown"]["rateFpm"].GetDouble() == doctest::Approx(184.0));
  CHECK(std::string(doc["touchdown"]["rateSource"].GetString()) == "latch");
  CHECK(doc["touchdown"]["wind"]["headwindKt"].IsNumber());
  CHECK(doc["touchdown"]["wind"]["crosswindKt"].IsNumber());
  CHECK(doc["bounceCount"].GetInt() == 1);
  REQUIRE(doc["bounces"].IsArray());
  REQUIRE(doc["bounces"].Size() == 1);
  CHECK(doc["bounces"][0]["rateFpm"].GetDouble() == doctest::Approx(420.0));
  CHECK(doc["bounces"][0]["centerlineOffsetFt"].GetDouble() == doctest::Approx(10.0).epsilon(1e-3));
  CHECK(std::string(doc["rating"].GetString()) == "stable");
  CHECK(doc["worst"]["contactIndex"].GetInt() == 1);

  // Nulls when runway is unavailable.
  RunwayMatch noMatch;
  LandingRecord recNoRunway = buildRecord(h.lastFinal, meta, noMatch);
  CHECK_FALSE(recNoRunway.hasRunway);
  CHECK_FALSE(recNoRunway.touchdown.hasWindComponents);
  CHECK_FALSE(recNoRunway.bounces[0].hasCenterline);
  const std::string json2 = recordToJson(recNoRunway);
  rapidjson::Document doc2;
  doc2.Parse(json2.c_str(), json2.size());
  REQUIRE_FALSE(doc2.HasParseError());
  CHECK(doc2["runway"].IsNull());
  CHECK(doc2["touchdown"]["wind"]["headwindKt"].IsNull());
  CHECK(doc2["touchdown"]["wind"]["crosswindKt"].IsNull());
  CHECK(doc2["bounces"][0]["centerlineOffsetFt"].IsNull());

  // Live event wrapper.
  const std::string live = recordToJson(rec, false, "provisional", 3);
  rapidjson::Document liveDoc;
  liveDoc.Parse(live.c_str(), live.size());
  REQUIRE_FALSE(liveDoc.HasParseError());
  CHECK(std::string(liveDoc["stage"].GetString()) == "provisional");
  CHECK(liveDoc["revision"].GetInt() == 3);
}

TEST_CASE("recordToJson pretty prints and escapes control characters") {
  LandingRecord r = sampleRecord("id-1", 100.0, 1.1, "Line\nBreak\tTab");
  const std::string json = recordToJson(r, true);
  CHECK(json.find('\n') != std::string::npos);
  rapidjson::Document doc;
  doc.Parse(json.c_str(), json.size());
  REQUIRE_FALSE(doc.HasParseError());
  CHECK(std::string(doc["aircraft"]["title"].GetString()) == "Line\nBreak\tTab");
  CHECK(doc["bounces"].IsArray());
  CHECK(doc["bounceCount"].GetInt() == 0);
}

TEST_CASE("summary and history page JSON") {
  LandingRecord r = sampleRecord("abc", 184.0, 1.21, "A320neo");
  const LandingSummary s = makeSummary(r);
  CHECK(s.airportIdent == "ZSPD");
  CHECK(s.runwayDesignator == "34L");
  CHECK(s.rating == Rating::Stable);

  HistoryPage page;
  page.offset = 0;
  page.total = 1;
  page.stats = {1, 184.0, 1.21};
  page.items.push_back(s);
  const std::string json = historyPageToJson(page);
  rapidjson::Document doc;
  doc.Parse(json.c_str(), json.size());
  REQUIRE_FALSE(doc.HasParseError());
  CHECK(doc["total"].GetInt() == 1);
  CHECK(doc["stats"]["avgRateFpm"].GetDouble() == doctest::Approx(184.0));
  REQUIRE(doc["items"].Size() == 1);
  CHECK(std::string(doc["items"][0]["airportIdent"].GetString()) == "ZSPD");
  CHECK(std::string(doc["items"][0]["runwayDesignator"].GetString()) == "34L");
  CHECK(doc["items"][0]["rateFpm"].GetDouble() == doctest::Approx(184.0));
  CHECK(std::string(doc["items"][0]["rating"].GetString()) == "stable");
}

// ===========================================================================
// Store
// ===========================================================================

TEST_CASE("LandingStore handles missing files, append, paging, stats and detail") {
  TempDir dir;
  const std::string file = (dir.path / "landings.jsonl").string();
  LandingStore store(file, 500);

  std::string err;
  CHECK(store.load(&err));
  CHECK(store.total() == 0);
  CHECK(store.getPage(0, 10).items.empty());

  store.append(sampleRecord("id-1", 100.0, 1.10, "A320neo"));
  store.append(sampleRecord("id-2", 200.0, 1.30, "B738"));
  store.append(sampleRecord("id-3", 300.0, 1.50, "C172"));

  CHECK(store.total() == 3);
  HistoryPage page = store.getPage(0, 10);
  CHECK(page.total == 3);
  CHECK(page.offset == 0);
  REQUIRE(page.items.size() == 3);
  CHECK(page.items[0].id == "id-3"); // newest first
  CHECK(page.items[1].id == "id-2");
  CHECK(page.items[2].id == "id-1");
  CHECK(page.stats.count == 3);
  CHECK(page.stats.avgRateFpm == doctest::Approx(200.0));
  CHECK(page.stats.avgPeakG == doctest::Approx(1.30));

  page = store.getPage(1, 1);
  REQUIRE(page.items.size() == 1);
  CHECK(page.items[0].id == "id-2");
  CHECK(page.offset == 1);

  page = store.getPage(99, 10);
  CHECK(page.items.empty());
  CHECK(page.total == 3);

  // Limit is clamped to protect CommBus payload size.
  page = store.getPage(0, 9999);
  CHECK(page.items.size() == 3);

  std::string raw;
  CHECK(store.getRecordJson("id-2", &raw));
  rapidjson::Document doc;
  doc.Parse(raw.c_str(), raw.size());
  REQUIRE_FALSE(doc.HasParseError());
  CHECK(std::string(doc["aircraft"]["atcModel"].GetString()) == "A20N");
  CHECK_FALSE(store.getRecordJson("missing", &raw));

  // Reload from disk in a fresh store.
  LandingStore reloaded(file, 500);
  REQUIRE(reloaded.load(&err));
  CHECK(reloaded.total() == 3);
  CHECK(reloaded.getPage(0, 10).items[0].id == "id-3");
}

TEST_CASE("LandingStore skips corrupt lines and invalid records") {
  TempDir dir;
  const std::string file = (dir.path / "landings.jsonl").string();
  {
    std::ofstream out(file, std::ios::binary);
    out << recordToJson(sampleRecord("good-1", 100.0, 1.1, "A320")) << "\n";
    out << "this is not json\n";
    out << "{\"schema\":1,\"id\":\"\",\"touchdown\":{}}\n";
    out << "{\"schema\":1,\"id\":\"no-touchdown\"}\n";
    out << recordToJson(sampleRecord("good-2", 200.0, 1.2, "B738")) << "\r\n";
    out << "\n";
    out << "{\"schema\":1,\"id\":\"bad-json\",\n";
  }

  LandingStore store(file, 500);
  std::string err;
  REQUIRE(store.load(&err));
  CHECK(store.total() == 2);
  CHECK(store.getPage(0, 10).items[0].id == "good-2");
  CHECK(store.getPage(0, 10).items[1].id == "good-1");

  // Cleaned file should only contain the two valid lines.
  LandingStore again(file, 500);
  REQUIRE(again.load(&err));
  CHECK(again.total() == 2);
  std::string raw;
  CHECK(again.getRecordJson("good-1", &raw));
  CHECK_FALSE(again.getRecordJson("no-touchdown", &raw));
}

TEST_CASE("LandingStore compacts to maxRecords") {
  TempDir dir;
  const std::string file = (dir.path / "landings.jsonl").string();
  LandingStore store(file, 3);
  REQUIRE(store.load());

  for (int i = 1; i <= 5; ++i) {
    store.append(sampleRecord("id-" + std::to_string(i), 100.0 + i, 1.1, "Plane" + std::to_string(i)));
  }
  CHECK(store.total() == 3);
  HistoryPage page = store.getPage(0, 10);
  REQUIRE(page.items.size() == 3);
  CHECK(page.items[0].id == "id-5");
  CHECK(page.items[1].id == "id-4");
  CHECK(page.items[2].id == "id-3");
  CHECK(page.total == 3);

  LandingStore reloaded(file, 3);
  REQUIRE(reloaded.load());
  CHECK(reloaded.total() == 3);
  CHECK(reloaded.getPage(0, 10).items[0].id == "id-5");
  CHECK_FALSE(std::filesystem::exists(file + ".tmp"));
  CHECK_FALSE(std::filesystem::exists(file + ".bak"));

  // No duplicate IDs / lost lines in the raw file.
  const std::string raw = readFile(file);
  int lines = 0;
  for (char c : raw) if (c == '\n') ++lines;
  CHECK(lines == 3);
}

TEST_CASE("LandingStore removes middle, oldest, newest and last records by exact ID") {
  TempDir dir;
  const std::string file = (dir.path / "landings.jsonl").string();
  const std::string csv = (dir.path / "export.csv").string();
  LandingStore store(file);
  REQUIRE(store.load());
  REQUIRE(store.append(sampleRecord("id-1", 100.0, 1.10, "A320")));
  REQUIRE(store.append(sampleRecord("id-2", 500.0, 1.90, "B738")));
  REQUIRE(store.append(sampleRecord("id-20", 200.0, 1.30, "C172")));
  REQUIRE(store.append(sampleRecord("id-4", 300.0, 1.50, "B744")));

  std::string original;
  REQUIRE(store.getRecordJson("id-20", &original));
  REQUIRE(store.removeById("id-2"));
  std::string raw;
  CHECK_FALSE(store.getRecordJson("id-2", &raw));
  REQUIRE(store.getRecordJson("id-20", &raw));
  CHECK(raw == original);
  HistoryPage page = store.getPage(0, 2);
  CHECK(page.total == 3);
  CHECK(page.stats.count == 3);
  CHECK(page.stats.avgRateFpm == doctest::Approx(200.0));
  CHECK(page.stats.avgPeakG == doctest::Approx(1.30));
  REQUIRE(page.items.size() == 2);
  CHECK(page.items[0].id == "id-4");
  CHECK(page.items[1].id == "id-20");
  page = store.getPage(2, 2);
  REQUIRE(page.items.size() == 1);
  CHECK(page.items[0].id == "id-1");

  REQUIRE(store.exportCsv(csv));
  const std::string content = readFile(csv);
  CHECK(content.find("\nid-2,") == std::string::npos);
  CHECK(content.find("\nid-1,") != std::string::npos);
  CHECK(content.find("\nid-20,") != std::string::npos);
  CHECK(content.find("\nid-4,") != std::string::npos);

  REQUIRE(store.removeById("id-1"));
  page = store.getPage(0, 10);
  REQUIRE(page.items.size() == 2);
  CHECK(page.items[0].id == "id-4");
  CHECK(page.items[1].id == "id-20");
  CHECK(page.stats.avgRateFpm == doctest::Approx(250.0));
  CHECK(page.stats.avgPeakG == doctest::Approx(1.40));

  REQUIRE(store.removeById("id-4"));
  REQUIRE(store.total() == 1);
  CHECK(store.summaries()[0].id == "id-20");
  CHECK(readFile(file) == original + "\n");
  LandingStore reloaded(file);
  REQUIRE(reloaded.load());
  page = reloaded.getPage(0, 10);
  REQUIRE(page.items.size() == 1);
  CHECK(page.items[0].id == "id-20");
  CHECK(page.stats.count == 1);
  CHECK(page.stats.avgRateFpm == doctest::Approx(200.0));
  CHECK(page.stats.avgPeakG == doctest::Approx(1.30));

  REQUIRE(reloaded.removeById("id-20"));
  page = reloaded.getPage(0, 10);
  CHECK(page.items.empty());
  CHECK(page.total == 0);
  CHECK(page.stats.count == 0);
  CHECK(page.stats.avgRateFpm == 0.0);
  CHECK(page.stats.avgPeakG == 0.0);
  CHECK(readFile(file).empty());
}

TEST_CASE("LandingStore removes only the newest duplicate ID") {
  TempDir dir;
  LandingStore store((dir.path / "landings.jsonl").string());
  REQUIRE(store.append(sampleRecord("same", 100.0, 1.10, "A320")));
  const std::string first = readFile(store.path());
  REQUIRE(store.append(sampleRecord("same", 300.0, 1.50, "B738")));
  REQUIRE(store.removeById("same"));
  REQUIRE(store.total() == 1);
  CHECK(store.summaries()[0].aircraftTitle == "A320");
  CHECK(readFile(store.path()) == first);
}

TEST_CASE("LandingStore keeps memory and file intact on removal failure") {
  TempDir dir;
  const std::string file = (dir.path / "landings.jsonl").string();
  LandingStore store(file);
  REQUIRE(store.append(sampleRecord("id-1", 100.0, 1.10, "A320")));
  REQUIRE(store.append(sampleRecord("id-2", 300.0, 1.50, "B738")));
  const std::string before = readFile(file);
  std::string err;
  SUBCASE("empty, partial, case-mismatched and missing IDs") {
    for (const char* id : {"", "id-", "ID-1", "missing"}) {
      err.clear();
      CHECK_FALSE(store.removeById(id, &err));
      CHECK(err == "record not found");
    }
  }
  SUBCASE("the temporary file cannot be opened") {
    REQUIRE(std::filesystem::create_directory(file + ".tmp"));
    CHECK_FALSE(store.removeById("id-1", &err));
    CHECK(err.find("cannot open temp history file") == 0);
  }
  CHECK(readFile(file) == before);
  const HistoryPage page = store.getPage(0, 10);
  REQUIRE(page.items.size() == 2);
  CHECK(page.items[0].id == "id-2");
  CHECK(page.items[1].id == "id-1");
  CHECK(page.stats.count == 2);
  CHECK(page.stats.avgRateFpm == doctest::Approx(200.0));
  CHECK(page.stats.avgPeakG == doctest::Approx(1.30));
}

TEST_CASE("LandingStore clears history and exports CSV") {
  TempDir dir;
  const std::string file = (dir.path / "landings.jsonl").string();
  const std::string csv = (dir.path / "export.csv").string();
  LandingStore store(file, 500);
  REQUIRE(store.load());

  LandingRecord r1 = sampleRecord("id-1", 184.0, 1.21, "Airbus, \"A320neo\"");
  r1.touchdown.rateSource = RateSource::Latch;
  r1.touchdown.sideslipDeg = -1.25;
  LandingRecord r2 = sampleRecord("id-2", 420.0, 1.86, "Boeing 737");
  r2.touchdown.windSpeedKt = 12.0;
  store.append(r1);
  store.append(r2);

  std::string err;
  REQUIRE(store.exportCsv(csv, &err));
  const std::string content = readFile(csv);
  REQUIRE(content.size() > 3);
  CHECK(static_cast<unsigned char>(content[0]) == 0xEF);
  CHECK(static_cast<unsigned char>(content[1]) == 0xBB);
  CHECK(static_cast<unsigned char>(content[2]) == 0xBF);
  CHECK(content.find("rateFpm,peakG") != std::string::npos);
  CHECK(content.find("crosswindKt,crabDeg,bankDeg") != std::string::npos);
  CHECK(content.find("simRate,sideslipDeg\n") != std::string::npos);
  CHECK(content.find(",-1.25\n") != std::string::npos);
  CHECK(content.find(",\n") != std::string::npos);
  CHECK(content.find("\"Airbus, \"\"A320neo\"\"\"") != std::string::npos);
  CHECK(content.find("id-1") != std::string::npos);
  CHECK(content.find("id-2") != std::string::npos);
  CHECK(content.find("ZSPD") != std::string::npos);
  // Two data rows plus header.
  int newlines = 0;
  for (char c : content) if (c == '\n') ++newlines;
  CHECK(newlines == 3);

  REQUIRE(store.clear(&err));
  CHECK(store.total() == 0);
  CHECK(store.getPage(0, 10).items.empty());
  CHECK(readFile(file).empty());

  LandingStore reloaded(file, 500);
  REQUIRE(reloaded.load());
  CHECK(reloaded.total() == 0);

  // Clearing an empty history still works.
  REQUIRE(reloaded.clear(&err));
  CHECK(reloaded.total() == 0);
}
