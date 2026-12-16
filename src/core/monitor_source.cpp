#include "core/monitor_source.h"

#include <algorithm>
#include <regex>
#include <system_error>

namespace logmanager {
namespace {

bool regex_meta(char ch) {
    switch (ch) {
    case '.': case '^': case '$': case '|': case '(': case ')': case '{': case '}':
    case '+': case '\\':
        return true;
    default:
        return false;
    }
}

std::string glob_to_regex(const std::string& glob) {
    std::string expression = "^";
    for (std::size_t i = 0; i < glob.size(); ++i) {
        const char ch = glob[i];
        if (ch == '*') {
            expression += ".*";
        } else if (ch == '?') {
            expression += '.';
        } else if (ch == '[') {
            const auto close = glob.find(']', i + 1);
            if (close == std::string::npos || close == i + 1) {
                expression += "\\[";
                continue;
            }
            expression += '[';
            std::size_t member = i + 1;
            if (glob[member] == '!' || glob[member] == '^') {
                expression += '^';
                ++member;
            }
            if (member < close && glob[member] == ']') {
                expression += "\\]";
                ++member;
            }
            for (; member < close; ++member) {
                const char item = glob[member];
                if (item == '\\' || item == ']' || item == '^') expression += '\\';
                expression += item;
            }
            expression += ']';
            i = close;
        } else {
            if (regex_meta(ch)) expression += '\\';
            expression += ch;
        }
    }
    expression += '$';
    return expression;
}

bool matches_filename(const std::regex& pattern, const std::filesystem::path& path) {
    return std::regex_match(path.filename().string(), pattern);
}

}  // namespace

std::vector<std::filesystem::path> enumerate(const MonitorSource& source) {
    std::vector<std::filesystem::path> result;
    std::error_code error;
    if (!std::filesystem::is_directory(source.directory, error) || error) return result;

    std::regex pattern;
    try {
#ifdef _WIN32
        pattern = std::regex(glob_to_regex(source.glob), std::regex::ECMAScript | std::regex::icase);
#else
        pattern = std::regex(glob_to_regex(source.glob), std::regex::ECMAScript);
#endif
    } catch (const std::regex_error&) {
        return result;
    }

    const auto add_if_match = [&](const std::filesystem::directory_entry& entry) {
        std::error_code type_error;
        if (!entry.is_regular_file(type_error) || type_error) return;
        if (source.glob.empty() || matches_filename(pattern, entry.path()))
            result.push_back(entry.path());
    };

    if (source.recursive) {
        std::filesystem::recursive_directory_iterator current(
            source.directory, std::filesystem::directory_options::skip_permission_denied, error);
        const std::filesystem::recursive_directory_iterator end;
        while (!error && current != end) {
            add_if_match(*current);
            current.increment(error);
            if (error) error.clear();
        }
    } else {
        std::filesystem::directory_iterator current(
            source.directory, std::filesystem::directory_options::skip_permission_denied, error);
        const std::filesystem::directory_iterator end;
        while (!error && current != end) {
            add_if_match(*current);
            current.increment(error);
            if (error) error.clear();
        }
    }

    std::sort(result.begin(), result.end());
    return result;
}

}  // namespace logmanager
