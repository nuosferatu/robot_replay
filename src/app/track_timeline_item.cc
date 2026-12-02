#include "app/track_timeline_item.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRectF>

namespace robot_replay {

namespace {

constexpr qreal TICK_RECT_WIDTH = 3.0;
constexpr qreal PLAYHEAD_LINE_WIDTH = 2.0;
constexpr qreal TICK_HIT_RADIUS_PX = 4.5;

struct ViewTimeWindow {
    bool valid = false;
    int64_t total_start_ms = 0;
    int64_t total_end_ms = 0;
    int64_t start_ms = 0;
    int64_t end_ms = 0;
    double span_ms = 0.0;
};

ViewTimeWindow ComputeViewTimeWindow(const PlaybackState& pb,
                                     qreal view_start_ratio,
                                     qreal view_end_ratio) {
    ViewTimeWindow win;
    if (!pb.has_data) {
        return win;
    }

    win.valid = true;
    win.total_start_ms = pb.start_ts_ms;
    win.total_end_ms = std::max(pb.start_ts_ms, pb.loaded_end_ts_ms);
    const double total_span = static_cast<double>(win.total_end_ms - win.total_start_ms);

    const double s = std::clamp(static_cast<double>(view_start_ratio), 0.0, 1.0);
    const double e = std::clamp(static_cast<double>(view_end_ratio), s, 1.0);

    if (total_span <= 0.0) {
        win.start_ms = win.total_start_ms;
        win.end_ms = win.total_end_ms;
        win.span_ms = 0.0;
        return win;
    }

    int64_t start_ms = win.total_start_ms + static_cast<int64_t>(std::llround(s * total_span));
    int64_t end_ms = win.total_start_ms + static_cast<int64_t>(std::llround(e * total_span));
    start_ms = std::clamp(start_ms, win.total_start_ms, win.total_end_ms);
    end_ms = std::clamp(end_ms, start_ms, win.total_end_ms);
    if (end_ms <= start_ms && win.total_end_ms > win.total_start_ms) {
        if (start_ms < win.total_end_ms) {
            end_ms = start_ms + 1;
        } else {
            start_ms = std::max(win.total_start_ms, end_ms - 1);
        }
    }

    win.start_ms = start_ms;
    win.end_ms = end_ms;
    win.span_ms = static_cast<double>(end_ms - start_ms);
    return win;
}

int64_t PickNiceRulerStepMs(double span_ms, qreal usable_width) {
    if (span_ms <= 0.0 || usable_width <= 1.0) {
        return 10;
    }
    constexpr qreal TARGET_TICK_SPACING_PX = 92.0;
    const double approx_ticks = std::max(1.0, static_cast<double>(usable_width) / TARGET_TICK_SPACING_PX);
    const double raw_step = span_ms / approx_ticks;

    // 标尺最小刻度单位限制为 10 ms
    static constexpr std::array<int64_t, 21> NICE_STEPS = {
        10,       20,       50,       100,      200,      500,
        1000,     2000,     5000,     10000,    20000,    30000,
        60000,    120000,   300000,   600000,   1200000,  1800000,
        3600000,  7200000,  14400000
    };
    for (int64_t step : NICE_STEPS) {
        if (static_cast<double>(step) >= raw_step) {
            return step;
        }
    }
    return NICE_STEPS.back();
}

int MinorDivisionsForStep(int64_t major_step) {
    // 确保次刻度间距不小于 10 ms
    if (major_step <= 10) {
        return 1;
    }
    if (major_step == 20) {
        return 2;
    }
    int64_t lead = major_step;
    while (lead >= 10) {
        lead /= 10;
    }
    int divs = 5;
    if (lead == 2) {
        divs = 4;
    } else if (lead == 3) {
        divs = 3;
    }
    while (divs > 1 && (major_step / divs) < 10) {
        --divs;
    }
    return std::max(1, divs);
}

}  // namespace

// ============================================================================
// TrackTimelineItem
// ============================================================================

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

void TrackTimelineItem::SetViewStartRatio(qreal ratio) {
    const qreal clamped = std::clamp<qreal>(ratio, 0.0, 1.0);
    if (qFuzzyCompare(view_start_ratio_ + 1.0, clamped + 1.0)) {
        return;
    }
    view_start_ratio_ = clamped;
    emit viewRangeChanged();
    update();
}

void TrackTimelineItem::SetViewEndRatio(qreal ratio) {
    const qreal clamped = std::clamp<qreal>(ratio, 0.0, 1.0);
    if (qFuzzyCompare(view_end_ratio_ + 1.0, clamped + 1.0)) {
        return;
    }
    view_end_ratio_ = clamped;
    emit viewRangeChanged();
    update();
}

void TrackTimelineItem::SetCollapsedGroups(const QStringList& groups) {
    if (collapsed_groups_ == groups) {
        return;
    }
    collapsed_groups_ = groups;
    if (has_hovered_tick_) {
        has_hovered_tick_ = false;
        hovered_tick_row_ = -1;
        emit hoveredTickChanged();
    }
    emit collapsedGroupsChanged();
    update();
}

void TrackTimelineItem::SetHasSelectedTick(bool has_selected) {
    if (has_selected_tick_ == has_selected) {
        return;
    }
    has_selected_tick_ = has_selected;
    emit selectedTickChanged();
    update();
}

void TrackTimelineItem::SetSelectedTickTopic(const QString& topic) {
    if (selected_tick_topic_ == topic) {
        return;
    }
    selected_tick_topic_ = topic;
    emit selectedTickChanged();
    update();
}

void TrackTimelineItem::SetSelectedTickDataType(const QString& data_type) {
    if (selected_tick_data_type_ == data_type) {
        return;
    }
    selected_tick_data_type_ = data_type;
    emit selectedTickChanged();
    update();
}

void TrackTimelineItem::SetSelectedTickTsMs(double ts_ms) {
    const int64_t next_ts = static_cast<int64_t>(std::llround(ts_ms));
    if (selected_tick_ts_ms_ == next_ts) {
        return;
    }
    selected_tick_ts_ms_ = next_ts;
    emit selectedTickChanged();
    update();
}

bool TrackTimelineItem::IsGroupCollapsed(const std::string& group_key) const {
    if (collapsed_groups_.isEmpty() || group_key.empty()) {
        return false;
    }
    return collapsed_groups_.contains(QString::fromStdString(group_key));
}

std::vector<TrackRowDescriptor> TrackTimelineItem::BuildVisibleRows() const {
    std::vector<TrackRowDescriptor> visible;
    if (!view_model_) {
        return visible;
    }
    const auto all_rows = view_model_->BuildTrackRows();
    visible.reserve(all_rows.size());
    for (const auto& row : all_rows) {
        if (row.is_group || !IsGroupCollapsed(row.group_key)) {
            visible.push_back(row);
        }
    }
    return visible;
}

int TrackTimelineItem::rowIndexAtY(qreal local_y) const {
    if (!view_model_ || local_y < 0.0 || local_y > height()) {
        return -1;
    }

    const qreal content_y = local_y + scroll_y_;
    if (content_y < 0.0) {
        return -1;
    }

    const auto rows = BuildVisibleRows();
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

QVariantMap TrackTimelineItem::hitTestTick(qreal local_x, qreal local_y) const {
    QVariantMap result;
    result.insert(QStringLiteral("hit"), false);
    result.insert(QStringLiteral("rowIndex"), -1);
    result.insert(QStringLiteral("isGroup"), false);

    if (!view_model_ || local_y < 0.0 || local_y > height()) {
        return result;
    }

    const int row_idx = rowIndexAtY(local_y);
    if (row_idx < 0) {
        return result;
    }

    const auto rows = BuildVisibleRows();
    if (static_cast<size_t>(row_idx) >= rows.size()) {
        return result;
    }

    const TrackRowDescriptor& row = rows[static_cast<size_t>(row_idx)];
    qreal row_top_y = -scroll_y_;
    for (int i = 0; i < row_idx; ++i) {
        row_top_y += static_cast<qreal>(rows[static_cast<size_t>(i)].is_group ? group_row_height_ : topic_row_height_);
    }

    result.insert(QStringLiteral("rowIndex"), row_idx);
    result.insert(QStringLiteral("rowTopY"), row_top_y);
    result.insert(QStringLiteral("isGroup"), row.is_group);
    result.insert(QStringLiteral("groupKey"), QString::fromStdString(row.group_key));
    result.insert(QStringLiteral("rendererKind"),
                  QString::fromStdString(RendererKindToString(row.renderer_kind)));

    if (row.is_group) {
        return result;
    }

    const PlaybackState pb = view_model_->PlaybackStateRef();
    const ViewTimeWindow win = ComputeViewTimeWindow(pb, view_start_ratio_, view_end_ratio_);
    if (!win.valid) {
        return result;
    }

    const qreal pad = static_cast<qreal>(horizontal_padding_);
    const qreal usable_w = std::max<qreal>(1.0, width() - 2.0 * pad);
    if (local_x < pad - TICK_HIT_RADIUS_PX || local_x > pad + usable_w + TICK_HIT_RADIUS_PX) {
        return result;
    }

    int64_t target_ts = win.start_ms;
    int64_t min_ts = win.start_ms;
    int64_t max_ts = win.end_ms;
    if (win.span_ms > 0.0) {
        const double center_ratio = std::clamp<double>((local_x - pad) / usable_w, 0.0, 1.0);
        const double lo_ratio =
            std::clamp<double>((local_x - pad - TICK_HIT_RADIUS_PX) / usable_w, 0.0, 1.0);
        const double hi_ratio =
            std::clamp<double>((local_x - pad + TICK_HIT_RADIUS_PX) / usable_w, 0.0, 1.0);

        target_ts = win.start_ms + static_cast<int64_t>(std::llround(center_ratio * win.span_ms));
        min_ts = win.start_ms + static_cast<int64_t>(std::floor(lo_ratio * win.span_ms));
        max_ts = win.start_ms + static_cast<int64_t>(std::ceil(hi_ratio * win.span_ms));
        min_ts = std::clamp(min_ts, win.start_ms, win.end_ms);
        max_ts = std::clamp(max_ts, min_ts, win.end_ms);
    }

    const auto nearest = view_model_->FindNearestTrackTimestamp(
        row.data_type, row.topic, target_ts, min_ts, max_ts);
    if (!nearest.has_value()) {
        return result;
    }

    const double matched_ratio =
        (win.span_ms > 0.0)
            ? std::clamp(static_cast<double>(*nearest - win.start_ms) / win.span_ms, 0.0, 1.0)
            : 0.0;
    const qreal matched_x = pad + matched_ratio * usable_w;
    if (std::abs(local_x - matched_x) > TICK_HIT_RADIUS_PX + 1.0) {
        return result;
    }

    result.insert(QStringLiteral("hit"), true);
    result.insert(QStringLiteral("topic"), QString::fromStdString(row.topic));
    result.insert(QStringLiteral("dataType"), QString::fromStdString(DataTypeToString(row.data_type)));
    result.insert(QStringLiteral("timestampMs"), static_cast<double>(*nearest));
    result.insert(QStringLiteral("tickX"), matched_x);
    return result;
}

QVariantMap TrackTimelineItem::updateHoverAt(qreal local_x, qreal local_y) {
    const QVariantMap hit = hitTestTick(local_x, local_y);
    const bool next_has = hit.value(QStringLiteral("hit")).toBool();
    const int next_row = next_has ? hit.value(QStringLiteral("rowIndex")).toInt() : -1;
    const int64_t next_ts =
        next_has ? static_cast<int64_t>(std::llround(hit.value(QStringLiteral("timestampMs")).toDouble()))
                 : 0;

    if (has_hovered_tick_ != next_has ||
        hovered_tick_row_ != next_row ||
        (next_has && hovered_tick_ts_ms_ != next_ts)) {
        has_hovered_tick_ = next_has;
        hovered_tick_row_ = next_row;
        hovered_tick_ts_ms_ = next_ts;
        emit hoveredTickChanged();
        update();
    }
    return hit;
}

QVariantMap TrackTimelineItem::scrubRowAtX(int row_index, qreal local_x) {
    QVariantMap result;
    result.insert(QStringLiteral("hit"), false);
    result.insert(QStringLiteral("rowIndex"), row_index);

    if (!view_model_ || row_index < 0) {
        return result;
    }

    const auto rows = BuildVisibleRows();
    if (static_cast<size_t>(row_index) >= rows.size()) {
        return result;
    }

    const TrackRowDescriptor& row = rows[static_cast<size_t>(row_index)];
    if (row.is_group) {
        return result;
    }

    const PlaybackState pb = view_model_->PlaybackStateRef();
    const ViewTimeWindow win = ComputeViewTimeWindow(pb, view_start_ratio_, view_end_ratio_);
    if (!win.valid) {
        return result;
    }

    const qreal pad = static_cast<qreal>(horizontal_padding_);
    const qreal usable_w = std::max<qreal>(1.0, width() - 2.0 * pad);
    const double ratio = std::clamp<double>((local_x - pad) / usable_w, 0.0, 1.0);
    const int64_t target_ts =
        (win.span_ms > 0.0)
            ? (win.start_ms + static_cast<int64_t>(std::llround(ratio * win.span_ms)))
            : win.start_ms;

    // 锁定在当前轨道并在当前视口范围内查找距鼠标横向位置最近的数据时间戳
    const auto nearest = view_model_->FindNearestTrackTimestamp(
        row.data_type, row.topic, target_ts, win.start_ms, win.end_ms);
    if (!nearest.has_value()) {
        return result;
    }

    qreal row_top_y = -scroll_y_;
    for (int i = 0; i < row_index; ++i) {
        row_top_y += static_cast<qreal>(rows[static_cast<size_t>(i)].is_group ? group_row_height_ : topic_row_height_);
    }

    const double matched_ratio =
        (win.span_ms > 0.0)
            ? std::clamp(static_cast<double>(*nearest - win.start_ms) / win.span_ms, 0.0, 1.0)
            : 0.0;
    const qreal matched_x = pad + matched_ratio * usable_w;

    if (!has_hovered_tick_ || hovered_tick_row_ != row_index || hovered_tick_ts_ms_ != *nearest) {
        has_hovered_tick_ = true;
        hovered_tick_row_ = row_index;
        hovered_tick_ts_ms_ = *nearest;
        emit hoveredTickChanged();
        update();
    }

    result.insert(QStringLiteral("hit"), true);
    result.insert(QStringLiteral("isGroup"), false);
    result.insert(QStringLiteral("rowTopY"), row_top_y);
    result.insert(QStringLiteral("topic"), QString::fromStdString(row.topic));
    result.insert(QStringLiteral("dataType"), QString::fromStdString(DataTypeToString(row.data_type)));
    result.insert(QStringLiteral("rendererKind"),
                  QString::fromStdString(RendererKindToString(row.renderer_kind)));
    result.insert(QStringLiteral("groupKey"), QString::fromStdString(row.group_key));
    result.insert(QStringLiteral("timestampMs"), static_cast<double>(*nearest));
    result.insert(QStringLiteral("tickX"), matched_x);
    return result;
}

void TrackTimelineItem::clearHover() {
    if (!has_hovered_tick_ && hovered_tick_row_ == -1) {
        return;
    }
    has_hovered_tick_ = false;
    hovered_tick_row_ = -1;
    hovered_tick_ts_ms_ = 0;
    emit hoveredTickChanged();
    update();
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
    const QColor bg_row_hover = is_light_theme_ ? QColor(QStringLiteral("#C5D0DF"))
                                                : QColor(QStringLiteral("#38414F"));
    const QColor border_subtle = is_light_theme_ ? QColor(QStringLiteral("#BCC3CD"))
                                                 : QColor(QStringLiteral("#383C44"));
    const QColor rail_color = is_light_theme_ ? QColor(0, 0, 0, 22)
                                              : QColor(255, 255, 255, 16);
    const QColor tick_color = is_light_theme_ ? QColor(QStringLiteral("#245EC7"))
                                              : QColor(QStringLiteral("#4A85D8"));
    const QColor staged_tick_color = is_light_theme_ ? QColor(36, 94, 199, 82)
                                                     : QColor(74, 133, 216, 88);
    const QColor tick_hover_color = is_light_theme_ ? QColor(QStringLiteral("#1D4ED8"))
                                                    : QColor(QStringLiteral("#6BA8FF"));
    const QColor staged_tick_hover_color = is_light_theme_ ? QColor(36, 94, 199, 145)
                                                           : QColor(107, 168, 255, 145);
    const QColor active_slice_color = is_light_theme_ ? QColor(QStringLiteral("#16A34A"))
                                                      : QColor(QStringLiteral("#2ED573"));
    const QColor active_slice_hover_color = is_light_theme_ ? QColor(QStringLiteral("#15803D"))
                                                            : QColor(QStringLiteral("#4ADE80"));
    const QColor selected_tick_color = is_light_theme_ ? QColor(QStringLiteral("#D97706"))
                                                       : QColor(QStringLiteral("#F59E0B"));
    const QColor playhead_color = is_light_theme_ ? QColor(QStringLiteral("#DC2626"))
                                                  : QColor(QStringLiteral("#EF4444"));

    painter->fillRect(bounds, bg_base);

    if (!view_model_) {
        return;
    }

    const auto rows = BuildVisibleRows();
    const PlaybackState pb = view_model_->PlaybackStateRef();
    const ViewTimeWindow win = ComputeViewTimeWindow(pb, view_start_ratio_, view_end_ratio_);

    const qreal pad = static_cast<qreal>(horizontal_padding_);
    const qreal usable_w = std::max<qreal>(1.0, w - 2.0 * pad);
    const int pixel_bins = std::max(1, static_cast<int>(std::ceil(usable_w)) + 1);

    std::vector<uint8_t> store_occupied;
    std::vector<uint8_t> staging_occupied;
    if (win.valid) {
        store_occupied.resize(static_cast<size_t>(pixel_bins), 0);
        staging_occupied.resize(static_cast<size_t>(pixel_bins), 0);
    }

    const std::string selected_topic_std = selected_tick_topic_.toStdString();
    const std::string selected_type_std = selected_tick_data_type_.toStdString();

    const bool has_playhead = win.valid && !rows.empty() &&
                              pb.current_ts_ms >= win.start_ms && pb.current_ts_ms <= win.end_ms;
    const qreal cursor_x = has_playhead
        ? std::floor(pad + (win.span_ms > 0.0
                                ? std::clamp(static_cast<double>(pb.current_ts_ms - win.start_ms) / win.span_ms, 0.0, 1.0)
                                : 0.0) * usable_w)
        : 0.0;

    // 按分组（或无分组整体）拆分：分组标题行在卡片之外，仅将各分组下的 Topic 轨道行绘制在独立圆角矩形卡片内
    size_t idx = 0;
    qreal block_y = -scroll_y_;
    while (idx < rows.size()) {
        const size_t block_start = idx;
        qreal header_h = 0.0;
        if (rows[idx].is_group) {
            header_h = static_cast<qreal>(group_row_height_);
            ++idx;
        }
        const size_t topic_start = idx;
        qreal topics_h = 0.0;
        while (idx < rows.size() && !rows[idx].is_group) {
            topics_h += static_cast<qreal>(topic_row_height_);
            ++idx;
        }
        const size_t block_end = idx;
        const qreal block_top = block_y;
        const qreal block_h = header_h + topics_h;
        block_y += block_h;

        if (block_top + block_h < 0.0 || block_top > h) {
            continue;
        }

        // 分组标题行不在圆角矩形范畴内，仅在悬浮时绘制行高亮
        if (header_h > 0.0 && static_cast<int>(block_start) == hovered_row_index_) {
            painter->fillRect(QRectF(0.0, block_top, w, header_h), bg_row_hover);
        }

        if (topic_start >= block_end) {
            continue;
        }

        const qreal topics_top = block_top + header_h;
        const QRectF card_rect(0.5, topics_top + 1.0, std::max<qreal>(1.0, w - 1.0), std::max<qreal>(1.0, topics_h - 2.0));
        QPainterPath card_path;
        card_path.addRoundedRect(card_rect, 6.0, 6.0);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->fillPath(card_path, bg_surface);
        painter->setClipPath(card_path);
        painter->setRenderHint(QPainter::Antialiasing, false);

        qreal y = topics_top;
        for (size_t i = topic_start; i < block_end; ++i) {
            const TrackRowDescriptor& row = rows[i];
            const qreal row_h = static_cast<qreal>(row.is_group ? group_row_height_ : topic_row_height_);

            const bool is_hovered_row = (static_cast<int>(i) == hovered_row_index_);
            if (is_hovered_row) {
                painter->fillRect(QRectF(0.0, y, w, row_h), bg_row_hover);
            }

        if (!row.is_group) {
            // 轨道中轴参考线
            const qreal center_y = std::floor(y + row_h * 0.5);
            painter->fillRect(QRectF(pad, center_y, usable_w, 1.0), rail_color);

            if (win.valid) {
                std::fill(store_occupied.begin(), store_occupied.end(), 0);
                std::fill(staging_occupied.begin(), staging_occupied.end(), 0);
                view_model_->MarkTrackOccupiedPixelsByStage(
                    row.data_type,
                    row.topic,
                    win.start_ms,
                    win.end_ms,
                    pixel_bins,
                    store_occupied,
                    staging_occupied);

                const qreal tick_h = std::max<qreal>(6.0, row_h - 10.0);
                const qreal tick_y = std::floor(y + (row_h - tick_h) * 0.5);

                auto draw_occupied_runs = [&](const std::vector<uint8_t>& mask,
                                              const QColor& color) {
                    int px = 0;
                    while (px < pixel_bins) {
                        if (mask[static_cast<size_t>(px)] == 0) {
                            ++px;
                            continue;
                        }
                        const int run_start = px;
                        while (px + 1 < pixel_bins && mask[static_cast<size_t>(px + 1)] != 0) {
                            ++px;
                        }
                        const int run_end = px;
                        const qreal rx = std::floor(pad + static_cast<qreal>(run_start) - TICK_RECT_WIDTH * 0.5);
                        const qreal rw = static_cast<qreal>(run_end - run_start) + TICK_RECT_WIDTH;
                        painter->fillRect(QRectF(rx, tick_y, rw, tick_h), color);
                        ++px;
                    }
                };

                // 1) 尚在待分发队列（未入快照仓库、正按回放/固定模拟倍速 feed）的数据块使用浅色绘制
                draw_occupied_runs(staging_occupied, staged_tick_color);
                // 2) 已进入快照仓库（TimelineStore）的数据块覆盖绘制为正常深色
                draw_occupied_runs(store_occupied, tick_color);

                // 当前 TopicSlice 命中的小矩形（与普通小矩形严格等宽，仅以颜色和高度区分）
                if (row.has_matched_slice &&
                    row.matched_ts_ms >= win.start_ms &&
                    row.matched_ts_ms <= win.end_ms) {
                    const double ratio =
                        (win.span_ms > 0.0)
                            ? std::clamp(static_cast<double>(row.matched_ts_ms - win.start_ms) / win.span_ms,
                                         0.0,
                                         1.0)
                            : 0.0;
                    const qreal active_cx = pad + ratio * usable_w;
                    const qreal active_h = std::max<qreal>(10.0, row_h - 6.0);
                    const qreal active_y = std::floor(y + (row_h - active_h) * 0.5);
                    const qreal active_x = std::floor(active_cx - TICK_RECT_WIDTH * 0.5);
                    painter->fillRect(
                        QRectF(active_x, active_y, TICK_RECT_WIDTH, active_h),
                        active_slice_color);
                }

                // 已点击选中的数据小矩形高亮标记（与普通小矩形严格等宽，仅以颜色和高度区分）
                const bool is_selected_row =
                    has_selected_tick_ &&
                    row.topic == selected_topic_std &&
                    DataTypeToString(row.data_type) == selected_type_std &&
                    selected_tick_ts_ms_ >= win.start_ms &&
                    selected_tick_ts_ms_ <= win.end_ms;
                if (is_selected_row) {
                    const double sel_ratio =
                        (win.span_ms > 0.0)
                            ? std::clamp(static_cast<double>(selected_tick_ts_ms_ - win.start_ms) / win.span_ms,
                                         0.0,
                                         1.0)
                            : 0.0;
                    const qreal sel_cx = pad + sel_ratio * usable_w;
                    const qreal sel_h = std::max<qreal>(12.0, row_h - 4.0);
                    const qreal sel_y = std::floor(y + (row_h - sel_h) * 0.5);
                    const qreal sel_x = std::floor(sel_cx - TICK_RECT_WIDTH * 0.5);
                    painter->fillRect(
                        QRectF(sel_x, sel_y, TICK_RECT_WIDTH, sel_h),
                        selected_tick_color);
                }

                // 鼠标悬浮（或拖拽预览）在数据轨道小矩形上时：保持相同宽度，高度填满整条轨道
                if (has_hovered_tick_ &&
                    static_cast<int>(i) == hovered_tick_row_ &&
                    hovered_tick_ts_ms_ >= win.start_ms &&
                    hovered_tick_ts_ms_ <= win.end_ms) {
                    const double hover_ratio =
                        (win.span_ms > 0.0)
                            ? std::clamp(static_cast<double>(hovered_tick_ts_ms_ - win.start_ms) / win.span_ms,
                                         0.0,
                                         1.0)
                            : 0.0;
                    const qreal hcx = pad + hover_ratio * usable_w;
                    const qreal hx = std::floor(hcx - TICK_RECT_WIDTH * 0.5);

                    const bool is_hover_selected =
                        is_selected_row && (selected_tick_ts_ms_ == hovered_tick_ts_ms_);
                    const bool is_hover_active =
                        row.has_matched_slice && (row.matched_ts_ms == hovered_tick_ts_ms_);
                    const int hover_bin = std::clamp(
                        static_cast<int>(std::llround(hover_ratio * static_cast<double>(pixel_bins - 1))),
                        0,
                        pixel_bins - 1);
                    const bool is_staged_only =
                        store_occupied[static_cast<size_t>(hover_bin)] == 0 &&
                        staging_occupied[static_cast<size_t>(hover_bin)] != 0;
                    const QColor& hover_fill =
                        is_hover_selected
                            ? selected_tick_color
                            : (is_hover_active
                                   ? active_slice_hover_color
                                   : (is_staged_only ? staged_tick_hover_color : tick_hover_color));

                    const qreal full_h = std::max<qreal>(1.0, row_h - 1.0);
                    painter->fillRect(QRectF(hx, y, TICK_RECT_WIDTH, full_h), hover_fill);
                }
            }
        }

        // 组内相邻行之间的 1px 分隔线（最后一行不画，由卡片圆角边框收尾）
        if (i + 1 < block_end) {
            painter->fillRect(QRectF(0.0, y + row_h - 1.0, w, 1.0), border_subtle);
        }
        y += row_h;
    }

        // 卡片内部当前播放时间戳竖线（严格裁剪在分组圆角卡片内）
        if (has_playhead) {
            painter->fillRect(QRectF(cursor_x, card_rect.top(), PLAYHEAD_LINE_WIDTH, card_rect.height()), playhead_color);
        }

        painter->restore();

        // 分组卡片 1px 圆角边框
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(border_subtle, 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(card_rect, 6.0, 6.0);
        painter->restore();
    }
}

// ============================================================================
// TrackMinimapItem
// ============================================================================

TrackMinimapItem::TrackMinimapItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setRenderTarget(QQuickPaintedItem::Image);
    setAntialiasing(true);
    setOpaquePainting(false);
}

void TrackMinimapItem::SetViewModel(QObject* view_model) {
    auto* typed = qobject_cast<AppViewModel*>(view_model);
    if (view_model_.data() == typed) {
        return;
    }
    view_model_ = typed;
    emit viewModelChanged();
    update();
}

void TrackMinimapItem::SetRevision(int revision) {
    if (revision_ == revision) {
        return;
    }
    revision_ = revision;
    emit revisionChanged();
    update();
}

void TrackMinimapItem::SetIsLightTheme(bool is_light) {
    if (is_light_theme_ == is_light) {
        return;
    }
    is_light_theme_ = is_light;
    emit isLightThemeChanged();
    update();
}

void TrackMinimapItem::SetHorizontalPadding(int padding) {
    const int clamped = std::max(0, padding);
    if (horizontal_padding_ == clamped) {
        return;
    }
    horizontal_padding_ = clamped;
    emit layoutChanged();
    update();
}

void TrackMinimapItem::SetViewStartRatio(qreal ratio) {
    const qreal clamped = std::clamp<qreal>(ratio, 0.0, 1.0);
    if (qFuzzyCompare(view_start_ratio_ + 1.0, clamped + 1.0)) {
        return;
    }
    view_start_ratio_ = clamped;
    emit viewRangeChanged();
    update();
}

void TrackMinimapItem::SetViewEndRatio(qreal ratio) {
    const qreal clamped = std::clamp<qreal>(ratio, 0.0, 1.0);
    if (qFuzzyCompare(view_end_ratio_ + 1.0, clamped + 1.0)) {
        return;
    }
    view_end_ratio_ = clamped;
    emit viewRangeChanged();
    update();
}

void TrackMinimapItem::SetHoveredViewport(bool hovered) {
    if (hovered_viewport_ == hovered) {
        return;
    }
    hovered_viewport_ = hovered;
    emit interactionChanged();
    update();
}

void TrackMinimapItem::SetDraggingViewport(bool dragging) {
    if (dragging_viewport_ == dragging) {
        return;
    }
    dragging_viewport_ = dragging;
    emit interactionChanged();
    update();
}

void TrackMinimapItem::paint(QPainter* painter) {
    if (painter == nullptr) {
        return;
    }

    const QRectF bounds = boundingRect();
    const qreal w = bounds.width();
    const qreal h = bounds.height();
    if (w <= 0.0 || h <= 0.0) {
        return;
    }

    const QColor rail_color = is_light_theme_ ? QColor(0, 0, 0, 16)
                                              : QColor(255, 255, 255, 14);
    const QColor tick_color = is_light_theme_ ? QColor(36, 94, 199, 195)
                                              : QColor(74, 133, 216, 200);
    const QColor staged_tick_color = is_light_theme_ ? QColor(36, 94, 199, 75)
                                                     : QColor(74, 133, 216, 80);
    const QColor playhead_color = is_light_theme_ ? QColor(QStringLiteral("#DC2626"))
                                                  : QColor(QStringLiteral("#EF4444"));
    const QColor viewport_border = is_light_theme_
                                       ? (dragging_viewport_ || hovered_viewport_
                                              ? QColor(QStringLiteral("#1D4ED8"))
                                              : QColor(QStringLiteral("#245EC7")))
                                       : (dragging_viewport_ || hovered_viewport_
                                              ? QColor(QStringLiteral("#6BA8FF"))
                                              : QColor(QStringLiteral("#4A85D8")));
    const QColor viewport_fill = is_light_theme_
                                     ? QColor(36, 94, 199, dragging_viewport_ ? 58 : (hovered_viewport_ ? 44 : 28))
                                     : QColor(74, 133, 216, dragging_viewport_ ? 72 : (hovered_viewport_ ? 56 : 38));

    if (!view_model_) {
        return;
    }

    const auto all_rows = view_model_->BuildTrackRows();
    std::vector<const TrackRowDescriptor*> topic_rows;
    topic_rows.reserve(all_rows.size());
    for (const auto& row : all_rows) {
        if (!row.is_group) {
            topic_rows.push_back(&row);
        }
    }

    const PlaybackState pb = view_model_->PlaybackStateRef();
    const bool has_data = pb.has_data;
    const int64_t total_start = pb.start_ts_ms;
    const int64_t total_end = std::max(pb.start_ts_ms, pb.loaded_end_ts_ms);
    const double total_span = static_cast<double>(total_end - total_start);

    const qreal pad = static_cast<qreal>(horizontal_padding_);
    const qreal usable_w = std::max<qreal>(1.0, w - 2.0 * pad);
    const int pixel_bins = std::max(1, static_cast<int>(std::ceil(usable_w)) + 1);

    // 绘制所有已启用 Topic 轨道在完整时间轴上的缩略分布
    if (!topic_rows.empty()) {
        const qreal v_pad = 6.0;
        const qreal avail_h = std::max<qreal>(4.0, h - 2.0 * v_pad);
        const qreal stride = avail_h / static_cast<qreal>(topic_rows.size());
        const qreal bar_h = std::clamp<qreal>(std::floor(stride * 0.65), 2.0, 5.0);

        std::vector<uint8_t> store_occupied;
        std::vector<uint8_t> staging_occupied;
        if (has_data) {
            store_occupied.resize(static_cast<size_t>(pixel_bins), 0);
            staging_occupied.resize(static_cast<size_t>(pixel_bins), 0);
        }

        for (size_t idx = 0; idx < topic_rows.size(); ++idx) {
            const TrackRowDescriptor* row = topic_rows[idx];
            const qreal band_top = v_pad + static_cast<qreal>(idx) * stride;
            const qreal bar_y = std::floor(band_top + (stride - bar_h) * 0.5);
            const qreal rail_y = std::floor(band_top + stride * 0.5);
            painter->fillRect(QRectF(pad, rail_y, usable_w, 1.0), rail_color);

            if (!has_data) {
                continue;
            }
            std::fill(store_occupied.begin(), store_occupied.end(), 0);
            std::fill(staging_occupied.begin(), staging_occupied.end(), 0);
            view_model_->MarkTrackOccupiedPixelsByStage(
                row->data_type,
                row->topic,
                total_start,
                total_end,
                pixel_bins,
                store_occupied,
                staging_occupied);

            auto draw_minimap_runs = [&](const std::vector<uint8_t>& mask, const QColor& color) {
                int px = 0;
                while (px < pixel_bins) {
                    if (mask[static_cast<size_t>(px)] == 0) {
                        ++px;
                        continue;
                    }
                    const int run_start = px;
                    while (px + 1 < pixel_bins && mask[static_cast<size_t>(px + 1)] != 0) {
                        ++px;
                    }
                    const int run_end = px;
                    const qreal rx = std::floor(pad + static_cast<qreal>(run_start));
                    const qreal rw = std::max<qreal>(2.0, static_cast<qreal>(run_end - run_start + 1));
                    painter->fillRect(QRectF(rx, bar_y, rw, bar_h), color);
                    ++px;
                }
            };

            draw_minimap_runs(staging_occupied, staged_tick_color);
            draw_minimap_runs(store_occupied, tick_color);
        }
    }

    // 完整时间轴上的红色当前播放竖线
    if (has_data && !topic_rows.empty()) {
        const double cursor_ratio =
            (total_span > 0.0)
                ? std::clamp(static_cast<double>(pb.current_ts_ms - total_start) / total_span, 0.0, 1.0)
                : 0.0;
        const qreal cursor_x = std::floor(pad + cursor_ratio * usable_w);
        painter->fillRect(QRectF(cursor_x, 0.0, 1.5, h), playhead_color);
    }

    // 视口高亮矩形（视口外沿用小地图自身背景色）
    const qreal s = std::clamp<qreal>(view_start_ratio_, 0.0, 1.0);
    const qreal e = std::clamp<qreal>(view_end_ratio_, s, 1.0);
    qreal vx0 = pad + s * usable_w;
    qreal vx1 = pad + e * usable_w;
    constexpr qreal MIN_VIEWPORT_W = 8.0;
    if (vx1 - vx0 < MIN_VIEWPORT_W) {
        const qreal center = (vx0 + vx1) * 0.5;
        vx0 = std::clamp<qreal>(center - MIN_VIEWPORT_W * 0.5, pad, pad + usable_w - MIN_VIEWPORT_W);
        vx1 = vx0 + MIN_VIEWPORT_W;
    }

    // 圆角高亮视口矩形与边框（上下左右与外围圆角卡片保持等距边距）
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const qreal v_margin = pad;
    const QRectF vp_rect(
        std::floor(vx0) + 0.5,
        v_margin + 0.5,
        std::max<qreal>(MIN_VIEWPORT_W, std::ceil(vx1 - vx0)) - 1.0,
        std::max<qreal>(2.0, h - v_margin * 2.0 - 1.0)
    );
    constexpr qreal vp_radius = 4.0;
    painter->setBrush(viewport_fill);
    painter->setPen(QPen(viewport_border, 1.5));
    painter->drawRoundedRect(vp_rect, vp_radius, vp_radius);
    painter->restore();
}

// ============================================================================
// TrackRulerItem
// ============================================================================

TrackRulerItem::TrackRulerItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setRenderTarget(QQuickPaintedItem::Image);
    setAntialiasing(false);
    setOpaquePainting(true);
}

void TrackRulerItem::SetViewModel(QObject* view_model) {
    auto* typed = qobject_cast<AppViewModel*>(view_model);
    if (view_model_.data() == typed) {
        return;
    }
    view_model_ = typed;
    emit viewModelChanged();
    emit cellStepMsChanged();
    update();
}

void TrackRulerItem::SetRevision(int revision) {
    if (revision_ == revision) {
        return;
    }
    revision_ = revision;
    emit revisionChanged();
    emit cellStepMsChanged();
    update();
}

void TrackRulerItem::SetIsLightTheme(bool is_light) {
    if (is_light_theme_ == is_light) {
        return;
    }
    is_light_theme_ = is_light;
    emit isLightThemeChanged();
    update();
}

void TrackRulerItem::SetHorizontalPadding(int padding) {
    const int clamped = std::max(0, padding);
    if (horizontal_padding_ == clamped) {
        return;
    }
    horizontal_padding_ = clamped;
    emit layoutChanged();
    emit cellStepMsChanged();
    update();
}

void TrackRulerItem::SetViewStartRatio(qreal ratio) {
    const qreal clamped = std::clamp<qreal>(ratio, 0.0, 1.0);
    if (qFuzzyCompare(view_start_ratio_ + 1.0, clamped + 1.0)) {
        return;
    }
    view_start_ratio_ = clamped;
    emit viewRangeChanged();
    emit cellStepMsChanged();
    update();
}

void TrackRulerItem::SetViewEndRatio(qreal ratio) {
    const qreal clamped = std::clamp<qreal>(ratio, 0.0, 1.0);
    if (qFuzzyCompare(view_end_ratio_ + 1.0, clamped + 1.0)) {
        return;
    }
    view_end_ratio_ = clamped;
    emit viewRangeChanged();
    emit cellStepMsChanged();
    update();
}

void TrackRulerItem::SetHoverActive(bool active) {
    if (hover_active_ == active) {
        return;
    }
    hover_active_ = active;
    emit hoverChanged();
    update();
}

void TrackRulerItem::SetHoverX(qreal x) {
    if (qFuzzyCompare(hover_x_ + 1.0, x + 1.0)) {
        return;
    }
    hover_x_ = x;
    emit hoverChanged();
    update();
}

void TrackRulerItem::SetMonoFontFamily(const QString& family) {
    if (mono_font_family_ == family) {
        return;
    }
    mono_font_family_ = family;
    emit layoutChanged();
    update();
}

void TrackRulerItem::SetMonoFontPixelSize(int px) {
    const int clamped = std::max(6, px);
    if (mono_font_pixel_size_ == clamped) {
        return;
    }
    mono_font_pixel_size_ = clamped;
    emit layoutChanged();
    update();
}

double TrackRulerItem::CellStepMs() const {
    if (!view_model_) {
        return 0.0;
    }
    const PlaybackState pb = view_model_->PlaybackStateRef();
    const ViewTimeWindow win = ComputeViewTimeWindow(pb, view_start_ratio_, view_end_ratio_);
    if (!win.valid) {
        return 0.0;
    }
    const qreal pad = static_cast<qreal>(horizontal_padding_);
    const qreal usable_w = std::max<qreal>(1.0, width() - 2.0 * pad);
    if (win.span_ms <= 0.0) {
        return 10.0;
    }
    const int64_t major_step = PickNiceRulerStepMs(win.span_ms, usable_w);
    const int minor_divs = MinorDivisionsForStep(major_step);
    return static_cast<double>(major_step) / static_cast<double>(std::max(1, minor_divs));
}

void TrackRulerItem::geometryChange(const QRectF& new_geometry, const QRectF& old_geometry) {
    QQuickPaintedItem::geometryChange(new_geometry, old_geometry);
    if (!qFuzzyCompare(new_geometry.width() + 1.0, old_geometry.width() + 1.0)) {
        emit cellStepMsChanged();
    }
}

void TrackRulerItem::paint(QPainter* painter) {
    if (painter == nullptr) {
        return;
    }

    const QRectF bounds = boundingRect();
    const qreal w = bounds.width();
    const qreal h = bounds.height();
    if (w <= 0.0 || h <= 0.0) {
        return;
    }

    const QColor bg_ruler = is_light_theme_ ? QColor(QStringLiteral("#D7DBE0"))
                                            : QColor(QStringLiteral("#1B1D20"));
    const QColor major_tick_color = is_light_theme_ ? QColor(QStringLiteral("#6B7482"))
                                                    : QColor(QStringLiteral("#7D8594"));
    const QColor minor_tick_color = is_light_theme_ ? QColor(QStringLiteral("#9AA3B0"))
                                                    : QColor(QStringLiteral("#4C525E"));
    const QColor text_color = is_light_theme_ ? QColor(QStringLiteral("#454D59"))
                                              : QColor(QStringLiteral("#9BA1AC"));
    const QColor playhead_color = is_light_theme_ ? QColor(QStringLiteral("#DC2626"))
                                                  : QColor(QStringLiteral("#EF4444"));
    const QColor hover_red_color = is_light_theme_ ? QColor(220, 38, 38, 85)
                                                   : QColor(239, 68, 68, 95);

    painter->fillRect(bounds, bg_ruler);

    if (!view_model_) {
        return;
    }

    const PlaybackState pb = view_model_->PlaybackStateRef();
    const ViewTimeWindow win = ComputeViewTimeWindow(pb, view_start_ratio_, view_end_ratio_);
    const qreal pad = static_cast<qreal>(horizontal_padding_);
    const qreal usable_w = std::max<qreal>(1.0, w - 2.0 * pad);

    QFont font;
    font.setFamily(mono_font_family_.isEmpty() ? QStringLiteral("Maple Mono CN")
                                               : mono_font_family_);
    font.setPixelSize(std::max(6, mono_font_pixel_size_));
    painter->setFont(font);
    const QFontMetricsF fm(font);

    if (win.valid) {
        if (win.span_ms <= 0.0) {
            const qreal x = std::floor(pad);
            painter->fillRect(QRectF(x, h - 9.0, 1.0, 8.0), major_tick_color);
            painter->setPen(text_color);
            painter->drawText(QRectF(x + 3.0, 1.0, w - x - 6.0, h - 10.0),
                              Qt::AlignLeft | Qt::AlignVCenter,
                              QStringLiteral("%1 ms").arg(win.start_ms));
        } else {
            const int64_t major_step = PickNiceRulerStepMs(win.span_ms, usable_w);
            const int minor_divs = MinorDivisionsForStep(major_step);
            const double minor_step = static_cast<double>(major_step) / static_cast<double>(minor_divs);

            // 先绘制次刻度线
            if (minor_divs > 1 && minor_step >= 1.0) {
                const int64_t first_minor_idx = static_cast<int64_t>(
                    std::ceil(static_cast<double>(win.start_ms) / minor_step));
                const int64_t last_minor_idx = static_cast<int64_t>(
                    std::floor(static_cast<double>(win.end_ms) / minor_step));
                const int64_t max_minor_ticks = 600;
                if (last_minor_idx - first_minor_idx <= max_minor_ticks) {
                    for (int64_t idx = first_minor_idx; idx <= last_minor_idx; ++idx) {
                        const double ts = static_cast<double>(idx) * minor_step;
                        const double ratio = (ts - static_cast<double>(win.start_ms)) / win.span_ms;
                        if (ratio < -1e-6 || ratio > 1.0 + 1e-6) {
                            continue;
                        }
                        const qreal tx = std::floor(pad + std::clamp(ratio, 0.0, 1.0) * usable_w);
                        painter->fillRect(QRectF(tx, h - 5.0, 1.0, 4.0), minor_tick_color);
                    }
                }
            }

            // 再绘制主刻度线与时间戳文本标签（防重叠裁剪）
            const int64_t first_major =
                ((win.start_ms >= 0) ? ((win.start_ms + major_step - 1) / major_step)
                                     : (win.start_ms / major_step)) *
                major_step;
            qreal last_label_right = -1e9;
            painter->setPen(text_color);

            for (int64_t ts = first_major; ts <= win.end_ms; ts += major_step) {
                const double ratio = static_cast<double>(ts - win.start_ms) / win.span_ms;
                if (ratio < -1e-6 || ratio > 1.0 + 1e-6) {
                    continue;
                }
                const qreal tx = std::floor(pad + std::clamp(ratio, 0.0, 1.0) * usable_w);
                painter->fillRect(QRectF(tx, h - 9.0, 1.0, 8.0), major_tick_color);

                const QString label = QStringLiteral("%1 ms").arg(ts);
                const qreal lw = fm.horizontalAdvance(label);
                qreal lx = tx + 3.0;
                if (lx + lw > w - 4.0) {
                    lx = tx - lw - 3.0;
                }
                if (lx >= last_label_right + 8.0 && lx >= 2.0 && lx + lw <= w - 2.0) {
                    painter->drawText(QRectF(lx, 1.0, lw + 2.0, h - 10.0),
                                      Qt::AlignLeft | Qt::AlignVCenter,
                                      label);
                    last_label_right = lx + lw;
                }
                if (ts > win.end_ms - major_step) {
                    break;
                }
            }
        }
    }

    // 标尺悬浮浅红色纵向参考线顶部延伸段（置于当前播放位置深红线下方）
    if (hover_active_ && win.valid) {
        const qreal hx = std::floor(std::clamp<qreal>(hover_x_, pad, pad + usable_w));
        painter->fillRect(QRectF(hx, 0.0, 1.0, h), hover_red_color);
    }

    // 当前播放位置深红色竖线贯穿整条标尺，与下方轨道区的播放位置红线严丝合缝连通
    if (win.valid && pb.current_ts_ms >= win.start_ms && pb.current_ts_ms <= win.end_ms) {
        const double cur_ratio =
            (win.span_ms > 0.0)
                ? std::clamp(static_cast<double>(pb.current_ts_ms - win.start_ms) / win.span_ms, 0.0, 1.0)
                : 0.0;
        const qreal cx = std::floor(pad + cur_ratio * usable_w);
        painter->fillRect(QRectF(cx, 0.0, PLAYHEAD_LINE_WIDTH, h), playhead_color);
    }
}

}  // namespace robot_replay
