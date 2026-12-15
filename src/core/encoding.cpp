#include "core/encoding.h"

#include <cstdint>
#include <string>
#include <vector>

#ifndef _WIN32
#include <cerrno>
#include <iconv.h>
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifndef _WIN32
bool iconv_to_utf8(std::string_view bytes, const char* source_encoding, std::string& output) {
    iconv_t converter = iconv_open("UTF-8", source_encoding);
    if (converter == reinterpret_cast<iconv_t>(-1)) return false;
    output.clear();
    output.resize(bytes.size() * 2 + 16);
    char* input = const_cast<char*>(bytes.data());
    std::size_t input_left = bytes.size();
    char* converted = output.data();
    std::size_t output_left = output.size();
    while (input_left != 0) {
        const auto result = iconv(converter, &input, &input_left, &converted, &output_left);
        if (result != static_cast<std::size_t>(-1)) continue;
        if (errno == E2BIG) {
            const auto used = output.size() - output_left;
            output.resize(output.size() * 2 + 16);
            converted = output.data() + used;
            output_left = output.size() - used;
            continue;
        }
        iconv_close(converter);
        output.clear();
        return false;
    }
    iconv_close(converter);
    output.resize(output.size() - output_left);
    return true;
}
#endif

namespace logmanager {
namespace {

bool valid_utf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        if (lead <= 0x7F) { ++i; continue; }
        std::size_t count = 0;
        std::uint32_t codepoint = 0;
        if (lead >= 0xC2 && lead <= 0xDF) { count = 2; codepoint = lead & 0x1F; }
        else if (lead >= 0xE0 && lead <= 0xEF) { count = 3; codepoint = lead & 0x0F; }
        else if (lead >= 0xF0 && lead <= 0xF4) { count = 4; codepoint = lead & 0x07; }
        else return false;
        if (i + count > text.size()) return false;
        for (std::size_t j = 1; j < count; ++j) {
            const auto byte = static_cast<unsigned char>(text[i + j]);
            if ((byte & 0xC0) != 0x80) return false;
            codepoint = (codepoint << 6) | (byte & 0x3F);
        }
        if ((count == 3 && codepoint < 0x800) || (count == 4 && codepoint < 0x10000) ||
            codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF)) return false;
        i += count;
    }
    return true;
}

bool looks_like_gbk(std::string_view bytes) {
    bool has_pair = false;
    for (std::size_t i = 0; i < bytes.size();) {
        const auto lead = static_cast<unsigned char>(bytes[i]);
        if (lead < 0x80) { ++i; continue; }
        if (lead >= 0x81 && lead <= 0xFE && i + 1 < bytes.size()) {
            const auto trail = static_cast<unsigned char>(bytes[i + 1]);
            if (trail >= 0x40 && trail <= 0xFE && trail != 0x7F) {
                has_pair = true;
                i += 2;
                continue;
            }
        }
        ++i;
    }
    return has_pair;
}

#ifdef _WIN32
bool codepage_to_utf8(std::string_view bytes, unsigned int codepage, std::string& output) {
    if (bytes.empty()) { output.clear(); return true; }
    const int wide_size = MultiByteToWideChar(codepage, MB_ERR_INVALID_CHARS, bytes.data(),
                                               static_cast<int>(bytes.size()), nullptr, 0);
    if (wide_size <= 0) return false;
    std::wstring wide(static_cast<std::size_t>(wide_size), L'\0');
    if (MultiByteToWideChar(codepage, MB_ERR_INVALID_CHARS, bytes.data(),
                            static_cast<int>(bytes.size()), wide.data(), wide_size) != wide_size) return false;
    const int utf8_size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), wide_size,
                                               nullptr, 0, nullptr, nullptr);
    if (utf8_size <= 0) return false;
    output.resize(static_cast<std::size_t>(utf8_size));
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), wide_size,
                               output.data(), utf8_size, nullptr, nullptr) == utf8_size;
}
#endif

}  // namespace

EncodingResult to_utf8(std::string_view raw_bytes, SourceEncoding source_hint) {
    EncodingResult result;
    result.detected = source_hint;
    std::string_view content = raw_bytes;
    if (source_hint == SourceEncoding::Auto) {
        if (content.size() >= 3 && static_cast<unsigned char>(content[0]) == 0xEF &&
            static_cast<unsigned char>(content[1]) == 0xBB && static_cast<unsigned char>(content[2]) == 0xBF) {
            result.detected = SourceEncoding::Utf8;
            content.remove_prefix(3);
        } else {
            const bool utf16le = content.size() >= 2 && static_cast<unsigned char>(content[0]) == 0xFF &&
                                 static_cast<unsigned char>(content[1]) == 0xFE;
            const bool utf16be = content.size() >= 2 && static_cast<unsigned char>(content[0]) == 0xFE &&
                                 static_cast<unsigned char>(content[1]) == 0xFF;
            if (utf16le || utf16be) {
                result.detected = utf16le ? SourceEncoding::Utf16LE : SourceEncoding::Utf16BE;
                content.remove_prefix(2);
            } else if (valid_utf8(content)) result.detected = SourceEncoding::Utf8;
            else if (looks_like_gbk(content)) result.detected = SourceEncoding::Gbk;
            else {
                result.detected = SourceEncoding::Utf8;
                result.mapped = false;
                result.error_message = "Input is not valid UTF-8 and has no detectable GBK byte pairs";
                result.utf8.assign(raw_bytes);
                return result;
            }
        }
    }

    if (result.detected == SourceEncoding::Utf8) {
        if (valid_utf8(content)) result.utf8.assign(content);
        else { result.mapped = false; result.error_message = "Invalid UTF-8 byte sequence"; result.utf8.assign(raw_bytes); }
        return result;
    }
    if (source_hint != SourceEncoding::Auto) {
        const bool has_matching_bom = content.size() >= 2 &&
            ((result.detected == SourceEncoding::Utf16LE && static_cast<unsigned char>(content[0]) == 0xFF &&
              static_cast<unsigned char>(content[1]) == 0xFE) ||
             (result.detected == SourceEncoding::Utf16BE && static_cast<unsigned char>(content[0]) == 0xFE &&
              static_cast<unsigned char>(content[1]) == 0xFF));
        if (has_matching_bom) content.remove_prefix(2);
    }

#ifdef _WIN32
    if (result.detected == SourceEncoding::Gbk) {
        if (codepage_to_utf8(content, 936, result.utf8)) return result;
    } else if (result.detected == SourceEncoding::Utf16LE || result.detected == SourceEncoding::Utf16BE) {
        if (content.size() % 2 == 0) {
            std::wstring wide;
            wide.reserve(content.size() / 2);
            for (std::size_t i = 0; i < content.size(); i += 2) {
                const auto a = static_cast<unsigned char>(content[i]);
                const auto b = static_cast<unsigned char>(content[i + 1]);
                const auto unit = result.detected == SourceEncoding::Utf16LE
                    ? static_cast<unsigned short>(a | (b << 8))
                    : static_cast<unsigned short>((a << 8) | b);
                wide.push_back(static_cast<wchar_t>(unit));
            }
            const int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
                                                    static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
            if (needed > 0) {
                result.utf8.resize(static_cast<std::size_t>(needed));
                if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), static_cast<int>(wide.size()),
                                        result.utf8.data(), needed, nullptr, nullptr) == needed) return result;
            }
        }
    }
#endif
#ifndef _WIN32
    if (result.detected == SourceEncoding::Gbk) {
        if (iconv_to_utf8(content, "GB18030", result.utf8)) return result;
    } else if (result.detected == SourceEncoding::Utf16LE || result.detected == SourceEncoding::Utf16BE) {
        const char* encoding = result.detected == SourceEncoding::Utf16LE ? "UTF-16LE" : "UTF-16BE";
        if (iconv_to_utf8(content, encoding, result.utf8)) return result;
    }
#endif
    result.mapped = false;
    result.error_message = "Unable to convert detected source encoding to UTF-8 on this platform or for these bytes";
    result.utf8.assign(raw_bytes);
    return result;
}

SourceEncoding detect_encoding(std::string_view prefix) {
    if (prefix.size() >= 3 && static_cast<unsigned char>(prefix[0]) == 0xEF &&
        static_cast<unsigned char>(prefix[1]) == 0xBB && static_cast<unsigned char>(prefix[2]) == 0xBF)
        return SourceEncoding::Utf8;
    if (prefix.size() >= 2 && static_cast<unsigned char>(prefix[0]) == 0xFF &&
        static_cast<unsigned char>(prefix[1]) == 0xFE) return SourceEncoding::Utf16LE;
    if (prefix.size() >= 2 && static_cast<unsigned char>(prefix[0]) == 0xFE &&
        static_cast<unsigned char>(prefix[1]) == 0xFF) return SourceEncoding::Utf16BE;
    if (valid_utf8(prefix)) return SourceEncoding::Utf8;
    std::size_t utf8_complete_size = prefix.size();
    while (utf8_complete_size > 0 &&
           (static_cast<unsigned char>(prefix[utf8_complete_size - 1]) & 0xC0) == 0x80)
        --utf8_complete_size;
    if (utf8_complete_size < prefix.size() && utf8_complete_size > 0) {
        const auto lead = static_cast<unsigned char>(prefix[utf8_complete_size - 1]);
        const std::size_t expected = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC2 ? 2 : 1;
        if (prefix.size() - (utf8_complete_size - 1) < expected &&
            valid_utf8(prefix.substr(0, utf8_complete_size - 1))) return SourceEncoding::Utf8;
    } else if (!prefix.empty()) {
        const auto lead = static_cast<unsigned char>(prefix.back());
        const std::size_t expected = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC2 ? 2 : 1;
        if (expected > 1 && valid_utf8(prefix.substr(0, prefix.size() - 1))) return SourceEncoding::Utf8;
    }
    if (looks_like_gbk(prefix)) return SourceEncoding::Gbk;
    return SourceEncoding::Utf8;
}

}  // namespace logmanager
