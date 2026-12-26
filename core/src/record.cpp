#include "la/record.h"

namespace la {

LandingRecord buildRecord(const LandingResult& result, const RecordMeta& meta,
                          const RunwayMatch& match) {
  LandingRecord rec;
  rec.id = meta.id;
  rec.appVersion = meta.appVersion;
  rec.savedAtUtc = meta.savedAtUtc;
  rec.touchdownUtc = meta.touchdownUtc;
  rec.aircraft = meta.aircraft;
  rec.hasAirport = meta.hasAirport;
  rec.airport = meta.airport;
  rec.simRate = result.simRate;

  if (result.contactCount <= 0) {
    rec.bounceCount = 0;
    return rec;
  }

  const Contact& first = result.contacts[0];
  rec.touchdown = first;

  const bool hasRunway = match.matched && match.runway.lengthFt > 0.0 && match.runway.widthFt > 0.0;
  if (hasRunway) {
    rec.hasRunway = true;
    rec.runway = match.runway;
    rec.runwayMatch = match;
    if (!rec.hasAirport && !match.runway.airportIdent.empty()) {
      rec.hasAirport = true;
      rec.airport.ident = match.runway.airportIdent;
      rec.airport.name = match.runway.airportName;
    }
    windComponents(rec.touchdown.windFromTrueDeg, rec.touchdown.windSpeedKt,
                   match.runway.headingTrueDeg, &rec.touchdown.headwindKt, &rec.touchdown.crosswindKt);
    rec.touchdown.hasWindComponents = true;
  }

  rec.bounces.reserve(static_cast<size_t>(result.contactCount > 1 ? result.contactCount - 1 : 0));
  for (int i = 1; i < result.contactCount; ++i) {
    const Contact& c = result.contacts[i];
    BounceRecord b;
    b.tSec = c.relativeTimeSec;
    b.airBeforeSec = c.airBeforeSec;
    b.rateFpm = c.rateFpm;
    b.rateSource = c.rateSource;
    b.peakG = c.peakG;
    if (hasRunway) {
      const RunwayPosition pos = evaluateRunwayPosition(match.runway, c.latDeg, c.lonDeg);
      if (pos.valid) {
        b.hasCenterline = true;
        b.centerlineOffsetFt = pos.centerlineOffsetFt;
      }
    }
    rec.bounces.push_back(b);
  }

  rec.bounceCount = static_cast<int>(rec.bounces.size());
  rec.worstContactIndex = result.worstContactIndex;
  rec.worstRateFpm = result.worstRateFpm;
  rec.worstPeakG = result.worstPeakG;
  rec.rating = result.rating;
  return rec;
}

LandingSummary makeSummary(const LandingRecord& record) {
  LandingSummary s;
  s.id = record.id;
  s.savedAtUtc = record.savedAtUtc;
  s.touchdownUtc = record.touchdownUtc;
  s.aircraftTitle = record.aircraft.title;
  s.aircraftModel = record.aircraft.atcModel;
  if (record.hasAirport) {
    s.airportIdent = record.airport.ident;
    s.airportName = record.airport.name;
  }
  if (record.hasRunway) {
    s.runwayDesignator = record.runway.designator;
  }
  s.rateFpm = record.touchdown.rateFpm;
  s.peakG = record.touchdown.peakG;
  s.worstRateFpm = record.worstRateFpm;
  s.worstPeakG = record.worstPeakG;
  s.bounceCount = record.bounceCount;
  s.rating = record.rating;
  return s;
}

}  // namespace la
