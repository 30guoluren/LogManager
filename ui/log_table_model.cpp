#include "log_table_model.h"

#include <QString>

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
    case 1:
        switch (record.level) {
        case logmanager::Level::trace: return QStringLiteral("TRACE");
        case logmanager::Level::debug: return QStringLiteral("DEBUG");
        case logmanager::Level::info: return QStringLiteral("INFO");
        case logmanager::Level::warn: return QStringLiteral("WARN");
        case logmanager::Level::error: return QStringLiteral("ERROR");
        case logmanager::Level::fatal: return QStringLiteral("FATAL");
        }
        return {};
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
