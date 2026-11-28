#ifndef ROBOT_REPLAY_CORE_MODEL_DATA_TYPES_H_
#define ROBOT_REPLAY_CORE_MODEL_DATA_TYPES_H_

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/api/json_value.h"

namespace robot_replay {

// 平台支持的数据类型枚举
enum class DataType { Unknown, PointCloud3D, Pose2D, Pose3D, TextLog };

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
    // 估算该载荷本身占用的堆/对象内存字节数（用于状态栏与 Debug Memory 面板统计）
    virtual size_t EstimateMemoryBytes() const = 0;
};

// 3D 点云载荷
struct PointCloudPayload : public DataPayload {
    std::vector<Point3f> points;

    DataType Type() const override {
        return DataType::PointCloud3D;
    }

    size_t EstimateMemoryBytes() const override {
        return sizeof(PointCloudPayload) + points.size() * sizeof(Point3f);
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("point_count", static_cast<int64_t>(points.size()));
        return root;
    }
};

// 2D 平面位姿载荷（仅包含平面坐标与偏航角）
struct Pose2DPayload : public DataPayload {
    double x = 0.0;
    double y = 0.0;
    double yaw_rad = 0.0;

    DataType Type() const override {
        return DataType::Pose2D;
    }

    size_t EstimateMemoryBytes() const override {
        return sizeof(Pose2DPayload);
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("x", x);
        root.SetField("y", y);
        root.SetField("yaw_rad", yaw_rad);
        return root;
    }
};

// 3D 空间刚体位姿载荷（三维平移 + 单位四元数姿态）
struct Pose3DPayload : public DataPayload {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double qx = 0.0;
    double qy = 0.0;
    double qz = 0.0;
    double qw = 1.0;

    // 便捷构造：由三维位置与绕 Z 轴偏航角生成单位四元数位姿
    static Pose3DPayload FromPositionYaw(double px, double py, double pz, double yaw_rad) {
        Pose3DPayload pose;
        pose.x = px;
        pose.y = py;
        pose.z = pz;
        pose.qz = std::sin(yaw_rad * 0.5);
        pose.qw = std::cos(yaw_rad * 0.5);
        return pose;
    }

    // 使用当前四元数对三维向量执行旋转（不含平移）
    void RotateVector(double vx, double vy, double vz,
                      double& out_x, double& out_y, double& out_z) const {
        const double tx = 2.0 * (qy * vz - qz * vy);
        const double ty = 2.0 * (qz * vx - qx * vz);
        const double tz = 2.0 * (qx * vy - qy * vx);
        out_x = vx + qw * tx + (qy * tz - qz * ty);
        out_y = vy + qw * ty + (qz * tx - qx * tz);
        out_z = vz + qw * tz + (qx * ty - qy * tx);
    }

    DataType Type() const override {
        return DataType::Pose3D;
    }

    size_t EstimateMemoryBytes() const override {
        return sizeof(Pose3DPayload);
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("x", x);
        root.SetField("y", y);
        root.SetField("z", z);
        root.SetField("qx", qx);
        root.SetField("qy", qy);
        root.SetField("qz", qz);
        root.SetField("qw", qw);
        return root;
    }
};

// 文本日志单条载荷：
// - content 保存完整的原始日志行正文，不做前缀/正文拆分；
// - tag 由解析器对整行日志做严格区分大小写的子串匹配分类得到，未命中任何规则时留空；
// - fields 为可选的键值对预留扩展表（键值均为 string），不填时为空不占额外数据。
struct TextLogPayload : public DataPayload {
    std::string tag;                            // 匹配得到的标签（未命中任何规则时为空串）
    std::string content;                        // 完整原始日志行正文
    std::map<std::string, std::string> fields;  // 可选自定义扩展字段（全 string 键值）

    DataType Type() const override {
        return DataType::TextLog;
    }

    size_t EstimateMemoryBytes() const override {
        size_t total = sizeof(TextLogPayload) + tag.size() + content.size();
        for (const auto& [k, v] : fields) {
            total += k.size() + v.size() + 32;
        }
        return total;
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        if (!tag.empty()) {
            root.SetField("tag", tag);
        }
        root.SetField("content", content);
        if (!fields.empty()) {
            JsonValue extra = JsonValue::MakeObject();
            for (const auto& [k, v] : fields) {
                extra.SetField(k, v);
            }
            root.SetField("fields", std::move(extra));
        }
        return root;
    }
};

// 统一轻量数据记录（毫秒精度，同时保存数据自身时间戳与到达时间戳）
struct DataRecord {
    std::string topic;            // 分组 Topic 名称（例如 /input/lidar/front_ground）
    DataType data_type = DataType::Unknown;
    int64_t data_ts_ms = 0;       // 数据自身时间戳（毫秒）
    int64_t arrival_ts_ms = 0;    // 数据到达/就绪播放时间戳（毫秒）
    std::shared_ptr<const DataPayload> payload;

    JsonValue MetaToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("topic", topic);
        root.SetField("data_type", DataTypeToString(data_type));
        root.SetField("data_ts_ms", data_ts_ms);
        root.SetField("arrival_ts_ms", arrival_ts_ms);
        if (payload) {
            root.SetField("payload", payload->SummaryToJson());
        }
        return root;
    }
};

// Topic 通道描述信息
struct TopicDescriptor {
    std::string topic;
    DataType data_type = DataType::Unknown;
    int64_t decay_window_ms = 0;  // 0 表示永不过期；>0 表示超过该毫秒差则隐藏
    int64_t record_count = 0;
    int64_t first_ts_ms = 0;
    int64_t last_ts_ms = 0;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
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
