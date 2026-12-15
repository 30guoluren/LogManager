#include "parser/log_filter.h"

#include <algorithm>
#include <cctype>

namespace logmanager {
namespace {

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

}  // namespace

std::vector<LogRecord> LogFilter::filter(const std::vector<LogRecord>& records,
                                         const std::set<Level>& levels,
                                         const std::string& keyword,
                                         const std::string& module) {
    const auto normalized_keyword = lowercase(keyword);
    std::vector<LogRecord> filtered;
    for (const auto& record : records) {
        if (!levels.empty() && levels.find(record.level) == levels.end()) {
            continue;
        }
        if (!module.empty() && record.module != module) {
            continue;
        }
        if (!normalized_keyword.empty() &&
            lowercase(record.module).find(normalized_keyword) == std::string::npos &&
            lowercase(record.message).find(normalized_keyword) == std::string::npos) {
            continue;
        }
        filtered.push_back(record);
    }
    return filtered;
}

}  // namespace logmanager
