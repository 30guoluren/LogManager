#include "log_table_model.h"

#include <QString>
#include <optional>

LogTableModel::LogTableModel(QObject* parent) : QAbstractTableModel(parent) {}

int LogTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() || !source_ ? 0 : static_cast<int>(source_->filtered_count());
}

int LogTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : 5;
}

QVariant LogTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || role != Qt::DisplayRole || index.row() < 0 ||
        !source_ || static_cast<std::size_t>(index.row()) >= source_->filtered_count()) {
        return {};
    }
    const auto row = static_cast<std::size_t>(index.row());
    if (row < base_offset_ || row >= base_offset_ + page_records_.size()) {
        base_offset_ = (row / page_size_) * page_size_;
        page_records_ = source_->fetch_page(base_offset_, page_size_);
    }
    const auto& record = page_records_[row - base_offset_];
    switch (index.column()) {
    case 0: return QString::fromStdString(record.timestamp);
    case 1: return QString::fromLatin1(logmanager::level_name(record.level));
    case 2: return QString::fromStdString(record.module);
    case 3: return QString::fromStdString(record.message);
    case 4: {
        const auto separator = record.source_file.find_last_of("/\\");
        const auto basename = separator == std::string::npos ? record.source_file : record.source_file.substr(separator + 1);
        return basename.empty() ? QStringLiteral("-") : QString::fromStdString(basename);
    }
    default: return {};
    }
}

QVariant LogTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal) {
        return {};
    }
    switch (section) {
    case 0: return QStringLiteral("时间");
    case 1: return QStringLiteral("等级");
    case 2: return QStringLiteral("模块");
    case 3: return QStringLiteral("消息");
    case 4: return QStringLiteral("来源文件");
    default: return {};
    }
}

void LogTableModel::setDataSource(std::shared_ptr<logmanager::LogDataSource> source) {
    beginResetModel();
    source_ = std::move(source);
    base_offset_ = static_cast<std::size_t>(-1);
    page_records_.clear();
    endResetModel();
}

void LogTableModel::refresh() {
    beginResetModel();
    base_offset_ = static_cast<std::size_t>(-1);
    page_records_.clear();
    endResetModel();
}

void LogTableModel::appendRows(std::size_t old_filtered_total) {
    // The monitor just committed a batch to the end of the data source. The view
    // shows the filtered result set, so only the rows after the caller's
    // pre-append filtered total are new here; a filter may keep every appended
    // row out, in which case nothing is inserted (and the view is left alone).
    const auto new_total = source_ ? source_->filtered_count() : 0;
    if (!source_ || new_total <= old_filtered_total) return;
    base_offset_ = static_cast<std::size_t>(-1);
    page_records_.clear();
    const int first = static_cast<int>(old_filtered_total);
    const int last = static_cast<int>(new_total) - 1;
    beginInsertRows(QModelIndex(), first, last);
    endInsertRows();
}

std::optional<logmanager::LogRecord> LogTableModel::record_at(int row) const {
    if (row < 0 || !source_ || static_cast<std::size_t>(row) >= source_->filtered_count()) return std::nullopt;
    const auto page_offset = (static_cast<std::size_t>(row) / page_size_) * page_size_;
    if (page_offset != base_offset_) {
        base_offset_ = page_offset;
        page_records_ = source_->fetch_page(base_offset_, page_size_);
    }
    const auto index = static_cast<std::size_t>(row) - base_offset_;
    return index < page_records_.size() ? std::optional<logmanager::LogRecord>(page_records_[index]) : std::nullopt;
}
