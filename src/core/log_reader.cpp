#include "core/log_reader.h"
#include "core/trace_extractor.h"
#include "core/encoding.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

namespace logmanager {
namespace {

constexpr std::size_t kReadChunkSize = 4U * 1024U * 1024U;
constexpr std::size_t kEncodingProbeSize = 4U * 1024U;

std::size_t complete_prefix_size(std::string_view bytes, SourceEncoding encoding, bool final) {
    if (final || bytes.empty()) return bytes.size();
    if (encoding == SourceEncoding::Utf8) {
        std::size_t start = bytes.size();
        while (start > 0 && (static_cast<unsigned char>(bytes[start - 1]) & 0xC0) == 0x80) --start;
        if (start == bytes.size()) {
            const auto lead = static_cast<unsigned char>(bytes.back());
            if (lead >= 0xC2) {
                const std::size_t expected = lead <= 0xDF ? 2 : lead <= 0xEF ? 3 : lead <= 0xF4 ? 4 : 1;
                if (expected > 1) return bytes.size() - 1;
            }
            return bytes.size();
        }
        const auto lead = static_cast<unsigned char>(bytes[start - 1]);
        const std::size_t expected = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC2 ? 2 : 1;
        const auto available = bytes.size() - (start - 1);
        return available < expected ? start - 1 : bytes.size();
    }
    if (encoding == SourceEncoding::Gbk) {
        const auto last = static_cast<unsigned char>(bytes.back());
        if (last >= 0x81 && last <= 0xFE) return bytes.size() - 1;
        return bytes.size();
    }
    if (encoding == SourceEncoding::Utf16LE || encoding == SourceEncoding::Utf16BE) {
        std::size_t safe = bytes.size() - bytes.size() % 2;
        if (safe >= 2) {
            const auto first = static_cast<unsigned char>(bytes[safe - 2]);
            const auto second = static_cast<unsigned char>(bytes[safe - 1]);
            const auto unit = encoding == SourceEncoding::Utf16LE
                ? static_cast<unsigned short>(first | (second << 8))
                : static_cast<unsigned short>((first << 8) | second);
            if (unit >= 0xD800 && unit <= 0xDBFF) safe -= 2;
        }
        return safe;
    }
    return bytes.size();
}

void parse_complete_lines(std::string& pending, ParseFormat format, bool& first_csv_line,
                          ParseResult& result, const std::string& source_path) {
    std::size_t start = 0;
    while (true) {
        const auto newline = pending.find('\n', start);
        if (newline == std::string::npos) break;
        std::string line = pending.substr(start, newline - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (format == ParseFormat::Csv && first_csv_line) {
            first_csv_line = false;
            if (line != "timestamp,level,module,message") ++result.error_count;
        } else {
            auto record = LogParser::parse_line(line, format);
            if (record) {
                record->source_file = source_path;
                result.records.push_back(std::move(*record));
            } else {
                ++result.error_count;
            }
        }
        start = newline + 1;
    }
    if (start != 0) pending.erase(0, start);
}

}  // namespace

LoadResult LogReader::load_file(const std::string& path, ParseFormat format) {
    LoadResult result;
    std::ifstream input(path, std::ios::in | std::ios::binary);
    if (!input.is_open()) {
        result.error_message = "Unable to open log file: " + path;
        return result;
    }

    std::array<char, kEncodingProbeSize> probe{};
    input.read(probe.data(), static_cast<std::streamsize>(probe.size()));
    const auto probe_size = static_cast<std::size_t>(input.gcount());
    if (input.bad()) {
        result.error_message = "Error while reading log file: " + path;
        return result;
    }
    const std::string_view prefix(probe.data(), probe_size);
    const auto encoding = detect_encoding(prefix);
    if ((encoding == SourceEncoding::Utf8 || encoding == SourceEncoding::Gbk) &&
        prefix.find('\0') != std::string_view::npos) {
        result.error_message = "Binary input contains NUL bytes: " + path;
        return result;
    }
    std::string undecoded;
    std::string decoded_pending;
    std::size_t offset = 0;
    if (encoding == SourceEncoding::Utf8 && prefix.size() >= 3 &&
        static_cast<unsigned char>(prefix[0]) == 0xEF && static_cast<unsigned char>(prefix[1]) == 0xBB &&
        static_cast<unsigned char>(prefix[2]) == 0xBF) offset = 3;
    else if (encoding == SourceEncoding::Utf16LE && prefix.size() >= 2) offset = 2;
    else if (encoding == SourceEncoding::Utf16BE && prefix.size() >= 2) offset = 2;

    bool first_csv_line = true;
    const auto decode_and_parse = [&](std::string_view bytes, bool final, std::string& carry,
                                      std::string& text_pending, ParseResult& parsed) -> bool {
        if (!bytes.empty()) carry.append(bytes.data(), bytes.size());
        const auto safe_size = complete_prefix_size(carry, encoding, final);
        if (safe_size == 0 && !final) return true;
        const auto converted = to_utf8(std::string_view(carry.data(), safe_size), encoding);
        if (!converted.mapped) {
            result.error_message = converted.error_message;
            return false;
        }
        text_pending += converted.utf8;
        parse_complete_lines(text_pending, format, first_csv_line, parsed, path);
        carry.erase(0, safe_size);
        if (final && !carry.empty()) {
            result.error_message = "Incomplete character sequence at end of file: " + path;
            return false;
        }
        return true;
    };

    std::string raw_chunk(prefix.substr(offset));
    std::vector<char> buffer(kReadChunkSize);
    while (true) {
        if ((encoding == SourceEncoding::Utf8 || encoding == SourceEncoding::Gbk) &&
            raw_chunk.find('\0') != std::string::npos) {
            result.error_message = "Binary input contains NUL bytes: " + path;
            return result;
        }
        if (!decode_and_parse(raw_chunk, false, undecoded, decoded_pending, result.parse_result)) return result;
        raw_chunk.clear();
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = static_cast<std::size_t>(input.gcount());
        if (count != 0) raw_chunk.assign(buffer.data(), count);
        if (input.bad()) {
            result.error_message = "Error while reading log file: " + path;
            return result;
        }
        if (count == 0) break;
    }
    if (!decode_and_parse(raw_chunk, true, undecoded, decoded_pending, result.parse_result)) return result;
    if (!decoded_pending.empty()) {
        std::string line = std::move(decoded_pending);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (format == ParseFormat::Csv && first_csv_line) {
            if (line != "timestamp,level,module,message") ++result.parse_result.error_count;
        } else {
            auto record = LogParser::parse_line(line, format);
            if (record) {
                record->source_file = path;
                result.parse_result.records.push_back(std::move(*record));
            } else {
                ++result.parse_result.error_count;
            }
        }
    }
    result.ok = true;
    extract_trace_ids(result.parse_result.records);
    return result;
}

LoadResult LogReader::load_files(const std::vector<std::string>& paths, ParseFormat format) {
    LoadResult combined;
    std::size_t successful_files = 0;
    for (const auto& path : paths) {
        auto loaded = load_file(path, format);
        if (!loaded.ok) {
            combined.errors.push_back(path + ": " + loaded.error_message);
            ++combined.parse_result.error_count;
            continue;
        }
        ++successful_files;
        combined.parse_result.error_count += loaded.parse_result.error_count;
        if (loaded.parse_result.error_count > 0) {
            combined.errors.push_back(path + ": " + std::to_string(loaded.parse_result.error_count) +
                                      " line(s) failed to parse");
        }
        combined.parse_result.records.insert(
            combined.parse_result.records.end(),
            std::make_move_iterator(loaded.parse_result.records.begin()),
            std::make_move_iterator(loaded.parse_result.records.end()));
    }
    combined.ok = successful_files > 0;
    combined.partial_success = combined.ok && !combined.errors.empty();
    if (!combined.ok && !combined.errors.empty()) combined.error_message = combined.errors.front();
    return combined;
}

}  // namespace logmanager
