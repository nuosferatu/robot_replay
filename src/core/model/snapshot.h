#ifndef ROBOT_REPLAY_CORE_MODEL_SNAPSHOT_H_
#define ROBOT_REPLAY_CORE_MODEL_SNAPSHOT_H_

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"

namespace robot_replay {

// 轨道复合索引键：由数据类型与 Topic 共同确定，允许不同数据类型使用相同的 Topic 名称而不冲突
using TopicKey = std::pair<DataType, std::string>;

// 历史同步位姿索引键：由同步位姿类型、Topic 与数据帧自身时间戳共同确定
struct SyncPoseLookupKey {
    DataType pose_type = DataType::Unknown;
    std::string pose_topic;
    int64_t target_ts_ms = 0;

    bool operator<(const SyncPoseLookupKey& other) const {
        if (pose_type != other.pose_type) {
            return pose_type < other.pose_type;
        }
        if (pose_topic != other.pose_topic) {
            return pose_topic < other.pose_topic;
        }
        return target_ts_ms < other.target_ts_ms;
    }
};

// 某个轨道（data_type + topic）在指定时刻 t 命中的轻量切片视图（同毫秒允许存在多条记录）
struct TopicSlice {
    std::string topic;
    DataType data_type = DataType::Unknown;
    int64_t matched_ts_ms = 0;
    bool expired_by_decay = false;
    std::vector<DataRecord> records_at_ts;   // 该命中毫秒内的全部记录（同毫秒多条均完整保留）

    // 返回该时刻最新一条记录（适用于点云、位姿等单帧为主的渲染场景）
    const DataRecord* LatestRecord() const {
        if (records_at_ts.empty()) {
            return nullptr;
        }
        return &records_at_ts.back();
    }

    // 判断该切片在给定查询时刻与渲染器独立 Decay 窗口下是否已过期：
    // - 严格以 query_ts_ms 为基准向左回看过去窗口 [query_ts_ms - decay_ms, query_ts_ms]，绝不显示未来数据；
    // - decay_ms == 0 时要求 matched_ts_ms == query_ts_ms（差 1ms 即隐藏）；
    // - decay_ms > 0 时要求 (query_ts_ms - matched_ts_ms) <= decay_ms，超时无新帧则隐藏。
    bool IsExpiredAt(int64_t query_ts_ms, int64_t renderer_decay_ms) const {
        if (expired_by_decay) {
            return true;
        }
        if (matched_ts_ms > query_ts_ms) {
            return true;
        }
        const int64_t clamped_decay = std::max<int64_t>(0, renderer_decay_ms);
        return (query_ts_ms - matched_ts_ms) > clamped_decay;
    }

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("topic", topic);
        root.SetField("data_type", DataTypeToString(data_type));
        root.SetField("matched_ts_ms", matched_ts_ms);
        root.SetField("expired_by_decay", expired_by_decay);
        root.SetField("count_at_ts", static_cast<int64_t>(records_at_ts.size()));
        if (const auto* latest = LatestRecord()) {
            root.SetField("latest", latest->MetaToJson());
        }
        return root;
    }
};

// 时刻 t 的世界状态轻量快照：仅持有不可变记录引用，不含深拷贝，回看结果 100% 一致
struct WorldSnapshot {
    int64_t timestamp_ms = 0;
    bool valid = false;
    bool has_resolved_sync_poses = false;
    std::map<TopicKey, TopicSlice> topics;
    // 按数据帧自身时间戳 matched_ts_ms 预解析的历史同步位姿表：
    // 确保 Decay 期间数据未更新、位姿继续推进时，该数据帧仍严格绑定其自身时间戳对应的历史位姿，
    // 无论正向播放、倒退、随机 Seek 还是框选拾取结果 100% 一致。
    std::map<SyncPoseLookupKey, DataRecord> sync_poses_by_ts;

    // 按 (data_type, topic) 精确查找轨道切片
    const TopicSlice* FindTopic(DataType data_type, const std::string& topic_name) const {
        const auto it = topics.find(TopicKey{data_type, topic_name});
        if (it == topics.end()) {
            return nullptr;
        }
        return &it->second;
    }

    // 查找与指定数据帧时间戳 data_ts_ms 同步的位姿记录（严格回看 <= data_ts_ms，避免 Decay 期间随最新位姿漂移）
    const DataRecord* FindSyncedPose(DataType pose_type,
                                     const std::string& pose_topic,
                                     int64_t data_ts_ms) const {
        const auto it = sync_poses_by_ts.find(SyncPoseLookupKey{pose_type, pose_topic, data_ts_ms});
        if (it != sync_poses_by_ts.end()) {
            return &it->second;
        }
        if (has_resolved_sync_poses) {
            return nullptr;
        }
        // 兼容手动构造 WorldSnapshot 的轻量单元测试：仅当位姿时间戳 <= 数据时间戳时回退使用
        const TopicSlice* pose_slice = FindTopic(pose_type, pose_topic);
        if (pose_slice != nullptr && !pose_slice->expired_by_decay &&
            pose_slice->matched_ts_ms <= data_ts_ms) {
            return pose_slice->LatestRecord();
        }
        return nullptr;
    }

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("valid", valid);
        root.SetField("timestamp_ms", timestamp_ms);

        JsonValue topic_obj = JsonValue::MakeObject();
        for (const auto& [key, slice] : topics) {
            const std::string composite_key = DataTypeToString(key.first) + ":" + key.second;
            topic_obj.SetField(composite_key, slice.ToJson());
        }
        root.SetField("topics", std::move(topic_obj));
        return root;
    }
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_MODEL_SNAPSHOT_H_
