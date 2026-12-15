#include <array>
#include <charconv>
#include <cstddef>
#include <iostream>
#include <string_view>

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: gen_logs <line_count>\n";
        return 1;
    }

    std::size_t line_count = 0;
    const std::string_view argument(argv[1]);
    const auto parsed = std::from_chars(argument.data(), argument.data() + argument.size(), line_count);
    if (parsed.ec != std::errc{} || parsed.ptr != argument.data() + argument.size()) {
        std::cerr << "Invalid line count: " << argument << '\n';
        return 1;
    }

    constexpr std::array<std::string_view, 6> levels{
        "TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"};
    constexpr std::array<std::string_view, 5> modules{
        "Network", "Parser", "Storage", "UI", "Auth"};

    for (std::size_t i = 0; i < line_count; ++i) {
        const auto second = i % 60;
        const auto minute = (i / 60) % 60;
        std::cout << "2026-12-11 15:";
        if (minute < 10) std::cout << '0';
        std::cout << minute << ':';
        if (second < 10) std::cout << '0';
        std::cout << second << " [" << levels[i % levels.size()] << "] ["
                  << modules[i % modules.size()] << "] Generated log record " << i << '\n';
    }
    return std::cout ? 0 : 1;
}
