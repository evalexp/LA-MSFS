#include "la/runway.h"

#include <cmath>

namespace la {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;
constexpr double kMetersPerDegLat = 111320.0;
constexpr double kFeetPerMeter = 3.280839895013123;

double degToRad(double deg) { return deg * kDegToRad; }

}  // namespace

double wrap180(double deg) {
  double a = std::fmod(deg + 180.0, 360.0);
  if (a < 0.0) a += 360.0;
  const double r = a - 180.0;
  return r == -180.0 ? 180.0 : r;
}

// Local equirectangular projection around the first point. Distances are short
// (runway scale), so the error is far below the display resolution.
double distanceFt(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg) {
  const double meanLatRad = degToRad((lat1Deg + lat2Deg) * 0.5);
  const double northFt = (lat2Deg - lat1Deg) * kMetersPerDegLat * kFeetPerMeter;
  const double eastFt =
      (lon2Deg - lon1Deg) * kMetersPerDegLat * std::cos(meanLatRad) * kFeetPerMeter;
  return std::sqrt(northFt * northFt + eastFt * eastFt);
}

RunwayPosition evaluateRunwayPosition(const RunwayInfo& runway, double latDeg, double lonDeg) {
  RunwayPosition pos;
  if (runway.lengthFt <= 0.0 || runway.widthFt <= 0.0) return pos;

  const double meanLatRad = degToRad((runway.thresholdLatDeg + latDeg) * 0.5);
  const double northFt = (latDeg - runway.thresholdLatDeg) * kMetersPerDegLat * kFeetPerMeter;
  const double eastFt =
      (lonDeg - runway.thresholdLonDeg) * kMetersPerDegLat * std::cos(meanLatRad) * kFeetPerMeter;

  const double hdg = degToRad(runway.headingTrueDeg);
  const double fwdNorth = std::cos(hdg);
  const double fwdEast = std::sin(hdg);
  // Right-hand normal of (east, north): rotate forward clockwise by +90 degrees.
  const double rightNorth = -std::sin(hdg);
  const double rightEast = std::cos(hdg);

  pos.fromThresholdFt = eastFt * fwdEast + northFt * fwdNorth;
  pos.centerlineOffsetFt = eastFt * rightEast + northFt * rightNorth;
  pos.percentAlong = pos.fromThresholdFt / runway.lengthFt;
  pos.beforeThreshold = pos.fromThresholdFt < 0.0;
  pos.overrun = pos.fromThresholdFt > runway.lengthFt;
  pos.valid = true;
  return pos;
}

RunwayMatch matchRunway(const RunwayInfo* runways, int count, double latDeg, double lonDeg,
                        const RunwayMatchConfig& cfg, double headingTrueDeg) {
  RunwayMatch best;
  if (!runways || count <= 0) return best;
  double bestAbsLateral = 0.0;
  double bestOutside = 0.0;

  const double lateralTolFt = cfg.lateralToleranceM * kFeetPerMeter;
  const double beforeTolFt = cfg.beforeThresholdToleranceM * kFeetPerMeter;
  const double overrunTolFt = cfg.overrunToleranceM * kFeetPerMeter;

  for (int i = 0; i < count; ++i) {
    const RunwayInfo& rwy = runways[i];
    if (headingTrueDeg >= 0.0 &&
        std::fabs(wrap180(rwy.headingTrueDeg - headingTrueDeg)) > cfg.maxHeadingDiffDeg) {
      continue;
    }
    const RunwayPosition pos = evaluateRunwayPosition(rwy, latDeg, lonDeg);
    if (!pos.valid) continue;

    const double absLateral = std::fabs(pos.centerlineOffsetFt);
    if (absLateral > rwy.widthFt * 0.5 + lateralTolFt) continue;
    if (pos.fromThresholdFt < -beforeTolFt) continue;
    if (pos.fromThresholdFt > rwy.lengthFt + overrunTolFt) continue;

    double outside = 0.0;
    if (pos.fromThresholdFt < 0.0) outside = -pos.fromThresholdFt;
    else if (pos.fromThresholdFt > rwy.lengthFt) outside = pos.fromThresholdFt - rwy.lengthFt;

    const bool better =
        !best.matched || absLateral < bestAbsLateral - 1e-9 ||
        (std::fabs(absLateral - bestAbsLateral) <= 1e-9 && outside < bestOutside - 1e-9);
    if (better) {
      best.matched = true;
      best.runway = rwy;
      best.position = pos;
      bestAbsLateral = absLateral;
      bestOutside = outside;
    }
  }
  return best;
}

RunwayMatch matchRunway(const std::vector<RunwayInfo>& runways, double latDeg, double lonDeg,
                        const RunwayMatchConfig& cfg, double headingTrueDeg) {
  return matchRunway(runways.data(), static_cast<int>(runways.size()), latDeg, lonDeg, cfg,
                     headingTrueDeg);
}

void windComponents(double windFromTrueDeg, double windSpeedKt, double runwayHeadingTrueDeg,
                    double* headwindKt, double* crosswindKt) {
  const double rel = degToRad(windFromTrueDeg - runwayHeadingTrueDeg);
  const double head = windSpeedKt * std::cos(rel);
  const double cross = windSpeedKt * std::sin(rel);
  if (headwindKt) *headwindKt = head;
  if (crosswindKt) *crosswindKt = cross;
}

}  // namespace la
