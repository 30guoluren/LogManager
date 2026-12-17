#ifndef LOGMANAGER_UI_CLUSTER_DIALOG_H
#define LOGMANAGER_UI_CLUSTER_DIALOG_H

#include "storage/log_storage.h"

#include <QDialog>
#include <QBrush>
#include <array>
#include <memory>
#include <unordered_map>
#include <vector>

class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

namespace logmanager { class SqlLogSource; }

class ClusterDialog final : public QDialog {
public:
    ClusterDialog(std::shared_ptr<logmanager::SqlLogSource> source,
                  logmanager::ClusterQuery query, QWidget* parent = nullptr);

    // Visual helpers (pure, testable without widgets): an 8-cell occupancy bar
    // for "how big is this group relative to everything scanned", and a
    // level-colored brush matching the trace waterfall palette.
    static QString occupancy_bar(std::size_t count, std::size_t total, int cells = 8);
    static QBrush level_brush(logmanager::Level level);

private:
    struct Group {
        std::vector<std::int64_t> ids;
        std::array<std::size_t, 6> levels{};
        std::size_t loaded = 0;
        bool children_loaded = false;
    };

    void buildGroups();
    void loadNextPage(QTreeWidgetItem* group_item, QTreeWidgetItem* more_item = nullptr);

    std::shared_ptr<logmanager::SqlLogSource> source_;
    logmanager::ClusterQuery query_;
    QTreeWidget* tree_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* status_ = nullptr;
    std::size_t scanned_total_ = 0;
    std::unordered_map<QTreeWidgetItem*, Group> groups_;
    bool built_ = false;
};

#endif
