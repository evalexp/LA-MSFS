#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>

namespace la {

constexpr int kSchemaVersion = 1;
constexpr char kAppVersion[] = "0.1.1";

// Configurable boundaries between the four rating labels. Defaults are used
// until the user changes them in Settings; the Hard label starts above the
// Firm limits. Rates are positive DOWN, in ft/min.
struct RatingThresholds {
  double rateSmoothFpm = 120.0;
  double rateStableFpm = 300.0;
  double rateFirmFpm = 600.0;
  double gSmooth = 1.25;
  double gStable = 1.50;
  double gFirm = 2.00;
};

inline bool validRatingThresholds(const RatingThresholds& t) {
  return std::isfinite(t.rateSmoothFpm) && std::isfinite(t.rateStableFpm) &&
         std::isfinite(t.rateFirmFpm) && std::isfinite(t.gSmooth) &&
         std::isfinite(t.gStable) && std::isfinite(t.gFirm) &&
         t.rateSmoothFpm > 0.0 && t.rateSmoothFpm < t.rateStableFpm &&
         t.rateStableFpm < t.rateFirmFpm && t.gSmooth > 0.0 &&
         t.gSmooth < t.gStable && t.gStable < t.gFirm;
}

struct Config {
  // Arming: continuously airborne and reaching at least armAglFt.
  double armAirborneSec = 3.0;
  double armAglFt = 50.0;

  // Live approach display: descending below this AGL and above the minimum IAS.
  double approachAglFt = 1500.0;
  double approachMinIasKt = 30.0;

  // Go-around while in the approach state.
  double goAroundClimbFpm = 300.0;
  double goAroundMinAglFt = 100.0;

  // Contact handling.
  double contactDebounceSec = 0.04;
  double bounceMinAirSec = 0.30;
  double bounceWindowSec = 8.0;
  double finalGroundHoldSec = 8.0;

  // Touch-and-go after a contact: airborne this long plus climbing / gaining height.
  double touchAndGoAirSec = 5.0;
  double touchAndGoAglFt = 50.0;
  double touchAndGoClimbFpm = 150.0;

  // Measurement windows.
  double gWindowSec = 1.0;
  double rateFallbackWindowSec = 0.4;
  double rateMaxFpm = 6000.0;

  // Validity.
  double simRateMax = 2.0;

  // Rating thresholds (user configurable).
  RatingThresholds rating;
};

// One simulation frame in canonical units. All rates are positive DOWN.
struct Frame {
  double timeSec = 0.0;
  bool onGround = true;
  bool slew = false;
  bool airplane = true;
  double simRate = 1.0;

  // PLANE TOUCHDOWN NORMAL VELOCITY: latched, positive down, feet per minute.
  double touchdownFpm = 0.0;
  double gForce = 1.0;
  // ACCELERATION BODY Y: diagnostic only, feet per second squared.
  double accelBodyY = 0.0;
  // VERTICAL SPEED: positive down, feet per minute.
  double vsFpm = 0.0;
  double aglFt = 0.0;
  double sideslipDeg = std::numeric_limits<double>::quiet_NaN(); // INCIDENCE BETA

  // Attitude: pitch nose-up positive, bank right-wing-down positive.
  double pitchDeg = 0.0;
  double bankDeg = 0.0;
  double headingTrueDeg = 0.0;
  double trackTrueDeg = 0.0;

  double iasKt = 0.0;
  double gsKt = 0.0;
  double windFromTrueDeg = 0.0;
  double windSpeedKt = 0.0;

  double latDeg = 0.0;
  double lonDeg = 0.0;

  // Optional context recorded for diagnostics / future use.
  double weightKg = 0.0;
  int flapsIndex = 0;
  int flapsPositions = 0;
};

enum class RateSource { Latch, VsFallback };

inline const char* rateSourceName(RateSource s) {
  return s == RateSource::Latch ? "latch" : "vs_fallback";
}

enum class Rating { Smooth, Stable, Firm, Hard };

inline const char* ratingName(Rating r) {
  switch (r) {
    case Rating::Smooth: return "smooth";
    case Rating::Stable: return "stable";
    case Rating::Firm: return "firm";
    case Rating::Hard: return "hard";
  }
  return "stable";
}

struct Contact {
  double tSec = 0.0;            // simulation time of the actual contact
  double relativeTimeSec = 0.0; // seconds after the first contact
  double airBeforeSec = -1.0;   // airborne before this contact, -1 for the first

  double rateFpm = 0.0; // positive down
  RateSource rateSource = RateSource::Latch;
  double peakG = 1.0;
  double accelBodyYPeak = 0.0;

  double iasKt = 0.0;
  double gsKt = 0.0;
  double pitchDeg = 0.0;
  double bankDeg = 0.0;
  double crabDeg = 0.0;
  double sideslipDeg = std::numeric_limits<double>::quiet_NaN();

  double windFromTrueDeg = 0.0;
  double windSpeedKt = 0.0;
  bool hasWindComponents = false;
  double headwindKt = 0.0;  // positive = wind from ahead
  double crosswindKt = 0.0; // positive = wind from the right

  double latDeg = 0.0;
  double lonDeg = 0.0;
  double headingTrueDeg = 0.0;
  double trackTrueDeg = 0.0;
};

// Contacts are stored in a fixed-size array so the per-frame hot path performs no
// heap allocation. A landing with more than 15 bounces is pathological; further
// contacts are ignored for logging (the landing is still tracked and finalized).
constexpr int kMaxContacts = 16;

struct LandingResult {
  std::array<Contact, kMaxContacts> contacts{}; // contacts[0] is the first touchdown
  int contactCount = 0;
  double firstContactTimeSec = 0.0;
  double lastContactTimeSec = 0.0;
  int worstContactIndex = 0;
  double worstRateFpm = 0.0;
  double worstPeakG = 0.0;
  Rating rating = Rating::Stable;
  double simRate = 1.0;

  int bounceCount() const { return contactCount > 0 ? contactCount - 1 : 0; }
};

}  // namespace la
