#include "analysis/message_template.h"

#include <algorithm>
#include <cctype>
#include <regex>
#include <string>
#include <utility>
#include <vector>

namespace logmanager {
namespace {

bool is_access_request(const std::string& value) {
    static const std::regex request(R"(^\s*(GET|POST|PUT|DELETE|PATCH|HEAD|OPTIONS|TRACE|CONNECT)\s+.*\s+HTTP/[0-9]+\.[0-9]+\s*$)",
                                   std::regex::icase);
    return std::regex_match(value, request);
}

bool valid_ipv4(const std::string& text) {
    unsigned parts = 0;
    std::size_t start = 0;
    while (start <= text.size()) {
        const auto end = text.find('.', start);
        const auto token_end = end == std::string::npos ? text.size() : end;
        if (token_end == start) return false;
        unsigned value = 0;
        for (std::size_t i = start; i < token_end; ++i) {
            if (!std::isdigit(static_cast<unsigned char>(text[i]))) return false;
            value = value * 10 + static_cast<unsigned>(text[i] - '0');
            if (value > 255) return false;
        }
        ++parts;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return parts == 4;
}

std::string replace_ipv4(const std::string& input) {
    static const std::regex address(R"((^|[^0-9A-Za-z.])([0-9]{1,3}(?:\.[0-9]{1,3}){3})(?::([0-9]+))?(?=$|[^0-9A-Za-z.]))");
    std::string output;
    std::sregex_iterator it(input.begin(), input.end(), address), end;
    std::size_t copied = 0;
    for (; it != end; ++it) {
        const auto& match = *it;
        output.append(input, copied, static_cast<std::size_t>(match.position()) - copied);
        output += match[1].str();
        if (valid_ipv4(match[2].str())) {
            output += "0.0.0.0";
            if (match[3].matched) output += ":0";
        } else {
            output += match[2].str();
            if (match[3].matched) output += ":" + match[3].str();
        }
        copied = static_cast<std::size_t>(match.position() + match.length());
    }
    output.append(input, copied, std::string::npos);
    return output;
}

std::string replace_quoted(const std::string& input) {
    static const std::regex quoted(R"rx("([^"\r\n]*)"|'([^'\r\n]*)')rx");
    std::string output;
    std::sregex_iterator it(input.begin(), input.end(), quoted), end;
    std::size_t copied = 0;
    for (; it != end; ++it) {
        const auto& match = *it;
        output.append(input, copied, static_cast<std::size_t>(match.position()) - copied);
        const std::string token = match[1].matched ? match[1].str() : match[2].str();
        const char quote = input[static_cast<std::size_t>(match.position())];
        output += quote;
        if (quote == '"' && is_access_request(token)) output += token;
        else output += '*';
        output += quote;
        copied = static_cast<std::size_t>(match.position() + match.length());
    }
    output.append(input, copied, std::string::npos);
    return output;
}

std::string replace_hex_ids(const std::string& input) {
    // A long hexadecimal token containing A-F is treated as an identifier.
    // Digit-only values remain numeric tokens and are collapsed below.
    static const std::regex hex_id(R"(\b(?=[0-9A-Fa-f]{8,}\b)(?=[0-9A-Fa-f]*[A-Fa-f])[0-9A-Fa-f]+\b)");
    return std::regex_replace(input, hex_id, "*");
}

struct ProtectedStatuses {
    std::string text;
    std::vector<std::string> values;
};

std::string alpha_marker(unsigned value) {
    std::string code;
    do {
        code.push_back(static_cast<char>('A' + (value % 26)));
        value /= 26;
    } while (value != 0);
    std::reverse(code.begin(), code.end());
    return code;
}

std::size_t marker_index(const std::string& code) {
    std::size_t value = 0;
    for (const char letter : code) value = value * 26 + static_cast<std::size_t>(letter - 'A');
    return value;
}

ProtectedStatuses preserve_status_codes(const std::string& input) {
    ProtectedStatuses result;
    std::string output;
    output.reserve(input.size());
    static const std::regex status(R"(\b([1-5][0-9]{2})\b)");
    std::size_t line_start = 0;
    unsigned marker = 0;
    while (line_start <= input.size()) {
        auto line_end = input.find('\n', line_start);
        if (line_end == std::string::npos) line_end = input.size();
        const std::string line = input.substr(line_start, line_end - line_start);
        const bool http = line.find("HTTP/") != std::string::npos || line.find("http/") != std::string::npos;
        const auto first_pipe = line.find('|');
        const bool gin = first_pipe != std::string::npos &&
            std::regex_match(line.substr(0, first_pipe), std::regex(R"(^\s*[1-5][0-9]{2}\s*$)"));
        if (http || gin) {
            std::string protected_line;
            std::sregex_iterator it(line.begin(), line.end(), status), end;
            std::size_t copied = 0;
            for (; it != end; ++it) {
                const auto& match = *it;
                const auto pos = static_cast<std::size_t>(match.position());
                const auto after = pos + static_cast<std::size_t>(match.length());
                std::size_t token_end = after;
                while (token_end < line.size() && std::isspace(static_cast<unsigned char>(line[token_end]))) ++token_end;
                const bool trailing = token_end == line.size() ||
                    (token_end + 1 < line.size() && line[token_end] == '|' && line[token_end + 1] == ' ');
                const bool reason_suffix = http && token_end < line.size() &&
                    std::isupper(static_cast<unsigned char>(line[token_end]));
                if (gin || trailing || reason_suffix) {
                    protected_line.append(line, copied, pos - copied);
                    protected_line += "__CLUSTER_STATUS_" + alpha_marker(marker++) + "__";
                    result.values.push_back(match[1].str());
                    copied = after;
                }
            }
            if (copied != 0) {
                protected_line.append(line, copied, std::string::npos);
                output += protected_line;
            } else output += line;
        } else output += line;
        if (line_end == input.size()) break;
        output += '\n';
        line_start = line_end + 1;
    }
    result.text = std::move(output);
    return result;
}

}  // namespace

std::string normalize_message_template(std::string_view message) {
    std::string value(message);
    auto statuses = preserve_status_codes(value);
    value = std::move(statuses.text);
    value = replace_ipv4(value);
    value = replace_quoted(value);
    value = replace_hex_ids(value);
    static const std::regex digit_run(R"(([0-9])[0-9]+)");
    value = std::regex_replace(value, digit_run, "$1");
    static const std::regex status_marker(R"(__CLUSTER_STATUS_([A-Z]+)__)");
    std::string restored;
    std::sregex_iterator it(value.begin(), value.end(), status_marker), end;
    std::size_t copied = 0;
    for (; it != end; ++it) {
        const auto& match = *it;
        restored.append(value, copied, static_cast<std::size_t>(match.position()) - copied);
        const auto index = marker_index(match[1].str());
        restored += index < statuses.values.size() ? statuses.values[index] : std::string{};
        copied = static_cast<std::size_t>(match.position() + match.length());
    }
    restored.append(value, copied, std::string::npos);
    value = std::move(restored);
    return value;
}

}  // namespace logmanager
