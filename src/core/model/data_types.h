#ifndef ROBOT_REPLAY_CORE_MODEL_DATA_TYPES_H_
#define ROBOT_REPLAY_CORE_MODEL_DATA_TYPES_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/api/json_value.h"

namespace robot_replay {

// 平台支持的数据类型枚举
enum class DataType {
    Unknown,
    PointCloud3D,
    Pose2D,
    Pose3D,
    TextLog
};

inline std::string DataTypeToString(DataType type) {
    switch (type) {
        case DataType::PointCloud3D:
            return "point_cloud_3d";
        case DataType::Pose2D:
            return "pose_2d";
        case DataType::Pose3D:
            return "pose_3d";
        case DataType::TextLog:
            return "text_log";
        case DataType::Unknown:
            return "unknown";
    }
    return "unknown";
}

inline bool TryParseDataType(const std::string& text, DataType& out_type) {
    if (text == "point_cloud_3d") {
        out_type = DataType::PointCloud3D;
        return true;
    }
    if (text == "pose_2d") {
        out_type = DataType::Pose2D;
        return true;
    }
    if (text == "pose_3d") {
        out_type = DataType::Pose3D;
        return true;
    }
    if (text == "text_log") {
        out_type = DataType::TextLog;
        return true;
    }
    return false;
}

// 显式定义数据类型之间的位姿同步兼容关系：
// 例如 3D 点云允许与 2D 位姿或 3D 位姿同步，后续扩展新位姿类型只需在此登记。
inline std::vector<DataType> ListSupportedSyncPoseTypes(DataType source_type) {
    if (source_type == DataType::PointCloud3D) {
        return {DataType::Pose2D, DataType::Pose3D};
    }
    return {};
}

inline bool IsSyncCompatible(DataType source_type, DataType sync_target_type) {
    const auto supported = ListSupportedSyncPoseTypes(source_type);
    for (DataType t : supported) {
        if (t == sync_target_type) {
            return true;
        }
    }
    return false;
}

// 单个 3D 点结构（局部坐标系，单位：米）
struct Point3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float intensity = 1.0f;
};

// 所有不可变数据载荷的基类（真实大块数据全局只存一份，通过智能指针共享）
struct DataPayload {
    virtual ~DataPayload() = default;
    virtual DataType Type() const = 0;
    virtual JsonValue SummaryToJson() const = 0;
};

// 3D 点云载荷
struct PointCloudPayload : public DataPayload {
    std::vector<Point3f> points;

    DataType Type() const override { return DataType::PointCloud3D; }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("point_count", static_cast<int64_t>(points.size()));
        return root;
    }
};

// 位姿载荷（兼容 2D 与 3D 位姿，朝向用偏航角 yaw_rad 表示，后续可扩展四元数）
struct PosePayload : public DataPayload {
    DataType pose_type = DataType::Pose3D;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double yaw_rad = 0.0;

    DataType Type() const override { return pose_type; }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(pose_type));
        root.SetField("x", x);
        root.SetField("y", y);
        root.SetField("z", z);
        root.SetField("yaw_rad", yaw_rad);
        return root;
    }
};

// 文本日志单条载荷
struct TextLogPayload : public DataPayload {
    std::string level;     // DEBUG / INFO / WARN / ERROR / DISPATCH
    std::string source;    // 模块或函数位置
    std::string message;   // 日志正文

    DataType Type() const override { return DataType::TextLog; }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("level", level);
        root.SetField("source", source);
        root.SetField("message", message);
        return root;
    }
};

// 统一轻量数据记录（毫秒精度，同时保存数据逻辑时间戳与到达时间戳）
struct DataRecord {
    std::string track = "input";    // 所属线路（V1 为 input，V2 预留算法输出线路）
    std::string topic;              // 分组 Topic 名称（例如 /lidar/front_ground）
    DataType data_type = DataType::Unknown;
    int64_t data_ts_ms = 0;         // 数据自身时间戳（毫秒）
    int64_t arrival_ts_ms = 0;      // 数据到达/就绪播放时间戳（毫秒）
    uint64_t frame_id = 0;          // 关联帧号
    std::shared_ptr<const DataPayload> payload;

    JsonValue MetaToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("track", track);
        root.SetField("topic", topic);
        root.SetField("data_type", DataTypeToString(data_type));
        root.SetField("data_ts_ms", data_ts_ms);
        root.SetField("arrival_ts_ms", arrival_ts_ms);
        root.SetField("frame_id", static_cast<int64_t>(frame_id));
        if (payload) {
            root.SetField("payload", payload->SummaryToJson());
        }
        return root;
    }
};

// Topic 通道描述信息
struct TopicDescriptor {
    std::string track = "input";
    std::string topic;
    DataType data_type = DataType::Unknown;
    int64_t decay_window_ms = 0;    // 0 表示永不过期；>0 表示超过该毫秒差则隐藏
    int64_t record_count = 0;
    int64_t first_ts_ms = 0;
    int64_t last_ts_ms = 0;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("track", track);
        root.SetField("topic", topic);
        root.SetField("data_type", DataTypeToString(data_type));
        root.SetField("decay_window_ms", decay_window_ms);
        root.SetField("record_count", record_count);
        root.SetField("first_ts_ms", first_ts_ms);
        root.SetField("last_ts_ms", last_ts_ms);
        return root;
    }
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_MODEL_DATA_TYPES_H_
