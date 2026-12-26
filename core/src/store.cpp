#include "la/store.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <rapidjson/document.h>
#include <rapidjson/error/en.h>

#include "la/json.h"

namespace la {

namespace {

constexpr long kMaxReadBytes = 16L * 1024L * 1024L;

std::string errnoText() {
  char buf[128]{};
#if defined(_WIN32)
  strerror_s(buf, sizeof(buf), errno);
  return std::string(buf);
#else
  return std::string(std::strerror(errno));
#endif
}

double numOr(const rapidjson::Value& obj, const char* key, double fallback) {
  if (!obj.IsObject()) return fallback;
  auto it = obj.FindMember(key);
  if (it == obj.MemberEnd() || !it->value.IsNumber()) return fallback;
  return it->value.GetDouble();
}

int intOr(const rapidjson::Value& obj, const char* key, int fallback) {
  if (!obj.IsObject()) return fallback;
  auto it = obj.FindMember(key);
  if (it == obj.MemberEnd() || !it->value.IsInt()) return fallback;
  return it->value.GetInt();
}

std::string strOr(const rapidjson::Value& obj, const char* key) {
  if (!obj.IsObject()) return {};
  auto it = obj.FindMember(key);
  if (it == obj.MemberEnd() || !it->value.IsString()) return {};
  return std::string(it->value.GetString(), it->value.GetStringLength());
}

Rating ratingFromString(const std::string& s) {
  if (s == "smooth") return Rating::Smooth;
  if (s == "firm") return Rating::Firm;
  if (s == "hard") return Rating::Hard;
  return Rating::Stable;
}

bool parseSummaryLine(const std::string& line, LandingSummary* out) {
  if (line.size() > LandingStore::kMaxLineBytes) return false;
  rapidjson::Document doc;
  doc.Parse(line.c_str(), line.size());
  if (doc.HasParseError() || !doc.IsObject()) return false;

  auto schemaIt = doc.FindMember("schema");
  if (schemaIt == doc.MemberEnd() || !schemaIt->value.IsInt()) return false;
  if (schemaIt->value.GetInt() < 1) return false;

  auto idIt = doc.FindMember("id");
  if (idIt == doc.MemberEnd() || !idIt->value.IsString() || idIt->value.GetStringLength() == 0) {
    return false;
  }
  auto tdIt = doc.FindMember("touchdown");
  if (tdIt == doc.MemberEnd() || !tdIt->value.IsObject()) return false;

  LandingSummary s;
  s.id = std::string(idIt->value.GetString(), idIt->value.GetStringLength());
  s.savedAtUtc = strOr(doc, "savedAtUtc");
  s.touchdownUtc = strOr(doc, "touchdownUtc");

  auto acIt = doc.FindMember("aircraft");
  if (acIt != doc.MemberEnd() && acIt->value.IsObject()) {
    s.aircraftTitle = strOr(acIt->value, "title");
    s.aircraftModel = strOr(acIt->value, "atcModel");
  }
  auto apIt = doc.FindMember("airport");
  if (apIt != doc.MemberEnd() && apIt->value.IsObject()) {
    s.airportIdent = strOr(apIt->value, "ident");
    s.airportName = strOr(apIt->value, "name");
  }
  auto rwIt = doc.FindMember("runway");
  if (rwIt != doc.MemberEnd() && rwIt->value.IsObject()) {
    s.runwayDesignator = strOr(rwIt->value, "designator");
  }
  s.rateFpm = numOr(tdIt->value, "rateFpm", 0.0);
  s.peakG = numOr(tdIt->value, "peakG", 0.0);

  auto worstIt = doc.FindMember("worst");
  if (worstIt != doc.MemberEnd() && worstIt->value.IsObject()) {
    s.worstRateFpm = numOr(worstIt->value, "rateFpm", s.rateFpm);
    s.worstPeakG = numOr(worstIt->value, "peakG", s.peakG);
  } else {
    s.worstRateFpm = s.rateFpm;
    s.worstPeakG = s.peakG;
  }
  s.bounceCount = intOr(doc, "bounceCount", 0);
  s.rating = ratingFromString(strOr(doc, "rating"));
  *out = std::move(s);
  return true;
}

// Keep the original JSON lines aligned with the summaries retained by load and removal.
std::vector<LandingSummary> parseHistory(std::vector<std::string>& lines, int maxRecords) {
  std::vector<LandingSummary> summaries;
  for (size_t i = 0; i < lines.size(); ++i) {
    LandingSummary s;
    if (!parseSummaryLine(lines[i], &s)) continue;
    if (summaries.size() != i) lines[summaries.size()] = std::move(lines[i]);
    summaries.push_back(std::move(s));
  }
  lines.resize(summaries.size());
  if (static_cast<int>(summaries.size()) > maxRecords) {
    const auto excess = static_cast<long>(summaries.size()) - maxRecords;
    lines.erase(lines.begin(), lines.begin() + excess);
    summaries.erase(summaries.begin(), summaries.begin() + excess);
  }
  return summaries;
}

bool readWholeFileTail(const std::string& path, std::string* data, bool* missing,
                       std::string* error) {
  *missing = false;
  data->clear();
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) {
    if (errno == ENOENT) {
      *missing = true;
      return true;
    }
    // The MSFS WASI shim can report EIO instead of ENOENT for a missing file.
    // Probe by creating it for append; if that succeeds, history is just empty.
    FILE* probe = std::fopen(path.c_str(), "ab");
    if (probe) {
      std::fclose(probe);
      *missing = true;
      return true;
    }
    if (error) *error = std::string("cannot open file: ") + errnoText();
    return false;
  }
  if (std::fseek(f, 0, SEEK_END) != 0) {
    std::fclose(f);
    if (error) *error = "cannot seek history file";
    return false;
  }
  const long size = std::ftell(f);
  if (size < 0) {
    std::fclose(f);
    if (error) *error = "cannot size history file";
    return false;
  }
  const long start = size > kMaxReadBytes ? size - kMaxReadBytes : 0;
  if (std::fseek(f, start, SEEK_SET) != 0) {
    std::fclose(f);
    if (error) *error = "cannot seek history file";
    return false;
  }
  data->resize(static_cast<size_t>(size - start));
  const size_t got = data->empty() ? 0 : std::fread(&(*data)[0], 1, data->size(), f);
  const bool readError = std::ferror(f) != 0;
  std::fclose(f);
  if (readError) {
    if (error) *error = "error reading history file";
    return false;
  }
  data->resize(got);
  if (start > 0) {
    const size_t nl = data->find('\n');
    if (nl == std::string::npos) data->clear();
    else data->erase(0, nl + 1);
  }
  return true;
}

void csvEscape(FILE* f, const std::string& value) {
  bool needsQuotes = false;
  for (char c : value) {
    if (c == ',' || c == '"' || c == '\n' || c == '\r') {
      needsQuotes = true;
      break;
    }
  }
  if (!needsQuotes) {
    std::fwrite(value.data(), 1, value.size(), f);
    return;
  }
  std::fputc('"', f);
  for (char c : value) {
    if (c == '"') std::fputc('"', f);
    std::fputc(c, f);
  }
  std::fputc('"', f);
}

void csvNum(FILE* f, double v, int decimals) {
  if (!std::isfinite(v)) return;
  std::fprintf(f, "%.*f", decimals, v);
}

}  // namespace

LandingStore::LandingStore(std::string path, int maxRecords)
    : path_(std::move(path)), maxRecords_(maxRecords < 1 ? 1 : maxRecords) {}

bool LandingStore::readAllLines(std::vector<std::string>* lines, std::string* error) const {
  lines->clear();
  std::string data;
  bool missing = false;
  if (!readWholeFileTail(path_, &data, &missing, error)) return false;
  if (missing) return true;

  size_t pos = 0;
  while (pos < data.size()) {
    size_t nl = data.find('\n', pos);
    if (nl == std::string::npos) nl = data.size();
    size_t end = nl;
    if (end > pos && data[end - 1] == '\r') --end;
    if (end > pos && end - pos <= static_cast<size_t>(kMaxLineBytes)) {
      lines->emplace_back(data.data() + pos, end - pos);
    }
    pos = nl + 1;
  }
  return true;
}

bool LandingStore::writeLines(const std::vector<std::string>& lines, std::string* error) const {
  const std::string tmp = path_ + ".tmp";
  const std::string bak = path_ + ".bak";

  FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) {
    if (error) *error = std::string("cannot open temp history file: ") + errnoText();
    return false;
  }
  bool ok = true;
  for (const std::string& line : lines) {
    if (std::fwrite(line.data(), 1, line.size(), f) != line.size() || std::fputc('\n', f) == EOF) {
      ok = false;
      break;
    }
  }
  if (std::fclose(f) != 0) ok = false;
  if (!ok) {
    std::remove(tmp.c_str());
    if (error) *error = "failed to write history file";
    return false;
  }

  std::remove(bak.c_str());
  const bool hadOriginal = std::rename(path_.c_str(), bak.c_str()) == 0;
  if (std::rename(tmp.c_str(), path_.c_str()) != 0) {
    if (hadOriginal) std::rename(bak.c_str(), path_.c_str());
    std::remove(tmp.c_str());
    if (error) *error = std::string("failed to replace history file: ") + errnoText();
    return false;
  }
  if (hadOriginal) std::remove(bak.c_str());
  return true;
}

void LandingStore::recomputeStats() {
  HistoryStats st;
  st.count = static_cast<int>(summaries_.size());
  if (st.count > 0) {
    double sumRate = 0.0;
    double sumG = 0.0;
    for (const LandingSummary& s : summaries_) {
      sumRate += s.rateFpm;
      sumG += s.peakG;
    }
    st.avgRateFpm = sumRate / st.count;
    st.avgPeakG = sumG / st.count;
  }
  stats_ = st;
}

bool LandingStore::load(std::string* error) {
  summaries_.clear();
  stats_ = HistoryStats{};

  std::vector<std::string> lines;
  if (!readAllLines(&lines, error)) return false;

  const size_t originalCount = lines.size();
  summaries_ = parseHistory(lines, maxRecords_);
  recomputeStats();
  return lines.size() == originalCount || writeLines(lines, error);
}

bool LandingStore::append(const LandingRecord& record, std::string* error) {
  const std::string line = recordToJson(record, false);
  if (line.size() > static_cast<size_t>(kMaxLineBytes)) {
    if (error) *error = "record too large";
    return false;
  }

  FILE* f = std::fopen(path_.c_str(), "ab");
  if (!f) {
    if (error) *error = std::string("cannot open history file: ") + errnoText();
    return false;
  }
  const bool wrote = std::fwrite(line.data(), 1, line.size(), f) == line.size() &&
                     std::fputc('\n', f) != EOF;
  const bool closeOk = std::fclose(f) == 0;
  if (!wrote || !closeOk) {
    if (error) *error = "failed to append landing record";
    return false;
  }

  summaries_.push_back(makeSummary(record));
  bool needsCompaction = false;
  if (static_cast<int>(summaries_.size()) > maxRecords_) {
    const size_t excess = summaries_.size() - static_cast<size_t>(maxRecords_);
    summaries_.erase(summaries_.begin(), summaries_.begin() + static_cast<long>(excess));
    needsCompaction = true;
  }
  recomputeStats();

  if (needsCompaction) {
    std::vector<std::string> lines;
    std::string rerr;
    if (readAllLines(&lines, &rerr)) {
      if (static_cast<int>(lines.size()) > maxRecords_) {
        const size_t excess = lines.size() - static_cast<size_t>(maxRecords_);
        lines.erase(lines.begin(), lines.begin() + static_cast<long>(excess));
      }
      std::string werr;
      if (!writeLines(lines, &werr)) {
        // The new record is already appended; report the compaction failure
        // but do not pretend the landing was lost.
        if (error) *error = "record appended, but history compaction failed: " + werr;
      }
    }
  }
  return true;
}

HistoryPage LandingStore::getPage(int offset, int limit) const {
  HistoryPage page;
  page.total = total();
  page.stats = stats_;
  if (offset < 0) offset = 0;
  if (limit <= 0) limit = 10;
  if (limit > kMaxPageLimit) limit = kMaxPageLimit;
  page.offset = offset;
  if (offset >= page.total) return page;

  const int available = page.total - offset;
  const int count = available < limit ? available : limit;
  page.items.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    page.items.push_back(summaries_[static_cast<size_t>(page.total - 1 - offset - i)]);
  }
  return page;
}

bool LandingStore::getRecordJson(const std::string& id, std::string* out) const {
  if (!out) return false;
  out->clear();
  if (id.empty()) return false;

  std::vector<std::string> lines;
  if (!readAllLines(&lines, nullptr)) return false;
  for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
    rapidjson::Document doc;
    doc.Parse(it->c_str(), it->size());
    if (doc.HasParseError() || !doc.IsObject()) continue;
    auto idIt = doc.FindMember("id");
    if (idIt == doc.MemberEnd() || !idIt->value.IsString()) continue;
    if (id == std::string(idIt->value.GetString(), idIt->value.GetStringLength())) {
      *out = *it;
      return true;
    }
  }
  return false;
}

bool LandingStore::removeById(const std::string& id, std::string* error) {
  if (id.empty()) {
    if (error) *error = "record not found";
    return false;
  }

  std::vector<std::string> lines;
  if (!readAllLines(&lines, error)) return false;
  auto remaining = parseHistory(lines, maxRecords_);
  // Match getRecordJson's newest-first lookup, even if IDs repeat.
  for (size_t i = remaining.size(); i > 0; --i) {
    if (remaining[i - 1].id != id) continue;
    const auto index = static_cast<long>(i - 1);
    lines.erase(lines.begin() + index);
    remaining.erase(remaining.begin() + index);
    if (!writeLines(lines, error)) return false;

    summaries_.swap(remaining);
    recomputeStats();
    return true;
  }
  if (error) *error = "record not found";
  return false;
}

bool LandingStore::clear(std::string* error) {
  FILE* f = std::fopen(path_.c_str(), "wb");
  if (!f) {
    if (error) *error = std::string("cannot open history file: ") + errnoText();
    return false;
  }
  const bool ok = std::fclose(f) == 0;
  if (!ok) {
    if (error) *error = "failed to clear history file";
    return false;
  }
  summaries_.clear();
  stats_ = HistoryStats{};
  return true;
}

bool LandingStore::exportCsv(const std::string& path, std::string* error) const {
  std::vector<std::string> lines;
  if (!readAllLines(&lines, error)) return false;

  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) {
    if (error) *error = std::string("cannot open CSV file: ") + errnoText();
    return false;
  }

  bool ok = true;
  auto writeText = [&](const char* s) {
    if (std::fwrite(s, 1, std::strlen(s), f) != std::strlen(s)) ok = false;
  };

  // UTF-8 BOM so Excel opens the file with the correct encoding.
  writeText("\xEF\xBB\xBF");
  writeText(
      "id,savedAtUtc,touchdownUtc,aircraftTitle,aircraftModel,airportIdent,runway,"
      "rateFpm,peakG,iasKt,gsKt,windFromTrueDeg,windSpeedKt,headwindKt,crosswindKt,"
      "crabDeg,bankDeg,pitchDeg,bounces,worstRateFpm,worstPeakG,"
      "centerlineOffsetFt,fromThresholdFt,percentAlong,rating,simRate,sideslipDeg\n");

  for (const std::string& line : lines) {
    if (!ok) break;
    rapidjson::Document doc;
    doc.Parse(line.c_str(), line.size());
    if (doc.HasParseError() || !doc.IsObject()) continue;

    const rapidjson::Value* td = nullptr;
    auto tdIt = doc.FindMember("touchdown");
    if (tdIt != doc.MemberEnd() && tdIt->value.IsObject()) td = &tdIt->value;
    const rapidjson::Value* wind = nullptr;
    if (td) {
      auto wIt = td->FindMember("wind");
      if (wIt != td->MemberEnd() && wIt->value.IsObject()) wind = &wIt->value;
    }
    const rapidjson::Value* ac = nullptr;
    auto acIt = doc.FindMember("aircraft");
    if (acIt != doc.MemberEnd() && acIt->value.IsObject()) ac = &acIt->value;
    const rapidjson::Value* ap = nullptr;
    auto apIt = doc.FindMember("airport");
    if (apIt != doc.MemberEnd() && apIt->value.IsObject()) ap = &apIt->value;
    const rapidjson::Value* rw = nullptr;
    auto rwIt = doc.FindMember("runway");
    if (rwIt != doc.MemberEnd() && rwIt->value.IsObject()) rw = &rwIt->value;
    const rapidjson::Value* rwTd = nullptr;
    if (rw) {
      auto tIt = rw->FindMember("touchdown");
      if (tIt != rw->MemberEnd() && tIt->value.IsObject()) rwTd = &tIt->value;
    }
    const rapidjson::Value* worst = nullptr;
    auto worstIt = doc.FindMember("worst");
    if (worstIt != doc.MemberEnd() && worstIt->value.IsObject()) worst = &worstIt->value;

    auto strField = [](const rapidjson::Value* o, const char* k) -> std::string {
      if (!o) return {};
      auto it = o->FindMember(k);
      if (it == o->MemberEnd() || !it->value.IsString()) return {};
      return std::string(it->value.GetString(), it->value.GetStringLength());
    };
    auto numField = [](const rapidjson::Value* o, const char* k, double fallback) -> double {
      if (!o) return fallback;
      auto it = o->FindMember(k);
      if (it == o->MemberEnd() || !it->value.IsNumber()) return fallback;
      return it->value.GetDouble();
    };
    auto optNum = [](const rapidjson::Value* o, const char* k, bool* has) -> double {
      *has = false;
      if (!o) return 0.0;
      auto it = o->FindMember(k);
      if (it == o->MemberEnd() || !it->value.IsNumber()) return 0.0;
      *has = true;
      return it->value.GetDouble();
    };

    csvEscape(f, strField(&doc, "id")); std::fputc(',', f);
    csvEscape(f, strField(&doc, "savedAtUtc")); std::fputc(',', f);
    csvEscape(f, strField(&doc, "touchdownUtc")); std::fputc(',', f);
    csvEscape(f, strField(ac, "title")); std::fputc(',', f);
    csvEscape(f, strField(ac, "atcModel")); std::fputc(',', f);
    csvEscape(f, strField(ap, "ident")); std::fputc(',', f);
    csvEscape(f, strField(rw, "designator")); std::fputc(',', f);
    csvNum(f, numField(td, "rateFpm", 0.0), 2); std::fputc(',', f);
    csvNum(f, numField(td, "peakG", 0.0), 3); std::fputc(',', f);
    csvNum(f, numField(td, "iasKt", 0.0), 1); std::fputc(',', f);
    csvNum(f, numField(td, "gsKt", 0.0), 1); std::fputc(',', f);
    csvNum(f, numField(wind, "fromTrueDeg", 0.0), 1); std::fputc(',', f);
    csvNum(f, numField(wind, "speedKt", 0.0), 1); std::fputc(',', f);
    bool has = false;
    csvNum(f, optNum(wind, "headwindKt", &has), 1); std::fputc(',', f);
    csvNum(f, optNum(wind, "crosswindKt", &has), 1); std::fputc(',', f);
    csvNum(f, numField(td, "crabDeg", 0.0), 2); std::fputc(',', f);
    csvNum(f, numField(td, "bankDeg", 0.0), 2); std::fputc(',', f);
    csvNum(f, numField(td, "pitchDeg", 0.0), 2); std::fputc(',', f);
    csvNum(f, numField(&doc, "bounceCount", 0.0), 0); std::fputc(',', f);
    csvNum(f, numField(worst, "rateFpm", 0.0), 2); std::fputc(',', f);
    csvNum(f, numField(worst, "peakG", 0.0), 3); std::fputc(',', f);
    csvNum(f, optNum(rwTd, "centerlineOffsetFt", &has), 2); std::fputc(',', f);
    csvNum(f, optNum(rwTd, "fromThresholdFt", &has), 1); std::fputc(',', f);
    csvNum(f, optNum(rwTd, "percentAlong", &has), 4); std::fputc(',', f);
    csvEscape(f, strField(&doc, "rating")); std::fputc(',', f);
    csvNum(f, numField(&doc, "simRate", 1.0), 2); std::fputc(',', f);
    const double beta = optNum(td, "sideslipDeg", &has);
    if (has) csvNum(f, beta, 2);
    std::fputc('\n', f);
  }

  if (std::fclose(f) != 0) ok = false;
  if (!ok && error) *error = "failed while writing CSV file";
  return ok;
}

}  // namespace la
