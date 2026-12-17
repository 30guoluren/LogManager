#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace logmanager {

namespace {
// MinGW's std::filesystem decodes char paths as UTF-8, and building a path from
// GBK bytes therefore leaves it in an invalid state: every later .string(),
// last_write_time, or directory iterator throws filesystem_error ("Cannot
// convert character sequence: Illegal byte sequence"). Fix the whole problem at
// the byte->path boundary and never call the throwing conversions again.
#ifdef _WIN32
bool is_valid_utf8(const std::string_view bytes) {
    for (std::size_t i = 0; i < bytes.size();) {
        const auto lead = static_cast<unsigned char>(bytes[i]);
        if (lead < 0x80) { ++i; continue; }
        std::size_t need = 0;
        if (lead >= 0xC2 && lead <= 0xDF) need = 2;
        else if (lead >= 0xE0 && lead <= 0xEF) need = 3;
        else if (lead >= 0xF0 && lead <= 0xF4) need = 4;
        else return false;
        if (i + need > bytes.size()) return false;
        for (std::size_t k = 1; k < need; ++k)
            if ((static_cast<unsigned char>(bytes[i + k]) & 0xC0) != 0x80) return false;
        i += need;
    }
    return true;
}
#ifdef _WIN32
std::wstring ansi_to_wide(const char* bytes, std::size_t size) {
    const auto wide_len = ::MultiByteToWideChar(CP_ACP, 0, bytes, static_cast<int>(size),
                                                 nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(wide_len), L'\0');
    if (wide_len > 0)
        ::MultiByteToWideChar(CP_ACP, 0, bytes, static_cast<int>(size), wide.data(), wide_len);
    return wide;
}
#endif  // _WIN32
}  // namespace

// Bytes coming from the OS (QFile::encodeName, GetCommandLineW-free Win32 APIs)
// are in the active ANSI code page (GBK on a Chinese Windows). Build the path
// from its wide form so std::filesystem and Win32 both accept it. No-throw.
inline std::filesystem::path native_path(const std::string& native_bytes) {
#ifdef _WIN32
    return std::filesystem::path(ansi_to_wide(native_bytes.data(), native_bytes.size()));
#else
    return std::filesystem::path(native_bytes);
#endif
}

// Command-line arguments: Git bash and PowerShell pass UTF-8, a classic cmd
// session passes the ANSI/GBK bytes. Accept both: valid UTF-8 is read as UTF-8,
// otherwise fall back to the ANSI code page. No-throw.
inline std::filesystem::path argv_path(const char* text) {
    const std::string_view bytes(text);
#ifdef _WIN32
    if (is_valid_utf8(bytes)) return std::filesystem::path(std::string(bytes));
    return std::filesystem::path(ansi_to_wide(text, bytes.size()));
#else
    return std::filesystem::path(std::string(bytes));
#endif
}

// Reverse of native_path(): a filesystem path back to the OS native/ANSI bytes
// (what QFile::encodeName / Win32 wide APIs expect). No-throw: an undecodable
// path simply yields an empty string, so the monitor worker never terminates
// on a hostile path.
inline std::string to_native_bytes(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto& wide = path.wstring();
    if (wide.empty()) return {};
    const auto len = ::WideCharToMultiByte(CP_ACP, 0, wide.data(),
                                           static_cast<int>(wide.size()),
                                           nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(len), '\0');
    if (len > 0)
        ::WideCharToMultiByte(CP_ACP, 0, wide.data(), static_cast<int>(wide.size()),
                              out.data(), len, nullptr, nullptr);
    return out;
#else
    return path.string();
#endif
}

}  // namespace logmanager
