#ifndef ROBOT_REPLAY_APP_TRACK_TIMELINE_ITEM_H_
#define ROBOT_REPLAY_APP_TRACK_TIMELINE_ITEM_H_

#include <QPointer>
#include <QQuickPaintedItem>

#include "app/app_view_model.h"

namespace robot_replay {

// Tracks 非模态窗口右侧时间轴轨道自绘组件：
// - 直接读取 AppViewModel 中的分组轨道描述、TimelineStore 与 OrderedStagingQueue 已加载时间戳，
//   零 QML 大数组序列化，毫秒级完成数十万条日志的像素投影与渲染；
// - 支持左右同步行悬浮高亮（含组名行）、每条数据出现位置小矩形、当前 TopicSlice 异色高亮矩形，
//   以及贯穿所有轨道的红色当前播放时间戳竖线。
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

    // 根据右侧画布局部 Y 坐标（自动叠加 scrollY）精确反查命中的行索引（含组名行），未命中返回 -1
    Q_INVOKABLE int rowIndexAtY(qreal local_y) const;

    void paint(QPainter* painter) override;

signals:
    void viewModelChanged();
    void revisionChanged();
    void scrollYChanged();
    void hoveredRowIndexChanged();
    void isLightThemeChanged();
    void rowMetricsChanged();

private:
    QPointer<AppViewModel> view_model_;
    int revision_ = 0;
    qreal scroll_y_ = 0.0;
    int hovered_row_index_ = -1;
    bool is_light_theme_ = false;
    int group_row_height_ = 24;
    int topic_row_height_ = 26;
    int horizontal_padding_ = 8;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_TRACK_TIMELINE_ITEM_H_
