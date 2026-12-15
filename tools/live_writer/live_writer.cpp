#include "logger/logger.h"

#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <thread>

// Live log writer: feeds LogManager's realtime monitor for manual GUI testing.
// Usage: live_writer <file> [interval_ms] [total_lines|0]
//   file        target log file (created/rotated by the built-in spdlog Logger)
//   interval_ms pause between lines, default 200 (0 = as fast as possible)
//   total_lines 0 (default) = run until Ctrl+C
// Writes with the project's own rotating-file Logger, so running this also
// exercises the tailer's rotation handling (256KB x 3 files).
int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::fprintf(stderr, "Usage: live_writer <file> [interval_ms] [total_lines|0]\n");
        return 1;
    }
    const std::string path = argv[1];
    const int interval_ms = argc > 2 ? std::atoi(argv[2]) : 200;
    const std::size_t total = argc > 3 ? static_cast<std::size_t>(std::atoi(argv[3])) : 0;

    auto logger = logmanager::Logger::rotating_file("LiveWriter", path, 256 * 1024, 3);

    std::mt19937 engine{std::random_device{}()};
    std::uniform_int_distribution<> module_pick(0, 4);
    std::uniform_int_distribution<> message_pick(0, 5);
    std::uniform_int_distribution<> level_pick(0, 4);
    const char* messages[] = {"request completed", "connection reset", "cache miss",
                               "disk write ok", "token refreshed", "slow query detected"};

    std::size_t written = 0;
    do {
        const auto text = std::string(messages[message_pick(engine)]) + " #" + std::to_string(written);
        switch (level_pick(engine)) {
        case 0: logger.trace(text); break;
        case 1: logger.debug(text); break;
        case 2: logger.info(text); break;
        case 3: logger.warn("retrying: " + text); break;
        default: logger.error("operation failed: " + text); break;
        }
        ++written;
        if (interval_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
    } while (total == 0 || written < total);

    logger.flush();
    std::printf("live_writer: wrote %llu lines to %s\n",
                static_cast<unsigned long long>(written), path.c_str());
    return 0;
}
