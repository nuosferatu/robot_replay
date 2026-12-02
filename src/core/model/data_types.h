#ifndef ROBOT_REPLAY_CORE_MODEL_DATA_TYPES_H_
#define ROBOT_REPLAY_CORE_MODEL_DATA_TYPES_H_

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "core/api/json_value.h"

namespace robot_replay {

// 平台支持的数据类型枚举
enum class DataType {
    Unknown,
    PointCloud3D,
    MultiTofPoints,
    StereoPoints,
    MultiLaser,
    Pose2D,
    Pose3D,
    GyroOdo,
    TextLog,
    Details,
    Images,
    Path,
    MarkerArray,
    OccupancyMap3D
};

inline std::string DataTypeToString(DataType type) {
    switch (type) {
        case DataType::PointCloud3D:
            return "point_cloud_3d";
        case DataType::MultiTofPoints:
            return "multi_tof_points";
        case DataType::StereoPoints:
            return "stereo_points";
        case DataType::MultiLaser:
            return "multi_laser";
        case DataType::Pose2D:
            return "pose_2d";
        case DataType::Pose3D:
            return "pose_3d";
        case DataType::GyroOdo:
            return "gyro_odo";
        case DataType::TextLog:
            return "text_log";
        case DataType::Details:
            return "details";
        case DataType::Images:
            return "images";
        case DataType::Path:
            return "path";
        case DataType::MarkerArray:
            return "marker_array";
        case DataType::OccupancyMap3D:
            return "occupancy_map_3d";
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
    if (text == "multi_tof_points") {
        out_type = DataType::MultiTofPoints;
        return true;
    }
    if (text == "stereo_points") {
        out_type = DataType::StereoPoints;
        return true;
    }
    if (text == "multi_laser") {
        out_type = DataType::MultiLaser;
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
    if (text == "gyro_odo") {
        out_type = DataType::GyroOdo;
        return true;
    }
    if (text == "text_log") {
        out_type = DataType::TextLog;
        return true;
    }
    if (text == "details") {
        out_type = DataType::Details;
        return true;
    }
    if (text == "images") {
        out_type = DataType::Images;
        return true;
    }
    if (text == "path") {
        out_type = DataType::Path;
        return true;
    }
    if (text == "marker_array") {
        out_type = DataType::MarkerArray;
        return true;
    }
    if (text == "occupancy_map_3d") {
        out_type = DataType::OccupancyMap3D;
        return true;
    }
    return false;
}

// 判断某数据类型是否具备位姿同步能力（Pose2D / Pose3D / GyroOdo）
inline bool IsPoseLikeDataType(DataType type) {
    return type == DataType::Pose2D || type == DataType::Pose3D || type == DataType::GyroOdo;
}

// 显式定义数据类型之间的位姿同步兼容关系：
// - 3D 点云、多层激光（MultiLaser）、路径、几何图元数组与 3D 占据地图均允许与 Pose2D、Pose3D、GyroOdo 同步；
// - MultiTofPoints 与 StereoPoints 双目点云仅允许与 3D 位姿（Pose3D）同步。
inline std::vector<DataType> ListSupportedSyncPoseTypes(DataType source_type) {
    if (source_type == DataType::PointCloud3D ||
        source_type == DataType::MultiLaser ||
        source_type == DataType::Path ||
        source_type == DataType::MarkerArray ||
        source_type == DataType::OccupancyMap3D) {
        return {DataType::Pose2D, DataType::Pose3D, DataType::GyroOdo};
    }
    if (source_type == DataType::MultiTofPoints ||
        source_type == DataType::StereoPoints) {
        return {DataType::Pose3D};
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

// 通用 RGBA 浮点颜色（各分量范围 [0.0, 1.0]，供 Path / MarkerArray / OccupancyMap3D 逐元素着色）
struct ColorRGBA {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    uint32_t PackRgba32() const noexcept {
        auto to_u8 = [](float v) -> uint32_t {
            if (v <= 0.0f) return 0U;
            if (v >= 1.0f) return 255U;
            return static_cast<uint32_t>(std::lround(v * 255.0f));
        };
        return (to_u8(r) << 24) | (to_u8(g) << 16) | (to_u8(b) << 8) | to_u8(a);
    }

    static ColorRGBA UnpackRgba32(uint32_t packed) noexcept {
        return ColorRGBA{
            static_cast<float>((packed >> 24) & 0xFFU) / 255.0f,
            static_cast<float>((packed >> 16) & 0xFFU) / 255.0f,
            static_cast<float>((packed >> 8) & 0xFFU) / 255.0f,
            static_cast<float>(packed & 0xFFU) / 255.0f
        };
    }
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

// MultiTofPoints 传感器标识（对齐 Nezha NAV_binId10 header.tofId：0=top, 1=rear, 2=bottom）
enum class TofSensorId : uint8_t {
    Top = 0,
    Rear = 1,
    Bottom = 2
};

inline constexpr size_t MULTI_TOF_SENSOR_COUNT = 3;

inline std::string TofSensorIdToString(TofSensorId id) {
    switch (id) {
        case TofSensorId::Top:
            return "top";
        case TofSensorId::Rear:
            return "rear";
        case TofSensorId::Bottom:
            return "bottom";
    }
    return "unknown";
}

// ToF 曝光/数据类型枚举（对齐 Bin10HeaderToFWithExpose::dataType）
enum class TofExposureType : uint8_t {
    Flood = 0,
    ShortSpot = 1,
    LongSpot = 2,
    HdrFlood = 3,
    HdrSpot = 4,
    Merged = 5,
    Wire = 6,
    Unknown = 255
};

// 单个 ToF 3D 点（C++20 强类型结构，坐标单位：米）
struct TofPoint3D {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint16_t amplitude = 0;
    uint8_t row = 0;
    uint8_t col = 0;
    float confidence = 0.0f;
    uint8_t flag = 0;
};

// 单路 ToF 传感器（单个 tof_id）子点云
struct TofSubCloud {
    TofSensorId sensor_id = TofSensorId::Top;
    TofExposureType exposure = TofExposureType::Unknown;
    uint32_t expose_time = 0;
    uint32_t frame_timestamp_ms = 0;
    std::vector<TofPoint3D> points;

    bool Empty() const noexcept {
        return points.empty();
    }

    size_t EstimateMemoryBytes() const noexcept {
        return sizeof(TofSubCloud) + points.size() * sizeof(TofPoint3D);
    }

    // 转换为标准 PointCloudPayload（intensity 使用 confidence 保持与参考解析器一致）
    std::shared_ptr<PointCloudPayload> ToPointCloudPayload() const {
        auto cloud = std::make_shared<PointCloudPayload>();
        cloud->points.reserve(points.size());
        for (const auto& pt : points) {
            cloud->points.push_back(Point3f{pt.x, pt.y, pt.z, pt.confidence});
        }
        return cloud;
    }
};

// 多路 ToF 聚合点云载荷（非 POD C++20 类型：单条消息聚合 tof_id 0/1/2 三路可选子点云）
struct MultiTofPointsPayload : public DataPayload {
    std::array<std::optional<TofSubCloud>, MULTI_TOF_SENSOR_COUNT> sub_clouds;

    std::optional<TofSubCloud>& SubCloud(TofSensorId id) {
        return sub_clouds[static_cast<size_t>(id)];
    }

    const std::optional<TofSubCloud>& SubCloud(TofSensorId id) const {
        return sub_clouds[static_cast<size_t>(id)];
    }

    bool HasAnyPoints() const noexcept {
        for (const auto& slot : sub_clouds) {
            if (slot.has_value() && !slot->points.empty()) {
                return true;
            }
        }
        return false;
    }

    size_t TotalPointCount() const noexcept {
        size_t total = 0;
        for (const auto& slot : sub_clouds) {
            if (slot.has_value()) {
                total += slot->points.size();
            }
        }
        return total;
    }

    DataType Type() const override {
        return DataType::MultiTofPoints;
    }

    size_t EstimateMemoryBytes() const override {
        size_t total = sizeof(MultiTofPointsPayload);
        for (const auto& slot : sub_clouds) {
            if (slot.has_value()) {
                total += slot->points.size() * sizeof(TofPoint3D);
            }
        }
        return total;
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("total_point_count", static_cast<int64_t>(TotalPointCount()));
        int64_t active_sensors = 0;
        JsonValue by_sensor = JsonValue::MakeObject();
        for (size_t i = 0; i < MULTI_TOF_SENSOR_COUNT; ++i) {
            const auto sensor_id = static_cast<TofSensorId>(i);
            const int64_t pt_count = sub_clouds[i].has_value()
                                         ? static_cast<int64_t>(sub_clouds[i]->points.size())
                                         : 0;
            if (sub_clouds[i].has_value()) {
                ++active_sensors;
            }
            by_sensor.SetField(TofSensorIdToString(sensor_id), pt_count);
        }
        root.SetField("active_sensor_count", active_sensors);
        root.SetField("by_sensor", std::move(by_sensor));
        return root;
    }
};

// -------------------- StereoPoints 双目点云载荷（对应 NAV_binId19） --------------------

enum class StereoClassify : uint8_t {
    Noise = 0,
    Ground = 1,
    Obstacle = 2,
    Wall = 3,
    LooseWire = 4,
    Wire = 5,
    UseLess = 6,
    Unknown = 7,
    RawData = 8,
    ArmPoint = 9,
    Edge = 10
};

inline constexpr size_t STEREO_CLASSIFY_COUNT = static_cast<size_t>(StereoClassify::Edge) + 1;

// 双目 3D 点（包含修正高度 correct_z、分类编号 classify 与可选聚类编号 cluster_id）
struct StereoPoint3D {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float correct_z = 0.0f;
    uint8_t classify = 0;
    int32_t cluster_id = -1;
};

struct StereoCluster {
    uint8_t classify = 0;
    uint8_t object_class = 0;
    uint8_t room_class = 0;
    bool corners_valid = false;
    uint16_t begin_index = 0;
    uint16_t point_count = 0;
    std::array<int16_t, 4> detection_box{};
    float confidence = 0.0f;
    std::array<int16_t, 4> pixel_range{};
    std::array<Point3f, 4> corners{};
};

struct StereoClusterInfo {
    uint16_t item_version = 0;
    uint8_t detection_cluster_count = 0;
    bool led_on = false;
    uint8_t version = 0;
    std::vector<StereoCluster> clusters;
};

struct StereoDisparityMeta {
    uint16_t item_version = 0;
    int16_t width = 0;
    int16_t height = 0;
    int16_t horizontal_offset = 0;
    int16_t vertical_offset = 0;
    std::string source_path;
    uint64_t source_offset = 0;
};

struct StereoPointsPayload : public DataPayload {
    double slam_pose_x = 0.0;
    double slam_pose_y = 0.0;
    double slam_pose_yaw_rad = 0.0;
    double odom_pose_x = 0.0;
    double odom_pose_y = 0.0;
    double odom_pose_yaw_rad = 0.0;
    float yaw_speed = 0.0f;
    uint8_t sub_version = 0;
    uint8_t point_size = 0;
    std::array<uint16_t, STEREO_CLASSIFY_COUNT> classify_counts{};
    std::vector<StereoPoint3D> points;
    std::optional<StereoClusterInfo> cluster_info;
    std::optional<StereoDisparityMeta> disparity_info;

    DataType Type() const override {
        return DataType::StereoPoints;
    }

    size_t EstimateMemoryBytes() const override {
        size_t total = sizeof(StereoPointsPayload) + points.size() * sizeof(StereoPoint3D);
        if (cluster_info.has_value()) {
            total += cluster_info->clusters.size() * sizeof(StereoCluster);
        }
        if (disparity_info.has_value()) {
            total += disparity_info->source_path.size();
        }
        return total;
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("point_count", static_cast<int64_t>(points.size()));
        root.SetField("sub_version", static_cast<int64_t>(sub_version));
        root.SetField("point_size", static_cast<int64_t>(point_size));
        root.SetField("yaw_speed", static_cast<double>(yaw_speed));
        root.SetField("has_cluster_info", cluster_info.has_value());
        root.SetField("has_disparity_info", disparity_info.has_value());
        return root;
    }
};

// -------------------- MultiLaser 多层激光扫描载荷（对应 RRLDR_fprintf slamLaser0..N） --------------------

struct LaserBeam {
    float rho = 0.0f;         // 极径（米）
    float theta = 0.0f;       // 极角（弧度）
    uint16_t intensity = 0;   // 强度值
    uint16_t flag = 0;        // 标志位
};

struct MultiLaserPayload : public DataPayload {
    using Scan = std::vector<LaserBeam>;

    uint32_t id = 0;
    float max_range = 0.0f;
    std::vector<Scan> scans;  // 按层索引 0..layer_count-1 存储各层极坐标激光束

    size_t TotalBeamCount() const noexcept {
        size_t total = 0;
        for (const auto& scan : scans) {
            total += scan.size();
        }
        return total;
    }

    DataType Type() const override {
        return DataType::MultiLaser;
    }

    size_t EstimateMemoryBytes() const override {
        size_t total = sizeof(MultiLaserPayload) + scans.size() * sizeof(Scan);
        for (const auto& scan : scans) {
            total += scan.size() * sizeof(LaserBeam);
        }
        return total;
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("id", static_cast<int64_t>(id));
        root.SetField("max_range", static_cast<double>(max_range));
        root.SetField("layer_count", static_cast<int64_t>(scans.size()));
        root.SetField("total_beam_count", static_cast<int64_t>(TotalBeamCount()));
        return root;
    }
};

// -------------------- GyroOdo 组合里程计/陀螺仪位姿载荷（对应 RRLDR_fprintf gyroOdo） --------------------

struct GyroOdoPose2D {
    double x = 0.0;
    double y = 0.0;
    double yaw_rad = 0.0;
};

struct GyroOdoVec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct GyroOdoMouse {
    int32_t x = 0;
    int32_t y = 0;
    uint16_t image_quality = 0;
    uint8_t shutter = 0;
    uint8_t lt_src = 0;
    uint8_t init_ok = 0;
    uint8_t frame_avg = 0;
    uint8_t qrd = 0;
    uint8_t dirty = 0;
    int32_t mouse_valid_cnt = 0;
};

// GyroOdo 载荷：具备 2D 位姿语义（可直接作为 Pose 渲染与同步位姿源），同时完整保存里程计/IMU/轮速等字段
struct GyroOdoPayload : public DataPayload {
    GyroOdoPose2D pose;            // 主位姿（x, y, theta）
    GyroOdoPose2D odo_gyro_pose;   // 里程计+陀螺仪位姿
    GyroOdoPose2D revised_pose;    // 修正位姿
    GyroOdoVec3 acceleration;      // 三轴线加速度 (ax, ay, az)
    GyroOdoVec3 euler;             // 欧拉角 (roll, pitch, yaw)
    GyroOdoVec3 angular_vel;       // 角速度 (roll, pitch, yaw)
    double actual_v = 0.0;         // 实际线速度
    double actual_w = 0.0;         // 实际角速度
    double desired_v = 0.0;        // 期望线速度
    double desired_w = 0.0;        // 期望角速度
    int32_t wheel_left = 0;
    int32_t wheel_right = 0;
    uint64_t mcu_timestamp = 0;
    double current_left = 0.0;
    double current_right = 0.0;
    std::optional<GyroOdoMouse> mouse;

    DataType Type() const override {
        return DataType::GyroOdo;
    }

    size_t EstimateMemoryBytes() const override {
        return sizeof(GyroOdoPayload);
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("x", pose.x);
        root.SetField("y", pose.y);
        root.SetField("yaw_rad", pose.yaw_rad);
        root.SetField("odo_x", odo_gyro_pose.x);
        root.SetField("odo_y", odo_gyro_pose.y);
        root.SetField("odo_yaw_rad", odo_gyro_pose.yaw_rad);
        root.SetField("actual_v", actual_v);
        root.SetField("actual_w", actual_w);
        root.SetField("mcu_timestamp", static_cast<int64_t>(mcu_timestamp));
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

// Details 键值对文本载荷：
// - 按写入顺序保存任意数量的 key-value 文本对，同一 Topic 不同时刻的键名与条数均可自由变化。
struct DetailsPayload : public DataPayload {
    std::vector<std::pair<std::string, std::string>> entries;

    DataType Type() const override {
        return DataType::Details;
    }

    size_t EstimateMemoryBytes() const override {
        size_t total = sizeof(DetailsPayload);
        for (const auto& [k, v] : entries) {
            total += sizeof(std::pair<std::string, std::string>) + k.size() + v.size();
        }
        return total;
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("entry_count", static_cast<int64_t>(entries.size()));
        JsonValue arr = JsonValue::MakeArray();
        for (const auto& [k, v] : entries) {
            JsonValue kv = JsonValue::MakeObject();
            kv.SetField("key", k);
            kv.SetField("value", v);
            arr.PushBack(std::move(kv));
        }
        root.SetField("entries", std::move(arr));
        return root;
    }
};

// Images 键值对图片路径载荷：
// - 仅保存图片标签（key）与磁盘文件路径（path），不在内存中预复制图像像素，渲染时按路径按需读取。
struct ImagesPayload : public DataPayload {
    std::vector<std::pair<std::string, std::string>> items;

    DataType Type() const override {
        return DataType::Images;
    }

    size_t EstimateMemoryBytes() const override {
        size_t total = sizeof(ImagesPayload);
        for (const auto& [k, path] : items) {
            total += sizeof(std::pair<std::string, std::string>) + k.size() + path.size();
        }
        return total;
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("image_count", static_cast<int64_t>(items.size()));
        JsonValue arr = JsonValue::MakeArray();
        for (const auto& [k, path] : items) {
            JsonValue kv = JsonValue::MakeObject();
            kv.SetField("key", k);
            kv.SetField("path", path);
            arr.PushBack(std::move(kv));
        }
        root.SetField("items", std::move(arr));
        return root;
    }
};

// 路径航点：统一采用 3D 坐标（2D 时 z=0）并携带 XYZ 方向向量（非四元数；零向量表示无朝向）
struct PathPoint {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double dir_x = 0.0;
    double dir_y = 0.0;
    double dir_z = 0.0;
};

// 单条完整路径（支持可选逐轨迹独立颜色、track_id 与标签）
struct SinglePath {
    std::vector<PathPoint> points;
    std::optional<ColorRGBA> color;
    int32_t track_id = -1;
    std::string label;
};

// 多路径载荷（非增量式：每一帧均完整保存当前时刻的一条或多条路径）
struct PathPayload : public DataPayload {
    std::vector<SinglePath> paths;

    DataType Type() const override {
        return DataType::Path;
    }

    size_t EstimateMemoryBytes() const override {
        size_t total = sizeof(PathPayload) + paths.size() * sizeof(SinglePath);
        for (const auto& path : paths) {
            total += path.points.size() * sizeof(PathPoint);
        }
        return total;
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("path_count", static_cast<int64_t>(paths.size()));
        int64_t total_points = 0;
        for (const auto& path : paths) {
            total_points += static_cast<int64_t>(path.points.size());
        }
        root.SetField("total_points", total_points);
        return root;
    }
};

// -------------------- MarkerArray 通用几何图元定义（std::variant 数组） --------------------

struct MarkerPoint2d {
    double x = 0.0;
    double y = 0.0;
};

struct MarkerPoint3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

// 2D 基础图元（均绘制在 z = 0 平面上；均支持可选逐图元颜色/透明度/命名空间/ID）
struct MarkerRect2D {
    double x = 0.0;
    double y = 0.0;
    double width = 1.0;
    double height = 1.0;
    double yaw_rad = 0.0;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerCircle2D {
    double x = 0.0;
    double y = 0.0;
    double radius = 0.5;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerLine2D {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerArrow2D {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

// 2D 地面文本（固定写在 z = 0 地面；基准点 (x, y) 为单行首行/多行最后一行左下角）
struct MarkerText2D {
    double x = 0.0;
    double y = 0.0;
    double height = 0.4;   // 单行文字高度（米）
    double yaw_rad = 0.0;  // 地面平面内文字基线旋转角（弧度）
    std::string text;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerTriangle2D {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
    double x2 = 0.0;
    double y2 = 1.0;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerPolygon2D {
    std::vector<MarkerPoint2d> vertices;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

// 3D 基础图元
struct MarkerSphere3D {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double radius = 0.5;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerCube3D {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double size_x = 1.0;
    double size_y = 1.0;
    double size_z = 1.0;
    double roll_rad = 0.0;
    double pitch_rad = 0.0;
    double yaw_rad = 0.0;
    bool use_quaternion = false;
    double qx = 0.0;
    double qy = 0.0;
    double qz = 0.0;
    double qw = 1.0;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerCone3D {
    double x0 = 0.0;
    double y0 = 0.0;
    double z0 = 0.0;       // 底面圆心
    double x1 = 0.0;
    double y1 = 0.0;
    double z1 = 1.0;       // 锥尖顶点
    double base_radius = 0.5;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerCylinder3D {
    double x0 = 0.0;
    double y0 = 0.0;
    double z0 = 0.0;       // 起点端面圆心
    double x1 = 0.0;
    double y1 = 0.0;
    double z1 = 1.0;       // 终点端面圆心
    double radius = 0.5;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerLine3D {
    double x0 = 0.0;
    double y0 = 0.0;
    double z0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
    double z1 = 0.0;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerArrow3D {
    double x0 = 0.0;
    double y0 = 0.0;
    double z0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
    double z1 = 0.0;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

// 3D 空间文本（始终朝向相机；基准点 (x, y, z) 为单行首行/多行最后一行左下角）
struct MarkerText3D {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double height = 0.4;   // 单行文字高度（米）
    std::string text;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerPolygon3D {
    std::vector<MarkerPoint3d> vertices;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

using MarkerPrimitive = std::variant<
    MarkerRect2D,
    MarkerCircle2D,
    MarkerLine2D,
    MarkerArrow2D,
    MarkerText2D,
    MarkerTriangle2D,
    MarkerPolygon2D,
    MarkerSphere3D,
    MarkerCube3D,
    MarkerCone3D,
    MarkerCylinder3D,
    MarkerLine3D,
    MarkerArrow3D,
    MarkerText3D,
    MarkerPolygon3D>;

// 返回几何图元的规范类型名称（用于摘要展示与 Workspace 按类型分流 Topic 命名）
inline std::string MarkerPrimitiveTypeName(const MarkerPrimitive& primitive) {
    return std::visit(
        [](const auto& m) -> std::string {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, MarkerRect2D>) return "rect_2d";
            if constexpr (std::is_same_v<T, MarkerCircle2D>) return "circle_2d";
            if constexpr (std::is_same_v<T, MarkerLine2D>) return "line_2d";
            if constexpr (std::is_same_v<T, MarkerArrow2D>) return "arrow_2d";
            if constexpr (std::is_same_v<T, MarkerText2D>) return "text_2d";
            if constexpr (std::is_same_v<T, MarkerTriangle2D>) return "triangle_2d";
            if constexpr (std::is_same_v<T, MarkerPolygon2D>) return "polygon_2d";
            if constexpr (std::is_same_v<T, MarkerSphere3D>) return "sphere_3d";
            if constexpr (std::is_same_v<T, MarkerCube3D>) return "cube_3d";
            if constexpr (std::is_same_v<T, MarkerCone3D>) return "cone_3d";
            if constexpr (std::is_same_v<T, MarkerCylinder3D>) return "cylinder_3d";
            if constexpr (std::is_same_v<T, MarkerLine3D>) return "line_3d";
            if constexpr (std::is_same_v<T, MarkerArrow3D>) return "arrow_3d";
            if constexpr (std::is_same_v<T, MarkerText3D>) return "text_3d";
            if constexpr (std::is_same_v<T, MarkerPolygon3D>) return "polygon_3d";
            return "unknown";
        },
        primitive
    );
}

// 通用几何图元数组载荷：支持在同一个数组中混合存放任意数量、不同类型的 2D/3D 图元
struct MarkerArrayPayload : public DataPayload {
    std::vector<MarkerPrimitive> markers;

    DataType Type() const override {
        return DataType::MarkerArray;
    }

    size_t EstimateMemoryBytes() const override {
        size_t total = sizeof(MarkerArrayPayload) + markers.size() * sizeof(MarkerPrimitive);
        for (const auto& primitive : markers) {
            std::visit(
                [&total](const auto& m) {
                    using T = std::decay_t<decltype(m)>;
                    if constexpr (std::is_same_v<T, MarkerText2D> ||
                                  std::is_same_v<T, MarkerText3D>) {
                        total += m.text.size();
                    } else if constexpr (std::is_same_v<T, MarkerPolygon2D>) {
                        total += m.vertices.size() * sizeof(MarkerPoint2d);
                    } else if constexpr (std::is_same_v<T, MarkerPolygon3D>) {
                        total += m.vertices.size() * sizeof(MarkerPoint3d);
                    }
                },
                primitive
            );
        }
        return total;
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("marker_count", static_cast<int64_t>(markers.size()));
        std::map<std::string, int64_t> counts;
        for (const auto& primitive : markers) {
            ++counts[MarkerPrimitiveTypeName(primitive)];
        }
        JsonValue breakdown = JsonValue::MakeObject();
        for (const auto& [name, count] : counts) {
            breakdown.SetField(name, count);
        }
        root.SetField("by_type", std::move(breakdown));
        return root;
    }
};

// -------------------- OccupancyMap3D 稀疏 3D 体素占据地图载荷 --------------------

struct Voxel3D {
    float x = 0.0f;                 // 体素中心 X（米）
    float y = 0.0f;                 // 体素中心 Y（米）
    float z = 0.0f;                 // 体素中心 Z（米）
    float value = 1.0f;             // 占据概率 / 高度 / 代价值
    uint32_t label = 0;             // 可选语义分类标签
    std::optional<ColorRGBA> color; // 可选逐体素独立颜色（未指定时回退渲染器配色模式）
};

struct OccupancyMap3DPayload : public DataPayload {
    float voxel_size_x = 0.05f;
    float voxel_size_y = 0.05f;
    float voxel_size_z = 0.05f;
    std::vector<Voxel3D> voxels;

    DataType Type() const override {
        return DataType::OccupancyMap3D;
    }

    size_t EstimateMemoryBytes() const override {
        return sizeof(OccupancyMap3DPayload) + voxels.size() * sizeof(Voxel3D);
    }

    JsonValue SummaryToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("type", DataTypeToString(Type()));
        root.SetField("voxel_count", static_cast<int64_t>(voxels.size()));
        root.SetField("voxel_size_x", static_cast<double>(voxel_size_x));
        root.SetField("voxel_size_y", static_cast<double>(voxel_size_y));
        root.SetField("voxel_size_z", static_cast<double>(voxel_size_z));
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
    std::string frame_id;         // 可选坐标系标识（如 "base_link" / "map"）

    JsonValue MetaToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("topic", topic);
        root.SetField("data_type", DataTypeToString(data_type));
        root.SetField("data_ts_ms", data_ts_ms);
        root.SetField("arrival_ts_ms", arrival_ts_ms);
        if (!frame_id.empty()) {
            root.SetField("frame_id", frame_id);
        }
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
