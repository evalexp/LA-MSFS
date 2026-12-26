#pragma once

#include <string>
#include <vector>

#include "la/types.h"

namespace la {

struct RunwayInfo {
  std::string airportIdent;
  std::string airportName;
  std::string designator; // e.g. "34L"
  double thresholdLatDeg = 0.0;
  double thresholdLonDeg = 0.0;
  double headingTrueDeg = 0.0;
  double lengthFt = 0.0;
  double widthFt = 0.0;
};

struct RunwayPosition {
  bool valid = false;
  double fromThresholdFt = 0.0;    // along the runway from the threshold, positive inside
  // Positive = right of the centreline. The position passed to
  // evaluateRunwayPosition() is the aircraft reference datum; a banked
  // single-wheel touchdown therefore measures the datum, not the tyre patch.
  double centerlineOffsetFt = 0.0;
  double percentAlong = 0.0;       // fromThresholdFt / lengthFt
  bool beforeThreshold = false;
  bool overrun = false;
};

struct RunwayMatch {
  bool matched = false;
  RunwayInfo runway;
  RunwayPosition position;
};

struct RunwayMatchConfig {
  double lateralToleranceM = 15.0;
  double beforeThresholdToleranceM = 30.0;
  double overrunToleranceM = 150.0;
  double maxHeadingDiffDeg = 45.0;
  static constexpr double kFeetPerMeter = 3.280839895013123;
};

// Geographic helpers. Lat/lon in degrees, distances in feet.
double distanceFt(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg);

// Projects a point into the runway's threshold-based local frame.
RunwayPosition evaluateRunwayPosition(const RunwayInfo& runway, double latDeg, double lonDeg);

// Selects the runway whose frame contains the point within tolerance. Among
// qualifying runways the smallest absolute lateral offset wins; ties are broken
// by the distance outside the runway length (0 while inside the runway). When
// headingTrueDeg is >= 0, runways whose direction differs by more than
// maxHeadingDiffDeg are ignored, which prevents matching the reciprocal end.
RunwayMatch matchRunway(const RunwayInfo* runways, int count, double latDeg, double lonDeg,
                        const RunwayMatchConfig& cfg = {}, double headingTrueDeg = -1.0);
RunwayMatch matchRunway(const std::vector<RunwayInfo>& runways, double latDeg, double lonDeg,
                        const RunwayMatchConfig& cfg = {}, double headingTrueDeg = -1.0);

// Computes headwind / crosswind components from a "wind from" direction and the
// runway true heading. Headwind is positive from ahead; crosswind is positive
// from the right.
void windComponents(double windFromTrueDeg, double windSpeedKt, double runwayHeadingTrueDeg,
                    double* headwindKt, double* crosswindKt);

// Wraps an angle to (-180, 180].
double wrap180(double deg);

}  // namespace la
