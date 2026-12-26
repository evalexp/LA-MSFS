#include "la/rating.h"

namespace la {

Rating rateRating(double rateFpm, const RatingThresholds& thresholds) {
  if (rateFpm <= thresholds.rateSmoothFpm) return Rating::Smooth;
  if (rateFpm <= thresholds.rateStableFpm) return Rating::Stable;
  if (rateFpm <= thresholds.rateFirmFpm) return Rating::Firm;
  return Rating::Hard;
}

Rating gRating(double peakG, const RatingThresholds& thresholds) {
  if (peakG <= thresholds.gSmooth) return Rating::Smooth;
  if (peakG <= thresholds.gStable) return Rating::Stable;
  if (peakG <= thresholds.gFirm) return Rating::Firm;
  return Rating::Hard;
}

Rating overallRating(double rateFpm, double peakG, const RatingThresholds& thresholds) {
  const Rating r = rateRating(rateFpm, thresholds);
  const Rating g = gRating(peakG, thresholds);
  return static_cast<int>(r) >= static_cast<int>(g) ? r : g;
}

}  // namespace la
