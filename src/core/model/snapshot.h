#ifndef ROBOT_REPLAY_CORE_MODEL_SNAPSHOT_H_
#define ROBOT_REPLAY_CORE_MODEL_SNAPSHOT_H_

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
    std::map<TopicKey, TopicSlice> topics;

    // 按 (data_type, topic) 精确查找轨道切片
    const TopicSlice* FindTopic(DataType data_type, const std::string& topic_name) const {
        const auto it = topics.find(TopicKey{data_type, topic_name});
        if (it == topics.end()) {
            return nullptr;
        }
        return &it->second;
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
