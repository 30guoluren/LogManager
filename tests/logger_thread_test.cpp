#include "logger/logger.h"
#include "parser/log_parser.h"

#include <gtest/gtest.h>

#include <array>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace {

std::filesystem::path rotated_path(const std::filesystem::path& base, int index) {
    if (index == 0) return base;
    return base.parent_path() /
           (base.stem().string() + "." + std::to_string(index) + base.extension().string());
}

}  // namespace

TEST(LoggerThreadTest, FourThreadsWriteEverySequenceAcrossRotatedFiles) {
    constexpr int thread_count = 4;
    constexpr int messages_per_thread = 10000;
    const auto path = std::filesystem::temp_directory_path() / "logmanager_thread_integrity.log";
    std::error_code ignored;
    for (int file_index = 0; file_index < 5; ++file_index) {
        std::filesystem::remove(rotated_path(path, file_index), ignored);
    }

    {
        auto logger = logmanager::Logger::rotating_file("ThreadTest", path.string(), 1024 * 1024, 5);
        std::array<std::thread, thread_count> workers;
        for (int thread_id = 0; thread_id < thread_count; ++thread_id) {
            workers[static_cast<std::size_t>(thread_id)] = std::thread([&, thread_id] {
                for (int sequence = 0; sequence < messages_per_thread; ++sequence) {
                    logger.info("T" + std::to_string(thread_id) + "-" +
                                std::to_string(sequence) + "-fixed-payload-0123456789");
                }
            });
        }
        for (auto& worker : workers) worker.join();
        logger.flush();
    }

    logmanager::ParseResult combined;
    int existing_files = 0;
    for (int file_index = 0; file_index < 5; ++file_index) {
        const auto file = rotated_path(path, file_index);
        if (!std::filesystem::exists(file)) continue;
        ++existing_files;
        std::ifstream input(file, std::ios::binary);
        ASSERT_TRUE(input.is_open()) << file.string();
        auto parsed = logmanager::LogParser::parse_stream(input);
        combined.error_count += parsed.error_count;
        combined.records.insert(combined.records.end(),
                                std::make_move_iterator(parsed.records.begin()),
                                std::make_move_iterator(parsed.records.end()));
    }

    EXPECT_GT(existing_files, 1) << "Expected the 1 MiB rotating sink to roll files";
    ASSERT_EQ(combined.records.size(), static_cast<std::size_t>(thread_count * messages_per_thread));
    EXPECT_EQ(combined.error_count, 0U);

    std::array<std::vector<bool>, thread_count> seen;
    for (auto& thread_seen : seen) thread_seen.resize(messages_per_thread, false);
    for (const auto& record : combined.records) {
        ASSERT_EQ(record.module, "ThreadTest");
        const auto& message = record.message;
        ASSERT_TRUE(message.size() >= 3 && message[0] == 'T');
        const auto separator = message.find('-');
        ASSERT_NE(separator, std::string::npos);
        const int thread_id = std::stoi(message.substr(1, separator - 1));
        const auto sequence_end = message.find('-', separator + 1);
        ASSERT_NE(sequence_end, std::string::npos);
        const int sequence = std::stoi(message.substr(separator + 1, sequence_end - separator - 1));
        ASSERT_GE(thread_id, 0);
        ASSERT_LT(thread_id, thread_count);
        ASSERT_GE(sequence, 0);
        ASSERT_LT(sequence, messages_per_thread);
        EXPECT_FALSE(seen[static_cast<std::size_t>(thread_id)][static_cast<std::size_t>(sequence)]);
        seen[static_cast<std::size_t>(thread_id)][static_cast<std::size_t>(sequence)] = true;
    }
    for (int thread_id = 0; thread_id < thread_count; ++thread_id) {
        EXPECT_TRUE(std::all_of(seen[static_cast<std::size_t>(thread_id)].begin(),
                                seen[static_cast<std::size_t>(thread_id)].end(),
                                [](bool present) { return present; })) << "Missing sequence for thread " << thread_id;
    }

    for (int file_index = 0; file_index < 5; ++file_index) {
        std::filesystem::remove(rotated_path(path, file_index), ignored);
    }
}
