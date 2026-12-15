#ifndef LOGMANAGER_STORAGE_SQL_LOG_SOURCE_H
#define LOGMANAGER_STORAGE_SQL_LOG_SOURCE_H

#include "core/log_data_source.h"
#include "storage/log_storage.h"

#include <memory>

namespace logmanager {

// Holds only a database handle and filter conditions; records stay in SQLite.
class SqlLogSource final : public LogDataSource {
public:
    std::string init(const std::string& db_path, const std::vector<LogRecord>& records);
    std::string open(const std::string& db_path);
    std::size_t filtered_count() const override;
    std::vector<LogRecord> fetch_page(std::size_t offset, std::size_t limit) const override;
    void apply_filter(const std::set<Level>& levels, const std::string& keyword,
                      const std::string& module) override;
    void clear_filter() override;
    const std::string& error() const noexcept { return error_; }
private:
    std::unique_ptr<LogStorage> storage_;
    std::set<Level> levels_;
    std::string keyword_;
    std::string module_;
    mutable std::string error_;
};

}  // namespace logmanager

#endif
