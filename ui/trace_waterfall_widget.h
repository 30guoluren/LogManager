#pragma once

#include "core/log_record.h"

#include <QAbstractScrollArea>

#include <cstdint>
#include <vector>

class QResizeEvent;

namespace logmanager {

// Custom-painted Gantt chart of one trace chain: one bar per record, x-axis is
// time within the trace span, bar color is the level. Pure Qt, no chart
// dependencies; the bar geometry comes from the pure function
// compute_trace_intervals (include/analysis/trace_geometry.h) so it is
// independently unit-testable. If any row has an invalid timestamp, every
// row uses deterministic index-based positions (i * 1 second); real timestamp
// positions are used only when all rows parse successfully.
class TraceWaterfallWidget : public QAbstractScrollArea {
public:
    explicit TraceWaterfallWidget(const std::vector<logmanager::LogRecord>& rows,
                                  QWidget* parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct Bar {
        int row;                 // record index, also the vertical row
        double start_frac;       // (start_us - trace_min) / span
        double width_frac;       // (end_us - start_us) / span, clamped >= 2px
        logmanager::Level level;
    };

    void rebuild_viewport();
    void update_vertical_scroll_range();

    std::vector<logmanager::LogRecord> rows_;
    std::vector<Bar> bars_;
    int row_height_ = 18;
    int label_width_ = 110;
    std::int64_t content_span_us_ = 0;
    bool rebuilt_ = false;
};

}  // namespace logmanager
