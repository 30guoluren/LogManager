#include <gtest/gtest.h>
#include <sqlite3.h>
#include "storage/log_storage.h"
#include "parser/log_filter.h"

#include <cstdio>
#include <iomanip>
#include <sstream>

TEST(StorageTest, Fts5Available) {
    sqlite3* db = nullptr;
    ASSERT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
    char* error = nullptr;
    const int rc = sqlite3_exec(db, "CREATE VIRTUAL TABLE t USING fts5(x)", nullptr, nullptr, &error);
    const std::string detail = error ? error : sqlite3_errmsg(db);
    sqlite3_free(error);
    sqlite3_close(db);
    EXPECT_EQ(rc, SQLITE_OK) << "FTS5 unavailable: " << detail;
}

namespace {
std::string test_db_path() {
    return ":memory:";
}
std::vector<logmanager::LogRecord> fixture_records() {
    std::vector<logmanager::LogRecord> records;
    for (int i = 0; i < 1000; ++i) {
        std::ostringstream timestamp;
        timestamp << "2026-12-13 10:" << std::setw(2) << std::setfill('0') << (i / 60)
                  << ':' << std::setw(2) << std::setfill('0') << (i % 60);
        const auto level = static_cast<logmanager::Level>(i % 6);
        records.push_back({timestamp.str(), level, "Module" + std::to_string(i % 4),
                           i % 200 == 0 ? "exception detected" : "regular event " + std::to_string(i),
                           "raw " + std::to_string(i), "source.log"});
    }
    return records;
}
}

TEST(StorageTest, ImportAndQuery) {
    const auto path = test_db_path();
    logmanager::LogStorage storage(path);
    ASSERT_TRUE(storage.init().empty());
    const auto fixtures = fixture_records();
    std::string error;
    EXPECT_EQ(storage.import_records(fixtures, 1000, &error), 1000U) << error;
    EXPECT_EQ(storage.count_total({}, {}, {}, &error), 1000U) << error;
    EXPECT_EQ(storage.count_total({}, "exception", {}, &error), 5U) << error;
    const auto page = storage.query_page(0, 10, {}, {}, {}, &error);
    ASSERT_EQ(page.size(), 10U) << error;
    for (std::size_t i = 1; i < page.size(); ++i) EXPECT_LE(page[i-1].timestamp, page[i].timestamp);
    EXPECT_EQ(storage.count_total(logmanager::LogFilter::levels_at_or_above(logmanager::Level::warn), {}, {}, &error), 499U) << error;
}

TEST(StorageTest, ArchiveRoundtrip) {
    const auto path = test_db_path();
    logmanager::LogStorage storage(path);
    ASSERT_TRUE(storage.init().empty());
    const auto fixtures = fixture_records();
    std::string error;
    ASSERT_EQ(storage.import_records(fixtures, 1000, &error), 1000U) << error;
    const auto expected = storage.export_range(fixtures[0].timestamp, fixtures[5].timestamp, &error);
    ASSERT_EQ(expected.size(), 6U) << error;
    EXPECT_EQ(expected[2].message, fixtures[2].message);
    EXPECT_EQ(expected[2].source_file, fixtures[2].source_file);
    EXPECT_TRUE(storage.delete_range(fixtures[0].timestamp, fixtures[5].timestamp, &error)) << error;
    EXPECT_EQ(storage.count_total(), 994U);
    EXPECT_EQ(storage.import_records(expected, 1000, &error), 6U) << error;
    const auto roundtrip = storage.export_range(fixtures[0].timestamp, fixtures[5].timestamp, &error);
    ASSERT_EQ(roundtrip.size(), expected.size()) << error;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(roundtrip[i].timestamp, expected[i].timestamp);
        EXPECT_EQ(roundtrip[i].level, expected[i].level);
        EXPECT_EQ(roundtrip[i].module, expected[i].module);
        EXPECT_EQ(roundtrip[i].message, expected[i].message);
        EXPECT_EQ(roundtrip[i].source_file, expected[i].source_file);
    }
}
