#ifndef LOGMANAGER_PARSER_LOG_FORMAT_H
#define LOGMANAGER_PARSER_LOG_FORMAT_H

#include <map>
#include <algorithm>
#include <cctype>
#include <string>

namespace logmanager {

enum class ParseFormat {
    Text,
    Json,
    Csv
};

struct RegexFormat {
    std::string regex_pattern;
    // Maps named capture groups to timestamp, level, module, or message.
    std::map<std::string, std::string> mapping;
};

inline ParseFormat detect_format(const std::string& path) {
    const auto dot = path.find_last_of('.');
    if (dot == std::string::npos) return ParseFormat::Text;
    std::string extension = path.substr(dot);
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (extension == ".json") return ParseFormat::Json;
    if (extension == ".csv") return ParseFormat::Csv;
    return ParseFormat::Text;
}

}  // namespace logmanager

#endif  // LOGMANAGER_PARSER_LOG_FORMAT_H
