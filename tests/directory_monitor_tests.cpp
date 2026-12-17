#include "core/directory_monitor.h"
#include "core/native_path.h"
#include "storage/log_storage.h"

#include <gtest/gtest.h>
#include <sqlite3.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

class DirectoryMonitorTest : public ::testing::Test {
protected:
    void SetUp() override {
        directory_ = std::filesystem::temp_directory_path() / "logmanager_directory_monitor_tests";
        db_path_ = (std::filesystem::temp_directory_path() / "logmanager_directory_monitor_tests.db").string();
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
        std::filesystem::remove(db_path_, error);
        std::filesystem::remove(db_path_ + "-wal", error);
        std::filesystem::remove(db_path_ + "-shm", error);
        auto snapshot_path = std::filesystem::path(db_path_);
        snapshot_path.replace_extension(".meta");
        std::filesystem::remove(snapshot_path, error);
        std::filesystem::remove(snapshot_path.string() + ".tmp", error);
        std::filesystem::create_directories(directory_);
    }

    void TearDown() override {
        monitor_.stop();
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
        std::filesystem::remove(db_path_, error);
        std::filesystem::remove(db_path_ + "-wal", error);
        std::filesystem::remove(db_path_ + "-shm", error);
        auto snapshot_path = std::filesystem::path(db_path_);
        snapshot_path.replace_extension(".meta");
        std::filesystem::remove(snapshot_path, error);
        std::filesystem::remove(snapshot_path.string() + ".tmp", error);
    }

    void write(const std::string& name, const std::string& content, std::ios::openmode mode = std::ios::trunc) {
        std::ofstream output(directory_ / name, std::ios::binary | mode);
        ASSERT_TRUE(output);
        output << content;
    }

    bool wait_for_count(std::size_t expected) {
        for (int i = 0; i < 60; ++i) {
            sqlite3* database = nullptr;
            if (sqlite3_open(db_path_.c_str(), &database) == SQLITE_OK) {
                sqlite3_stmt* statement = nullptr;
                if (sqlite3_prepare_v2(database, "SELECT COUNT(*) FROM logs", -1, &statement, nullptr) == SQLITE_OK &&
                    sqlite3_step(statement) == SQLITE_ROW) {
                    const auto count = static_cast<std::size_t>(sqlite3_column_int64(statement, 0));
                    sqlite3_finalize(statement);
                    sqlite3_close(database);
                    if (count == expected) return true;
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    continue;
                }
                if (statement) sqlite3_finalize(statement);
                sqlite3_close(database);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return false;
    }

    bool wait_for_message(const std::string& expected) {
        for (int i = 0; i < 30; ++i) {
            sqlite3* database = nullptr;
            sqlite3_stmt* statement = nullptr;
            if (sqlite3_open(db_path_.c_str(), &database) == SQLITE_OK &&
                sqlite3_prepare_v2(database, "SELECT message FROM logs ORDER BY timestamp", -1,
                                   &statement, nullptr) == SQLITE_OK) {
                std::string last;
                while (sqlite3_step(statement) == SQLITE_ROW) {
                    const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(statement, 0));
                    last = text ? text : "";
                }
                sqlite3_finalize(statement);
                sqlite3_close(database);
                if (last == expected) return true;
            } else if (database) {
                if (statement) sqlite3_finalize(statement);
                sqlite3_close(database);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return false;
    }

    void start() {
        source_ = {directory_, "*.log", false};
        ASSERT_TRUE(monitor_.start(source_, db_path_, logmanager::ParseFormat::Text, std::nullopt, false));
    }

    std::filesystem::path directory_;
    std::string db_path_;
    logmanager::MonitorSource source_;
    logmanager::DirectoryMonitor monitor_;
};

TEST_F(DirectoryMonitorTest, ImportsAllInitialMatchingFiles) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] first\n");
    write("b.log", "2026-12-16 10:00:01 [INFO] [B] second\n");
    write("ignored.txt", "not a log\n");
    start();
    EXPECT_TRUE(wait_for_count(2U));
}

TEST_F(DirectoryMonitorTest, TakesOverNewMatchingFile) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] first\n");
    start();
    ASSERT_TRUE(wait_for_count(1U));
    write("b.log", "2026-12-16 10:00:01 [INFO] [B] second\n");
    EXPECT_TRUE(wait_for_count(2U));
}

TEST_F(DirectoryMonitorTest, RdcwDirectoryWatcherNoticesNewMatchingFile) {
    write("initial.log", "2026-12-16 10:00:00 [INFO] [A] first\n");
    source_ = {directory_, "*.log", false};
    ASSERT_TRUE(monitor_.start(source_, db_path_,
                               logmanager::ParseFormat::Text, std::nullopt, true));
    ASSERT_TRUE(wait_for_count(1U));
    write("appeared.log", "2026-12-16 10:00:01 [INFO] [B] second\n");
    bool noticed = wait_for_count(2U);
    if (!noticed) {
        // Distinguish "RDCW notification lost but polling fallback eventually
        // catches up" from "worker thread died": keep waiting up to 4 more
        // seconds, counting rows directly (avoid wait_for_count's 6s budget).
        for (int i = 0; i < 40 && !noticed; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            sqlite3* database = nullptr;
            if (sqlite3_open(db_path_.c_str(), &database) == SQLITE_OK) {
                sqlite3_stmt* statement = nullptr;
                if (sqlite3_prepare_v2(database, "SELECT COUNT(*) FROM logs", -1, &statement,
                                       nullptr) == SQLITE_OK &&
                    sqlite3_step(statement) == SQLITE_ROW)
                    noticed = sqlite3_column_int64(statement, 0) == 2;
                if (statement) sqlite3_finalize(statement);
                sqlite3_close(database);
            }
        }
        if (noticed) std::printf("DIAG: caught up only via fallback poll\n");
        else {
            monitor_.stop();
            std::printf("DIAG: worker not appending after extra 4s wait; last_error='%s'\n",
                        monitor_.last_error().c_str());
        }
    }
    EXPECT_TRUE(noticed);
}

TEST_F(DirectoryMonitorTest, SurvivesConcurrentReadTransaction) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] first\n");
    start();
    ASSERT_TRUE(wait_for_count(1U));
    // A reader that keeps a read transaction open while the monitor wants to
    // write used to kill the worker with "database is locked"; the busy
    // timeout must let the monitor outlive it.
    sqlite3* reader = nullptr;
    ASSERT_EQ(sqlite3_open(db_path_.c_str(), &reader), SQLITE_OK);
    sqlite3_stmt* hold = nullptr;
    ASSERT_EQ(sqlite3_prepare_v2(reader, "BEGIN IMMEDIATE", -1, &hold, nullptr), SQLITE_OK);
    ASSERT_EQ(sqlite3_step(hold), SQLITE_DONE);  // holds the write lock
    ASSERT_EQ(sqlite3_finalize(hold), SQLITE_OK);
    hold = nullptr;
    std::this_thread::sleep_for(std::chrono::seconds(2));
    ASSERT_EQ(sqlite3_exec(reader, "ROLLBACK", nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(reader);
    write("b.log", "2026-12-16 10:00:01 [INFO] [B] second\n");
    EXPECT_TRUE(wait_for_count(2U));
}

TEST_F(DirectoryMonitorTest, RollingReplacementDoesNotDuplicateRows) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] old\n");
    start();
    ASSERT_TRUE(wait_for_count(1U));
    std::filesystem::rename(directory_ / "a.log", directory_ / "a.old");
    write("a.log", "2026-12-16 10:00:01 [INFO] [A] new\n");
    ASSERT_TRUE(wait_for_message("new"));
    logmanager::LogStorage storage(db_path_);
    ASSERT_TRUE(storage.init().empty());
    std::string error;
    const auto rows = storage.query_page(0, 10, {}, {}, {}, &error);
    ASSERT_EQ(rows.size(), 1U) << error;
    EXPECT_EQ(rows.front().message, "new");
}

TEST_F(DirectoryMonitorTest, RemovesDeletedFileRows) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] old\n");
    start();
    ASSERT_TRUE(wait_for_count(1U));
    std::filesystem::remove(directory_ / "a.log");
    EXPECT_TRUE(wait_for_count(0U));
}

TEST_F(DirectoryMonitorTest, StopJoinsWorker) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] old\n");
    start();
    ASSERT_TRUE(wait_for_count(1U));
    const auto started = std::chrono::steady_clock::now();
    monitor_.stop();
    EXPECT_LT(std::chrono::duration_cast<std::chrono::seconds>(
                  std::chrono::steady_clock::now() - started).count(), 2);
}

TEST_F(DirectoryMonitorTest, RestartResumesSnapshotWithoutDuplicateImport) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] one\n2026-12-16 10:00:01 [INFO] [A] two\n");
    start(); ASSERT_TRUE(wait_for_count(2U)); monitor_.stop();
    start();
    EXPECT_TRUE(wait_for_count(2U));
}

TEST_F(DirectoryMonitorTest, RestartReadsAppendedBytesFromSnapshotOffset) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] one\n");
    start(); ASSERT_TRUE(wait_for_count(1U)); monitor_.stop();
    write("a.log", "2026-12-16 10:00:01 [INFO] [A] two\n", std::ios::app);
    start();
    EXPECT_TRUE(wait_for_count(2U));
}

TEST_F(DirectoryMonitorTest, FromBeginningRescanReplacesRowsWithoutDuplicates) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] one\n2026-12-16 10:00:01 [INFO] [A] two\n");
    start(); ASSERT_TRUE(wait_for_count(2U)); monitor_.stop();
    // Drop the imported rows so only a real re-read from offset 0 can bring
    // the count back to 2: if the from_beginning run silently resumed from
    // the snapshot's end-of-file offset, the rows would never reappear.
    {
        logmanager::LogStorage storage(db_path_);
        ASSERT_TRUE(storage.init().empty());
        std::string error;
        const auto source = logmanager::to_native_bytes(directory_ / "a.log");
        storage.replace_source_file(source, {}, &error);
        ASSERT_TRUE(error.empty()) << error;
    }
    source_ = {directory_, "*.log", false};
    ASSERT_TRUE(monitor_.start(source_, db_path_, logmanager::ParseFormat::Text, std::nullopt, false, true));
    ASSERT_TRUE(wait_for_count(2U));
    monitor_.stop();
    logmanager::LogStorage storage(db_path_);
    ASSERT_TRUE(storage.init().empty());
    std::string error;
    const auto rows = storage.query_page(0, 10, {}, {}, {}, &error);
    ASSERT_EQ(rows.size(), 2U) << error;
    EXPECT_EQ(rows.front().message, "one");
    EXPECT_EQ(rows[1].message, "two");
    // A normal restart now resumes from the freshly saved snapshot: no re-read,
    // no duplicates.
    start();
    ASSERT_TRUE(wait_for_count(2U));
}


TEST_F(DirectoryMonitorTest, RestartAfterTruncationReplacesOldRows) {
    write("a.log", "2026-12-16 10:00:00 [INFO] [A] previous-long-line\n");
    start(); ASSERT_TRUE(wait_for_count(1U)); monitor_.stop();
    write("a.log", "2026-12-16 10:00:02 [INFO] [A] fresh\n");
    start();
    ASSERT_TRUE(wait_for_message("fresh"));
    ASSERT_TRUE(wait_for_count(1U));
    logmanager::LogStorage storage(db_path_); ASSERT_TRUE(storage.init().empty());
    std::string error;
    const auto rows = storage.query_page(0, 10, {}, {}, {}, &error);
    ASSERT_EQ(rows.size(), 1U) << error;
    EXPECT_EQ(rows.front().message, "fresh");
}
