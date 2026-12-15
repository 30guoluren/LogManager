#include "main_window.h"

#include "core/log_reader.h"
#include "log_table_model.h"
#include "parser/log_filter.h"

#include <QComboBox>
#include <array>
#include <QFile>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QStatusBar>
#include <QTableView>
#include <QToolBar>
#include <QToolButton>

#include <set>
#include <utility>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), model_(new LogTableModel(this)), table_(new QTableView(this)),
      search_edit_(new QLineEdit(this)), level_combo_(new QComboBox(this)),
      module_combo_(new QComboBox(this)), statistics_(new QLabel(this)) {
    setWindowTitle(QStringLiteral("LogManager"));
    resize(1000, 650);

    auto* toolbar = addToolBar(QStringLiteral("工具栏"));
    auto* open_button = new QToolButton(toolbar);
    open_button->setText(QStringLiteral("打开文件"));
    toolbar->addWidget(open_button);
    connect(open_button, &QToolButton::clicked, this, &MainWindow::openFile);

    search_edit_->setPlaceholderText(QStringLiteral("搜索模块或消息"));
    search_edit_->setClearButtonEnabled(true);
    toolbar->addWidget(search_edit_);
    level_combo_->addItem(QStringLiteral("全部等级"), -1);
    level_combo_->addItem(QStringLiteral("TRACE"), static_cast<int>(logmanager::Level::trace));
    level_combo_->addItem(QStringLiteral("DEBUG"), static_cast<int>(logmanager::Level::debug));
    level_combo_->addItem(QStringLiteral("INFO"), static_cast<int>(logmanager::Level::info));
    level_combo_->addItem(QStringLiteral("WARN"), static_cast<int>(logmanager::Level::warn));
    level_combo_->addItem(QStringLiteral("ERROR"), static_cast<int>(logmanager::Level::error));
    level_combo_->addItem(QStringLiteral("FATAL"), static_cast<int>(logmanager::Level::fatal));
    toolbar->addWidget(level_combo_);
    module_combo_->addItem(QStringLiteral("全部模块"), QString{});
    toolbar->addWidget(module_combo_);

    connect(search_edit_, &QLineEdit::textChanged, this, &MainWindow::applyFilters);
    connect(level_combo_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::applyFilters);
    connect(module_combo_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::applyFilters);

    table_->setModel(model_);
    table_->setAlternatingRowColors(true);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->horizontalHeader()->setStretchLastSection(true);
    setCentralWidget(table_);
    statusBar()->addPermanentWidget(statistics_, 1);
    statusBar()->showMessage(QStringLiteral("就绪"));
    updateStatistics({});
}

void MainWindow::openFile() {
    const auto path = QFileDialog::getOpenFileName(
        this, QStringLiteral("打开日志文件"), {}, QStringLiteral("日志文件 (*.log *.txt);;所有文件 (*)"));
    if (path.isEmpty()) {
        return;
    }

    auto result = logmanager::LogReader::load_file(QFile::encodeName(path).toStdString());
    if (!result.ok) {
        statusBar()->showMessage(QString::fromStdString(result.error_message));
        return;
    }

    records_ = std::move(result.parse_result.records);
    updateModuleOptions();
    applyFilters();
}

void MainWindow::updateModuleOptions() {
    const auto previous = module_combo_->currentData().toString();
    std::set<QString> modules;
    for (const auto& record : records_) {
        modules.insert(QString::fromStdString(record.module));
    }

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
    const auto filtered = logmanager::LogFilter::filter(
        records_, levels, search_edit_->text().toStdString(), module);
    model_->setRecords(filtered);
    updateStatistics(filtered);
}

void MainWindow::updateStatistics(const std::vector<logmanager::LogRecord>& filtered) {
    std::array<qulonglong, 6> counts{};
    for (const auto& record : records_) {
        ++counts[static_cast<std::size_t>(record.level)];
    }
    statistics_->setText(
        QStringLiteral("总行数 %1 | 当前 %2 | TRACE %3 DEBUG %4 INFO %5 WARN %6 ERROR %7 FATAL %8")
            .arg(static_cast<qulonglong>(records_.size()))
            .arg(static_cast<qulonglong>(filtered.size()))
            .arg(counts[0]).arg(counts[1]).arg(counts[2]).arg(counts[3]).arg(counts[4]).arg(counts[5]));
}

