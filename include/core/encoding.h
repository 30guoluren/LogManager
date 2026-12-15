#ifndef LOGMANAGER_CORE_ENCODING_H
#define LOGMANAGER_CORE_ENCODING_H

#include <string>
#include <string_view>

namespace logmanager {

enum class SourceEncoding { Auto, Utf8, Gbk, Utf16LE, Utf16BE };

struct EncodingResult {
    std::string utf8;
    SourceEncoding detected = SourceEncoding::Utf8;
    bool mapped = true;
    std::string error_message;
};

// Converts byte content to UTF-8. Windows uses CP 936 for GBK and Win32 wide
// character conversion for UTF-16. Other platforms deliberately return the
// original bytes with mapped=false for GBK/UTF-16 instead of silently losing
// data; a portable full GBK mapping would require an additional dependency.
EncodingResult to_utf8(std::string_view raw_bytes,
                       SourceEncoding source_hint = SourceEncoding::Auto);
SourceEncoding detect_encoding(std::string_view prefix);

}  // namespace logmanager

#endif  // LOGMANAGER_CORE_ENCODING_H
