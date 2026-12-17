#include "cluster_dialog.h"

#include "analysis/message_template.h"
#include "storage/sql_log_source.h"

#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <unordered_map>

namespace {

constexpr std::size_t kChildPageSize = 500;
constexpr int kItemKindRole = Qt::UserRole + 1;
constexpr int kGroupItem = 0;
constexpr int kLoadingItem = 1;
constexpr int kMoreItem = 2;

// Columns: 0 template/content, 1 occupancy, 2 time, 3 level, 4 module, 5 message.
constexpr int kColContent = 0;
constexpr int kColOccupancy = 1;
constexpr int kColTime = 2;
constexpr int kColLevel = 3;
constexpr int kColModule = 4;
constexpr int kColMessage = 5;

// Palette deliberately matches the trace waterfall so both views read the
// same way. index = static_cast<int>(Level).
const QColor kLevelColors[] = {
    QColor(158, 158, 158),  // TRACE gray
    QColor(52, 152, 219),   // DEBUG blue
    QColor(46, 204, 113),   // INFO green
    QColor(241, 196, 15),   // WARN yellow
    QColor(231, 76, 60),    // ERROR red
    QColor(142, 30, 90)     // FATAL purple
};
const char* kLevelLetters[] = {"T", "D", "I", "W", "E", "F"};

QString level_summary(const std::array<std::size_t, 6>& counts, int* dominant_level) {
    QStringList pieces;
    *dominant_level = -1;
    for (std::size_t i = 0; i < counts.size(); ++i) {
        if (counts[i] == 0) continue;
        pieces << QStringLiteral("%1:%2").arg(QLatin1String(kLevelLetters[i])).arg(
                     static_cast<qulonglong>(counts[i]));
        *dominant_level = static_cast<int>(i);  // higher index = more severe, kept last
    }
    return pieces.join(QLatin1String(" "));
}

}  // namespace

QString ClusterDialog::occupancy_bar(std::size_t count, std::size_t total, int cells) {
    constexpr QChar kFilled(0x2588);  // █ filled block
    constexpr QChar kEmpty(0x2591);   // ░ light shade
    if (total == 0 || count == 0) return QString(cells, kEmpty);
    const auto filled = static_cast<int>(
        (static_cast<std::int64_t>(count) * cells + total / 2) / static_cast<std::int64_t>(total));
    const auto n = std::clamp(filled, 1, cells);
    return QString(n, kFilled) + QString(cells - n, kEmpty);
}

QBrush ClusterDialog::level_brush(logmanager::Level level) {
    return QBrush(kLevelColors[static_cast<std::size_t>(level)]);
}

ClusterDialog::ClusterDialog(std::shared_ptr<logmanager::SqlLogSource> source,
                             logmanager::ClusterQuery query, QWidget* parent)
    : QDialog(parent), source_(std::move(source)), query_(std::move(query)) {
    setWindowTitle(QStringLiteral("消息模板聚类"));
    resize(1100, 650);
    auto* layout = new QVBoxLayout(this);
    summary_ = new QLabel(this);
    summary_->setText(QStringLiteral("正在扫描…"));
    summary_->setStyleSheet(QStringLiteral("font-weight: 600; font-size: 15px; padding: 4px 2px;"));
    layout->addWidget(summary_);
    status_ = new QLabel(this);
    status_->setStyleSheet(QStringLiteral("color: #777; padding: 0 2px 6px 2px;"));
    layout->addWidget(status_);

    tree_ = new QTreeWidget(this);
    tree_->setColumnCount(6);
    tree_->setHeaderLabels({QStringLiteral("模板 / 日志"), QStringLiteral("占比"),
                            QStringLiteral("时间"), QStringLiteral("级别"),
                            QStringLiteral("模块"), QStringLiteral("消息")});
    tree_->setIndentation(22);
    tree_->setStyleSheet(QStringLiteral(
        "QTreeWidget::item { padding-top: 2px; padding-bottom: 2px; }"
        "QTreeWidget::item:disabled { color: #999; }"));
    auto* header = tree_->header();
    header->setSectionResizeMode(kColOccupancy, QHeaderView::Fixed);
    header->setSectionResizeMode(kColTime, QHeaderView::Fixed);
    header->setSectionResizeMode(kColLevel, QHeaderView::Fixed);
    header->setSectionResizeMode(kColModule, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(kColMessage, QHeaderView::Stretch);
    tree_->setColumnWidth(kColOccupancy, 190);
    tree_->setColumnWidth(kColTime, 140);
    tree_->setColumnWidth(kColLevel, 90);
    layout->addWidget(tree_, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    layout->addWidget(buttons);
    connect(tree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        const int kind = item->data(0, kItemKindRole).toInt();
        if (kind == kGroupItem) {
            if (!groups_[item].children_loaded) loadNextPage(item);
        } else if (kind == kMoreItem && item->parent()) {
            loadNextPage(item->parent(), item);
        }
    });
    QTimer::singleShot(0, this, [this] { buildGroups(); });
}

void ClusterDialog::buildGroups() {
    if (built_) return;
    built_ = true;
    if (!source_) {
        summary_->setText(QStringLiteral("没有可用的 SQL 日志数据源。"));
        return;
    }
    struct CollectedGroup {
        std::string pattern;
        Group group;
    };
    std::vector<CollectedGroup> collected;
    std::unordered_map<std::string, std::size_t> by_template;
    std::size_t visited = 0;
    bool capped = false;
    std::string error;
    source_->for_each_filtered(query_, [&](std::int64_t id, std::string_view message) {
        const auto pattern = logmanager::normalize_message_template(message);
        auto found = by_template.find(pattern);
        if (found == by_template.end()) {
            const auto index = collected.size();
            found = by_template.emplace(pattern, index).first;
            collected.push_back({pattern, {}});
        }
        collected[found->second].group.ids.push_back(id);
        ++visited;
        if (visited >= logmanager::kMessageTemplateClusterScanLimit) { capped = true; return false; }
        return true;
    }, &error);
    if (!error.empty()) {
        summary_->setText(QStringLiteral("聚类扫描失败：%1").arg(QString::fromStdString(error)));
        return;
    }
    scanned_total_ = visited;

    std::vector<std::int64_t> ids;
    ids.reserve(visited);
    std::unordered_map<std::int64_t, std::size_t> group_for_id;
    group_for_id.reserve(visited);
    for (std::size_t i = 0; i < collected.size(); ++i) {
        for (const auto id : collected[i].group.ids) {
            ids.push_back(id);
            group_for_id.emplace(id, i);
        }
    }
    const auto id_levels = source_->query_id_levels_by_ids(ids, &error);
    if (!error.empty()) {
        summary_->setText(QStringLiteral("读取级别汇总失败：%1").arg(QString::fromStdString(error)));
        return;
    }
    for (const auto& entry : id_levels) {
        const auto group = group_for_id.find(entry.first);
        const auto level = static_cast<std::size_t>(entry.second);
        if (group != group_for_id.end() && level < 6) ++collected[group->second].group.levels[level];
    }
    std::sort(collected.begin(), collected.end(), [](const auto& left, const auto& right) {
        if (left.group.ids.size() != right.group.ids.size()) return left.group.ids.size() > right.group.ids.size();
        return left.pattern < right.pattern;
    });

    const auto fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const auto mono = fixed;
    tree_->clear();
    groups_.clear();
    for (auto& entry : collected) {
        auto* item = new QTreeWidgetItem(tree_);
        const auto count = entry.group.ids.size();
        item->setFont(kColContent, mono);
        item->setText(kColContent, QString::fromStdString(entry.pattern));
        item->setFont(kColOccupancy, mono);
        const auto share = scanned_total_ == 0 ? 0 :
            static_cast<double>(count) / static_cast<double>(scanned_total_) * 100.0;
        item->setText(kColOccupancy,
                      QStringLiteral("%1× %2  %3%").arg(static_cast<qulonglong>(count))
                          .arg(occupancy_bar(count, scanned_total_))
                          .arg(share >= 10 ? QString::number(share, 'f', 0)
                                           : QString::number(share, 'f', 1)));
        int dominant = -1;
        const auto summary = level_summary(entry.group.levels, &dominant);
        if (!summary.isEmpty()) {
            item->setText(kColLevel, summary);
            if (dominant >= 3)  // WARN and above: tint the cell so hot groups jump out
                item->setForeground(kColLevel, level_brush(
                    static_cast<logmanager::Level>(dominant)));
        }
        item->setData(0, kItemKindRole, kGroupItem);
        groups_.emplace(item, std::move(entry.group));
        auto* placeholder = new QTreeWidgetItem(item);
        placeholder->setText(kColContent, QStringLiteral("展开以加载日志记录"));
        placeholder->setForeground(0, QBrush(QColor(150, 150, 150)));
        placeholder->setData(0, kItemKindRole, kLoadingItem);
    }
    summary_->setText(QStringLiteral("扫描 %1 行 → %2 个模板（按行数排序，展开查看记录）")
                         .arg(static_cast<qulonglong>(scanned_total_))
                         .arg(static_cast<qulonglong>(collected.size())));
    QString note;
    if (capped)
        note = QStringLiteral("已达 200,000 行上限，结果只覆盖当前筛选结果的前 200,000 行。");
    status_->setText(note);
}

void ClusterDialog::loadNextPage(QTreeWidgetItem* group_item, QTreeWidgetItem* more_item) {
    auto found = groups_.find(group_item);
    if (found == groups_.end()) return;
    auto& group = found->second;
    if (more_item) {
        const int index = group_item->indexOfChild(more_item);
        if (index >= 0) delete group_item->takeChild(index);
    } else {
        group.children_loaded = true;
        while (group_item->childCount() > 0) delete group_item->takeChild(0);
    }
    std::string error;
    const auto records = source_->query_by_ids(group.ids, group.loaded, kChildPageSize, &error);
    if (!error.empty()) {
        status_->setText(QStringLiteral("加载记录失败：%1").arg(QString::fromStdString(error)));
        return;
    }
    const auto mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (const auto& record : records) {
        auto* row = new QTreeWidgetItem(group_item);
        row->setText(kColTime, QString::fromStdString(record.timestamp));
        row->setText(kColLevel, QString::fromLatin1(logmanager::level_name(record.level)));
        row->setForeground(kColLevel, level_brush(record.level));
        row->setText(kColModule, QString::fromStdString(record.module));
        row->setText(kColMessage, QString::fromStdString(record.message));
        row->setFont(kColMessage, mono);
    }
    group.loaded += records.size();
    if (group.loaded < group.ids.size()) {
        auto* more = new QTreeWidgetItem(group_item);
        more->setText(kColContent, QStringLiteral("加载更多…（余 %1 条）")
                                      .arg(static_cast<qulonglong>(group.ids.size() - group.loaded)));
        more->setForeground(0, QBrush(QColor(120, 120, 120)));
        more->setData(0, kItemKindRole, kMoreItem);
        new QTreeWidgetItem(more);  // keep the "more" row expandable
    }
}
