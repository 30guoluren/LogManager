#include "trace_waterfall_widget.h"

#include "analysis/trace_geometry.h"
#include "core/log_record.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSize>
#include <QTextOption>

#include <algorithm>

namespace logmanager {
namespace {

const QColor kLevelColors[] = {
    QColor(158, 158, 158),  // TRACE gray
    QColor(52, 152, 219),   // DEBUG blue
    QColor(46, 204, 113),   // INFO green
    QColor(241, 196, 15),   // WARN yellow
    QColor(231, 76, 60),    // ERROR red
    QColor(142, 30, 90)     // FATAL purple
};

}  // namespace

TraceWaterfallWidget::TraceWaterfallWidget(const std::vector<logmanager::LogRecord>& rows,
                                           QWidget* parent)
    : QAbstractScrollArea(parent), rows_(rows) {
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
}

QSize TraceWaterfallWidget::sizeHint() const {
    const auto height = std::clamp(16 + static_cast<int>(rows_.size()) * row_height_ + 10,
                                   96, 480);
    return {label_width_ + 560, height};
}

void TraceWaterfallWidget::rebuild_viewport() {
    bars_.clear();
    std::vector<std::int64_t> starts;
    starts.reserve(rows_.size());
    bool all_parsed = true;
    for (const auto& row : rows_) {
        if (const auto parsed = parse_log_timestamp_us(row.timestamp); parsed) {
            starts.push_back(*parsed);
        } else {
            all_parsed = false;
        }
    }
    if (rows_.empty()) {
        content_span_us_ = 0;
        update_vertical_scroll_range();
        rebuilt_ = true;
        return;
    }
    if (!all_parsed) {
        // A partly parsed chain has no coherent absolute timeline. Use stable
        // index positions for every row whenever any timestamp is invalid.
        starts.clear();
        starts.reserve(rows_.size());
        for (std::size_t i = 0; i < rows_.size(); ++i)
            starts.push_back(static_cast<std::int64_t>(i) * 1'000'000);
    }
    const auto intervals = compute_trace_intervals(starts);
    auto min_us = starts.front();
    auto max_us = intervals.front().end_us;
    for (const auto& interval : intervals) {
        min_us = std::min(min_us, interval.start_us);
        max_us = std::max(max_us, interval.end_us);
    }
    content_span_us_ = std::max<std::int64_t>(max_us - min_us, 1);
    for (const auto& bar : intervals) {
        const auto width_us = std::max(bar.end_us - bar.start_us, std::int64_t{1});
        bars_.push_back({static_cast<int>(bar.record_index),
                         static_cast<double>(bar.start_us - min_us) / content_span_us_,
                         static_cast<double>(width_us) / content_span_us_,
                         rows_[bar.record_index].level});
    }
    update_vertical_scroll_range();
    horizontalScrollBar()->setRange(0, 0);
    rebuilt_ = true;
}

void TraceWaterfallWidget::update_vertical_scroll_range() {
    constexpr int axis_top = 14;
    constexpr int bottom_padding = 12;
    const auto content_height = axis_top + static_cast<int>(rows_.size()) * row_height_ + bottom_padding;
    const auto max_scroll = std::max(0, content_height - viewport()->height());
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, max_scroll);
    horizontalScrollBar()->setRange(0, 0);
}

void TraceWaterfallWidget::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    update_vertical_scroll_range();
    viewport()->update();
}

void TraceWaterfallWidget::paintEvent(QPaintEvent*) {
    if (!rebuilt_) rebuild_viewport();
    update_vertical_scroll_range();
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), Qt::white);
    if (bars_.empty() || viewport()->width() <= label_width_) {
        painter.setPen(QColor(120, 120, 120));
        painter.drawText(viewport()->rect(), Qt::AlignCenter, QStringLiteral("(无可绘制的 trace 数据)"));
        return;
    }
    const auto axis_top = 14;
    const auto y_offset = -verticalScrollBar()->value();
    const auto chart_width = viewport()->width() - label_width_;
    const auto fm = painter.fontMetrics();

    // Axis: relative 0..span labels (span in seconds) plus faint tick lines.
    painter.setPen(QColor(200, 200, 200));
    for (int t = 0; t <= 4; ++t) {
        const auto x = label_width_ + chart_width * t / 4;
        painter.drawLine(QPoint(x, axis_top), QPoint(x, viewport()->height()));
    }
    const auto span_secs = static_cast<double>(content_span_us_) / 1e6;
    auto axis_text = QStringLiteral("0s");
    if (span_secs >= 60)
        axis_text = QStringLiteral("0 .. ") + QString::number(span_secs / 60.0, 'f', 1) +
                    QStringLiteral(" min");
    else if (span_secs >= 1)
        axis_text = QStringLiteral("0 .. ") + QString::number(span_secs, 'f', 1) + QStringLiteral("s");
    else
        axis_text = QStringLiteral("0 .. ") + QString::number(span_secs * 1000.0, 'f', 0) +
                    QStringLiteral("ms");
    painter.setPen(QColor(110, 110, 110));
    painter.drawText(QRectF(label_width_, 0, chart_width, axis_top),
                     Qt::AlignLeft | Qt::AlignVCenter, axis_text);

    // Rows: left label (HH:mm:ss level) + color bar.
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto y = axis_top + static_cast<int>(i) * row_height_ + y_offset;
        if (y + row_height_ < axis_top || y > viewport()->height()) continue;
        const auto& row = rows_[i];
        const auto& bar = bars_[i];
        const auto label = QString::fromStdString(row.timestamp).mid(11, 8) + " " +
                           QString::fromLatin1(level_name(row.level)) + " " +
                           QString::fromStdString(row.module);
        painter.setPen(QColor(50, 50, 50));
        painter.drawText(QRect(2, y, label_width_ - 8, row_height_),
                         Qt::AlignRight | Qt::AlignVCenter,
                         fm.elidedText(label, Qt::ElideLeft, label_width_ - 10));
        const auto x = label_width_ + bar.start_frac * chart_width;
        const auto w = std::max(2, static_cast<int>(bar.width_frac * chart_width));
        const auto color = kLevelColors[static_cast<std::size_t>(row.level)];
        painter.fillRect(QRect(static_cast<int>(x), y + 3, w, row_height_ - 7), color.darker(108));
        painter.setPen(color);
        painter.drawRect(QRect(static_cast<int>(x), y + 3, w, row_height_ - 7));
    }
}

}  // namespace logmanager
