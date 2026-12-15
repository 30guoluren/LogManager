#include "storage/log_storage.h"

#include <sqlite3.h>

namespace logmanager {

std::vector<LogRecord> LogStorage::export_range(const std::string& start, const std::string& end,
                                                std::string* error) const {
    std::vector<std::vector<SqlValue>> rows;
    const auto message = db_->query(
        "SELECT timestamp,level,module,message,source_file FROM logs WHERE timestamp>=? AND timestamp<=? ORDER BY timestamp",
        {start, end}, rows);
    std::vector<LogRecord> records;
    if (message.empty()) {
        for (const auto& row : rows) {
            records.push_back({std::get<std::string>(row[0]),
                               static_cast<Level>(std::get<std::int64_t>(row[1])),
                               std::get<std::string>(row[2]), std::get<std::string>(row[3]), {},
                               std::get<std::string>(row[4])});
        }
    }
    if (error) *error = message;
    return records;
}

bool LogStorage::delete_range(const std::string& start, const std::string& end, std::string* error) {
    SqliteDb::Statement statement;
    std::string message = db_->prepare("DELETE FROM logs WHERE timestamp>=? AND timestamp<=?", statement);
    if (message.empty()) message = statement.bind(1, start);
    if (message.empty()) message = statement.bind(2, end);
    if (message.empty() && statement.step() != SQLITE_DONE) message = db_->error();
    if (error) *error = message;
    return message.empty();
}

}  // namespace logmanager
