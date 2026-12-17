#include "parser/log_parser.h"

#include <array>
#include <cctype>
#include <map>
#include <regex>
#include <string_view>
#include <utility>

namespace logmanager {
namespace {

constexpr std::array<Level, 6> kLevels{
    Level::trace, Level::debug, Level::info, Level::warn, Level::error, Level::fatal};

bool valid_digits(const std::string& line, std::size_t start, std::size_t count) {
    for (std::size_t i = start; i < start + count; ++i) {
        if (line[i] < '0' || line[i] > '9') return false;
    }
    return true;
}

bool valid_timestamp(const std::string& line) {
    if (line.size() < 19 || !valid_digits(line, 0, 4) || line[4] != '-' ||
        !valid_digits(line, 5, 2) || line[7] != '-' || !valid_digits(line, 8, 2) ||
        line[10] != ' ' || !valid_digits(line, 11, 2) || line[13] != ':' ||
        !valid_digits(line, 14, 2) || line[16] != ':' || !valid_digits(line, 17, 2)) return false;
    const auto number = [&line](std::size_t start) {
        return ((line[start] - '0') * 10) + (line[start + 1] - '0');
    };
    return number(5) >= 1 && number(5) <= 12 && number(8) >= 1 && number(8) <= 31 &&
           number(11) <= 23 && number(14) <= 59 && number(17) <= 59;
}

std::optional<Level> parse_level(std::string value) {
    for (auto& ch : value) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (value == "warning") value = "warn";
    if (value == "critical") value = "fatal";
    for (const auto candidate : kLevels) {
        std::string candidate_name = level_name(candidate);
        for (auto& ch : candidate_name)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (candidate_name == value) return candidate;
    }
    return std::nullopt;
}

void skip_space(const std::string& text, std::size_t& pos) {
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])) != 0) ++pos;
}

bool append_codepoint(std::string& out, unsigned int cp) {
    if (cp >= 0xD800 && cp <= 0xDFFF) return false;
    if (cp <= 0x7F) out.push_back(static_cast<char>(cp));
    else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else return false;
    return true;
}

bool parse_json_string(const std::string& text, std::size_t& pos, std::string& out) {
    if (pos >= text.size()) return false;
    if (text[pos++] != '"') return false;
    out.clear();
    while (pos < text.size()) {
        const char ch = text[pos++];
        if (ch == '"') return true;
        if (static_cast<unsigned char>(ch) < 0x20) return false;
        if (ch != '\\') { out.push_back(ch); continue; }
        if (pos >= text.size()) return false;
        const char escaped = text[pos++];
        switch (escaped) {
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        case '/': out.push_back('/'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
            if (pos + 4 > text.size()) return false;
            unsigned int cp = 0;
            for (int i = 0; i < 4; ++i) {
                const char digit = text[pos++];
                cp <<= 4;
                if (digit >= '0' && digit <= '9') cp |= static_cast<unsigned int>(digit - '0');
                else if (digit >= 'a' && digit <= 'f') cp |= static_cast<unsigned int>(digit - 'a' + 10);
                else if (digit >= 'A' && digit <= 'F') cp |= static_cast<unsigned int>(digit - 'A' + 10);
                else return false;
            }
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                if (pos + 6 > text.size() || text[pos] != '\\' || text[pos + 1] != 'u') return false;
                pos += 2;
                unsigned int low = 0;
                for (int i = 0; i < 4; ++i) {
                    const char digit = text[pos++];
                    low <<= 4;
                    if (digit >= '0' && digit <= '9') low |= static_cast<unsigned int>(digit - '0');
                    else if (digit >= 'a' && digit <= 'f') low |= static_cast<unsigned int>(digit - 'a' + 10);
                    else if (digit >= 'A' && digit <= 'F') low |= static_cast<unsigned int>(digit - 'A' + 10);
                    else return false;
                }
                if (low < 0xDC00 || low > 0xDFFF) return false;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) return false;
            if (!append_codepoint(out, cp)) return false;
            break;
        }
        default: return false;
        }
    }
    return false;
}

bool parse_json_object(const std::string& text, std::map<std::string, std::string>& fields) {
    std::size_t pos = 0;
    skip_space(text, pos);
    if (pos >= text.size()) return false;
    if (text[pos++] != '{') return false;
    skip_space(text, pos);
    while (pos < text.size() && text[pos] != '}') {
        std::string key;
        std::string value;
        if (!parse_json_string(text, pos, key)) return false;
        skip_space(text, pos);
        if (pos >= text.size()) return false;
        if (text[pos++] != ':') return false;
        skip_space(text, pos);
        if (!parse_json_string(text, pos, value) || !fields.emplace(key, value).second) return false;
        skip_space(text, pos);
        if (pos < text.size() && text[pos] == ',') { ++pos; skip_space(text, pos); continue; }
        break;
    }
    if (pos >= text.size()) return false;
    if (text[pos++] != '}') return false;
    skip_space(text, pos);
    return pos == text.size();
}

std::optional<std::vector<std::string>> parse_csv_row(const std::string& line) {
    std::vector<std::string> fields;
    std::string field;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (quoted) {
            if (ch == '"' && i + 1 < line.size() && line[i + 1] == '"') { field.push_back('"'); ++i; }
            else if (ch == '"') quoted = false;
            else field.push_back(ch);
        } else if (ch == ',' ) {
            fields.push_back(std::move(field)); field.clear();
        } else if (ch == '"' && field.empty()) quoted = true;
        else if (ch == '"') return std::nullopt;
        else field.push_back(ch);
    }
    if (quoted) return std::nullopt;
    fields.push_back(std::move(field));
    return fields;
}

// GIN access-log line: [GIN] 2026-12-17 - 14:52:20 | 200 |  8.88ms |  127.0.0.1 | POST "/api/embed"
// The GIN timestamp is "YYYY-MM-DD - HH:MM:SS" (a literal " - " between date and
// time, 21 characters wide); some configurations use '/' date separators. The
// status class maps to a level (2xx/3xx INFO, 4xx WARN, 5xx ERROR); status,
// duration, client and request are kept in the message so nothing is lost.
std::optional<LogRecord> parse_gin_line(const std::string& line) {
    static constexpr char kPrefix[] = "[GIN] ";
    if (line.rfind(kPrefix, 0) != 0) return std::nullopt;
    const auto pos = sizeof(kPrefix) - 1;
    if (pos + 21 > line.size()) return std::nullopt;
    const auto two = [&line](std::size_t at) {
        return line[at] >= '0' && line[at] <= '9' && line[at + 1] >= '0' && line[at + 1] <= '9';
    };
    const auto number = [&line](std::size_t at) {
        return (line[at] - '0') * 10 + (line[at + 1] - '0');
    };
    const auto sep = [&line](std::size_t at) { return line[at] == '-' || line[at] == '/'; };
    if (!two(pos) || !sep(pos + 4) || !two(pos + 5) || !sep(pos + 7) || !two(pos + 8) ||
        line[pos + 10] != ' ' || line[pos + 11] != '-' || line[pos + 12] != ' ' ||
        !two(pos + 13) || line[pos + 15] != ':' || !two(pos + 16) || line[pos + 18] != ':' ||
        !two(pos + 19) ||
        number(pos + 5) < 1 || number(pos + 5) > 12 || number(pos + 8) < 1 || number(pos + 8) > 31 ||
        number(pos + 13) > 23 || number(pos + 16) > 59 || number(pos + 19) > 59)
        return std::nullopt;
    std::string timestamp = line.substr(pos, 10);
    timestamp[4] = '-';
    timestamp[7] = '-';
    timestamp += ' ';
    timestamp += line.substr(pos + 13, 8);
    const auto pipe = line.find('|', pos + 21);
    if (pipe == std::string::npos || pipe + 5 > line.size() || line[pipe + 1] != ' ' ||
        line[pipe + 2] < '1' || line[pipe + 2] > '5' ||
        line[pipe + 3] < '0' || line[pipe + 3] > '9' ||
        line[pipe + 4] < '0' || line[pipe + 4] > '9' ||
        line[pipe + 5] != ' ')
        return std::nullopt;
    const int status = (line[pipe + 2] - '0') * 100 + (line[pipe + 3] - '0') * 10 + (line[pipe + 4] - '0');
    const Level level = status >= 500 ? Level::error : status >= 400 ? Level::warn : Level::info;
    return LogRecord{timestamp, level, "GIN", line.substr(pipe + 2), line};
}

std::optional<LogRecord> make_record(const std::string& timestamp, const std::string& level_text,
                                     const std::string& module, const std::string& message,
                                     const std::string& raw) {
    const auto level = parse_level(level_text);
    if (!level || !valid_timestamp(timestamp) || module.empty()) return std::nullopt;
    return LogRecord{timestamp, *level, module, message, raw};
}

struct CompiledRegex {
    std::regex expression;
    std::map<std::string, std::size_t> capture_indices;
};

std::optional<CompiledRegex> compile_regex_format(const RegexFormat& format,
                                                   std::string& error) {
    if (format.regex_pattern.empty()) {
        error = "Regex pattern is empty";
        return std::nullopt;
    }
    std::string translated;
    translated.reserve(format.regex_pattern.size());
    std::map<std::string, std::size_t> captures;
    std::size_t group_index = 0;
    bool escaped = false;
    bool in_character_class = false;
    for (std::size_t i = 0; i < format.regex_pattern.size(); ++i) {
        const char ch = format.regex_pattern[i];
        if (escaped) { translated.push_back(ch); escaped = false; continue; }
        if (ch == '\\') { translated.push_back(ch); escaped = true; continue; }
        if (ch == '[') in_character_class = true;
        else if (ch == ']') in_character_class = false;
        if (!in_character_class && ch == '(') {
            if (format.regex_pattern.compare(i, 4, "(?P<") == 0) {
                const auto name_end = format.regex_pattern.find('>', i + 4);
                if (name_end == std::string::npos || name_end == i + 4) {
                    error = "Malformed named capture group; expected (?P<name>...)";
                    return std::nullopt;
                }
                const auto name = format.regex_pattern.substr(i + 4, name_end - i - 4);
                if (!captures.emplace(name, ++group_index).second) {
                    error = "Duplicate named capture group: " + name;
                    return std::nullopt;
                }
                translated.push_back('(');
                i = name_end;
                continue;
            }
            if (i + 1 >= format.regex_pattern.size() || format.regex_pattern[i + 1] != '?') {
                ++group_index;
            }
        }
        translated.push_back(ch);
    }
    try {
        std::regex expression(translated, std::regex::ECMAScript);
        for (const auto& entry : format.mapping) {
            if (captures.find(entry.first) == captures.end()) {
                error = "Mapping refers to missing capture group: " + entry.first;
                return std::nullopt;
            }
            if (entry.second != "timestamp" && entry.second != "level" &&
                entry.second != "module" && entry.second != "message") {
                error = "Unsupported mapped field: " + entry.second;
                return std::nullopt;
            }
        }
        bool has_timestamp = false;
        bool has_message = false;
        for (const auto& entry : format.mapping) {
            has_timestamp = has_timestamp || entry.second == "timestamp";
            has_message = has_message || entry.second == "message";
        }
        if (!has_timestamp || !has_message) {
            error = "Regex mapping must include timestamp and message capture groups";
            return std::nullopt;
        }
        return CompiledRegex{std::move(expression), std::move(captures)};
    } catch (const std::regex_error& exception) {
        error = std::string("Invalid regex pattern: ") + exception.what();
        return std::nullopt;
    }
}

}  // namespace

std::optional<LogRecord> LogParser::parse_line(const std::string& line, ParseFormat format) {
    if (format == ParseFormat::Json) {
        std::map<std::string, std::string> fields;
        if (!parse_json_object(line, fields)) return std::nullopt;
        for (const auto* key : {"timestamp", "level", "module", "message"}) {
            if (fields.find(key) == fields.end()) return std::nullopt;
        }
        return make_record(fields["timestamp"], fields["level"], fields["module"], fields["message"], line);
    }
    if (format == ParseFormat::Csv) {
        const auto fields = parse_csv_row(line);
        if (!fields || fields->size() != 4) return std::nullopt;
        return make_record((*fields)[0], (*fields)[1], (*fields)[2], (*fields)[3], line);
    }

    if (const auto gin = parse_gin_line(line)) return gin;
    if (!valid_timestamp(line) || line.size() < 25 || line[19] != ' ' || line[20] != '[') return std::nullopt;
    const auto level_end = line.find(']', 21);
    if (level_end == std::string::npos || level_end + 2 >= line.size() ||
        line[level_end + 1] != ' ' || line[level_end + 2] != '[') return std::nullopt;
    const auto level = parse_level(line.substr(21, level_end - 21));
    const auto module_start = level_end + 3;
    const auto module_end = line.find(']', module_start);
    if (!level || module_end == std::string::npos || module_end == module_start ||
        module_end + 2 >= line.size() || line[module_end + 1] != ' ') return std::nullopt;
    return LogRecord{line.substr(0, 19), *level, line.substr(module_start, module_end - module_start),
                     line.substr(module_end + 2), line};
}

ParseResult LogParser::parse_stream(std::istream& input, ParseFormat format) {
    ParseResult result;
    std::string line;
    bool first_line = true;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (format == ParseFormat::Csv && first_line) {
            first_line = false;
            const auto header = parse_csv_row(line);
            if (!header || *header != std::vector<std::string>{"timestamp", "level", "module", "message"})
                ++result.error_count;
            continue;
        }
        first_line = false;
        auto record = parse_line(line, format);
        if (record) result.records.push_back(std::move(*record));
        else ++result.error_count;
    }
    return result;
}

std::optional<std::string> LogParser::validate_regex_format(const RegexFormat& format) {
    std::string error;
    if (compile_regex_format(format, error)) return std::nullopt;
    return error;
}

std::optional<LogRecord> LogParser::parse_line(const std::string& line,
                                               const RegexFormat& format) {
    std::string error;
    const auto compiled = compile_regex_format(format, error);
    if (!compiled) return std::nullopt;
    std::smatch matches;
    if (!std::regex_match(line, matches, compiled->expression)) return std::nullopt;

    std::string timestamp;
    std::string level_text = "INFO";
    std::string module = "-";
    std::string message;
    for (const auto& mapping : format.mapping) {
        const auto value = matches[compiled->capture_indices.at(mapping.first)].str();
        if (mapping.second == "timestamp") timestamp = value;
        else if (mapping.second == "level") level_text = value;
        else if (mapping.second == "module") module = value;
        else if (mapping.second == "message") message = value;
        else if (mapping.first == "trace_id" || mapping.second == "trace_id") {}
    }
    // Custom format levels outside our standard enum (for example ERR) fall back to INFO.
    if (!parse_level(level_text)) level_text = "INFO";
    auto record = make_record(timestamp, level_text, module, message, line);
    if (record) {
        const auto found = format.mapping.find("trace_id");
        if (found != format.mapping.end()) record->trace_id = matches[compiled->capture_indices.at(found->first)].str();
    }
    return record;
}

ParseResult LogParser::parse_stream(std::istream& input, const RegexFormat& format) {
    ParseResult result;
    std::string error;
    if (!compile_regex_format(format, error)) {
        result.error_message = error;
        return result;
    }
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto record = parse_line(line, format);
        if (record) result.records.push_back(std::move(*record));
        else ++result.error_count;
    }
    return result;
}

}  // namespace logmanager
