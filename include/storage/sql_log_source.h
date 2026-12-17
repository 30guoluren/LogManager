#ifndef LOGMANAGER_STORAGE_SQL_LOG_SOURCE_H
#define LOGMANAGER_STORAGE_SQL_LOG_SOURCE_H

#include "core/log_data_source.h"
#include "storage/log_storage.h"

#include <memory>
#include <functional>

namespace logmanager {

// Holds only a database handle and filter conditions; records stay in SQLite.
class SqlLogSource final : public LogDataSource {
public:
    std::string init(const std::string& db_path, const std::vector<LogRecord>& records);
    std::string open(const std::string& db_path);
    std::size_t filtered_count() const override;
    std::vector<LogRecord> fetch_page(std::size_t offset, std::size_t limit) const override;
    std::size_t for_each_filtered(const ClusterQuery& query,
                                  const std::function<bool(std::int64_t id, std::string_view message)>& visitor,
                                  std::string* error = nullptr) const;
    std::size_t for_each_filtered(const std::function<bool(std::int64_t id, std::string_view message)>& visitor,
                                  std::string* error = nullptr) const;
    std::vector<LogRecord> query_by_ids(const std::vector<std::int64_t>& ids,
                                        std::size_t offset, std::size_t limit,
                                        std::string* error = nullptr) const;
    std::vector<std::pair<std::int64_t, Level>> query_id_levels_by_ids(
        const std::vector<std::int64_t>& ids, std::string* error = nullptr) const;
    void apply_filter(const std::set<Level>& levels, const std::string& keyword,
                      const std::string& module) override;
    void clear_filter() override;
    void invalidate_count() noexcept { count_valid_ = false; }
    std::array<std::size_t, 6> total_level_counts(std::string* error = nullptr) const;
    std::size_t total_count(std::string* error = nullptr) const;
    const std::string& error() const noexcept { return error_; }
    std::vector<std::string> modules() const;
    std::vector<LogRecord> query_by_trace(const std::string& trace, std::size_t offset, std::size_t limit) const;
    std::size_t trace_count(const std::string& trace) const;
    std::size_t trace_source_file_count(const std::string& trace) const;
    std::size_t count_query_calls() const noexcept { return count_query_calls_; }
private:
    std::unique_ptr<LogStorage> storage_;
    std::set<Level> levels_;
    std::string keyword_;
    std::string module_;
    mutable std::string error_;
    mutable std::size_t cached_count_ = 0;
    mutable bool count_valid_ = false;
    mutable std::size_t count_query_calls_ = 0;
};

}  // namespace logmanager

#endif
