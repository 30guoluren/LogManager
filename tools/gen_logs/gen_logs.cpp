#include <array>
#include <charconv>
#include <cstddef>
#include <iostream>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

std::string make_line(std::size_t index) {
    constexpr std::array<std::string_view, 6> levels{
        "TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"};
    constexpr std::array<std::string_view, 5> modules{
        "Network", "Parser", "Storage", "UI", "Auth"};

    const auto second = index % 60;
    const auto minute = (index / 60) % 60;
    std::string line = "2026-12-11 15:";
    if (minute < 10) line += '0';
    line += std::to_string(minute);
    line += ':';
    if (second < 10) line += '0';
    line += std::to_string(second);
    line += " [";
    line += levels[index % levels.size()];
    line += "] [";
    line += modules[index % modules.size()];
    line += "] Generated log record ";
    line += std::to_string(index);
    line += '\n';
    return line;
}

bool parse_size(std::string_view text, std::size_t& value) {
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && value > 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    const bool byte_target = argc == 3 && std::string_view(argv[1]) == "--bytes";
    if ((!byte_target && argc != 2) || (byte_target && argc != 3)) {
        std::cerr << "Usage: gen_logs <line_count> | gen_logs --bytes <minimum_file_size>\n";
        return 1;
    }

    std::size_t target = 0;
    const auto argument = byte_target ? std::string_view(argv[2]) : std::string_view(argv[1]);
    if (!parse_size(argument, target)) {
        std::cerr << "Invalid size or line count: " << argument << '\n';
        return 1;
    }

#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    constexpr std::size_t buffer_limit = 1U << 20;
    std::string buffer;
    buffer.reserve(buffer_limit + 128);
    std::size_t line_count = 0;
    std::size_t byte_count = 0;
    while (byte_target ? byte_count < target : line_count < target) {
        auto line = make_line(line_count);
        byte_count += line.size();
        ++line_count;
        buffer += line;
        if (buffer.size() >= buffer_limit) {
            std::cout.write(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            if (!std::cout) return 1;
            buffer.clear();
        }
    }
    if (!buffer.empty()) std::cout.write(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    return std::cout ? 0 : 1;
}
