#ifndef ROBOT_REPLAY_APP_LOG_LIST_MODEL_H_
#define ROBOT_REPLAY_APP_LOG_LIST_MODEL_H_

#include <QAbstractListModel>
#include <QHash>
#include <QString>

#include <cstdint>
#include <string>

#include "core/playback/playback_controller.h"
#include "core/state/renderer_config.h"
#include "core/storage/timeline_store.h"

namespace robot_replay {

// 面向 QML ListView 的虚拟日志列表模型：
// - 直接按行号从 TimelineStore 零拷贝按需读取屏幕可见行，不再全量序列化为 QVariantList；
// - 回放推进时仅触发 beginInsertRows 尾部增量追加，避免破坏 Follow=OFF 时的当前滚动视口；
// - 当前时刻高亮行变化时仅对受影响的旧/新高亮区间发射局部 dataChanged。
class LogListModel : public QAbstractListModel {
    Q_OBJECT

    Q_PROPERTY(int count READ Count NOTIFY countChanged)
    Q_PROPERTY(int activeFirstIndex READ ActiveFirstIndex NOTIFY activeRangeChanged)
    Q_PROPERTY(int activeLastIndex READ ActiveLastIndex NOTIFY activeRangeChanged)
    Q_PROPERTY(int prevActiveFirstIndex READ PrevActiveFirstIndex NOTIFY activeRangeChanged)

public:
    enum Roles {
        TsMsRole = Qt::UserRole + 1,
        TagRole,
        ContentRole,
        IsCurrentRole,
    };

    explicit LogListModel(const TimelineStore& store, QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int Count() const { return row_count_; }
    int ActiveFirstIndex() const { return active_first_; }
    int ActiveLastIndex() const { return active_last_; }
    int PrevActiveFirstIndex() const { return prev_active_first_; }

    // 与最新回放状态和渲染器配置进行增量同步（仅在必要时 reset 或 tail-insert）
    void Sync(const PlaybackState& pb,
              const WorldSnapshot& snap,
              const LogViewRendererConfig& log_cfg);

    // 清空模型（渲染器移除或关闭前安全复原）
    void ResetEmpty();

    // O(log N) 查找 <= ts_ms 的最后一条日志索引（供 Locate 按钮在当前时刻无精确高亮行时兜底定位）
    Q_INVOKABLE int findLastIndexAtOrBefore(double ts_ms) const;

signals:
    void countChanged();
    void activeRangeChanged();
    void synced(bool modelWasReset, bool activeChanged);

private:
    void InvalidateRowCache() const;
    bool EnsureRowCached(int row) const;

    const TimelineStore& store_;
    std::string topic_;
    std::string tag_filter_ = "All";
    uint64_t store_generation_ = 0;
    uint64_t bucket_structure_rev_ = 0;
    int row_count_ = 0;
    int prev_active_first_ = -1;
    int active_first_ = -1;
    int active_last_ = -1;

    // 单行读取缓存：同一 delegate 连续读取 tsMs/tag/content 时避免重复加锁查询
    mutable int cached_row_ = -1;
    mutable double cached_ts_ms_ = 0.0;
    mutable QString cached_tag_;
    mutable QString cached_content_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_LOG_LIST_MODEL_H_
