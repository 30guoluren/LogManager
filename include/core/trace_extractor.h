#pragma once
#include "core/log_record.h"
#include "parser/log_format.h"
#include <algorithm>
#include <cctype>
#include <optional>
#include <vector>

namespace logmanager {
inline std::string extract_trace_id(const std::string& message) {
    std::string lower = message;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const std::string key : {"trace_id=", "traceid:", "trace_id:"}) {
        const auto at = lower.find(key);
        if (at == std::string::npos) continue;
        auto begin = at + key.size();
        while (begin < message.size() && (message[begin] == ' ' || message[begin] == '\t')) ++begin;
        auto end = begin;
        while (end < message.size()) {
            const auto c = static_cast<unsigned char>(message[end]);
            if (!std::isalnum(c) && c != '.' && c != '_' && c != '-') break;
            ++end;
        }
        if (end > begin) return message.substr(begin, end - begin);
    }
    return {};
}
inline void extract_trace_ids(std::vector<LogRecord>& records, const std::optional<RegexFormat>& regex = std::nullopt) {
    const bool capture = regex && regex->mapping.find("trace_id") != regex->mapping.end();
    for (auto& record : records) {
        if (!capture || record.trace_id.empty()) record.trace_id = extract_trace_id(record.message);
    }
}
}
