#include "app/track_timeline_item.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <QColor>
#include <QPainter>
#include <QRectF>

namespace robot_replay {

namespace {

constexpr qreal TICK_RECT_WIDTH = 3.0;
constexpr qreal ACTIVE_SLICE_RECT_WIDTH = 5.0;
constexpr qreal PLAYHEAD_LINE_WIDTH = 2.0;

}  // namespace

TrackTimelineItem::TrackTimelineItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    // 与 TintedIconItem 一致采用 Image 目标，严格兼容 OpenGL 3.3 Core Profile、高分屏与无头测试
    setRenderTarget(QQuickPaintedItem::Image);
    setAntialiasing(false);
    setOpaquePainting(true);
}

void TrackTimelineItem::SetViewModel(QObject* view_model) {
    auto* typed = qobject_cast<AppViewModel*>(view_model);
    if (view_model_.data() == typed) {
        return;
    }
    view_model_ = typed;
    emit viewModelChanged();
    update();
}

void TrackTimelineItem::SetRevision(int revision) {
    if (revision_ == revision) {
        return;
    }
    revision_ = revision;
    emit revisionChanged();
    update();
}

void TrackTimelineItem::SetScrollY(qreal scroll_y) {
    if (qFuzzyCompare(scroll_y_ + 1.0, scroll_y + 1.0)) {
        return;
    }
    scroll_y_ = scroll_y;
    emit scrollYChanged();
    update();
}

void TrackTimelineItem::SetHoveredRowIndex(int index) {
    if (hovered_row_index_ == index) {
        return;
    }
    hovered_row_index_ = index;
    emit hoveredRowIndexChanged();
    update();
}

void TrackTimelineItem::SetIsLightTheme(bool is_light) {
    if (is_light_theme_ == is_light) {
        return;
    }
    is_light_theme_ = is_light;
    emit isLightThemeChanged();
    update();
}

void TrackTimelineItem::SetGroupRowHeight(int height) {
    const int clamped = std::max(16, height);
    if (group_row_height_ == clamped) {
        return;
    }
    group_row_height_ = clamped;
    emit rowMetricsChanged();
    update();
}

void TrackTimelineItem::SetTopicRowHeight(int height) {
    const int clamped = std::max(16, height);
    if (topic_row_height_ == clamped) {
        return;
    }
    topic_row_height_ = clamped;
    emit rowMetricsChanged();
    update();
}

void TrackTimelineItem::SetHorizontalPadding(int padding) {
    const int clamped = std::max(0, padding);
    if (horizontal_padding_ == clamped) {
        return;
    }
    horizontal_padding_ = clamped;
    emit rowMetricsChanged();
    update();
}

int TrackTimelineItem::rowIndexAtY(qreal local_y) const {
    if (!view_model_ || local_y < 0.0 || local_y > height()) {
        return -1;
    }

    const qreal content_y = local_y + scroll_y_;
    if (content_y < 0.0) {
        return -1;
    }

    const auto rows = view_model_->BuildTrackRows();
    qreal y = 0.0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const qreal h = static_cast<qreal>(rows[i].is_group ? group_row_height_ : topic_row_height_);
        if (content_y >= y && content_y < y + h) {
            return static_cast<int>(i);
        }
        y += h;
    }
    return -1;
}

void TrackTimelineItem::paint(QPainter* painter) {
    if (painter == nullptr) {
        return;
    }

    const QRectF bounds = boundingRect();
    const qreal w = bounds.width();
    const qreal h = bounds.height();
    if (w <= 0.0 || h <= 0.0) {
        return;
    }

    // 严格对齐 Theme.qml 的深浅工业配色板
    const QColor bg_base = is_light_theme_ ? QColor(QStringLiteral("#D7DBE0"))
                                           : QColor(QStringLiteral("#1B1D20"));
    const QColor bg_surface = is_light_theme_ ? QColor(QStringLiteral("#E6E9ED"))
                                              : QColor(QStringLiteral("#23262A"));
    const QColor bg_header = is_light_theme_ ? QColor(QStringLiteral("#DCE0E6"))
                                             : QColor(QStringLiteral("#2A2D32"));
    const QColor bg_row_hover = is_light_theme_ ? QColor(QStringLiteral("#C5D0DF"))
                                                : QColor(QStringLiteral("#38414F"));
    const QColor border_subtle = is_light_theme_ ? QColor(QStringLiteral("#BCC3CD"))
                                                 : QColor(QStringLiteral("#383C44"));
    const QColor rail_color = is_light_theme_ ? QColor(0, 0, 0, 22)
                                              : QColor(255, 255, 255, 16);
    const QColor tick_color = is_light_theme_ ? QColor(QStringLiteral("#245EC7"))
                                              : QColor(QStringLiteral("#4A85D8"));
    const QColor active_slice_color = is_light_theme_ ? QColor(QStringLiteral("#16A34A"))
                                                      : QColor(QStringLiteral("#2ED573"));
    const QColor playhead_color = is_light_theme_ ? QColor(QStringLiteral("#DC2626"))
                                                  : QColor(QStringLiteral("#EF4444"));

    painter->fillRect(bounds, bg_base);

    if (!view_model_) {
        return;
    }

    const auto rows = view_model_->BuildTrackRows();
    const PlaybackState pb = view_model_->PlaybackStateRef();
    const bool has_data = pb.has_data;
    const int64_t start_ts = pb.start_ts_ms;
    const int64_t end_ts = pb.loaded_end_ts_ms;
    const double span = (end_ts > start_ts) ? static_cast<double>(end_ts - start_ts) : 0.0;

    const qreal pad = static_cast<qreal>(horizontal_padding_);
    const qreal usable_w = std::max<qreal>(1.0, w - 2.0 * pad);
    const int pixel_bins = std::max(1, static_cast<int>(std::ceil(usable_w)) + 1);

    std::vector<uint8_t> occupied;
    if (has_data) {
        occupied.resize(static_cast<size_t>(pixel_bins), 0);
    }

    qreal y = -scroll_y_;
    for (size_t i = 0; i < rows.size(); ++i) {
        const TrackRowDescriptor& row = rows[i];
        const qreal row_h = static_cast<qreal>(row.is_group ? group_row_height_ : topic_row_height_);

        if (y + row_h < 0.0) {
            y += row_h;
            continue;
        }
        if (y > h) {
            break;
        }

        const bool is_hovered = (static_cast<int>(i) == hovered_row_index_);
        const QColor& row_bg = is_hovered ? bg_row_hover : (row.is_group ? bg_header : bg_surface);
        painter->fillRect(QRectF(0.0, y, w, row_h), row_bg);

        if (!row.is_group) {
            // 轨道中轴参考线
            const qreal center_y = std::floor(y + row_h * 0.5);
            painter->fillRect(QRectF(pad, center_y, usable_w, 1.0), rail_color);

            if (has_data) {
                std::fill(occupied.begin(), occupied.end(), 0);
                view_model_->MarkTrackOccupiedPixels(
                    row.data_type, row.topic, start_ts, end_ts, pixel_bins, occupied);

                const qreal tick_h = std::max<qreal>(6.0, row_h - 10.0);
                const qreal tick_y = std::floor(y + (row_h - tick_h) * 0.5);

                // 合并相邻已占用像素列，兼顾稀疏清晰小矩形与高密度轨迹的零卡顿绘制
                int px = 0;
                while (px < pixel_bins) {
                    if (occupied[static_cast<size_t>(px)] == 0) {
                        ++px;
                        continue;
                    }
                    const int run_start = px;
                    while (px + 1 < pixel_bins && occupied[static_cast<size_t>(px + 1)] != 0) {
                        ++px;
                    }
                    const int run_end = px;
                    const qreal rx = std::floor(pad + static_cast<qreal>(run_start) - TICK_RECT_WIDTH * 0.5);
                    const qreal rw = static_cast<qreal>(run_end - run_start) + TICK_RECT_WIDTH;
                    painter->fillRect(QRectF(rx, tick_y, rw, tick_h), tick_color);
                    ++px;
                }

                // 当前 TopicSlice 命中的小矩形以高对比度异色覆盖绘制于最上层
                if (row.has_matched_slice) {
                    const double ratio =
                        (span > 0.0)
                            ? std::clamp(static_cast<double>(row.matched_ts_ms - start_ts) / span,
                                         0.0,
                                         1.0)
                            : 0.0;
                    const qreal active_cx = pad + ratio * usable_w;
                    const qreal active_h = std::max<qreal>(8.0, row_h - 8.0);
                    const qreal active_y = std::floor(y + (row_h - active_h) * 0.5);
                    const qreal active_x = std::floor(active_cx - ACTIVE_SLICE_RECT_WIDTH * 0.5);
                    painter->fillRect(
                        QRectF(active_x, active_y, ACTIVE_SLICE_RECT_WIDTH, active_h),
                        active_slice_color);
                }
            }
        }

        // 行底 1px 分隔线（与左侧列表严格齐平）
        painter->fillRect(QRectF(0.0, y + row_h - 1.0, w, 1.0), border_subtle);
        y += row_h;
    }

    // 贯穿所有轨道的红色当前播放时间戳竖线
    if (has_data && !rows.empty()) {
        const double cursor_ratio =
            (span > 0.0)
                ? std::clamp(static_cast<double>(pb.current_ts_ms - start_ts) / span, 0.0, 1.0)
                : 0.0;
        const qreal cursor_x = std::floor(pad + cursor_ratio * usable_w);
        painter->fillRect(QRectF(cursor_x, 0.0, PLAYHEAD_LINE_WIDTH, h), playhead_color);
    }
}

}  // namespace robot_replay
