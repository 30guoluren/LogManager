#include "storage/sql_log_source.h"

#include <filesystem>

namespace logmanager {

std::string SqlLogSource::init(const std::string& db_path, const std::vector<LogRecord>& records) {
    std::error_code filesystem_error;
    std::filesystem::remove(db_path, filesystem_error);
    storage_ = std::make_unique<LogStorage>(db_path);
    error_ = storage_->init();
    count_valid_ = false;
    if (!error_.empty()) return error_;
    storage_->import_records(records, &error_);
    return error_;
}

std::string SqlLogSource::open(const std::string& db_path) {
    storage_ = std::make_unique<LogStorage>(db_path);
    error_ = storage_->init();
    count_valid_ = false;
    return error_;
}

std::array<std::size_t, 6> SqlLogSource::total_level_counts(std::string* error) const {
    return storage_ ? storage_->level_counts(error) : std::array<std::size_t, 6>{};
}

std::size_t SqlLogSource::total_count(std::string* error) const {
    return storage_ ? storage_->count_total({}, {}, {}, error) : 0;
}

std::size_t SqlLogSource::filtered_count() const {
    if (!storage_) return 0;
    if (!count_valid_) { cached_count_ = storage_->count_total(levels_, keyword_, module_, &error_); ++count_query_calls_; count_valid_ = true; }
    return cached_count_;
}

std::vector<LogRecord> SqlLogSource::fetch_page(std::size_t offset, std::size_t limit) const {
    return storage_ ? storage_->query_page(offset, limit, levels_, keyword_, module_, &error_)
                    : std::vector<LogRecord>{};
}

void SqlLogSource::apply_filter(const std::set<Level>& levels, const std::string& keyword,
                                const std::string& module) {
    levels_ = levels; keyword_ = keyword; module_ = module; count_valid_ = false;
}

void SqlLogSource::clear_filter() { levels_.clear(); keyword_.clear(); module_.clear(); count_valid_ = false; }

std::vector<std::string> SqlLogSource::modules() const {
    return storage_ ? storage_->distinct_modules(&error_) : std::vector<std::string>{};
}

std::vector<LogRecord> SqlLogSource::query_by_trace(const std::string& trace, std::size_t offset, std::size_t limit) const {
    return storage_ ? storage_->query_by_trace(trace, offset, limit, &error_) : std::vector<LogRecord>{};
}

std::size_t SqlLogSource::trace_count(const std::string& trace) const {
    return storage_ ? storage_->trace_count(trace, &error_) : 0;
}

std::size_t SqlLogSource::trace_source_file_count(const std::string& trace) const {
    return storage_ ? storage_->trace_source_file_count(trace, &error_) : 0;
}

}  // namespace logmanager
