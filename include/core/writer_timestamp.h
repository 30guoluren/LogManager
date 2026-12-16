#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace logmanager {
inline std::optional<std::uint64_t> writer_timestamp_us(const std::string& message) {
    constexpr char marker[] = "[__write_us=";
    const auto begin = message.find(marker);
    if (begin == std::string::npos) return std::nullopt;
    const auto value_begin = begin + sizeof(marker) - 1;
    const auto value_end = message.find(']', value_begin);
    if (value_end == std::string::npos || value_end == value_begin) return std::nullopt;
    try {
        std::size_t parsed = 0;
        const auto value = std::stoull(message.substr(value_begin, value_end - value_begin), &parsed);
        return parsed == value_end - value_begin ? std::optional<std::uint64_t>(value) : std::nullopt;
    } catch (...) { return std::nullopt; }
}
}
