#pragma once

#include <string>

#include "la/record.h"
#include "la/types.h"

namespace la {

// Compact JSON for CommBus / JSONL. Extended fields are additive and optional.
// `stage` and `revision` are added only when stage != nullptr (live updates).
std::string recordToJson(const LandingRecord& record, bool pretty = false,
                         const char* stage = nullptr, int revision = -1);
std::string summaryToJson(const LandingSummary& summary);
std::string historyPageToJson(const HistoryPage& page);

}  // namespace la
