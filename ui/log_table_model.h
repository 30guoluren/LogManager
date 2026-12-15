#ifndef LOGMANAGER_UI_LOG_TABLE_MODEL_H
#define LOGMANAGER_UI_LOG_TABLE_MODEL_H

#include "core/log_record.h"

#include <QAbstractTableModel>
#include <QVariant>

#include <vector>

class LogTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit LogTableModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    void setRecords(std::vector<logmanager::LogRecord> records);
    const std::vector<logmanager::LogRecord>& records() const noexcept;

private:
    std::vector<logmanager::LogRecord> records_;
};

#endif  // LOGMANAGER_UI_LOG_TABLE_MODEL_H
