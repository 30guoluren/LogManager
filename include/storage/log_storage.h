#ifndef LOGMANAGER_STORAGE_LOG_STORAGE_H
#define LOGMANAGER_STORAGE_LOG_STORAGE_H

#include "core/log_record.h"
#include "storage/sqlite_db.h"

#include <cstddef>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace logmanager {

class LogStorage {
public:
    explicit LogStorage(const std::string& path);
    std::string init();
    std::size_t import_records(const std::vector<LogRecord>& records,
                               std::size_t commit_batch = 1000, std::string* error = nullptr);
    std::size_t count_total(const std::set<Level>& levels = {}, const std::string& keyword = {},
                            const std::string& module = {}, std::string* error = nullptr) const;
    std::vector<LogRecord> query_page(std::size_t offset, std::size_t limit,
                                     const std::set<Level>& levels = {}, const std::string& keyword = {},
                                     const std::string& module = {}, std::string* error = nullptr) const;
    std::vector<LogRecord> export_range(const std::string& start, const std::string& end,
                                        std::string* error = nullptr) const;
    bool delete_range(const std::string& start, const std::string& end, std::string* error = nullptr);
private:
    std::unique_ptr<SqliteDb> db_;
};

}  // namespace logmanager

#endif
