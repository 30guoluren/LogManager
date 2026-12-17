#ifndef LOGMANAGER_STORAGE_LOG_STORAGE_H
#define LOGMANAGER_STORAGE_LOG_STORAGE_H

#include "core/log_record.h"
#include "storage/sqlite_db.h"

#include <cstddef>
#include <array>
#include <functional>
#include <cstdint>
#include <string_view>
#include <utility>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <tuple>

namespace logmanager {

struct ClusterQuery {
    std::vector<int> levels;  // Empty means all levels.
    std::string keyword;
    std::string module;
};

class LogStorage {
public:
    explicit LogStorage(const std::string& path);
    std::string init();
    // import_records 为提速的取舍（性能 vs 实时一致性）：
    //  1) 导入前对连接设 PRAGMA journal_mode=WAL / synchronous=NORMAL / temp_store=MEMORY，
    //     并临时 wal_autocheckpoint=0（分批提交会不断触发默认 checkpoint，1M 行时实测很慢）；
    //     导入结束后恢复 synchronous=FULL、wal_autocheckpoint=1000 并 checkpoint(TRUNCATE)
    //     （journal_mode 持久保留为 WAL）。
    //  2) 导入期间 DROP 掉 logs_ai/logs_ad/logs_au 三个 FTS5 同步 trigger，批量插入后执行
    //     "INSERT INTO logs_fts(logs_fts) VALUES('rebuild')" 一次性重建 FTS 索引，再重建 trigger。
    //     代价：rebuild 完成前 logs_fts 与 logs 可能不一致，此窗口内不要对 FTS 做查询；
    //     若导入中途失败，已提交的批次保留在库中（返回已导入条数），rebuild 只在成功路径执行。
    //  3) 导入前同时挂起三个次级 B-tree 索引（idx_logs_timestamp/level/module），
    //     导入结束后（无论成败）都重建，避免库处于"无索引"退化状态；
    //     失败时 FTS trigger 与 rebuild 保持挂起（数据保留已提交批次，
    //     下次成功导入时才会重建 trigger + FTS 索引）。
    //  4) 按 commit_batch 分批 COMMIT，避免单事务无限增长。
    std::size_t import_records(const std::vector<LogRecord>& records,
                              std::size_t commit_batch = 5000, std::string* error = nullptr);
    std::size_t import_records(const std::vector<LogRecord>& records,
                              std::string* error, std::size_t commit_batch = 5000);
    std::size_t append_batch(const std::vector<LogRecord>& records, std::string* error = nullptr);
    std::size_t replace_source_file(const std::string& source_file,
                                     const std::vector<LogRecord>& records,
                                     std::string* error = nullptr);
    std::array<std::size_t, 6> level_counts(std::string* error = nullptr) const;
    std::vector<std::tuple<std::string, std::array<std::size_t, 6>>> level_counts_by_minute(
        const std::string& start = {}, const std::string& end = {}, std::string* error = nullptr) const;
    // Keyword search is FTS token hit OR module substring OR message substring;
    // the union is intentionally bounded by the indexed FTS path plus LIKE.
    // Worst-case cost on 1M rows is about 0.5s and is acceptable for this UI.
    std::size_t count_total(const std::set<Level>& levels = {}, const std::string& keyword = {},
                            const std::string& module = {}, std::string* error = nullptr) const;
    std::vector<std::string> distinct_modules(std::string* error = nullptr) const;
    std::vector<LogRecord> query_page(std::size_t offset, std::size_t limit,
                                     const std::set<Level>& levels = {}, const std::string& keyword = {},
                                     const std::string& module = {}, std::string* error = nullptr) const;
    std::size_t for_each_filtered(const ClusterQuery& query,
                                  const std::function<bool(std::int64_t id, std::string_view message)>& visitor,
                                  std::string* error = nullptr) const;
    std::vector<LogRecord> query_by_ids(const std::vector<std::int64_t>& ids,
                                        std::size_t offset, std::size_t limit,
                                        std::string* error = nullptr) const;
    std::vector<std::pair<std::int64_t, Level>> query_id_levels_by_ids(
        const std::vector<std::int64_t>& ids, std::string* error = nullptr) const;
    std::vector<LogRecord> query_by_trace(const std::string& trace, std::size_t offset, std::size_t limit, std::string* error = nullptr) const;
    std::size_t trace_count(const std::string& trace, std::string* error = nullptr) const;
    std::size_t trace_source_file_count(const std::string& trace, std::string* error = nullptr) const;
    std::size_t distinct_trace_count(const std::string& start = {}, const std::string& end = {}, std::string* error = nullptr) const;
    std::vector<LogRecord> export_range(const std::string& start, const std::string& end,
                                        std::string* error = nullptr) const;
    bool delete_range(const std::string& start, const std::string& end, std::string* error = nullptr);
private:
    std::unique_ptr<SqliteDb> db_;
};

}  // namespace logmanager

#endif
