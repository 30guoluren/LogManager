#ifndef LOGMANAGER_UI_MAIN_WINDOW_H
#define LOGMANAGER_UI_MAIN_WINDOW_H

#include "core/log_record.h"

#include <QMainWindow>

#include <vector>

class QComboBox;
class QLineEdit;
class QLabel;
class LogTableModel;
class QTableView;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

private slots:
    void openFile();
    void applyFilters();

private:
    void updateModuleOptions();
    void updateStatistics(const std::vector<logmanager::LogRecord>& filtered);

    LogTableModel* model_;
    QTableView* table_;
    QLineEdit* search_edit_;
    QComboBox* level_combo_;
    QComboBox* module_combo_;
    QLabel* statistics_;
    std::vector<logmanager::LogRecord> records_;
};

#endif  // LOGMANAGER_UI_MAIN_WINDOW_H
