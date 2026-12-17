#include "trace_waterfall_widget.h"

#include <QApplication>
#include <QImage>
#include <QPixmap>
#include <QScrollBar>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

// The QApplication must outlive every Qt object in the process AND must never
// be destroyed: on CI (Linux Qt6 + ASan) the static-destruction teardown of a
// QApplication owned by static storage segfaults inside QGuiApplication's
// destructor because Qt-internal static QThreadStorage entries are torn down
// "before end of thread" while the app is still being destroyed. Creating it
// once and leaking it (a single process-lifetime object, not a real leak)
// sidesteps the whole static-destruction ordering problem.
QApplication* ensure_application() {
    static QApplication* owned_app = nullptr;
    static int argc = 1;
    static char app_name[] = "trace_waterfall_widget_tests";
    static char* argv[] = {app_name, nullptr};
    if (!QApplication::instance())
        owned_app = new QApplication(argc, argv);  // intentionally never deleted
    return qobject_cast<QApplication*>(QApplication::instance());
}

logmanager::LogRecord row(std::string timestamp, logmanager::Level level = logmanager::Level::info) {
    return {std::move(timestamp), level, "test", "message", ""};
}

QPixmap render_viewport(logmanager::TraceWaterfallWidget& widget) {
    auto* app = ensure_application();
    app->processEvents();
    QPixmap pixmap(widget.viewport()->size());
    pixmap.fill(Qt::white);
    widget.viewport()->render(&pixmap);
    return pixmap;
}

bool has_non_white_pixel(const QPixmap& pixmap) {
    const auto image = pixmap.toImage().convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixelColor(x, y) != QColor(Qt::white)) return true;
        }
    }
    return false;
}

bool has_non_white_pixel_at(const QPixmap& pixmap, int x, int y) {
    if (x < 0 || y < 0 || x >= pixmap.width() || y >= pixmap.height()) return false;
    return pixmap.toImage().pixelColor(x, y) != QColor(Qt::white);
}

}  // namespace

TEST(TraceWaterfallWidget, ValidTraceRendersAndResizesVerticalScrollRange) {
    ensure_application();
    const std::vector<logmanager::LogRecord> rows = {
        row("2024-01-01 00:00:00"), row("2024-01-01 00:00:05"), row("2024-01-01 00:00:40")};
    logmanager::TraceWaterfallWidget widget(rows);
    widget.resize(420, 400);
    widget.show();
    QApplication::processEvents();
    EXPECT_EQ(widget.verticalScrollBar()->maximum(), 0);

    widget.resize(420, 70);
    const auto pixmap = render_viewport(widget);
    const auto content_height = 14 + static_cast<int>(rows.size()) * 18 + 12;
    EXPECT_EQ(widget.verticalScrollBar()->maximum(),
              std::max(0, content_height - widget.viewport()->height()));
    EXPECT_GT(widget.verticalScrollBar()->maximum(), 0);
    EXPECT_EQ(widget.horizontalScrollBar()->maximum(), 0);
    EXPECT_FALSE(pixmap.isNull());
    EXPECT_TRUE(has_non_white_pixel(pixmap));
}

TEST(TraceWaterfallWidget, EmptyRowsRenderPlaceholderWithoutCrashing) {
    ensure_application();
    logmanager::TraceWaterfallWidget widget({});
    widget.resize(420, 120);
    widget.show();
    const auto pixmap = render_viewport(widget);
    EXPECT_FALSE(pixmap.isNull());
    EXPECT_TRUE(has_non_white_pixel(pixmap));
    EXPECT_EQ(widget.verticalScrollBar()->maximum(), 0);
}

TEST(TraceWaterfallWidget, DuplicateTimestampsRender) {
    ensure_application();
    const std::vector<logmanager::LogRecord> rows = {
        row("2024-03-01 12:00:00"), row("2024-03-01 12:00:00"), row("2024-03-01 12:00:00")};
    logmanager::TraceWaterfallWidget widget(rows);
    widget.resize(420, 140);
    widget.show();
    const auto pixmap = render_viewport(widget);
    EXPECT_FALSE(pixmap.isNull());
    EXPECT_TRUE(has_non_white_pixel(pixmap));
}

TEST(TraceWaterfallWidget, MixedInvalidTimestampsUseIndexPositionsForEveryRow) {
    ensure_application();
    const std::vector<logmanager::LogRecord> rows = {
        row("2024-03-01 12:00:00"), row("invalid timestamp"), row("2024-03-01 12:00:00")};
    logmanager::TraceWaterfallWidget widget(rows);
    widget.resize(500, 140);
    widget.show();
    const auto pixmap = render_viewport(widget);

    // With synthetic starts at 0s, 1s, and 2s, the first row occupies the
    // left third of the chart and the final row occupies the right third.
    // A parsed/invalid mixture would bunch valid rows at the far right.
    ASSERT_GE(pixmap.width(), 430);
    EXPECT_TRUE(has_non_white_pixel_at(pixmap, 150, 22));
    EXPECT_FALSE(has_non_white_pixel_at(pixmap, 420, 22));
    EXPECT_TRUE(has_non_white_pixel_at(pixmap, 420, 58));
    EXPECT_EQ(widget.horizontalScrollBar()->maximum(), 0);
}
