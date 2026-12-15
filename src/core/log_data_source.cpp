#include "core/log_data_source.h"

#include "parser/log_filter.h"

#include <algorithm>

namespace logmanager {

MemoryLogSource::MemoryLogSource(std::vector<LogRecord> records)
    : records_(std::move(records)), filtered_(records_) {}

std::size_t MemoryLogSource::filtered_count() const { return filtered_.size(); }

std::vector<LogRecord> MemoryLogSource::fetch_page(std::size_t offset, std::size_t limit) const {
    if (offset >= filtered_.size() || limit == 0) return {};
    const auto end = offset + std::min(limit, filtered_.size() - offset);
    return {filtered_.begin() + static_cast<std::ptrdiff_t>(offset),
            filtered_.begin() + static_cast<std::ptrdiff_t>(end)};
}

void MemoryLogSource::apply_filter(const std::set<Level>& levels, const std::string& keyword,
                                   const std::string& module) {
    filtered_ = LogFilter::filter(records_, levels, keyword, module);
}

void MemoryLogSource::clear_filter() { filtered_ = records_; }

std::vector<std::string> MemoryLogSource::modules() const {
    std::set<std::string> unique;
    for (const auto& record : records_) unique.insert(record.module);
    return {unique.begin(), unique.end()};
}

}  // namespace logmanager
