#ifndef LOGMANAGER_CORE_LOG_DATA_SOURCE_H
#define LOGMANAGER_CORE_LOG_DATA_SOURCE_H

#include "core/log_record.h"

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace logmanager {

// Seam for replacing in-memory data with SQLite or a real-time tail source.
// A future SqlLogSource can implement this same paging and filtering interface.
class LogDataSource {
public:
    virtual ~LogDataSource() = default;
    virtual std::size_t filtered_count() const = 0;
    virtual std::vector<LogRecord> fetch_page(std::size_t offset, std::size_t limit) const = 0;
    virtual void apply_filter(const std::set<Level>& levels, const std::string& keyword,
                              const std::string& module) = 0;
    virtual void clear_filter() = 0;
};

class MemoryLogSource final : public LogDataSource {
public:
    explicit MemoryLogSource(std::vector<LogRecord> records);
    std::size_t filtered_count() const override;
    std::vector<LogRecord> fetch_page(std::size_t offset, std::size_t limit) const override;
    void apply_filter(const std::set<Level>& levels, const std::string& keyword,
                      const std::string& module) override;
    void clear_filter() override;
    const std::vector<LogRecord>& records() const noexcept { return records_; }
    std::vector<std::string> modules() const;

private:
    std::vector<LogRecord> records_;
    std::vector<LogRecord> filtered_;
};

}  // namespace logmanager

#endif
