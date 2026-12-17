#include "analysis/trace_geometry.h"

namespace logmanager {
namespace {

std::int64_t days_from_civil(std::int64_t year, int month, int day) {
    // Howard Hinnant's days_from_civil (proleptic Gregorian calendar): January
    // and February count as months of the previous cycle year, which keeps the
    // day-count arithmetic closed-form. Verified anchors: 1970-01-01 -> 0,
    // 1972-03-01 -> 790 (leap year crossed), 2000-03-01 -> 11017 (century leap),
    // and 2024-03-01 -> 19783.
    year -= month <= 2;
    const auto era = (year >= 0 ? year : year - 399) / 400;
    const auto yoe = static_cast<unsigned>(year - era * 400);               // [0, 399]
    const auto doy = (153u * (month > 2 ? static_cast<unsigned>(month - 3)
                                        : static_cast<unsigned>(month + 9)) + 2u) / 5u +
                     static_cast<unsigned>(day - 1);                       // [0, 365]
    const auto doe = static_cast<std::int64_t>(yoe) * 365 + yoe / 4u -
                     yoe / 100u + yoe / 400u + static_cast<std::int64_t>(doy);
    return era * 146097 + doe - 719468;                                     // days since 1970-01-01
}

}  // namespace

std::optional<std::int64_t> parse_log_timestamp_us(std::string_view text) {
    if (text.size() != 19) return std::nullopt;
    auto two = [](std::string_view s, std::size_t at) {
        return s[at] >= '0' && s[at] <= '9' && s[at + 1] >= '0' && s[at + 1] <= '9';
    };
    auto number = [](std::string_view s, std::size_t at) {
        return (s[at] - '0') * 10 + (s[at + 1] - '0');
    };
    if (!(text[4] == '-' && text[7] == '-' && text[10] == ' ' &&
          text[13] == ':' && text[16] == ':') ||
        !two(text, 0) || !two(text, 2) || !two(text, 5) || !two(text, 8) ||
        !two(text, 11) || !two(text, 14) || !two(text, 17) ||
        number(text, 5) < 1 || number(text, 5) > 12 ||
        number(text, 11) > 23 || number(text, 14) > 59 || number(text, 17) > 59)
        return std::nullopt;
    const auto year = static_cast<std::int64_t>(text[0] - '0') * 1000 +
                     static_cast<std::int64_t>(text[1] - '0') * 100 +
                     static_cast<std::int64_t>(text[2] - '0') * 10 +
                     static_cast<std::int64_t>(text[3] - '0');
    if (year == 0) return std::nullopt;
    const auto month = number(text, 5);
    const auto day = number(text, 8);
    const bool leap_year = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const int days_in_month[] = {31, leap_year ? 29 : 28, 31, 30, 31, 30,
                                 31, 31, 30, 31, 30, 31};
    if (day < 1 || day > days_in_month[month - 1]) return std::nullopt;
    const auto days = days_from_civil(year, month, day);
    const auto secs = days * 86400LL +
                      static_cast<std::int64_t>(number(text, 11)) * 3600 +
                      static_cast<std::int64_t>(number(text, 14)) * 60 +
                      number(text, 17);
    return secs * 1'000'000LL;
}

std::vector<TraceInterval> compute_trace_intervals(const std::vector<std::int64_t>& timestamps_us,
                                                   std::int64_t point_width_us) {
    std::vector<TraceInterval> result;
    result.reserve(timestamps_us.size());
    for (std::size_t i = 0; i < timestamps_us.size(); ++i) {
        std::int64_t end;
        if (i + 1 < timestamps_us.size() && timestamps_us[i + 1] > timestamps_us[i]) {
            end = timestamps_us[i + 1];
        } else {
            // Duplicate start position (zero gap) or final row: point event.
            const auto point = point_width_us > 0 ? point_width_us : 1;
            const auto start = timestamps_us[i];
            end = start >= INT64_MAX - point ? INT64_MAX : start + point;
        }
        result.push_back({i, timestamps_us[i], end});
    }
    return result;
}

}  // namespace logmanager
