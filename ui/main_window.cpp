#include "main_window.h"

#include "core/log_reader.h"
#include "core/encoding.h"
#include "core/file_tailer.h"
#include "log_table_model.h"
#include "trace_waterfall_widget.h"
#include "cluster_dialog.h"
#include "parser/log_filter.h"
#include "parser/log_format.h"
#include "storage/sql_log_source.h"
#include "core/native_path.h"

#include <QComboBox>
#include <QCheckBox>
#include <QClipboard>
#include <QApplication>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QAbstractScrollArea>
#include <QTimer>
#include <QDateTime>
#include <QCloseEvent>
#include <QTimer>
#include <QMenu>
#include <QItemSelectionModel>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QDateTime>
#include <QFile>
#include <QTextStream>
#include <array>
#include <algorithm>
#include <QFileDialog>
#include <QFileInfo>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QStatusBar>
#include <QTableView>
#include <QToolBar>
#include <QToolButton>
#include <QTimer>
#include <QMetaObject>
#include <QPointer>
#include <QVBoxLayout>
#include <QScrollBar>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QClipboard>
#include <QApplication>
#include <sstream>

#include <set>
#include <utility>
#include <thread>

namespace {
constexpr int kSearchDebounceIntervalMs = 200;
// Live-monitoring statistics coalescing: the bottom bar refreshes at most once
// per interval, so monitor batches never block the UI on a heavy COUNT.
constexpr int kStatisticsDebounceIntervalMs = 250;
const char* level_label(logmanager::Level level) {
    switch (level) {
    case logmanager::Level::trace: return "TRACE";
    case logmanager::Level::debug: return "DEBUG";
    case logmanager::Level::info: return "INFO";
    case logmanager::Level::warn: return "WARN";
    case logmanager::Level::error: return "ERROR";
    case logmanager::Level::fatal: return "FATAL";
    }
    return "INFO";
}

class TrendChart final : public QWidget {
public:
    explicit TrendChart(std::vector<std::tuple<std::string, std::array<std::size_t, 6>>> data, QWidget* parent = nullptr)
        : QWidget(parent), data_(std::move(data)) { setMinimumSize(700, 380); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this); painter.fillRect(rect(), palette().base());
        if (data_.empty()) { painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("暂无数据")); return; }
        static const std::array<QColor,6> colors{QColor("#7f8c8d"),QColor("#3498db"),QColor("#2ecc71"),QColor("#f1c40f"),QColor("#e67e22"),QColor("#e74c3c")};
        static const std::array<const char*,6> names{"TRACE","DEBUG","INFO","WARN","ERROR","FATAL"};
        const int left=55, top=52, bottom=height()-38, right=width()-15;
        const auto chart_h=bottom-top, chart_w=right-left;
        std::size_t max_total=1; for (const auto& item:data_) { std::size_t sum=0; for(auto c:std::get<1>(item)) sum+=c; max_total=std::max(max_total,sum); }
        for (std::size_t i=0;i<6;++i) { const int x=left+static_cast<int>(i)*110; painter.fillRect(x,12,12,12,colors[i]); painter.drawText(x+17,23,names[i]); }
        painter.drawLine(left,top,left,bottom); painter.drawLine(left,bottom,right,bottom);
        const double slot=static_cast<double>(chart_w)/data_.size();
        for (std::size_t i=0;i<data_.size();++i) {
            int y=bottom; const auto& counts=std::get<1>(data_[i]);
            for(std::size_t level=0;level<6;++level) { const int h=static_cast<int>(static_cast<double>(counts[level])*chart_h/max_total); y-=h; painter.fillRect(left+static_cast<int>(i*slot)+1,y,std::max(1,static_cast<int>(slot)-2),h,colors[level]); }
            if (data_.size()<12 || i%std::max<std::size_t>(1,data_.size()/10)==0) painter.drawText(left+static_cast<int>(i*slot),bottom+18,QString::fromStdString(std::get<0>(data_[i]).substr(11)));
        }
    }
private: std::vector<std::tuple<std::string,std::array<std::size_t,6>>> data_;
};
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), model_(new LogTableModel(this)), table_(new QTableView(this)),
      search_edit_(new QLineEdit(this)), level_combo_(new QComboBox(this)),
      module_combo_(new QComboBox(this)), statistics_(new QLabel(this)),
      directory_button_(nullptr), stop_button_(nullptr), trace_button_(nullptr), cluster_button_(nullptr) {
    monitor_ = std::make_unique<logmanager::LogMonitor>();
    directory_monitor_ = std::make_unique<logmanager::DirectoryMonitor>();
    connect(monitor_.get(), &logmanager::LogMonitor::recordsAppended, this, &MainWindow::handleAppended, Qt::QueuedConnection);
    connect(monitor_.get(), &logmanager::LogMonitor::fileStateChanged, this, &MainWindow::handleFileState, Qt::QueuedConnection);
    connect(monitor_.get(), &logmanager::LogMonitor::monitorError, this, [this](const QString& message) {
        statusBar()->showMessage(QStringLiteral("监控错误: ") + message);
    }, Qt::QueuedConnection);
    connect(directory_monitor_.get(), &logmanager::DirectoryMonitor::rowsAppended,
            this, &MainWindow::handleDirectoryAppended, Qt::QueuedConnection);
    connect(directory_monitor_.get(), &logmanager::DirectoryMonitor::sourceChanged,
            this, &MainWindow::handleDirectorySourceChanged, Qt::QueuedConnection);
    connect(directory_monitor_.get(), &logmanager::DirectoryMonitor::monitorError, this, [this](const QString& message) {
        statusBar()->showMessage(QStringLiteral("监控错误: ") + message);
    }, Qt::QueuedConnection);
    connect(directory_monitor_.get(), &logmanager::DirectoryMonitor::parseErrorCount,
            this, [this](std::size_t total) {
                directory_parse_errors_ = total;
                if (auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_))
                    sql->invalidate_count();
                refreshLiveStatistics();
            }, Qt::QueuedConnection);
    setWindowTitle(QStringLiteral("LogManager"));
    resize(1000, 650);

    auto* toolbar = addToolBar(QStringLiteral("工具栏"));
    open_button_ = new QToolButton(toolbar);
    auto* open_button = open_button_;
    open_button->setText(QStringLiteral("打开文件"));
    toolbar->addWidget(open_button);
    connect(open_button, &QToolButton::clicked, this, &MainWindow::openFile);
    directory_button_ = new QToolButton(toolbar);
    directory_button_->setText(QStringLiteral("监控目录..."));
    toolbar->addWidget(directory_button_);
    connect(directory_button_, &QToolButton::clicked, this, &MainWindow::monitorDirectory);
    stop_button_ = new QToolButton(toolbar);
    stop_button_->setText(QStringLiteral("停止监控"));
    stop_button_->setVisible(false);
    toolbar->addWidget(stop_button_);
    connect(stop_button_, &QToolButton::clicked, this, &MainWindow::stopMonitoring);
    trace_button_ = new QToolButton(toolbar);
    trace_button_->setText(QStringLiteral("查看 trace 链路"));
    trace_button_->setEnabled(false);
    toolbar->addWidget(trace_button_);
    connect(trace_button_, &QToolButton::clicked, this, &MainWindow::showTrace);
    auto* trend_button = new QToolButton(toolbar); trend_button->setText(QStringLiteral("趋势")); toolbar->addWidget(trend_button);
    connect(trend_button, &QToolButton::clicked, this, &MainWindow::showTrend);
    cluster_button_ = new QToolButton(toolbar);
    cluster_button_->setText(QStringLiteral("聚类..."));
    cluster_button_->setEnabled(false);
    toolbar->addWidget(cluster_button_);
    connect(cluster_button_, &QToolButton::clicked, this, &MainWindow::showCluster);
    auto* archive_button = new QToolButton(toolbar);
    archive_button->setText(QStringLiteral("归档清理"));
    toolbar->addWidget(archive_button);
    connect(archive_button, &QToolButton::clicked, this, &MainWindow::archiveCleanup);
    auto* regex_button = new QToolButton(toolbar);
    regex_button->setText(QStringLiteral("高级格式"));
    toolbar->addWidget(regex_button);
    connect(regex_button, &QToolButton::clicked, this, [this] {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("高级正则格式"));
        auto* layout = new QVBoxLayout(&dialog);
        auto* pattern = new QLineEdit(&dialog);
        pattern->setPlaceholderText(QStringLiteral("(?P<timestamp>...)\\|(?P<level>...)\\|(?P<module>...)\\|(?P<message>...)"));
        if (regex_format_) pattern->setText(QString::fromStdString(regex_format_->regex_pattern));
        layout->addWidget(pattern);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        logmanager::RegexFormat candidate{pattern->text().toStdString(), {{"timestamp","timestamp"},{"level","level"},{"module","module"},{"message","message"}}};
        if (const auto error = logmanager::LogParser::validate_regex_format(candidate)) { statusBar()->showMessage(QString::fromStdString(*error)); return; }
        regex_format_ = std::move(candidate);
        records_.clear(); parse_error_count_ = 0;
        for (const auto& path : opened_paths_) {
            QFile file(QString::fromLocal8Bit(path.c_str()));
            if (!file.open(QIODevice::ReadOnly)) continue;
            const auto decoded = logmanager::to_utf8(file.readAll().toStdString());
            if (!decoded.mapped) continue;
            std::istringstream stream(decoded.utf8);
            auto result = logmanager::LogParser::parse_stream(stream, *regex_format_);
            parse_error_count_ += result.error_count;
            for (auto& record : result.records) { record.source_file = path; records_.push_back(std::move(record)); }
        }
        data_source_ = std::make_shared<logmanager::MemoryLogSource>(records_);
        model_->setDataSource(data_source_);
        updateModuleOptions(); applyFilters();
    });

    search_edit_->setPlaceholderText(QStringLiteral("搜索模块或消息"));
    search_edit_->setClearButtonEnabled(true);
    toolbar->addWidget(search_edit_);
    level_combo_->addItem(QStringLiteral("全部等级"), -1);
    level_combo_->addItem(QStringLiteral("TRACE 及以上"), static_cast<int>(logmanager::Level::trace));
    level_combo_->addItem(QStringLiteral("DEBUG 及以上"), static_cast<int>(logmanager::Level::debug));
    level_combo_->addItem(QStringLiteral("INFO 及以上"), static_cast<int>(logmanager::Level::info));
    level_combo_->addItem(QStringLiteral("WARN 及以上"), static_cast<int>(logmanager::Level::warn));
    level_combo_->addItem(QStringLiteral("ERROR 及以上"), static_cast<int>(logmanager::Level::error));
    level_combo_->addItem(QStringLiteral("FATAL 及以上"), static_cast<int>(logmanager::Level::fatal));
    toolbar->addWidget(level_combo_);
    module_combo_->addItem(QStringLiteral("全部模块"), QString{});
    toolbar->addWidget(module_combo_);

    search_timer_ = new QTimer(this);
    search_timer_->setSingleShot(true);
    search_timer_->setInterval(kSearchDebounceIntervalMs);
    connect(search_edit_, &QLineEdit::textChanged, search_timer_, qOverload<>(&QTimer::start));
    connect(search_timer_, &QTimer::timeout, this, &MainWindow::applyFilters);
    connect(level_combo_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::applyFilters);
    connect(module_combo_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::applyFilters);

    table_->setModel(model_);
    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        selected_trace_id_.clear();
        const auto indexes = table_->selectionModel()->selectedRows();
        const auto record = indexes.empty() ? std::nullopt : model_->record_at(indexes.front().row());
        trace_button_->setEnabled(record && !record->trace_id.empty());
        if (!record || record->trace_id.empty()) {
            if (record) statusBar()->showMessage(QStringLiteral("该行无 trace_id"));
            refreshLiveStatistics();
            return;
        }
        selected_trace_id_ = record->trace_id;
        if (const auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_))
            statusBar()->showMessage(QStringLiteral("trace %1 命中 %2 条").arg(QString::fromStdString(selected_trace_id_)).arg(sql->trace_count(selected_trace_id_)));
        // A monitor batch may have landed since the last label refresh; coalesced
        // here so the "当前" count in the bottom bar tracks the selected row.
        refreshLiveStatistics();
    });
    connect(table_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        auto* bar = table_->verticalScrollBar();
        if (value >= bar->maximum() - 1) {
            follow_bottom_ = true; paused_new_rows_ = 0;
            statusBar()->showMessage(QStringLiteral("跟随中"));
        } else follow_bottom_ = false;
    });
    table_->setAlternatingRowColors(true);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->horizontalHeader()->setStretchLastSection(true);
    setCentralWidget(table_);
    statusBar()->addPermanentWidget(statistics_, 1);
    tray_ = new QSystemTrayIcon(this);
    tray_->setIcon(QIcon::fromTheme(QStringLiteral("utilities-system-monitor")));
    auto* tray_menu = new QMenu(this);
    tray_menu->addAction(QStringLiteral("打开主窗口"), this, &QWidget::showNormal);
    auto* threshold_menu = tray_menu->addMenu(QStringLiteral("告警阈值"));
    for (const auto threshold : {10,50,100}) threshold_menu->addAction(QString::number(threshold), this, [this, threshold] { alert_threshold_=static_cast<std::size_t>(threshold); });
    tray_menu->addSeparator(); tray_menu->addAction(QStringLiteral("退出"), qApp, &QCoreApplication::quit);
    tray_->setContextMenu(tray_menu);
    if (tray_->icon().isNull()) { QPixmap pixmap(16,16); pixmap.fill(QColor("#e74c3c")); tray_->setIcon(QIcon(pixmap)); }
    tray_->show();
    alert_timer_ = new QTimer(this); alert_timer_->setInterval(30000); connect(alert_timer_, &QTimer::timeout, this, &MainWindow::checkAlerts); alert_timer_->start();
    stats_refresh_timer_ = new QTimer(this);
    stats_refresh_timer_->setSingleShot(true);
    stats_refresh_timer_->setInterval(kStatisticsDebounceIntervalMs);
    connect(stats_refresh_timer_, &QTimer::timeout, this, [this] {
        if (!stats_stale_) return;
        stats_stale_ = false;
        updateStatistics();
    });
    statusBar()->showMessage(QStringLiteral("就绪"));
    updateStatistics();
}

MainWindow::~MainWindow() { if (monitor_) monitor_->stop(); if (directory_monitor_) directory_monitor_->stop(); }

void MainWindow::showTrend() {
    std::string db_path;
    if (auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_)) {
        if (!opened_paths_.empty()) db_path = QStringLiteral("index_cache/%1.db").arg(QFileInfo(QString::fromLocal8Bit(opened_paths_.front().c_str())).completeBaseName()).toStdString();
        else if (!directory_source_.directory.empty()) {
            auto normalized = QString::fromLocal8Bit(logmanager::to_native_bytes(directory_source_.directory).c_str());
            const auto digest = QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
            db_path = QStringLiteral("index_cache/dirs/%1.db").arg(QString::fromLatin1(digest)).toStdString();
        }
    }
    if (db_path.empty()) { statusBar()->showMessage(QStringLiteral("请先打开已索引的日志")); return; }
    QDialog dialog(this); dialog.setWindowTitle(QStringLiteral("日志趋势")); dialog.resize(900,500);
    auto* layout=new QVBoxLayout(&dialog); auto* window=new QComboBox(&dialog);
    for (int n : {1,5,15,60}) window->addItem(QStringLiteral("最近 %1 分钟").arg(n),n);
    auto* chart=new QWidget(&dialog); layout->addWidget(window); layout->addWidget(chart);
    auto* chart_layout=new QVBoxLayout(chart); chart_layout->setContentsMargins(0,0,0,0);
    auto reload=[db_path,window,chart_layout,&dialog] {
        const auto minutes=window->currentData().toInt();
        const auto end=QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm").toStdString();
        const auto start=QDateTime::currentDateTime().addSecs(-minutes*60).toString("yyyy-MM-dd HH:mm").toStdString();
        logmanager::LogStorage storage(db_path); std::string error;
        if (!storage.init().empty()) return;
        auto data=storage.level_counts_by_minute(start,end,&error); if(!error.empty()) return;
        auto* old=chart_layout->takeAt(0); if(old) { delete old->widget(); delete old; }
        chart_layout->addWidget(new TrendChart(std::move(data),&dialog));
    };
    connect(window,qOverload<int>(&QComboBox::currentIndexChanged),&dialog,[reload](int){reload();}); reload(); dialog.exec();
}

void MainWindow::showCluster() {
    auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_);
    if (!sql) return;
    logmanager::ClusterQuery query;
    const int selected_level = level_combo_->currentData().toInt();
    if (selected_level >= 0) {
        const auto levels = logmanager::LogFilter::levels_at_or_above(
            static_cast<logmanager::Level>(selected_level));
        query.levels.reserve(levels.size());
        for (const auto level : levels) query.levels.push_back(static_cast<int>(level));
    }
    query.keyword = search_edit_->text().toStdString();
    query.module = module_combo_->currentData().toString().toStdString();
    ClusterDialog dialog(std::move(sql), std::move(query), this);
    dialog.exec();
}

void MainWindow::checkAlerts() {
    QString db_path;
    if (!opened_paths_.empty()) db_path=QStringLiteral("index_cache/%1.db").arg(QFileInfo(QString::fromLocal8Bit(opened_paths_.front().c_str())).completeBaseName());
    else if (!directory_source_.directory.empty()) {
        auto normalized = QString::fromLocal8Bit(logmanager::to_native_bytes(directory_source_.directory).c_str());
        const auto digest = QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
        db_path = QStringLiteral("index_cache/dirs/%1.db").arg(QString::fromLatin1(digest));
    }
    if (db_path.isEmpty()) return;
    logmanager::LogStorage storage(QFile::encodeName(db_path).toStdString()); if (!storage.init().empty()) return;
    const auto now=QDateTime::currentDateTime(); const auto start=now.addSecs(-60).toString("yyyy-MM-dd HH:mm:ss").toStdString();
    std::string error; const auto counts=storage.level_counts_by_minute(start,now.toString("yyyy-MM-dd HH:mm:ss").toStdString(),&error); if(!error.empty()) return;
    std::size_t severe=0; for(const auto& item:counts) severe+=std::get<1>(item)[static_cast<std::size_t>(logmanager::Level::error)]+std::get<1>(item)[static_cast<std::size_t>(logmanager::Level::fatal)];
    const auto steady=std::chrono::steady_clock::now(); if(severe<alert_threshold_ || (last_alert_.time_since_epoch().count()!=0 && steady-last_alert_<std::chrono::minutes(5))) return;
    last_alert_=steady;
    if(QSystemTrayIcon::isSystemTrayAvailable() && tray_->isVisible()) tray_->showMessage(QStringLiteral("LogManager 告警"),QStringLiteral("最近 1 分钟 ERROR+FATAL: %1").arg(severe),QSystemTrayIcon::Warning,10000);
    else qWarning("LogManager alert: recent ERROR+FATAL count %llu",static_cast<unsigned long long>(severe));
}

bool MainWindow::runTraceSmoke() {
    auto sql = std::make_shared<logmanager::SqlLogSource>();
    const auto path = (std::filesystem::temp_directory_path() / "logmanager-trace-smoke.db").string();
    // Multiple events across a real time span so the trace waterfall has
    // bars with distinct start/end geometry to paint (a single-row trace
    // would only exercise the point-event fallback path).
    std::vector<logmanager::LogRecord> rows{
        {"2026-01-01 00:00:00", logmanager::Level::info, "Smoke", "step one", {}, "smoke.log", "smoke-trace"},
        {"2026-01-01 00:00:05", logmanager::Level::warn, "Smoke", "step two", {}, "smoke.log", "smoke-trace"},
        {"2026-01-01 00:00:40", logmanager::Level::error, "Smoke", "step three", {}, "smoke.log", "smoke-trace"}};
    if (!sql->init(path, rows).empty()) return false;
    data_source_ = sql; model_->setDataSource(data_source_);
    table_->selectRow(0); selected_trace_id_ = "smoke-trace";
    QTimer::singleShot(0, this, [this] { showTrace(); });
    QTimer::singleShot(100, this, [this] {
        trace_smoke_render_ok_ = false;
        logmanager::TraceWaterfallWidget* waterfall = nullptr;
        for (auto* child : findChildren<QAbstractScrollArea*>()) {
            waterfall = dynamic_cast<logmanager::TraceWaterfallWidget*>(child);
            if (waterfall) break;
        }
        if (waterfall) {
            QPixmap pixmap(waterfall->size());
            if (!pixmap.isNull()) {
                pixmap.fill(Qt::transparent);
                waterfall->render(&pixmap);
                const auto image = pixmap.toImage();
                for (int y = 0; y < image.height() && !trace_smoke_render_ok_; ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        const auto pixel = image.pixelColor(x, y);
                        if (pixel.alpha() != 0 && pixel != QColor(Qt::white)) {
                            trace_smoke_render_ok_ = true;
                            break;
                        }
                    }
                }
            }
        }
        for (auto* child : findChildren<QDialog*>())
            if (child->isVisible()) child->accept();
    });
    return true;
}

void MainWindow::startMonitor(const std::string& file, const QString& db_path, bool use_rdcw) {
    directory_monitor_->stop();
    if (!monitor_->start(logmanager::native_path(file), QFile::encodeName(db_path).toStdString(),
                         regex_format_ ? logmanager::ParseFormat::Text : logmanager::detect_format(file),
                         regex_format_, use_rdcw)) {
        statusBar()->showMessage(QStringLiteral("无法启动文件跟随: ") + QString::fromStdString(file));
        return;
    }
    paused_new_rows_ = 0; follow_bottom_ = true; file_state_notice_.clear();
    if (directory_monitor_) directory_monitor_->stop();
    stop_button_->setVisible(true);
    statusBar()->showMessage(QStringLiteral("跟随中: %1").arg(QString::fromStdString(file)));
}

void MainWindow::stopMonitoring() {
    monitor_->stop();
    directory_monitor_->stop();
    directory_mode_ = false;
    directory_parse_errors_ = 0;
    stop_button_->setVisible(false);
    statusBar()->showMessage(QStringLiteral("监控已停止"));
}

void MainWindow::monitorDirectory() {
    const auto directory = QFileDialog::getExistingDirectory(this, QStringLiteral("选择监控目录"));
    if (directory.isEmpty()) return;
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("目录监控设置"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* glob = new QLineEdit(QStringLiteral("*"), &dialog);
    glob->setPlaceholderText(QStringLiteral("Glob（留空匹配全部）"));
    auto* recursive = new QCheckBox(QStringLiteral("递归监控子目录"), &dialog);
    auto* format = new QComboBox(&dialog);
    format->addItem(QStringLiteral("自动检测"), -1);
    format->addItem(QStringLiteral("Text"), static_cast<int>(logmanager::ParseFormat::Text));
    format->addItem(QStringLiteral("JSON"), static_cast<int>(logmanager::ParseFormat::Json));
    format->addItem(QStringLiteral("CSV"), static_cast<int>(logmanager::ParseFormat::Csv));
    if (!opened_paths_.empty()) {
        const auto index = format->findData(static_cast<int>(logmanager::detect_format(opened_paths_.back())));
        if (index >= 0) format->setCurrentIndex(index);
    }
    auto* use_regex = new QCheckBox(QStringLiteral("使用当前高级正则格式"), &dialog);
    use_regex->setEnabled(regex_format_.has_value());
    use_regex->setChecked(regex_format_.has_value());
    auto* from_beginning = new QCheckBox(QStringLiteral("从文件开头重新摄入（一次性；平时断点续传）"), &dialog);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(new QLabel(QStringLiteral("文件名 Glob 模式:"), &dialog));
    layout->addWidget(glob); layout->addWidget(recursive);
    layout->addWidget(new QLabel(QStringLiteral("解析格式:"), &dialog));
    layout->addWidget(format); layout->addWidget(use_regex); layout->addWidget(from_beginning); layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;

    monitor_->stop(); directory_monitor_->stop();
    directory_source_ = {logmanager::native_path(QFile::encodeName(directory).toStdString()),
                         glob->text().toStdString(), recursive->isChecked()};
    QDir().mkpath(QStringLiteral("index_cache/dirs"));
    auto normalized = QDir(directory).canonicalPath();
    if (normalized.isEmpty()) normalized = QDir(directory).absolutePath();
    const auto digest = QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    const auto db_path = QStringLiteral("index_cache/dirs/%1.db").arg(QString::fromLatin1(digest));
    auto sql_source = std::make_shared<logmanager::SqlLogSource>();
    const auto open_error = sql_source->open(QFile::encodeName(db_path).toStdString());
    if (!open_error.empty()) { statusBar()->showMessage(QString::fromStdString(open_error)); return; }
    data_source_ = sql_source;
    records_.clear(); parse_error_count_ = 0;
    total_records_ = sql_source->total_count(); level_counts_ = sql_source->total_level_counts();
    model_->setDataSource(data_source_); updateModuleOptions(); applyFilters();
    auto parse_format = static_cast<logmanager::ParseFormat>(format->currentData().toInt());
    if (format->currentData().toInt() < 0) {
        const auto paths = logmanager::enumerate(directory_source_);
        parse_format = paths.empty() ? logmanager::ParseFormat::Text
            : logmanager::detect_format(logmanager::to_native_bytes(paths.front()));
    }
    const bool custom_regex = use_regex->isChecked();
    if (!directory_monitor_->start(directory_source_, QFile::encodeName(db_path).toStdString(),
                                   custom_regex ? logmanager::ParseFormat::Text : parse_format,
                                   custom_regex ? regex_format_ : std::nullopt, true,
                                   from_beginning->isChecked())) {
        statusBar()->showMessage(QStringLiteral("无法启动目录监控: ") + directory); return;
    }
    if (from_beginning->isChecked())
        statusBar()->showMessage(QStringLiteral("从开头重新摄入: ") + directory);
    directory_mode_ = true;
    directory_parse_errors_ = 0;
    directory_file_count_ = static_cast<int>(logmanager::enumerate(directory_source_).size());
    directory_activity_.clear(); paused_new_rows_ = 0; follow_bottom_ = true;
    stop_button_->setVisible(true);
    const auto pattern = glob->text().isEmpty() ? QStringLiteral("*") : glob->text();
    statusBar()->showMessage(QStringLiteral("监控目录: %1 (%2, %3 个文件)").arg(directory, pattern).arg(directory_file_count_));
}

void MainWindow::handleDirectoryAppended(int count) {
    handleAppended(count);
    const auto pattern = directory_source_.glob.empty() ? QStringLiteral("*") : QString::fromStdString(directory_source_.glob);
    statusBar()->showMessage(QStringLiteral("监控目录: %1 (%2, %3 个文件)%4")
        .arg(QString::fromLocal8Bit(logmanager::to_native_bytes(directory_source_.directory).c_str()), pattern)
        .arg(directory_file_count_)
        .arg(directory_activity_.isEmpty() ? QString() : QStringLiteral(" | 活动: ") + directory_activity_));
}

void MainWindow::handleDirectorySourceChanged(int added, int removed, const QString& newest_path) {
    directory_file_count_ = std::max(0, directory_file_count_ + added - removed);
    directory_activity_ = newest_path.isEmpty() ? QString() : QFileInfo(newest_path).fileName();
    const auto pattern = directory_source_.glob.empty() ? QStringLiteral("*") : QString::fromStdString(directory_source_.glob);
    statusBar()->showMessage(QStringLiteral("监控目录: %1 (%2, %3 个文件)%4")
        .arg(QString::fromLocal8Bit(logmanager::to_native_bytes(directory_source_.directory).c_str()), pattern)
        .arg(directory_file_count_)
        .arg(directory_activity_.isEmpty() ? QString() : QStringLiteral(" | 活动: ") + directory_activity_));
    if (auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_)) {
        sql->invalidate_count(); updateModuleOptions(); model_->refresh(); updateStatistics();
    }
}

void MainWindow::showTrace() {
    const auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_);
    if (!sql || selected_trace_id_.empty()) { statusBar()->showMessage(QStringLiteral("该行无 trace_id")); return; }
    const auto trace = selected_trace_id_;
    const auto total = sql->trace_count(trace);
    const auto files = sql->trace_source_file_count(trace);
    auto rows = sql->query_by_trace(trace, 0, total);
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Trace 链路: ") + QString::fromStdString(trace));
    dialog.resize(1000, 600);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(QStringLiteral("trace_id: %1 | 命中 %2 条 | 涉及 %3 个文件")
        .arg(QString::fromStdString(trace)).arg(total).arg(files), &dialog));
    auto* waterfall = new logmanager::TraceWaterfallWidget(rows, &dialog);
    layout->addWidget(waterfall);
    auto* table = new QTableWidget(static_cast<int>(rows.size()), 5, &dialog);
    table->setHorizontalHeaderLabels({QStringLiteral("时间"), QStringLiteral("等级"), QStringLiteral("模块"), QStringLiteral("消息"), QStringLiteral("来源文件")});
    QStringList exported;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        const auto separator = row.source_file.find_last_of("/\\");
        const auto basename = separator == std::string::npos ? row.source_file : row.source_file.substr(separator + 1);
        const auto timestamp = QString::fromStdString(row.timestamp);
        const auto level = QString::fromLatin1(logmanager::level_name(row.level));
        const auto module = QString::fromStdString(row.module);
        const auto message = QString::fromStdString(row.message);
        table->setItem(static_cast<int>(i), 0, new QTableWidgetItem(timestamp));
        table->setItem(static_cast<int>(i), 1, new QTableWidgetItem(level));
        table->setItem(static_cast<int>(i), 2, new QTableWidgetItem(module));
        table->setItem(static_cast<int>(i), 3, new QTableWidgetItem(message));
        table->setItem(static_cast<int>(i), 4, new QTableWidgetItem(QString::fromStdString(basename)));
        exported << QStringLiteral("%1 [%2] [%3] %4").arg(timestamp, level, module, message);
    }
    table->setSortingEnabled(false);
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table);
    auto* actions = new QHBoxLayout();
    auto* copy = new QToolButton(&dialog); copy->setText(QStringLiteral("复制全部"));
    auto* save = new QToolButton(&dialog); save->setText(QStringLiteral("导出 txt"));
    auto* close = new QToolButton(&dialog); close->setText(QStringLiteral("关闭"));
    actions->addWidget(copy); actions->addWidget(save); actions->addStretch(); actions->addWidget(close);
    layout->addLayout(actions);
    const auto text = exported.join('\n');
    connect(copy, &QToolButton::clicked, &dialog, [text] { QApplication::clipboard()->setText(text); });
    connect(save, &QToolButton::clicked, &dialog, [&dialog, text] {
        const auto path = QFileDialog::getSaveFileName(&dialog, QStringLiteral("导出 trace 链路"), {}, QStringLiteral("Text files (*.txt)"));
        if (path.isEmpty()) return;
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) file.write(text.toUtf8());
    });
    connect(close, &QToolButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
}

void MainWindow::handleAppended(int count) {
    // Incremental view update instead of beginResetModel(): a full reset repaints
    // every visible row on every monitor batch, which is what made the table
    // stutter during live monitoring. New rows land at the filtered tail only.
    const std::size_t old_total = model_->rowCount();  // still the pre-append cached count
    if (auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_)) {
        sql->invalidate_count();
    }
    if (count > 0) model_->appendRows(old_total);
    refreshLiveStatistics();
    if (follow_bottom_) {
        table_->scrollToBottom();
        statusBar()->showMessage(QStringLiteral("跟随中"));
    } else {
        paused_new_rows_ += static_cast<std::size_t>(count);
        statusBar()->showMessage(QStringLiteral("已暂停跟随(新 %1 条)").arg(paused_new_rows_));
    }
    if (!file_state_notice_.isEmpty()) statusBar()->showMessage(file_state_notice_);
}

void MainWindow::refreshLiveStatistics() {
    // The status label would otherwise run a full filtered COUNT + 6-way level
    // count on every monitor batch. Coalesce with a single-shot timer: a batch
    // that arrives while the timer is running just restarts it, so at most one
    // refresh runs per interval and the table never blocks on a heavy COUNT.
    stats_stale_ = true;
    if (stats_refresh_timer_) stats_refresh_timer_->start();
}

void MainWindow::updateStatistics() {
    if (auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_)) {
        std::string error;
        total_records_ = sql->total_count(&error);
        level_counts_ = sql->total_level_counts(&error);
    } else if (auto memory = std::dynamic_pointer_cast<logmanager::MemoryLogSource>(data_source_)) {
        total_records_ = memory->records().size();
        level_counts_.fill(0);
        for (const auto& record : memory->records()) ++level_counts_[static_cast<std::size_t>(record.level)];
    }
    std::array<qulonglong, 6> counts{};
    for (std::size_t i=0;i<counts.size();++i) counts[i]=level_counts_[i];
    statistics_->setText(
        QStringLiteral("总行数 %1 | 当前 %2 | TRACE %3 DEBUG %4 INFO %5 WARN %6 ERROR %7 FATAL %8")
            .arg(static_cast<qulonglong>(total_records_))
            .arg(static_cast<qulonglong>(data_source_ ? data_source_->filtered_count() : 0))
            .arg(counts[0]).arg(counts[1]).arg(counts[2]).arg(counts[3]).arg(counts[4]).arg(counts[5]) +
            QStringLiteral(" | 解析错误 %1").arg(static_cast<qulonglong>(parse_error_count_)) +
            (directory_mode_
                 ? QStringLiteral(" | 目录监控解析错误 %1").arg(static_cast<qulonglong>(directory_parse_errors_))
                 : QStringLiteral()));
}

void MainWindow::handleFileState(int status) {
    const auto truncated = static_cast<int>(logmanager::TailerState::Status::Truncated);
    const auto replaced = static_cast<int>(logmanager::TailerState::Status::Replaced);
    if (status == truncated) {
        file_state_notice_ = QStringLiteral("文件被截断, 已从头重新跟踪");
    } else if (status == replaced) {
        file_state_notice_ = QStringLiteral("文件被替换, 已重新跟踪");
    } else {
        return;
    }
    if (auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_)) {
        sql->invalidate_count();
        total_records_ = 0;
        level_counts_.fill(0);
    }
    model_->refresh();
    updateStatistics();
    statusBar()->showMessage(file_state_notice_);
}

void MainWindow::openFile() {
    monitor_->stop();
    directory_monitor_->stop();
    directory_mode_ = false;
    directory_parse_errors_ = 0;
    stop_button_->setVisible(false);
    const auto paths = QFileDialog::getOpenFileNames(
        this, QStringLiteral("打开日志文件"), {}, QStringLiteral("日志文件 (*.log *.txt *.json *.csv);;所有文件 (*)"));
    if (paths.isEmpty()) {
        return;
    }
    const auto source_path = QFile::encodeName(paths.front()).toStdString();
    const auto source_mtime = QFileInfo(paths.front()).lastModified().toMSecsSinceEpoch();
    QDir().mkpath(QStringLiteral("index_cache"));
    const auto cached_db = QStringLiteral("index_cache/%1.db").arg(QFileInfo(paths.front()).completeBaseName());
    QFile cached_meta(cached_db + QStringLiteral(".source"));
    if (QFileInfo::exists(cached_db) && cached_meta.open(QIODevice::ReadOnly) &&
        QString::fromUtf8(cached_meta.readAll()).trimmed() == QStringLiteral("%1|%2").arg(QString::fromStdString(source_path)).arg(source_mtime)) {
        auto reused = std::make_shared<logmanager::SqlLogSource>();
        const auto reuse_error = reused->open(QFile::encodeName(cached_db).toStdString());
        if (reuse_error.empty()) {
            opened_paths_.clear();
            for (const auto& path : paths) opened_paths_.push_back(QFile::encodeName(path).toStdString());
            records_.clear(); level_counts_.fill(0); parse_error_count_ = 0;
            data_source_ = reused; total_records_ = reused->filtered_count();
            model_->setDataSource(data_source_); updateModuleOptions(); applyFilters();
            startMonitor(source_path, cached_db);
            statusBar()->showMessage(QStringLiteral("复用索引 (%1 条)").arg(total_records_));
            return;
        }
    }
    records_.clear();
    opened_paths_.clear();
    parse_error_count_ = 0;
    int failures = 0;
    for (const auto& path : paths) {
        const auto native_path = QFile::encodeName(path).toStdString();
        opened_paths_.push_back(native_path);
        auto result = logmanager::LogReader::load_file(native_path, regex_format_ ? logmanager::ParseFormat::Text : logmanager::detect_format(native_path));
        if (!result.ok) { ++failures; continue; }
        if (regex_format_) {
            QFile file(path); if (!file.open(QIODevice::ReadOnly)) { ++failures; continue; }
            const auto decoded = logmanager::to_utf8(file.readAll().toStdString());
            std::istringstream stream(decoded.utf8);
            result.parse_result = logmanager::LogParser::parse_stream(stream, *regex_format_);
            for (auto& rec : result.parse_result.records) rec.source_file = native_path;
        }
        parse_error_count_ += result.parse_result.error_count;
        records_.insert(records_.end(),
                        std::make_move_iterator(result.parse_result.records.begin()),
                        std::make_move_iterator(result.parse_result.records.end()));
    }
    total_records_ = records_.size(); level_counts_.fill(0);
    for (const auto& rec : records_) ++level_counts_[static_cast<std::size_t>(rec.level)];
    updateModuleOptions();
    const auto db_path = cached_db; // NOLINT(performance-unnecessary-copy-initialization): captured by the detached worker.
    auto sql_source = std::make_shared<logmanager::SqlLogSource>();
    QElapsedTimer timer; timer.start();
    const auto meta_path = db_path + QStringLiteral(".source");
    auto records = std::move(records_);
    const auto count = records.size();
    open_button_->setEnabled(false);
    statusBar()->showMessage(QStringLiteral("正在索引 %1 条…").arg(count));
    QPointer<MainWindow> guard(this);
    std::thread([guard, sql_source, records, db_path, meta_path, source_path, source_mtime, count, timer]() mutable {
        const auto index_error = sql_source->init(QFile::encodeName(db_path).toStdString(), records);
        const auto elapsed = timer.elapsed();
        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, sql_source, records=std::move(records), index_error, db_path, meta_path, source_path, source_mtime, count, elapsed]() mutable {
            if (!guard) return;
            guard->open_button_->setEnabled(true);
            if (index_error.empty()) {
                QFile meta_out(meta_path);
                if (meta_out.open(QIODevice::WriteOnly | QIODevice::Truncate)) meta_out.write(QStringLiteral("%1|%2").arg(QString::fromStdString(source_path)).arg(source_mtime).toUtf8());
                guard->data_source_ = sql_source;
                guard->records_.clear(); guard->total_records_=count;
                guard->statusBar()->showMessage(QStringLiteral("已索引 %1 条 (%2 ms)").arg(count).arg(elapsed));
            } else {
                guard->records_ = records;
                guard->data_source_ = std::make_shared<logmanager::MemoryLogSource>(std::move(records));
                guard->statusBar()->showMessage(QStringLiteral("SQLite 索引失败，使用内存数据源: %1").arg(QString::fromStdString(index_error)));
            }
            guard->model_->setDataSource(guard->data_source_);
            guard->updateModuleOptions(); guard->applyFilters();
            if (index_error.empty() && !guard->opened_paths_.empty()) guard->startMonitor(guard->opened_paths_.back(), db_path);
        }, Qt::QueuedConnection);
    }).detach();
    if (failures) statusBar()->showMessage(QStringLiteral("%1 个文件失败；正在索引 %2 条…").arg(failures).arg(count));
}

void MainWindow::archiveCleanup() {
    if (opened_paths_.empty()) { statusBar()->showMessage(QStringLiteral("请先打开日志文件")); return; }
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("归档清理时间范围"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* start = new QLineEdit(&dialog);
    auto* end = new QLineEdit(&dialog);
    start->setPlaceholderText(QStringLiteral("起始 YYYY-MM-DD HH:MM:SS"));
    end->setPlaceholderText(QStringLiteral("结束 YYYY-MM-DD HH:MM:SS"));
    layout->addWidget(start); layout->addWidget(end);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;
    const auto begin = start->text().toStdString();
    const auto finish = end->text().toStdString();
    const auto db_path = QStringLiteral("index_cache/%1.db").arg(QFileInfo(QString::fromLocal8Bit(opened_paths_.front().c_str())).completeBaseName());
    logmanager::LogStorage storage(QFile::encodeName(db_path).toStdString());
    auto error = storage.init();
    if (!error.empty()) { statusBar()->showMessage(QString::fromStdString(error)); return; }
    const auto exported = storage.export_range(begin, finish, &error);
    if (!error.empty()) { statusBar()->showMessage(QString::fromStdString(error)); return; }
    const auto clean = [](std::string value) { for (char& ch : value) if (ch == ':' || ch == '/' || ch == '\\' || ch == ' ') ch = '_'; return value; };
    const auto archive_path = QStringLiteral("index_cache/archive_%1_%2.log").arg(QString::fromStdString(clean(begin)), QString::fromStdString(clean(finish)));
    QFile file(archive_path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) { statusBar()->showMessage(file.errorString()); return; }
    QTextStream output(&file);
    for (const auto& record : exported) output << QString::fromStdString(record.timestamp) << " [" << level_label(record.level) << "] [" << QString::fromStdString(record.module) << "] " << QString::fromStdString(record.message) << '\n';
    output.flush();
    if (output.status() != QTextStream::Ok || file.error() != QFileDevice::NoError) { statusBar()->showMessage(file.errorString()); return; }
    file.close();
    // Export and flush the archive before deleting from SQLite; this favors recoverability over atomic cross-file transactions.
    if (!storage.delete_range(begin, finish, &error)) { statusBar()->showMessage(QString::fromStdString(error)); return; }
    statusBar()->showMessage(QStringLiteral("归档 %1 条到 %2").arg(exported.size()).arg(archive_path));
}

void MainWindow::updateModuleOptions() {
    const auto previous = module_combo_->currentData().toString();
    std::set<QString> modules;
    if (auto memory = std::dynamic_pointer_cast<logmanager::MemoryLogSource>(data_source_))
        for (const auto& module : memory->modules()) modules.insert(QString::fromStdString(module));
    else if (auto sql = std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_))
        for (const auto& module : sql->modules()) modules.insert(QString::fromStdString(module));

    module_combo_->blockSignals(true);
    module_combo_->clear();
    module_combo_->addItem(QStringLiteral("全部模块"), QString{});
    for (const auto& module : modules) {
        module_combo_->addItem(module, module);
    }
    const auto index = module_combo_->findData(previous);
    module_combo_->setCurrentIndex(index >= 0 ? index : 0);
    module_combo_->blockSignals(false);
}

void MainWindow::applyFilters() {
    std::set<logmanager::Level> levels;
    const int level = level_combo_->currentData().toInt();
    if (level >= 0) {
        levels = logmanager::LogFilter::levels_at_or_above(
            static_cast<logmanager::Level>(level));
    }
    const auto module = module_combo_->currentData().toString().toStdString();
    if (data_source_) {
        data_source_->apply_filter(levels, search_edit_->text().toStdString(), module);
        model_->refresh();
    }
    if (cluster_button_)
        cluster_button_->setEnabled(static_cast<bool>(std::dynamic_pointer_cast<logmanager::SqlLogSource>(data_source_)));
    updateStatistics();
}

