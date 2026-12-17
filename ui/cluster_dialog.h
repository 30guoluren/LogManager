#ifndef LOGMANAGER_UI_CLUSTER_DIALOG_H
#define LOGMANAGER_UI_CLUSTER_DIALOG_H

#include "storage/log_storage.h"

#include <QDialog>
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
    QLabel* status_ = nullptr;
    std::unordered_map<QTreeWidgetItem*, Group> groups_;
    bool built_ = false;
};

#endif
