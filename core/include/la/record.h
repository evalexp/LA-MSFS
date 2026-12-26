#pragma once

#include <string>
#include <vector>

#include "la/runway.h"
#include "la/types.h"

namespace la {

struct AircraftInfo {
  std::string title;
  std::string atcModel;
  std::string category = "Airplane";
};

struct AirportInfo {
  std::string ident;
  std::string name;
};

struct BounceRecord {
  double tSec = 0.0;
  double airBeforeSec = 0.0;
  double rateFpm = 0.0;
  RateSource rateSource = RateSource::Latch;
  double peakG = 0.0;
  bool hasCenterline = false;
  double centerlineOffsetFt = 0.0;
};

struct LandingRecord {
  int schema = kSchemaVersion;
  std::string id;
  std::string appVersion = kAppVersion;
  std::string savedAtUtc;
  std::string touchdownUtc;
  AircraftInfo aircraft;
  bool hasAirport = false;
  AirportInfo airport;
  bool hasRunway = false;
  RunwayInfo runway;
  RunwayMatch runwayMatch;
  Contact touchdown;
  std::vector<BounceRecord> bounces;
  int worstContactIndex = 0;
  double worstRateFpm = 0.0;
  double worstPeakG = 0.0;
  int bounceCount = 0;
  Rating rating = Rating::Stable;
  double simRate = 1.0;
};

struct RecordMeta {
  std::string id;
  std::string appVersion = kAppVersion;
  std::string savedAtUtc;
  std::string touchdownUtc;
  AircraftInfo aircraft;
  bool hasAirport = false;
  AirportInfo airport;
};

// Enriches a detector result with metadata and (optionally) a matched runway.
LandingRecord buildRecord(const LandingResult& result, const RecordMeta& meta,
                          const RunwayMatch& match);

struct LandingSummary {
  std::string id;
  std::string savedAtUtc;
  std::string touchdownUtc;
  std::string aircraftTitle;
  std::string aircraftModel;
  std::string airportIdent;
  std::string airportName;
  std::string runwayDesignator;
  double rateFpm = 0.0;
  double peakG = 0.0;
  double worstRateFpm = 0.0;
  double worstPeakG = 0.0;
  int bounceCount = 0;
  Rating rating = Rating::Stable;
};

struct HistoryStats {
  int count = 0;
  double avgRateFpm = 0.0;
  double avgPeakG = 0.0;
};

struct HistoryPage {
  int offset = 0;
  int total = 0;
  HistoryStats stats;
  std::vector<LandingSummary> items;
};

LandingSummary makeSummary(const LandingRecord& record);

}  // namespace la
