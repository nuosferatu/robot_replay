#ifndef ROBOT_REPLAY_ALGO_ALGO_MODULE_H_
#define ROBOT_REPLAY_ALGO_ALGO_MODULE_H_

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace robot_replay::algo {

// 算法侧独立数据类型枚举（覆盖平台全部 13 种数据类型；零 gRPC / Protobuf / Qt / 核心框架依赖）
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
    MarkerArray = 12,
    OccupancyMap3D = 13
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

// 通用 RGBA 浮点颜色（各分量范围 [0.0, 1.0]）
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
    std::optional<ColorRGBA> color;
    int32_t track_id = -1;
    std::string label;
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

struct MarkerText2D {
    double x = 0.0;
    double y = 0.0;
    double height = 0.4;
    double yaw_rad = 0.0;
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
    double z0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    double z1 = 1.0;
    double base_radius = 0.5;
    std::optional<ColorRGBA> color;
    std::optional<float> alpha;
    std::string ns;
    int32_t id = 0;
};

struct MarkerCylinder3D {
    double x0 = 0.0;
    double y0 = 0.0;
    double z0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    double z1 = 1.0;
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

struct MarkerText3D {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double height = 0.4;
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

struct MarkerArray {
    std::vector<MarkerPrimitive> markers;
};

// 13. OccupancyMap3D（稀疏 3D 体素占据地图）
struct Voxel3D {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float value = 1.0f;
    uint32_t label = 0;
    std::optional<ColorRGBA> color;
};

struct OccupancyMap3D {
    float voxel_size_x = 0.05f;
    float voxel_size_y = 0.05f;
    float voxel_size_z = 0.05f;
    std::vector<Voxel3D> voxels;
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
    MarkerArray,
    OccupancyMap3D>;

// 算法输入/输出通用消息结构
struct AlgoMessage {
    std::string topic;
    DataType data_type = DataType::Unknown;
    int64_t data_ts_ms = 0;
    int64_t arrival_ts_ms = 0;
    AlgoPayload payload;
    std::string frame_id;  // 可选坐标系标识（如 "base_link" / "map"）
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
    std::string log_topic;  // 可选：算法注入 logger 默认回传的 TextLog Topic
};

// 算法侧虚拟时钟（由 AlgoRunner 根据上游输入 data_ts_ms 自动推进，线程安全）：
// 第三方算法适配器（例如通过 rock_perceptor_set_chrono 劫持 SDK 时钟）可直接读取 NowMs()/NowSec()/NowNs()，
// 在暂停、慢放或逐帧调试时保持算法内部时钟与回放数据时间严格一致。
class AlgoVirtualClock {
public:
    void Reset(int64_t ts_ms = 0) noexcept {
        now_ms_.store(ts_ms, std::memory_order_release);
    }

    // 单调向前推进虚拟时钟（允许重置后再从较小时间开始）
    void Advance(int64_t ts_ms) noexcept {
        if (ts_ms <= 0) {
            return;
        }
        int64_t cur = now_ms_.load(std::memory_order_acquire);
        while (ts_ms > cur && !now_ms_.compare_exchange_weak(
                                  cur, ts_ms, std::memory_order_acq_rel, std::memory_order_acquire)) {
        }
    }

    int64_t NowMs() const noexcept { return now_ms_.load(std::memory_order_acquire); }
    double NowSec() const noexcept { return static_cast<double>(NowMs()) * 0.001; }
    int64_t NowNs() const noexcept { return NowMs() * 1000000LL; }

private:
    std::atomic<int64_t> now_ms_{0};
};

// 算法日志注入接口：
// 适配器侧（例如对接 rock_perceptor_set_logger）无需自行过滤，直接将完整日志原文通过本接口回传，
// 由 AlgoRunner 封装为 TextLog 消息回传至主工具，交由主工具专用文本解析器动态解析、发布并过滤。
class IAlgoLogger {
public:
    virtual ~IAlgoLogger() = default;

    // 完整回传原始日志文本（data_ts_ms <= 0 时由宿主自动取当前虚拟时钟；tag 可留空交由主工具动态解析）
    virtual void Log(int64_t data_ts_ms,
                     std::string raw_text,
                     std::string tag = "",
                     std::string topic = "") = 0;

    // 附带扩展字段的完整文本日志回传
    virtual void LogWithFields(int64_t data_ts_ms,
                               std::string raw_text,
                               std::string tag,
                               std::map<std::string, std::string> fields,
                               std::string topic = "") {
        (void)fields;
        Log(data_ts_ms, std::move(raw_text), std::move(tag), std::move(topic));
    }
};

// 纯 C++ 算法静态库统一抽象接口：
// 算法实现仅依赖本头文件，不耦合 gRPC / Protobuf / 回放框架，可在独立 CMake 子工程中构建。
class IAlgoModule {
public:
    using OutputCallback = std::function<void(AlgoMessage)>;

    virtual ~IAlgoModule() = default;

    // 声明算法能力与期望订阅的输入通道
    virtual AlgoCapabilities Capabilities() const = 0;

    // 宿主在 Init 之前注入统一日志接口（算法适配器可将第三方 SDK 的 logger 回调直接桥接到此处）
    virtual void SetLogger(std::shared_ptr<IAlgoLogger> logger) {
        logger_ = std::move(logger);
    }

    // 宿主在 Init 之前注入只读虚拟时钟（算法适配器可直接读取当前回放逻辑时间）
    virtual void SetVirtualClock(std::shared_ptr<const AlgoVirtualClock> clock) {
        virtual_clock_ = std::move(clock);
    }

    // 会话初始化：注入配置与异步输出回调（允许算法在内部工作线程中安全调用 on_output 或 Logger()；
    // 即使在 StreamData 建流前触发的输出，AlgoRunner 也会缓存并在建流后按序冲刷，不会静默丢失）
    virtual bool Init(const AlgoInitConfig& config,
                      OutputCallback on_output,
                      std::string& out_error) = 0;

    // 可选钩子：当 StreamData 双向流建立且就绪时通知算法（适合需要建流后下发初始事件的场景）
    virtual void OnStreamReady() {}

    // 接收一条上游输入消息
    virtual void OnInput(const AlgoMessage& message) = 0;

    // 可选钩子：上游所有输入帧发送完毕（WritesDone）后、关闭输出流之前调用；
    // 异步多线程算法应在此等待内部队列/DAG 处理完尾部帧并完成所有 on_output 回调，防止尾部结果丢失。
    virtual void Flush() {}

    // 会话重置（清空内部状态）
    virtual void Reset() {}

    // 会话结束：安全停止内部线程并释放回调
    virtual void Shutdown() {}

protected:
    std::shared_ptr<IAlgoLogger> Logger() const { return logger_; }
    std::shared_ptr<const AlgoVirtualClock> VirtualClock() const { return virtual_clock_; }

    // 便捷日志回传辅助（未注入 logger 时安全空操作）
    void EmitLog(int64_t data_ts_ms,
                 std::string raw_text,
                 std::string tag = "",
                 std::string topic = "") const {
        if (logger_) {
            logger_->Log(data_ts_ms, std::move(raw_text), std::move(tag), std::move(topic));
        }
    }

    std::shared_ptr<IAlgoLogger> logger_;
    std::shared_ptr<const AlgoVirtualClock> virtual_clock_;
};

}  // namespace robot_replay::algo

#endif  // ROBOT_REPLAY_ALGO_ALGO_MODULE_H_
