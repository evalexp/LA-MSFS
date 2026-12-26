#pragma once

#include <string>
#include <vector>

#include "la/record.h"

namespace la {

// JSONL-backed landing history. The in-memory footprint is bounded by
// maxRecords (default 500) summaries; record bodies stay in the file and are
// fetched on demand. All file I/O uses stdio so the same code runs natively and
// inside the WASI/MSFS WASM module.
class LandingStore {
 public:
  explicit LandingStore(std::string path, int maxRecords = 500);

  // Loads and validates the JSONL file. Missing file -> empty history, true.
  bool load(std::string* error = nullptr);

  // Appends a record, compacts to maxRecords when necessary.
  bool append(const LandingRecord& record, std::string* error = nullptr);

  // Newest-first page of summaries plus all-time stats.
  HistoryPage getPage(int offset, int limit) const;

  // Returns the raw stored JSON line for the given id.
  bool getRecordJson(const std::string& id, std::string* out) const;

  // Removes the newest exact match. Empty or missing IDs report "record not found".
  bool removeById(const std::string& id, std::string* error = nullptr);

  bool clear(std::string* error = nullptr);

  // Exports all valid records as a UTF-8 (BOM) CSV file.
  bool exportCsv(const std::string& path, std::string* error = nullptr) const;

  int total() const { return static_cast<int>(summaries_.size()); }
  int maxRecords() const { return maxRecords_; }
  const HistoryStats& stats() const { return stats_; }
  const std::vector<LandingSummary>& summaries() const { return summaries_; }
  const std::string& path() const { return path_; }

  // Keeps page payloads small on CommBus.
  static constexpr int kMaxPageLimit = 20;
  static constexpr int kMaxLineBytes = 32 * 1024;

 private:
  bool readAllLines(std::vector<std::string>* lines, std::string* error) const;
  bool writeLines(const std::vector<std::string>& lines, std::string* error) const;
  void recomputeStats();

  std::string path_;
  int maxRecords_;
  std::vector<LandingSummary> summaries_; // chronological, oldest first
  HistoryStats stats_;
};

}  // namespace la
