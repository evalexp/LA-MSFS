#pragma once

#include "la/types.h"

namespace la {

Rating rateRating(double rateFpm, const RatingThresholds& thresholds);
Rating gRating(double peakG, const RatingThresholds& thresholds);

// Final rating is the worse of the rate level and the G level.
Rating overallRating(double rateFpm, double peakG, const RatingThresholds& thresholds);

}  // namespace la
