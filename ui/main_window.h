#ifndef LOGMANAGER_UI_MAIN_WINDOW_H
#define LOGMANAGER_UI_MAIN_WINDOW_H

#include "core/log_record.h"
#include "core/log_data_source.h"
#include "storage/sql_log_source.h"
#include "core/log_monitor.h"
#include "core/directory_monitor.h"

#include <QMainWindow>
#include <array>
#include <chrono>

#include <vector>
#include <optional>
#include "parser/log_format.h"

class QComboBox;
class QLineEdit;
class QLabel;
class LogTableModel;
class QTableView;
class QTimer;
class QToolButton;
class QCheckBox;
class QSystemTrayIcon;
class QTimer;
class QToolButton;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    bool runTraceSmoke();
    bool traceSmokeRenderOk() const { return trace_smoke_render_ok_; }

private slots:
    void openFile();
    void monitorDirectory();
    void stopMonitoring();
    void applyFilters();
    void archiveCleanup();
    void showTrace();
    void showTrend();
    void showCluster();
    void checkAlerts();

private:
    void updateModuleOptions();
    void updateStatistics();
    void refreshLiveStatistics();
    void startMonitor(const std::string& file, const QString& db_path, bool use_rdcw = true);
    void handleAppended(int count);
    void handleFileState(int status);
    void handleDirectoryAppended(int count);
    void handleDirectorySourceChanged(int added, int removed, const QString& newest_path);

    LogTableModel* model_;
    QTableView* table_;
    QLineEdit* search_edit_;
    QComboBox* level_combo_;
    QComboBox* module_combo_;
    QLabel* statistics_;
    QTimer* search_timer_;
    QToolButton* open_button_;
    QToolButton* directory_button_;
    QToolButton* stop_button_;
    QToolButton* trace_button_;
    QToolButton* cluster_button_;
    std::string selected_trace_id_;
    QSystemTrayIcon* tray_ = nullptr;
    QTimer* alert_timer_ = nullptr;
    QTimer* stats_refresh_timer_ = nullptr;
    bool stats_stale_ = false;
    std::size_t alert_threshold_ = 10;
    std::chrono::steady_clock::time_point last_alert_{};
    std::vector<logmanager::LogRecord> records_;
    std::vector<std::string> opened_paths_;
    std::size_t parse_error_count_ = 0;
    std::size_t directory_parse_errors_ = 0;
    bool directory_mode_ = false;
    std::optional<logmanager::RegexFormat> regex_format_;
    std::shared_ptr<logmanager::LogDataSource> data_source_;
    std::size_t total_records_ = 0;
    std::array<std::size_t, 6> level_counts_{};
    std::unique_ptr<logmanager::LogMonitor> monitor_;
    std::unique_ptr<logmanager::DirectoryMonitor> directory_monitor_;
    logmanager::MonitorSource directory_source_;
    int directory_file_count_ = 0;
    QString directory_activity_;
    bool follow_bottom_ = true;
    std::size_t paused_new_rows_ = 0;
    QString file_state_notice_;
    bool trace_smoke_render_ok_ = false;
};

#endif  // LOGMANAGER_UI_MAIN_WINDOW_H
