#include "cluster_dialog.h"

#include <gtest/gtest.h>

#include <QChar>
#include <QString>

namespace {
// The bar uses U+2588 (full block) for filled cells and U+2591 (light shade)
// for empty cells, matching what ClusterDialog::occupancy_bar renders.
const QString FULL = QString(8, QChar(0x2588));
const QString EMPTY = QString(8, QChar(0x2591));
QString filled_empty(int filled, int empty) {
    return QString(filled, QChar(0x2588)) + QString(empty, QChar(0x2591));
}
}  // namespace

TEST(ClusterVisual, OccupancyBarProportional) {
    EXPECT_EQ(ClusterDialog::occupancy_bar(8, 8), FULL);
    EXPECT_EQ(ClusterDialog::occupancy_bar(4, 8), filled_empty(4, 4));
    EXPECT_EQ(ClusterDialog::occupancy_bar(1, 8), filled_empty(1, 7));
    // Smallest nonzero count still shows at least one filled cell.
    EXPECT_EQ(ClusterDialog::occupancy_bar(1, 1000), filled_empty(1, 7));
    EXPECT_EQ(ClusterDialog::occupancy_bar(50, 50), FULL);
}

TEST(ClusterVisual, OccupancyBarEdgeCases) {
    // Zero total (nothing scanned) or zero count renders all empty cells.
    EXPECT_EQ(ClusterDialog::occupancy_bar(0, 0), EMPTY);
    EXPECT_EQ(ClusterDialog::occupancy_bar(0, 100), EMPTY);
    // Custom cell count is respected.
    EXPECT_EQ(ClusterDialog::occupancy_bar(1, 1, 4), QString(4, QChar(0x2588)));
}

TEST(ClusterVisual, LevelBrushMatchesWaterfallPalette) {
    // Same palette the trace waterfall uses, so the two views read identically.
    EXPECT_EQ(ClusterDialog::level_brush(logmanager::Level::info).color().name(), "#2ecc71");
    EXPECT_EQ(ClusterDialog::level_brush(logmanager::Level::warn).color().name(), "#f1c40f");
    EXPECT_EQ(ClusterDialog::level_brush(logmanager::Level::error).color().name(), "#e74c3c");
}
