#include "analysis/trace_geometry.h"

#include <gtest/gtest.h>

using logmanager::compute_trace_intervals;
using logmanager::parse_log_timestamp_us;

namespace {

std::int64_t secs_to_us(std::int64_t s) { return s * 1'000'000; }

}  // namespace

TEST(TraceGeometry, ParsesCanonicalTimestamps) {
    // Anchors verified with `date -u -d ... +%s` on this machine.
    EXPECT_EQ(parse_log_timestamp_us("2026-12-17 14:52:20"), secs_to_us(1'797'519'140LL));
    EXPECT_EQ(parse_log_timestamp_us("1970-01-01 00:00:00"), 0LL);
    EXPECT_EQ(parse_log_timestamp_us("2026-02-28 23:59:59"), secs_to_us(1'772'323'199LL));
    EXPECT_EQ(parse_log_timestamp_us("2024-03-01 00:00:00"), secs_to_us(19'783LL * 86'400));
}

TEST(TraceGeometry, RejectsMalformedTimestamps) {
    EXPECT_FALSE(parse_log_timestamp_us("2026-13-01 00:00:00"));  // month 13
    EXPECT_FALSE(parse_log_timestamp_us("2026-12-32 00:00:00"));  // day 32
    EXPECT_FALSE(parse_log_timestamp_us("2026-12-17 24:00:00"));  // hour 24
    EXPECT_FALSE(parse_log_timestamp_us("2026/12/17 14:52:20"));  // wrong separator
    EXPECT_FALSE(parse_log_timestamp_us("2026-12-17 14:52:2"));   // short
    EXPECT_FALSE(parse_log_timestamp_us(""));
    EXPECT_FALSE(parse_log_timestamp_us("20x6-12-17 14:52:20"));
    EXPECT_FALSE(parse_log_timestamp_us("2024-02-30 00:00:00"));
    EXPECT_FALSE(parse_log_timestamp_us("2023-04-31 00:00:00"));
    EXPECT_FALSE(parse_log_timestamp_us("2023-02-29 00:00:00"));
    EXPECT_FALSE(parse_log_timestamp_us("0000-01-01 00:00:00"));
    EXPECT_TRUE(parse_log_timestamp_us("2024-02-29 00:00:00"));
    EXPECT_TRUE(parse_log_timestamp_us("0001-01-01 00:00:00"));
    EXPECT_TRUE(parse_log_timestamp_us("9999-12-31 23:59:59"));
}

TEST(TraceGeometry, ComputesBarExtentsToNextEvent) {
    // t0, t1, t2 with gaps: bars run to the next start.
    const auto timestamps = {secs_to_us(100), secs_to_us(150), secs_to_us(200)};
    const auto bars = compute_trace_intervals(timestamps);
    ASSERT_EQ(bars.size(), 3U);
    EXPECT_EQ(bars[0].start_us, secs_to_us(100));
    EXPECT_EQ(bars[0].end_us, secs_to_us(150));
    EXPECT_EQ(bars[1].start_us, secs_to_us(150));
    EXPECT_EQ(bars[1].end_us, secs_to_us(200));
    EXPECT_EQ(bars[2].start_us, secs_to_us(200));
    // Final row: point-event fallback width.
    EXPECT_EQ(bars[2].end_us, secs_to_us(200) + 1'000'000);
}

TEST(TraceGeometry, DuplicatedStartsUseFallbackWidth) {
    const auto timestamps = {secs_to_us(100), secs_to_us(100), secs_to_us(200)};
    const auto bars = compute_trace_intervals(timestamps);
    EXPECT_EQ(bars[0].end_us, secs_to_us(100) + 1'000'000);  // zero gap to next -> point width
    EXPECT_EQ(bars[1].start_us, secs_to_us(100));
    EXPECT_EQ(bars[1].end_us, secs_to_us(200));               // distinct next event
    EXPECT_EQ(bars[2].end_us, secs_to_us(200) + 1'000'000);   // final row -> point width
}

TEST(TraceGeometry, EmptyAndSingleEvent) {
    EXPECT_TRUE(compute_trace_intervals({}).empty());
    const auto bars = compute_trace_intervals({secs_to_us(5)});
    ASSERT_EQ(bars.size(), 1U);
    EXPECT_EQ(bars[0].start_us, secs_to_us(5));
    EXPECT_EQ(bars[0].end_us, secs_to_us(5) + 1'000'000);
}

TEST(TraceGeometry, CustomPointWidth) {
    const auto bars = compute_trace_intervals({secs_to_us(0), secs_to_us(10)}, secs_to_us(3));
    EXPECT_EQ(bars[0].end_us, secs_to_us(10));                    // extends to the next event
    EXPECT_EQ(bars[1].end_us, secs_to_us(10) + 3'000'000);        // final row: start + custom width
}

TEST(TraceGeometry, PreservesOutOfOrderInput) {
    const auto bars = compute_trace_intervals({secs_to_us(30), secs_to_us(10), secs_to_us(20)});
    ASSERT_EQ(bars.size(), 3U);
    EXPECT_EQ(bars[0].start_us, secs_to_us(30));
    EXPECT_EQ(bars[1].start_us, secs_to_us(10));
    EXPECT_EQ(bars[2].start_us, secs_to_us(20));
    EXPECT_EQ(bars[0].end_us, secs_to_us(30) + 1'000'000);
    EXPECT_EQ(bars[1].end_us, secs_to_us(20));
}

TEST(TraceGeometry, FallbackWidthSaturatesAtInt64Max) {
    const auto bars = compute_trace_intervals({INT64_MAX - 5}, 10);
    ASSERT_EQ(bars.size(), 1U);
    EXPECT_EQ(bars[0].start_us, INT64_MAX - 5);
    EXPECT_EQ(bars[0].end_us, INT64_MAX);
}
