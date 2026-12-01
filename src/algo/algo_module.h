#ifndef ROBOT_REPLAY_ALGO_ALGO_MODULE_H_
#define ROBOT_REPLAY_ALGO_ALGO_MODULE_H_

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace robot_replay::algo {

// 算法侧独立数据类型枚举（覆盖平台全部 12 种数据类型；零 gRPC / Protobuf / Qt / 核心框架依赖）
enum class DataType {
    Unknown = 0,
    PointCloud3D = 1,
    MultiTofPoints = 2,
    StereoPoints = 3,
    MultiLaser = 4,
    Pose2D = 5,
    Pose3D = 6,
    GyroOdo = 7,
    TextLog = 8,
    Details = 9,
    Images = 10,
    Path = 11,
    MarkerArray = 12
};

inline constexpr size_t STEREO_CLASSIFY_COUNT = 11;

struct Point3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float intensity = 1.0f;
};

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

// 1. PointCloud3D
struct PointCloud3D {
    std::vector<Point3f> points;
};

// 2. MultiTofPoints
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

struct TofSubCloud {
    uint8_t sensor_id = 0;
    uint8_t exposure = 255;
    uint32_t expose_time = 0;
    uint32_t frame_timestamp_ms = 0;
    std::vector<TofPoint3D> points;
};

struct MultiTofPoints {
    std::vector<TofSubCloud> sub_clouds;
};

// 3. StereoPoints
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

struct StereoPoints {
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
};

// 4. MultiLaser
struct LaserBeam {
    float rho = 0.0f;
    float theta = 0.0f;
    uint16_t intensity = 0;
    uint16_t flag = 0;
};

struct MultiLaser {
    using Scan = std::vector<LaserBeam>;
    uint32_t id = 0;
    float max_range = 0.0f;
    std::vector<Scan> scans;
};

// 5. Pose2D
struct Pose2D {
    double x = 0.0;
    double y = 0.0;
    double yaw_rad = 0.0;
};

// 6. Pose3D
struct Pose3D {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double qx = 0.0;
    double qy = 0.0;
    double qz = 0.0;
    double qw = 1.0;
};

// 7. GyroOdo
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

struct GyroOdo {
    Pose2D pose;
    Pose2D odo_gyro_pose;
    Pose2D revised_pose;
    Vec3d acceleration;
    Vec3d euler;
    Vec3d angular_vel;
    double actual_v = 0.0;
    double actual_w = 0.0;
    double desired_v = 0.0;
    double desired_w = 0.0;
    int32_t wheel_left = 0;
    int32_t wheel_right = 0;
    uint64_t mcu_timestamp = 0;
    double current_left = 0.0;
    double current_right = 0.0;
    std::optional<GyroOdoMouse> mouse;
};

// 8. TextLog
struct TextLog {
    std::string tag;
    std::string content;
    std::map<std::string, std::string> fields;
};

// 9. Details
struct Details {
    std::vector<std::pair<std::string, std::string>> entries;
};

// 10. Images
struct Images {
    std::vector<std::pair<std::string, std::string>> items;
};

// 11. Path
struct PathPoint {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double dir_x = 0.0;
    double dir_y = 0.0;
    double dir_z = 0.0;
};

struct SinglePath {
    std::vector<PathPoint> points;
};

struct Path {
    std::vector<SinglePath> paths;
};

// 12. MarkerArray
struct MarkerPoint2d {
    double x = 0.0;
    double y = 0.0;
};

struct MarkerPoint3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct MarkerRect2D {
    double x = 0.0;
    double y = 0.0;
    double width = 1.0;
    double height = 1.0;
    double yaw_rad = 0.0;
};

struct MarkerCircle2D {
    double x = 0.0;
    double y = 0.0;
    double radius = 0.5;
};

struct MarkerLine2D {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
};

struct MarkerArrow2D {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
};

struct MarkerText2D {
    double x = 0.0;
    double y = 0.0;
    double height = 0.4;
    double yaw_rad = 0.0;
    std::string text;
};

struct MarkerTriangle2D {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
    double x2 = 0.0;
    double y2 = 1.0;
};

struct MarkerPolygon2D {
    std::vector<MarkerPoint2d> vertices;
};

struct MarkerSphere3D {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double radius = 0.5;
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
};

struct MarkerCone3D {
    double x0 = 0.0;
    double y0 = 0.0;
    double z0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    double z1 = 1.0;
    double base_radius = 0.5;
};

struct MarkerCylinder3D {
    double x0 = 0.0;
    double y0 = 0.0;
    double z0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    double z1 = 1.0;
    double radius = 0.5;
};

struct MarkerLine3D {
    double x0 = 0.0;
    double y0 = 0.0;
    double z0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
    double z1 = 0.0;
};

struct MarkerArrow3D {
    double x0 = 0.0;
    double y0 = 0.0;
    double z0 = 0.0;
    double x1 = 1.0;
    double y1 = 0.0;
    double z1 = 0.0;
};

struct MarkerText3D {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double height = 0.4;
    std::string text;
};

struct MarkerPolygon3D {
    std::vector<MarkerPoint3d> vertices;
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

struct MarkerArray {
    std::vector<MarkerPrimitive> markers;
};

using AlgoPayload = std::variant<
    std::monostate,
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
    MarkerArray>;

// 算法输入/输出通用消息结构
struct AlgoMessage {
    std::string topic;
    DataType data_type = DataType::Unknown;
    int64_t data_ts_ms = 0;
    int64_t arrival_ts_ms = 0;
    AlgoPayload payload;
};

// 算法声明的输入订阅描述（data_type=Unknown 且 topic="*" 表示订阅全部支持类型）
struct SubscriptionSpec {
    DataType data_type = DataType::Unknown;
    std::string topic = "*";
};

struct AlgoCapabilities {
    std::string name;
    std::string version;
    std::string default_output_prefix;
    std::vector<SubscriptionSpec> subscriptions;
};

struct AlgoInitConfig {
    std::string session_id;
    std::string config_json;
    std::string output_prefix;
};

// 纯 C++ 算法静态库统一抽象接口：
// 算法实现仅依赖本头文件，不耦合 gRPC / Protobuf / 回放框架，可独立编译为静态库。
class IAlgoModule {
public:
    using OutputCallback = std::function<void(AlgoMessage)>;

    virtual ~IAlgoModule() = default;

    // 声明算法能力与期望订阅的输入通道
    virtual AlgoCapabilities Capabilities() const = 0;

    // 会话初始化：注入配置与异步输出回调（允许算法在内部工作线程中安全调用 on_output）
    virtual bool Init(const AlgoInitConfig& config,
                      OutputCallback on_output,
                      std::string& out_error) = 0;

    // 接收一条上游输入消息
    virtual void OnInput(const AlgoMessage& message) = 0;

    // 会话重置（清空内部状态）
    virtual void Reset() {}

    // 会话结束：安全停止内部线程并释放回调
    virtual void Shutdown() {}
};

}  // namespace robot_replay::algo

#endif  // ROBOT_REPLAY_ALGO_ALGO_MODULE_H_
