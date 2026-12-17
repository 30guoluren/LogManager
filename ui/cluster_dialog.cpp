#include "cluster_dialog.h"

#include "analysis/message_template.h"
#include "storage/sql_log_source.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <unordered_map>

namespace {
constexpr std::size_t kClusterScanLimit = 200000;
constexpr std::size_t kChildPageSize = 500;
constexpr int kItemKindRole = Qt::UserRole + 1;
constexpr int kGroupItem = 0;
constexpr int kLoadingItem = 1;
constexpr int kMoreItem = 2;

QString level_summary(const std::array<std::size_t, 6>& counts) {
    static const std::array<const char*, 6> labels{"T", "D", "I", "W", "E", "F"};
    QStringList pieces;
    for (std::size_t i = 0; i < counts.size(); ++i)
        if (counts[i] != 0) pieces << QStringLiteral("%1:%2").arg(QLatin1String(labels[i])).arg(static_cast<qulonglong>(counts[i]));
    return pieces.join(QStringLiteral(" "));
}
}

ClusterDialog::ClusterDialog(std::shared_ptr<logmanager::SqlLogSource> source,
                             logmanager::ClusterQuery query, QWidget* parent)
    : QDialog(parent), source_(std::move(source)), query_(std::move(query)) {
    setWindowTitle(QStringLiteral("消息模板聚类"));
    resize(1100, 650);
    auto* layout = new QVBoxLayout(this);
    status_ = new QLabel(QStringLiteral("正在同步扫描当前筛选结果（最多 200,000 行）…"), this);
    layout->addWidget(status_);
    tree_ = new QTreeWidget(this);
    tree_->setColumnCount(5);
    tree_->setHeaderLabels({QStringLiteral("模板 / 日志"), QStringLiteral("时间"), QStringLiteral("级别"),
                            QStringLiteral("模块"), QStringLiteral("消息")});
    tree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(4, QHeaderView::Stretch);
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
        status_->setText(QStringLiteral("没有可用的 SQL 日志数据源。"));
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
        if (visited >= kClusterScanLimit) { capped = true; return false; }
        return true;
    }, &error);
    if (!error.empty()) {
        status_->setText(QStringLiteral("聚类扫描失败：%1").arg(QString::fromStdString(error)));
        return;
    }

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
        status_->setText(QStringLiteral("读取级别汇总失败：%1").arg(QString::fromStdString(error)));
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

    tree_->clear();
    groups_.clear();
    for (auto& entry : collected) {
        auto* item = new QTreeWidgetItem(tree_);
        const auto title = QStringLiteral("%1x %2").arg(static_cast<qulonglong>(entry.group.ids.size()))
            .arg(QString::fromStdString(entry.pattern));
        item->setText(0, title + QStringLiteral("   [%1]").arg(level_summary(entry.group.levels)));
        item->setData(0, kItemKindRole, kGroupItem);
        groups_.emplace(item, std::move(entry.group));
        auto* placeholder = new QTreeWidgetItem(item);
        placeholder->setText(0, QStringLiteral("展开以加载日志记录"));
        placeholder->setData(0, kItemKindRole, kLoadingItem);
    }
    QString message = QStringLiteral("同步扫描 %1 行，得到 %2 个模板；展开模板以按页查看记录。")
        .arg(static_cast<qulonglong>(visited)).arg(static_cast<qulonglong>(collected.size()));
    if (capped) message += QStringLiteral(" 已达到 200,000 行上限，结果只覆盖当前筛选结果的前 200,000 行。");
    status_->setText(message);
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
    for (const auto& record : records) {
        auto* row = new QTreeWidgetItem(group_item);
        row->setText(1, QString::fromStdString(record.timestamp));
        row->setText(2, QString::fromLatin1(logmanager::level_name(record.level)));
        row->setText(3, QString::fromStdString(record.module));
        row->setText(4, QString::fromStdString(record.message));
    }
    group.loaded += records.size();
    if (group.loaded < group.ids.size()) {
        auto* more = new QTreeWidgetItem(group_item);
        more->setText(0, QStringLiteral("加载更多…"));
        more->setData(0, kItemKindRole, kMoreItem);
        new QTreeWidgetItem(more);
    }
}
