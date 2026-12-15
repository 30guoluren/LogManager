#ifndef LOGMANAGER_UI_MAIN_WINDOW_H
#define LOGMANAGER_UI_MAIN_WINDOW_H

#include "core/log_record.h"
#include "core/log_data_source.h"

#include <QMainWindow>

#include <vector>
#include <optional>
#include "parser/log_format.h"

class QComboBox;
class QLineEdit;
class QLabel;
class LogTableModel;
class QTableView;
class QTimer;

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
    QTimer* search_timer_;
    QTimer* search_timer_;
    std::vector<logmanager::LogRecord> records_;
    std::vector<std::string> opened_paths_;
    std::size_t parse_error_count_ = 0;
    std::optional<logmanager::RegexFormat> regex_format_;
    std::shared_ptr<logmanager::MemoryLogSource> data_source_;
};

#endif  // LOGMANAGER_UI_MAIN_WINDOW_H
