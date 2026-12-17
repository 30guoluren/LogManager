#pragma once

#include <cstdint>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace logmanager {

// Parses the canonical "YYYY-MM-DD HH:mm:ss" timestamp that LogManager stores
// into microseconds since the Unix epoch (UTC). Days-from-civil is computed in
// pure C++ (no locale/platform time APIs), so the result is deterministic and
// unit-testable. Returns std::nullopt for anything that is not exactly this
// layout with plausible field values.
std::optional<std::int64_t> parse_log_timestamp_us(std::string_view text);

// One bar of the trace waterfall: the record at index record_index occupies
// [start_us, end_us).
struct TraceInterval {
    std::size_t record_index;
    std::int64_t start_us;
    std::int64_t end_us;
};

// Computes the bars for a trace waterfall from per-record start timestamps.
// Each bar extends to the start of the next event (its "duration" is the time
// until the following event). Two documented fallbacks:
//   * duplicated start positions (gap of zero) -> fallback width point_width_us
//   * the final row -> start + point_width_us (point events have no duration);
//     if that addition would overflow, the end saturates at INT64_MAX.
// Empty input yields an empty result; a single event yields one
// point-width bar. Input order is preserved, not sorted.
std::vector<TraceInterval> compute_trace_intervals(const std::vector<std::int64_t>& timestamps_us,
                                                   std::int64_t point_width_us = 1'000'000);

}  // namespace logmanager
