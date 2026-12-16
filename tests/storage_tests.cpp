#include <gtest/gtest.h>
#include <sqlite3.h>
#include "storage/log_storage.h"
#include "storage/sql_log_source.h"
#include "parser/log_filter.h"

#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <system_error>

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

TEST(StorageTest, GroupsLevelCountsByMinuteInTimeOrder) {
    logmanager::LogStorage storage(":memory:"); ASSERT_TRUE(storage.init().empty());
    std::vector<logmanager::LogRecord> rows{
        {"2026-12-16 10:02:20", logmanager::Level::error, "M", "e", {}, "x"},
        {"2026-12-16 10:01:10", logmanager::Level::info, "M", "i", {}, "x"},
        {"2026-12-16 10:02:05", logmanager::Level::fatal, "M", "f", {}, "x"},
        {"2026-12-16 10:02:21", logmanager::Level::error, "M", "e2", {}, "x"}};
    std::string error; ASSERT_EQ(storage.import_records(rows, &error), 4U) << error;
    const auto all = storage.level_counts_by_minute({}, {}, &error);
    ASSERT_EQ(all.size(), 2U) << error;
    EXPECT_EQ(std::get<0>(all[0]), "2026-12-16 10:01");
    EXPECT_EQ(std::get<1>(all[0])[static_cast<std::size_t>(logmanager::Level::info)], 1U);
    EXPECT_EQ(std::get<1>(all[0])[static_cast<std::size_t>(logmanager::Level::error)], 0U);
    EXPECT_EQ(std::get<0>(all[1]), "2026-12-16 10:02");
    EXPECT_EQ(std::get<1>(all[1])[static_cast<std::size_t>(logmanager::Level::error)], 2U);
    // Boundary minutes are included on both ends (comparison happens at
    // minute granularity, so "10:01"/"10:02" bounds keep their own rows).
    const auto window = storage.level_counts_by_minute("2026-12-16 10:01", "2026-12-16 10:02", &error);
    ASSERT_EQ(window.size(), 2U) << error;
    EXPECT_EQ(std::get<1>(window[0])[static_cast<std::size_t>(logmanager::Level::info)], 1U);
    EXPECT_EQ(std::get<1>(window[1])[static_cast<std::size_t>(logmanager::Level::fatal)], 1U);
    const auto single_minute = storage.level_counts_by_minute("2026-12-16 10:02", "2026-12-16 10:02", &error);
    ASSERT_EQ(single_minute.size(), 1U) << error;
    EXPECT_EQ(std::get<1>(single_minute[0])[static_cast<std::size_t>(logmanager::Level::error)], 2U);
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

TEST(StorageTest, SqlSourceCachesFilteredCount) {
    logmanager::SqlLogSource source;
    ASSERT_TRUE(source.init(":memory:", fixture_records()).empty());
    EXPECT_EQ(source.filtered_count(), 1000U);
    const auto queries = source.count_query_calls();
    EXPECT_EQ(source.filtered_count(), 1000U);
    EXPECT_EQ(source.count_query_calls(), queries);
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

TEST(StorageTest, TraceQueriesSortByTimestampThenIdAndCount) {
    logmanager::LogStorage storage(":memory:"); ASSERT_TRUE(storage.init().empty());
    std::vector<logmanager::LogRecord> rows{
        {"2026-01-02", logmanager::Level::info, "M", "trace_id=abc second", {}, "x", "abc"},
        {"2026-01-01", logmanager::Level::info, "M", "trace_id=abc first", {}, "x", "abc"},
        {"2026-01-03", logmanager::Level::info, "M", "trace_id=other", {}, "x", "other"}};
    std::string error;
    ASSERT_EQ(storage.import_records(rows, &error), 3U) << error;
    EXPECT_EQ(storage.trace_count("abc", &error), 2U) << error;
    const auto found = storage.query_by_trace("abc", 0, 10, &error);
    ASSERT_EQ(found.size(), 2U) << error;
    EXPECT_EQ(found[0].timestamp, "2026-01-01");
    EXPECT_EQ(found[1].timestamp, "2026-01-02");
    EXPECT_EQ(found[0].trace_id, "abc");
    EXPECT_EQ(storage.distinct_trace_count({}, {}, &error), 2U) << error;
}

TEST(StorageTest, TraceMigrationAddsColumnToLegacyFileDatabase) {
    const auto path = (std::filesystem::temp_directory_path() / "logmanager_legacy_trace.db").string();
    std::error_code error;
    std::filesystem::remove(path, error);
    {
        sqlite3* db = nullptr;
        ASSERT_EQ(sqlite3_open(path.c_str(), &db), SQLITE_OK);
        ASSERT_EQ(sqlite3_exec(db,
                                "CREATE TABLE logs(id INTEGER PRIMARY KEY AUTOINCREMENT,timestamp TEXT NOT NULL,"
                                "level INTEGER NOT NULL,module TEXT NOT NULL,message TEXT NOT NULL,"
                                "source_file TEXT NOT NULL DEFAULT ''); "
                                "INSERT INTO logs(timestamp,level,module,message,source_file) "
                                "VALUES('2026-01-01',2,'M','legacy row','x');",
                                nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(db);
    }
    logmanager::LogStorage storage(path);
    ASSERT_TRUE(storage.init().empty());
    ASSERT_TRUE(storage.init().empty());  // second init: idempotent
    std::string query_error;
    const auto rows = storage.query_by_trace("", 0, 10, &query_error);
    ASSERT_EQ(rows.size(), 1U) << query_error;
    EXPECT_TRUE(rows.front().trace_id.empty());
    EXPECT_EQ(storage.distinct_trace_count({}, {}, &query_error), 0U);
    std::filesystem::remove(path, error);
}

TEST(StorageTest, TraceExtractionFromMessageMarker) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    std::vector<logmanager::LogRecord> rows{
        {"2026-01-01", logmanager::Level::info, "M", "request ok trace_id=deadbeef done", {}, "x", {}},
        {"2026-01-01", logmanager::Level::info, "M", "traceid: 12345", {}, "x", {}},
        {"2026-01-01", logmanager::Level::info, "M", "no marker here", {}, "x", {}}};
    std::string error;
    ASSERT_EQ(storage.import_records(rows, &error), 3U) << error;
    EXPECT_EQ(storage.trace_count("deadbeef", &error), 1U) << error;
    EXPECT_EQ(storage.trace_count("12345", &error), 1U) << error;
    EXPECT_EQ(storage.distinct_trace_count({}, {}, &error), 2U) << error;
}

TEST(StorageTest, KeywordSearchMatchesModuleSubstring) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    const std::vector<logmanager::LogRecord> rows{
        {"2026-12-14 10:00:00", logmanager::Level::info, "Network", "Hello world", {}, "search.log"},
    };
    std::string error;
    ASSERT_EQ(storage.import_records(rows, &error), 1U) << error;
    EXPECT_EQ(storage.count_total({}, "Network", {}, &error), 1U) << error;
}

TEST(StorageTest, KeywordSearchMatchesMessageSubstring) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    const std::vector<logmanager::LogRecord> rows{
        {"2026-12-14 10:00:00", logmanager::Level::info, "Network", "Hello world", {}, "search.log"},
    };
    std::string error;
    ASSERT_EQ(storage.import_records(rows, &error), 1U) << error;
    EXPECT_EQ(storage.count_total({}, "worl", {}, &error), 1U) << error;
}

TEST(StorageTest, KeywordSearchKeepsFtsWholeWordMatching) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    const std::vector<logmanager::LogRecord> rows{
        {"2026-12-14 10:00:00", logmanager::Level::info, "Network", "Hello world", {}, "search.log"},
    };
    std::string error;
    ASSERT_EQ(storage.import_records(rows, &error), 1U) << error;
    EXPECT_EQ(storage.count_total({}, "world", {}, &error), 1U) << error;
}

TEST(StorageTest, KeywordCountMatchesPagedRows) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    const std::vector<logmanager::LogRecord> rows{
        {"2026-12-14 10:00:00", logmanager::Level::info, "Network", "Hello world", {}, "search.log"},
        {"2026-12-14 10:00:01", logmanager::Level::info, "Storage", "world write", {}, "search.log"},
        {"2026-12-14 10:00:02", logmanager::Level::info, "UI", "unrelated", {}, "search.log"},
    };
    std::string error;
    ASSERT_EQ(storage.import_records(rows, &error), rows.size()) << error;
    const auto count = storage.count_total({}, "world", {}, &error);
    const auto page = storage.query_page(0, 64, {}, "world", {}, &error);
    EXPECT_EQ(count, page.size()) << error;
}

TEST(StorageTest, AppendBatchKeepsFtsInSync) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    std::string error;
    auto first = fixture_records(); first.resize(100);
    auto second = fixture_records(); second.erase(second.begin(), second.begin() + 100);
    second.resize(100);
    for (auto& row : first) row.message = "appendprobe " + row.message;
    for (auto& row : second) row.message = "appendprobe " + row.message;
    ASSERT_EQ(storage.append_batch(first, &error), 100U) << error;
    ASSERT_EQ(storage.append_batch(second, &error), 100U) << error;
    EXPECT_EQ(storage.count_total({}, {}, {}, &error), 200U) << error;
    EXPECT_EQ(storage.count_total({}, "appendprobe", {}, &error), 200U) << error;
}

TEST(StorageTest, ReplaceSourceFileRemovesStaleRows) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    std::vector<logmanager::LogRecord> old_rows{
        {"2026-12-14 10:00:00", logmanager::Level::info, "old", "old row", {}, "tail.log"},
        {"2026-12-14 10:00:01", logmanager::Level::error, "old", "stale row", {}, "tail.log"},
        {"2026-12-14 10:00:02", logmanager::Level::warn, "other", "keep row", {}, "other.log"},
    };
    std::string error;
    ASSERT_EQ(storage.append_batch(old_rows, &error), old_rows.size()) << error;
    const std::vector<logmanager::LogRecord> new_rows{
        {"2026-12-14 10:00:03", logmanager::Level::info, "new", "replacement", {}, "tail.log"},
    };
    ASSERT_EQ(storage.replace_source_file("tail.log", new_rows, &error), 1U) << error;
    EXPECT_EQ(storage.count_total({}, {}, {}, &error), 2U) << error;
    EXPECT_EQ(storage.count_total({}, "stale", {}, &error), 0U) << error;
    EXPECT_EQ(storage.count_total({}, "replacement", {}, &error), 1U) << error;
    EXPECT_EQ(storage.count_total({}, "keep", {}, &error), 1U) << error;
}

TEST(StorageTest, AppendBatchLevelCountsFillMissingLevelsWithZero) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    std::vector<logmanager::LogRecord> rows;
    rows.push_back({"t1", logmanager::Level::trace, "m", "a", "a"});
    rows.push_back({"t2", logmanager::Level::trace, "m", "b", "b"});
    rows.push_back({"t3", logmanager::Level::error, "m", "c", "c"});
    std::string error;
    ASSERT_EQ(storage.append_batch(rows, &error), rows.size()) << error;
    const auto counts = storage.level_counts(&error);
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(counts[0], 2U);
    EXPECT_EQ(counts[1], 0U);
    EXPECT_EQ(counts[2], 0U);
    EXPECT_EQ(counts[3], 0U);
    EXPECT_EQ(counts[4], 1U);
    EXPECT_EQ(counts[5], 0U);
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

// FTS rebuild 等价性（import_records 提速路径 vs 普通逐条插 + trigger 同步）：
// 同一批记录，一边走 import_records（挂起 trigger + 导入后 FTS5 rebuild），
// 另一边用原始 sqlite3 逐条插入且 FTS5 同步 trigger 全程在位，
// 两边 count_total 必须一致，且 FTS 搜同一关键词命中数必须一致。
TEST(StorageTest, FtsRebuildEquivalence) {
    const auto fixtures = fixture_records();

    // 路径一：import_records（挂起 FTS trigger，导入后 rebuild）。
    logmanager::LogStorage storage(test_db_path());
    ASSERT_TRUE(storage.init().empty());
    std::string error;
    ASSERT_EQ(storage.import_records(fixtures, &error), fixtures.size()) << error;

    // 路径二：原始 sqlite3，trigger 全程在位，逐条插入。
    const std::string create =
        "CREATE TABLE logs(id INTEGER PRIMARY KEY, timestamp TEXT NOT NULL, level INTEGER NOT NULL,"
        " module TEXT NOT NULL, message TEXT NOT NULL, source_file TEXT NOT NULL DEFAULT '');"
        "CREATE VIRTUAL TABLE logs_fts USING fts5(message, content='logs', content_rowid='id');"
        "CREATE TRIGGER logs_ai AFTER INSERT ON logs BEGIN INSERT INTO logs_fts(rowid,message) VALUES(new.id,new.message); END;";
    sqlite3* reference = nullptr;
    ASSERT_EQ(sqlite3_open(":memory:", &reference), SQLITE_OK);
    char* exec_error = nullptr;
    ASSERT_EQ(sqlite3_exec(reference, create.c_str(), nullptr, nullptr, &exec_error), SQLITE_OK);
    if (exec_error) sqlite3_free(exec_error);
    sqlite3_stmt* insert = nullptr;
    ASSERT_EQ(sqlite3_prepare_v2(reference, "INSERT INTO logs(timestamp,level,module,message,source_file)"
                                           " VALUES(?,?,?,?,?)", -1, &insert, nullptr), SQLITE_OK);
    for (std::size_t i = 0; i < fixtures.size(); ++i) {
        const auto& record = fixtures[i];
        sqlite3_bind_text(insert, 1, record.timestamp.c_str(), static_cast<int>(record.timestamp.size()), SQLITE_TRANSIENT);
        sqlite3_bind_int64(insert, 2, static_cast<std::int64_t>(record.level));
        sqlite3_bind_text(insert, 3, record.module.c_str(), static_cast<int>(record.module.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(insert, 4, record.message.c_str(), static_cast<int>(record.message.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(insert, 5, record.source_file.c_str(), static_cast<int>(record.source_file.size()), SQLITE_TRANSIENT);
        ASSERT_EQ(sqlite3_step(insert), SQLITE_DONE);
        sqlite3_reset(insert);
        sqlite3_clear_bindings(insert);
    }
    sqlite3_finalize(insert);

    // 两边总行数一致。
    sqlite3_stmt* count = nullptr;
    ASSERT_EQ(sqlite3_prepare_v2(reference, "SELECT COUNT(*) FROM logs", -1, &count, nullptr), SQLITE_OK);
    std::int64_t reference_total = 0;
    while (sqlite3_step(count) == SQLITE_ROW) reference_total = sqlite3_column_int64(count, 0);
    sqlite3_finalize(count);
    EXPECT_EQ(storage.count_total({}, {}, {}, &error), static_cast<std::size_t>(reference_total)) << error;

    // FTS 搜同一关键词，命中数一致。
    const std::vector<std::string> keywords{"exception", "regular", "record"};
    for (const auto& keyword : keywords) {
        const auto import_hits = storage.count_total({}, keyword, {}, &error);
        ASSERT_TRUE(error.empty()) << error;
        const std::string match = "SELECT COUNT(*) FROM logs_fts WHERE logs_fts MATCH '\"" + keyword + "\"'";
        sqlite3_stmt* match_stmt = nullptr;
        const int match_rc = sqlite3_prepare_v2(reference, match.c_str(), -1, &match_stmt, nullptr);
        EXPECT_EQ(match_rc, SQLITE_OK) << "prepare of: " << match << " err: " << sqlite3_errmsg(reference);
        if (match_rc != SQLITE_OK) continue;
        std::int64_t reference_hits = 0;
        while (sqlite3_step(match_stmt) == SQLITE_ROW) reference_hits = sqlite3_column_int64(match_stmt, 0);
        sqlite3_finalize(match_stmt);
        EXPECT_EQ(import_hits, static_cast<std::size_t>(reference_hits)) << "keyword: " << keyword;
    }
    sqlite3_close(reference);
}
