#ifndef ROBOT_REPLAY_APP_TRACK_TIMELINE_ITEM_H_
#define ROBOT_REPLAY_APP_TRACK_TIMELINE_ITEM_H_

#include <QPointer>
#include <QQuickPaintedItem>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <cstdint>
#include <vector>

#include "app/app_view_model.h"

namespace robot_replay {

// Tracks 非模态窗口时间轴轨道自绘组件：
// - 直接读取 AppViewModel 中的分组轨道描述、TimelineStore 与 OrderedStagingQueue 已加载时间戳，
//   零 QML 大数组序列化，毫秒级完成数十万条日志的局部缩放视口像素投影与渲染；
// - 支持组折叠/展开、局部时间范围 [viewStartRatio, viewEndRatio] 缩放与平移、
//   左右同步行悬浮高亮（含组名行）、悬浮小矩形填满轨道高度、点击选中数据块预览、
//   当前 TopicSlice 异色高亮矩形，以及贯穿所有轨道的红色当前播放时间戳竖线。
class TrackTimelineItem : public QQuickPaintedItem {
    Q_OBJECT

    Q_PROPERTY(QObject* viewModel READ ViewModel WRITE SetViewModel NOTIFY viewModelChanged)
    Q_PROPERTY(int revision READ Revision WRITE SetRevision NOTIFY revisionChanged)
    Q_PROPERTY(qreal scrollY READ ScrollY WRITE SetScrollY NOTIFY scrollYChanged)
    Q_PROPERTY(int hoveredRowIndex READ HoveredRowIndex WRITE SetHoveredRowIndex NOTIFY hoveredRowIndexChanged)
    Q_PROPERTY(bool isLightTheme READ IsLightTheme WRITE SetIsLightTheme NOTIFY isLightThemeChanged)
    Q_PROPERTY(int groupRowHeight READ GroupRowHeight WRITE SetGroupRowHeight NOTIFY rowMetricsChanged)
    Q_PROPERTY(int topicRowHeight READ TopicRowHeight WRITE SetTopicRowHeight NOTIFY rowMetricsChanged)
    Q_PROPERTY(int horizontalPadding READ HorizontalPadding WRITE SetHorizontalPadding NOTIFY rowMetricsChanged)
    Q_PROPERTY(qreal viewStartRatio READ ViewStartRatio WRITE SetViewStartRatio NOTIFY viewRangeChanged)
    Q_PROPERTY(qreal viewEndRatio READ ViewEndRatio WRITE SetViewEndRatio NOTIFY viewRangeChanged)
    Q_PROPERTY(QStringList collapsedGroups READ CollapsedGroups WRITE SetCollapsedGroups NOTIFY collapsedGroupsChanged)
    Q_PROPERTY(bool hasHoveredTick READ HasHoveredTick NOTIFY hoveredTickChanged)
    Q_PROPERTY(int hoveredTickRow READ HoveredTickRow NOTIFY hoveredTickChanged)
    Q_PROPERTY(double hoveredTickTsMs READ HoveredTickTsMs NOTIFY hoveredTickChanged)
    Q_PROPERTY(bool hasSelectedTick READ HasSelectedTick WRITE SetHasSelectedTick NOTIFY selectedTickChanged)
    Q_PROPERTY(QString selectedTickTopic READ SelectedTickTopic WRITE SetSelectedTickTopic NOTIFY selectedTickChanged)
    Q_PROPERTY(QString selectedTickDataType READ SelectedTickDataType WRITE SetSelectedTickDataType NOTIFY selectedTickChanged)
    Q_PROPERTY(double selectedTickTsMs READ SelectedTickTsMs WRITE SetSelectedTickTsMs NOTIFY selectedTickChanged)

public:
    explicit TrackTimelineItem(QQuickItem* parent = nullptr);

    QObject* ViewModel() const { return view_model_.data(); }
    void SetViewModel(QObject* view_model);

    int Revision() const { return revision_; }
    void SetRevision(int revision);

    qreal ScrollY() const { return scroll_y_; }
    void SetScrollY(qreal scroll_y);

    int HoveredRowIndex() const { return hovered_row_index_; }
    void SetHoveredRowIndex(int index);

    bool IsLightTheme() const { return is_light_theme_; }
    void SetIsLightTheme(bool is_light);

    int GroupRowHeight() const { return group_row_height_; }
    void SetGroupRowHeight(int height);

    int TopicRowHeight() const { return topic_row_height_; }
    void SetTopicRowHeight(int height);

    int HorizontalPadding() const { return horizontal_padding_; }
    void SetHorizontalPadding(int padding);

    qreal ViewStartRatio() const { return view_start_ratio_; }
    void SetViewStartRatio(qreal ratio);

    qreal ViewEndRatio() const { return view_end_ratio_; }
    void SetViewEndRatio(qreal ratio);

    QStringList CollapsedGroups() const { return collapsed_groups_; }
    void SetCollapsedGroups(const QStringList& groups);

    bool HasHoveredTick() const { return has_hovered_tick_; }
    int HoveredTickRow() const { return hovered_tick_row_; }
    double HoveredTickTsMs() const { return static_cast<double>(hovered_tick_ts_ms_); }

    bool HasSelectedTick() const { return has_selected_tick_; }
    void SetHasSelectedTick(bool has_selected);

    QString SelectedTickTopic() const { return selected_tick_topic_; }
    void SetSelectedTickTopic(const QString& topic);

    QString SelectedTickDataType() const { return selected_tick_data_type_; }
    void SetSelectedTickDataType(const QString& data_type);

    double SelectedTickTsMs() const { return static_cast<double>(selected_tick_ts_ms_); }
    void SetSelectedTickTsMs(double ts_ms);

    // 根据画布局部 Y 坐标（自动叠加 scrollY，遵循折叠状态）精确反查命中的可见行索引，未命中返回 -1
    Q_INVOKABLE int rowIndexAtY(qreal local_y) const;

    // 命中测试：检测画布局部坐标 (local_x, local_y) 是否落在某条 Topic 轨道的数据小矩形上
    Q_INVOKABLE QVariantMap hitTestTick(qreal local_x, qreal local_y) const;

    // 同步更新鼠标悬浮命中的数据小矩形并按需重绘，返回完整命中信息（含 rowIndex、rowTopY、tickX 与 isGroup）
    Q_INVOKABLE QVariantMap updateHoverAt(qreal local_x, qreal local_y);

    // 锁定指定行索引，仅按局部 X 坐标在当前视口内查找该轨道最近的数据小矩形并同步高亮（供按住拖拽预览使用）
    Q_INVOKABLE QVariantMap scrubRowAtX(int row_index, qreal local_x);

    // 清空悬浮数据小矩形高亮
    Q_INVOKABLE void clearHover();

    void paint(QPainter* painter) override;

signals:
    void viewModelChanged();
    void revisionChanged();
    void scrollYChanged();
    void hoveredRowIndexChanged();
    void isLightThemeChanged();
    void rowMetricsChanged();
    void viewRangeChanged();
    void collapsedGroupsChanged();
    void hoveredTickChanged();
    void selectedTickChanged();

private:
    std::vector<TrackRowDescriptor> BuildVisibleRows() const;
    bool IsGroupCollapsed(const std::string& group_key) const;

    QPointer<AppViewModel> view_model_;
    int revision_ = 0;
    qreal scroll_y_ = 0.0;
    int hovered_row_index_ = -1;
    bool is_light_theme_ = false;
    int group_row_height_ = 24;
    int topic_row_height_ = 26;
    int horizontal_padding_ = 8;
    qreal view_start_ratio_ = 0.0;
    qreal view_end_ratio_ = 1.0;
    QStringList collapsed_groups_;

    bool has_hovered_tick_ = false;
    int hovered_tick_row_ = -1;
    int64_t hovered_tick_ts_ms_ = 0;

    bool has_selected_tick_ = false;
    QString selected_tick_topic_;
    QString selected_tick_data_type_;
    int64_t selected_tick_ts_ms_ = 0;
};

// Tracks 窗口底部全时间轴缩略小地图：
// - 在约三个轨道高度的区域内呈现所有已启用 Topic 轨道在完整时间轴上的数据分布；
// - 用高亮矩形框标示当前轨道视口所占的 [viewStartRatio, viewEndRatio] 范围。
class TrackMinimapItem : public QQuickPaintedItem {
    Q_OBJECT

    Q_PROPERTY(QObject* viewModel READ ViewModel WRITE SetViewModel NOTIFY viewModelChanged)
    Q_PROPERTY(int revision READ Revision WRITE SetRevision NOTIFY revisionChanged)
    Q_PROPERTY(bool isLightTheme READ IsLightTheme WRITE SetIsLightTheme NOTIFY isLightThemeChanged)
    Q_PROPERTY(int horizontalPadding READ HorizontalPadding WRITE SetHorizontalPadding NOTIFY layoutChanged)
    Q_PROPERTY(qreal viewStartRatio READ ViewStartRatio WRITE SetViewStartRatio NOTIFY viewRangeChanged)
    Q_PROPERTY(qreal viewEndRatio READ ViewEndRatio WRITE SetViewEndRatio NOTIFY viewRangeChanged)
    Q_PROPERTY(bool hoveredViewport READ HoveredViewport WRITE SetHoveredViewport NOTIFY interactionChanged)
    Q_PROPERTY(bool draggingViewport READ DraggingViewport WRITE SetDraggingViewport NOTIFY interactionChanged)

public:
    explicit TrackMinimapItem(QQuickItem* parent = nullptr);

    QObject* ViewModel() const { return view_model_.data(); }
    void SetViewModel(QObject* view_model);

    int Revision() const { return revision_; }
    void SetRevision(int revision);

    bool IsLightTheme() const { return is_light_theme_; }
    void SetIsLightTheme(bool is_light);

    int HorizontalPadding() const { return horizontal_padding_; }
    void SetHorizontalPadding(int padding);

    qreal ViewStartRatio() const { return view_start_ratio_; }
    void SetViewStartRatio(qreal ratio);

    qreal ViewEndRatio() const { return view_end_ratio_; }
    void SetViewEndRatio(qreal ratio);

    bool HoveredViewport() const { return hovered_viewport_; }
    void SetHoveredViewport(bool hovered);

    bool DraggingViewport() const { return dragging_viewport_; }
    void SetDraggingViewport(bool dragging);

    void paint(QPainter* painter) override;

signals:
    void viewModelChanged();
    void revisionChanged();
    void isLightThemeChanged();
    void layoutChanged();
    void viewRangeChanged();
    void interactionChanged();

private:
    QPointer<AppViewModel> view_model_;
    int revision_ = 0;
    bool is_light_theme_ = false;
    int horizontal_padding_ = 8;
    qreal view_start_ratio_ = 0.0;
    qreal view_end_ratio_ = 1.0;
    bool hovered_viewport_ = false;
    bool dragging_viewport_ = false;
};

// Tracks 窗口轨道区域上方时间比例尺：
// - 根据当前显示的时间范围动态计算主/次刻度与时间戳标签；
// - 同步绘制当前播放位置刻度标记与鼠标悬浮时的浅红色参考竖线。
class TrackRulerItem : public QQuickPaintedItem {
    Q_OBJECT

    Q_PROPERTY(QObject* viewModel READ ViewModel WRITE SetViewModel NOTIFY viewModelChanged)
    Q_PROPERTY(int revision READ Revision WRITE SetRevision NOTIFY revisionChanged)
    Q_PROPERTY(bool isLightTheme READ IsLightTheme WRITE SetIsLightTheme NOTIFY isLightThemeChanged)
    Q_PROPERTY(int horizontalPadding READ HorizontalPadding WRITE SetHorizontalPadding NOTIFY layoutChanged)
    Q_PROPERTY(qreal viewStartRatio READ ViewStartRatio WRITE SetViewStartRatio NOTIFY viewRangeChanged)
    Q_PROPERTY(qreal viewEndRatio READ ViewEndRatio WRITE SetViewEndRatio NOTIFY viewRangeChanged)
    Q_PROPERTY(bool hoverActive READ HoverActive WRITE SetHoverActive NOTIFY hoverChanged)
    Q_PROPERTY(qreal hoverX READ HoverX WRITE SetHoverX NOTIFY hoverChanged)
    Q_PROPERTY(QString monoFontFamily READ MonoFontFamily WRITE SetMonoFontFamily NOTIFY layoutChanged)
    Q_PROPERTY(int monoFontPixelSize READ MonoFontPixelSize WRITE SetMonoFontPixelSize NOTIFY layoutChanged)
    Q_PROPERTY(double cellStepMs READ CellStepMs NOTIFY cellStepMsChanged)

public:
    explicit TrackRulerItem(QQuickItem* parent = nullptr);

    QObject* ViewModel() const { return view_model_.data(); }
    void SetViewModel(QObject* view_model);

    int Revision() const { return revision_; }
    void SetRevision(int revision);

    bool IsLightTheme() const { return is_light_theme_; }
    void SetIsLightTheme(bool is_light);

    int HorizontalPadding() const { return horizontal_padding_; }
    void SetHorizontalPadding(int padding);

    qreal ViewStartRatio() const { return view_start_ratio_; }
    void SetViewStartRatio(qreal ratio);

    qreal ViewEndRatio() const { return view_end_ratio_; }
    void SetViewEndRatio(qreal ratio);

    bool HoverActive() const { return hover_active_; }
    void SetHoverActive(bool active);

    qreal HoverX() const { return hover_x_; }
    void SetHoverX(qreal x);

    QString MonoFontFamily() const { return mono_font_family_; }
    void SetMonoFontFamily(const QString& family);

    int MonoFontPixelSize() const { return mono_font_pixel_size_; }
    void SetMonoFontPixelSize(int px);

    // 返回当前标尺每个最小刻度单元格所代表的时间跨度（毫秒）；无数据时返回 0
    double CellStepMs() const;

    void paint(QPainter* painter) override;

signals:
    void viewModelChanged();
    void revisionChanged();
    void isLightThemeChanged();
    void layoutChanged();
    void viewRangeChanged();
    void hoverChanged();
    void cellStepMsChanged();

protected:
    void geometryChange(const QRectF& new_geometry, const QRectF& old_geometry) override;

private:
    QPointer<AppViewModel> view_model_;
    int revision_ = 0;
    bool is_light_theme_ = false;
    int horizontal_padding_ = 8;
    qreal view_start_ratio_ = 0.0;
    qreal view_end_ratio_ = 1.0;
    bool hover_active_ = false;
    qreal hover_x_ = 0.0;
    QString mono_font_family_ = QStringLiteral("Maple Mono CN");
    int mono_font_pixel_size_ = 10;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_TRACK_TIMELINE_ITEM_H_
