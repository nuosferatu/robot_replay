#ifndef ROBOT_REPLAY_CORE_STORAGE_TIMELINE_STORE_H_
#define ROBOT_REPLAY_CORE_STORAGE_TIMELINE_STORE_H_

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"
#include "core/model/snapshot.h"

namespace robot_replay {

// 时间轴范围与加载进度摘要
struct TimelineBounds {
    bool has_data = false;
    int64_t start_ts_ms = 0;
    int64_t loaded_end_ts_ms = 0;     // 当前已加载到的最靠后时间戳
    int64_t ready_until_ts_ms = 0;    // 双 Buffer 重排后的安全可播放水位线
    int64_t total_records = 0;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("has_data", has_data);
        root.SetField("start_ts_ms", start_ts_ms);
        root.SetField("loaded_end_ts_ms", loaded_end_ts_ms);
        root.SetField("ready_until_ts_ms", ready_until_ts_ms);
        root.SetField("total_records", total_records);
        return root;
    }
};

// 集中式时间轴数据仓库（线程安全）：
// 按 Topic 维护毫秒级有序索引，支持同毫秒多条数据、按需组装轻量快照、
// 纯数据时间差 Decay 过滤以及全局/按类型单步时间戳查询。
class TimelineStore {
public:
    // 批量写入已排序记录，并更新安全可播放水位线
    void AppendSortedBatch(std::vector<DataRecord> batch, int64_t ready_until_ts_ms);

    // 清空所有数据与索引（停止播放时必须彻底释放缓存，保证二次播放一致性）
    void Clear();

    // 设置指定 Topic 的 Decay 过期时间窗口（毫秒；0 表示永不过期）
    void SetTopicDecayWindow(const std::string& topic, int64_t decay_window_ms);

    // 按需组装给定时刻 t 的轻量世界快照（零数据拷贝）
    WorldSnapshot BuildSnapshot(int64_t timestamp_ms) const;

    // 查询截至 timestamp_ms 的最新 N 条文本日志（用于右侧 LOGS 面板展示）
    std::vector<DataRecord> QueryLogsUpTo(const std::string& topic,
                                          int64_t timestamp_ms,
                                          size_t max_count) const;

    // 单步定位：查询严格大于 timestamp_ms 的下一毫秒（type_filter 为空或 "any" 表示全局单步）
    std::optional<int64_t> FindNextTimestamp(int64_t timestamp_ms,
                                             const std::string& type_or_topic_filter = "any") const;

    // 单步定位：查询严格小于 timestamp_ms 的上一毫秒（type_filter 为空或 "any" 表示全局单步）
    std::optional<int64_t> FindPrevTimestamp(int64_t timestamp_ms,
                                             const std::string& type_or_topic_filter = "any") const;

    TimelineBounds GetBounds() const;
    std::vector<TopicDescriptor> ListTopics() const;
    std::vector<std::string> ListTopicsByType(DataType type) const;
    std::vector<std::string> ListCompatibleSyncTopics(DataType source_type) const;

    JsonValue SummaryToJson() const;

private:
    struct TopicBucket {
        TopicDescriptor desc;
        std::vector<DataRecord> records;    // 按 data_ts_ms 升序存储（允许同毫秒多条）
    };

    bool MatchesFilter(const TopicBucket& bucket, const std::string& filter) const;

    mutable std::mutex mutex_;
    std::map<std::string, TopicBucket> buckets_;
    std::map<std::string, int64_t> decay_overrides_;
    bool has_data_ = false;
    int64_t start_ts_ms_ = 0;
    int64_t loaded_end_ts_ms_ = 0;
    int64_t ready_until_ts_ms_ = 0;
    int64_t total_records_ = 0;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STORAGE_TIMELINE_STORE_H_
