#include "la/json.h"

#include <cmath>

#include <rapidjson/prettywriter.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace la {

namespace {

double finiteOrZero(double v) { return std::isfinite(v) ? v : 0.0; }

template <typename Writer>
void writeTouchdown(Writer& w, const Contact& c) {
  w.StartObject();
  w.Key("lat"); w.Double(finiteOrZero(c.latDeg));
  w.Key("lon"); w.Double(finiteOrZero(c.lonDeg));
  w.Key("rateFpm"); w.Double(finiteOrZero(c.rateFpm));
  w.Key("rateSource"); w.String(rateSourceName(c.rateSource));
  w.Key("peakG"); w.Double(finiteOrZero(c.peakG));
  w.Key("accelBodyYPeak"); w.Double(finiteOrZero(c.accelBodyYPeak));
  w.Key("iasKt"); w.Double(finiteOrZero(c.iasKt));
  w.Key("gsKt"); w.Double(finiteOrZero(c.gsKt));
  w.Key("pitchDeg"); w.Double(finiteOrZero(c.pitchDeg));
  w.Key("bankDeg"); w.Double(finiteOrZero(c.bankDeg));
  w.Key("crabDeg"); w.Double(finiteOrZero(c.crabDeg));
  if (std::isfinite(c.sideslipDeg)) {
    w.Key("sideslipDeg"); w.Double(c.sideslipDeg);
  }
  w.Key("headingTrueDeg"); w.Double(finiteOrZero(c.headingTrueDeg));
  w.Key("trackTrueDeg"); w.Double(finiteOrZero(c.trackTrueDeg));
  w.Key("wind");
  w.StartObject();
  w.Key("fromTrueDeg"); w.Double(finiteOrZero(c.windFromTrueDeg));
  w.Key("speedKt"); w.Double(finiteOrZero(c.windSpeedKt));
  w.Key("headwindKt");
  if (c.hasWindComponents) w.Double(finiteOrZero(c.headwindKt)); else w.Null();
  w.Key("crosswindKt");
  if (c.hasWindComponents) w.Double(finiteOrZero(c.crosswindKt)); else w.Null();
  w.EndObject();
  w.EndObject();
}

template <typename Writer>
void writeRecord(Writer& w, const LandingRecord& r, const char* stage, int revision, bool pretty) {
  (void)pretty;
  w.StartObject();
  w.Key("schema"); w.Int(r.schema);
  if (stage != nullptr) {
    w.Key("stage"); w.String(stage);
    if (revision >= 0) {
      w.Key("revision"); w.Int(revision);
    }
  }
  w.Key("id"); w.String(r.id.c_str());
  w.Key("appVersion"); w.String(r.appVersion.c_str());
  w.Key("savedAtUtc"); w.String(r.savedAtUtc.c_str());
  w.Key("touchdownUtc"); w.String(r.touchdownUtc.c_str());

  w.Key("aircraft");
  w.StartObject();
  w.Key("title"); w.String(r.aircraft.title.c_str());
  w.Key("atcModel"); w.String(r.aircraft.atcModel.c_str());
  w.Key("category"); w.String(r.aircraft.category.c_str());
  w.EndObject();

  w.Key("airport");
  if (r.hasAirport) {
    w.StartObject();
    w.Key("ident"); w.String(r.airport.ident.c_str());
    w.Key("name"); w.String(r.airport.name.c_str());
    w.EndObject();
  } else {
    w.Null();
  }

  w.Key("runway");
  if (r.hasRunway) {
    w.StartObject();
    w.Key("designator"); w.String(r.runway.designator.c_str());
    w.Key("headingTrueDeg"); w.Double(finiteOrZero(r.runway.headingTrueDeg));
    w.Key("lengthFt"); w.Double(finiteOrZero(r.runway.lengthFt));
    w.Key("widthFt"); w.Double(finiteOrZero(r.runway.widthFt));
    w.Key("thresholdLatDeg"); w.Double(finiteOrZero(r.runway.thresholdLatDeg));
    w.Key("thresholdLonDeg"); w.Double(finiteOrZero(r.runway.thresholdLonDeg));
    w.Key("touchdown");
    w.StartObject();
    w.Key("fromThresholdFt"); w.Double(finiteOrZero(r.runwayMatch.position.fromThresholdFt));
    w.Key("centerlineOffsetFt"); w.Double(finiteOrZero(r.runwayMatch.position.centerlineOffsetFt));
    w.Key("percentAlong"); w.Double(finiteOrZero(r.runwayMatch.position.percentAlong));
    w.Key("beforeThreshold"); w.Bool(r.runwayMatch.position.beforeThreshold);
    w.Key("overrun"); w.Bool(r.runwayMatch.position.overrun);
    w.EndObject();
    w.EndObject();
  } else {
    w.Null();
  }

  w.Key("touchdown");
  writeTouchdown(w, r.touchdown);

  w.Key("bounces");
  w.StartArray();
  for (const BounceRecord& b : r.bounces) {
    w.StartObject();
    w.Key("tSec"); w.Double(finiteOrZero(b.tSec));
    w.Key("airBeforeSec"); w.Double(finiteOrZero(b.airBeforeSec));
    w.Key("rateFpm"); w.Double(finiteOrZero(b.rateFpm));
    w.Key("rateSource"); w.String(rateSourceName(b.rateSource));
    w.Key("peakG"); w.Double(finiteOrZero(b.peakG));
    w.Key("centerlineOffsetFt");
    if (b.hasCenterline) w.Double(finiteOrZero(b.centerlineOffsetFt)); else w.Null();
    w.EndObject();
  }
  w.EndArray();

  w.Key("worst");
  w.StartObject();
  w.Key("rateFpm"); w.Double(finiteOrZero(r.worstRateFpm));
  w.Key("peakG"); w.Double(finiteOrZero(r.worstPeakG));
  w.Key("contactIndex"); w.Int(r.worstContactIndex);
  w.EndObject();

  w.Key("bounceCount"); w.Int(r.bounceCount);
  w.Key("rating"); w.String(ratingName(r.rating));
  w.Key("simRate"); w.Double(finiteOrZero(r.simRate));
  w.EndObject();
}

template <typename Writer>
void writeSummary(Writer& w, const LandingSummary& s) {
  w.StartObject();
  w.Key("id"); w.String(s.id.c_str());
  w.Key("savedAtUtc"); w.String(s.savedAtUtc.c_str());
  w.Key("touchdownUtc"); w.String(s.touchdownUtc.c_str());
  w.Key("aircraftTitle"); w.String(s.aircraftTitle.c_str());
  w.Key("aircraftModel"); w.String(s.aircraftModel.c_str());
  w.Key("airportIdent"); w.String(s.airportIdent.c_str());
  w.Key("airportName"); w.String(s.airportName.c_str());
  w.Key("runwayDesignator"); w.String(s.runwayDesignator.c_str());
  w.Key("rateFpm"); w.Double(finiteOrZero(s.rateFpm));
  w.Key("peakG"); w.Double(finiteOrZero(s.peakG));
  w.Key("worstRateFpm"); w.Double(finiteOrZero(s.worstRateFpm));
  w.Key("worstPeakG"); w.Double(finiteOrZero(s.worstPeakG));
  w.Key("bounceCount"); w.Int(s.bounceCount);
  w.Key("rating"); w.String(ratingName(s.rating));
  w.EndObject();
}

}  // namespace

std::string recordToJson(const LandingRecord& record, bool pretty, const char* stage, int revision) {
  rapidjson::StringBuffer buffer;
  if (pretty) {
    rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(buffer);
    writer.SetIndent(' ', 2);
    writeRecord(writer, record, stage, revision, true);
  } else {
    rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
    writeRecord(writer, record, stage, revision, false);
  }
  return std::string(buffer.GetString(), buffer.GetSize());
}

std::string summaryToJson(const LandingSummary& summary) {
  rapidjson::StringBuffer buffer;
  rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
  writeSummary(writer, summary);
  return std::string(buffer.GetString(), buffer.GetSize());
}

std::string historyPageToJson(const HistoryPage& page) {
  rapidjson::StringBuffer buffer;
  rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
  writer.StartObject();
  writer.Key("offset"); writer.Int(page.offset);
  writer.Key("total"); writer.Int(page.total);
  writer.Key("stats");
  writer.StartObject();
  writer.Key("count"); writer.Int(page.stats.count);
  writer.Key("avgRateFpm"); writer.Double(finiteOrZero(page.stats.avgRateFpm));
  writer.Key("avgPeakG"); writer.Double(finiteOrZero(page.stats.avgPeakG));
  writer.EndObject();
  writer.Key("items");
  writer.StartArray();
  for (const LandingSummary& item : page.items) writeSummary(writer, item);
  writer.EndArray();
  writer.EndObject();
  return std::string(buffer.GetString(), buffer.GetSize());
}

}  // namespace la
