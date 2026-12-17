#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <ctime>
#include <iostream>
#include <string>
#include <string_view>
#include <random>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

// now_seconds == 0 keeps the original fixed demo clock ("2026-12-11 15:xx:xx");
// otherwise row i (of total) is stamped (total-1-i) seconds before now_seconds,
// so the newest row lands at "now" and the rows fan out into the last minutes.
std::string make_line(std::size_t index, std::size_t total, bool trace, long long now_seconds) {
    constexpr std::array<std::string_view, 6> levels{
        "TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"};
    constexpr std::array<std::string_view, 5> modules{
        "Network", "Parser", "Storage", "UI", "Auth"};

    std::string line;
    if (now_seconds == 0) {
        const auto second = index % 60;
        const auto minute = (index / 60) % 60;
        line = "2026-12-11 15:";
        if (minute < 10) line += '0';
        line += std::to_string(minute);
        line += ':';
        if (second < 10) line += '0';
        line += std::to_string(second);
    } else {
        const time_t secs = static_cast<time_t>(now_seconds - static_cast<long long>(total - 1 - index));
        std::tm stamp{};
#ifdef _WIN32
        localtime_s(&stamp, &secs);
#else
        localtime_r(&secs, &stamp);
#endif
        char prefix[32]{};
        std::strftime(prefix, sizeof(prefix), "%Y-%m-%d %H:%M:%S", &stamp);
        line = prefix;
    }
    line += " [";
    line += levels[index % levels.size()];
    line += "] [";
    line += modules[index % modules.size()];
    line += "] Generated log record ";
    line += std::to_string(index);
    if (trace) {
        static std::mt19937 random{std::random_device{}()};
        const auto id = random() % 100;
        constexpr char hex[] = "0123456789abcdef";
        line += " trace_id=";
        for (int shift = 28; shift >= 0; shift -= 4) line += hex[(id >> shift) & 15];
    }
    line += '\n';
    return line;
}

bool parse_size(std::string_view text, std::size_t& value) {
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr != text.data() && parsed.ptr == text.data() + text.size() && value > 0;
}

void usage() {
    std::cerr << "Usage: gen_logs <line_count> [options]\n"
              << "  --bytes <minimum_file_size>  generate until at least N bytes\n"
              << "  --trace [line_count]         add random trace_id markers (default 100 lines)\n"
              << "  --recent [line_count]         timestamps in the last minutes instead of the fixed demo clock (default 100 lines)\n"
              << "Flags combine; an explicit count wins over flag defaults.\n";
}

}  // namespace

int main(int argc, char* argv[]) {
    bool trace = false;
    bool recent = false;
    bool byte_target = false;
    std::size_t target = 0;
    bool saw_count = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--trace") trace = true;
        else if (arg == "--recent") recent = true;
        else if (arg == "--bytes") {
            byte_target = true;
            if (i + 1 >= argc) { usage(); return 1; }
            if (!parse_size(argv[++i], target)) { std::cerr << "Invalid size: " << argv[i] << '\n'; return 1; }
        } else if (std::string_view(arg).front() != '-') {
            if (!parse_size(arg, target)) { std::cerr << "Invalid line count: " << arg << '\n'; return 1; }
            saw_count = true;
        } else {
            usage();
            return 1;
        }
    }

    const bool flag_mode = !byte_target && (trace || recent);
    if (byte_target) {
        // bytes mode: target already holds the byte minimum
    } else if (!saw_count && !flag_mode) {
        usage();
        return 1;
    } else if (target == 0) {
        target = 100;  // flag defaults for --trace / --recent
    }

#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    const long long now_seconds = recent
        ? std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()
        : 0;

    constexpr std::size_t buffer_limit = 1U << 20;
    std::string buffer;
    buffer.reserve(buffer_limit + 128);
    std::size_t line_count = 0;
    std::size_t byte_count = 0;
    while (byte_target ? byte_count < target : line_count < target) {
        // In bytes mode the total line count is unknown up front; using the count so far
        // keeps recent timestamps plausible (rows spread backwards, newest last).
        auto line = make_line(line_count, byte_target ? line_count + 1 : target, trace, now_seconds);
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
