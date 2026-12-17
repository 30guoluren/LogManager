#ifndef LOGMANAGER_UI_LOG_TABLE_MODEL_H
#define LOGMANAGER_UI_LOG_TABLE_MODEL_H

#include "core/log_data_source.h"

#include <QAbstractTableModel>
#include <QVariant>

#include <vector>
#include <memory>

class LogTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit LogTableModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    void setDataSource(std::shared_ptr<logmanager::LogDataSource> source);
    void refresh();
    // Live-monitoring append: the monitor's batch landed at the end of the filtered
    // result set. Instead of beginResetModel() (a full table repaint that stutters on
    // large views), insert only the new tail rows; data() refetches lazily on demand.
    // Pass the view's filtered total from BEFORE the append so the inserted range is
    // exact (a filter can keep every appended row out, in which case nothing inserts).
    void appendRows(std::size_t old_filtered_total);
    std::optional<logmanager::LogRecord> record_at(int row) const;

private:
    std::shared_ptr<logmanager::LogDataSource> source_;
    mutable std::size_t base_offset_ = static_cast<std::size_t>(-1);
    mutable std::vector<logmanager::LogRecord> page_records_;
    static constexpr std::size_t page_size_ = 64;
};

#endif  // LOGMANAGER_UI_LOG_TABLE_MODEL_H
