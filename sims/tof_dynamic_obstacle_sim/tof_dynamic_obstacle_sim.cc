#include "tof_dynamic_obstacle_sim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <sstream>
#include <thread>
#include <utility>

#include "perceptor.h"

namespace robot_replay::sims {

namespace {

static_assert(sizeof(message_t) == 16);
static_assert(sizeof(point_tof_raw_t) == 20);
static_assert(sizeof(tof_point_cloud_data_t) == 16);
static_assert(sizeof(multi_tof_point_cloud_data_t) == 32);
static_assert(sizeof(pose_3d_stamped_t) == 56);
static_assert(sizeof(point_3d_raw_t) == 12);

constexpr double ORIENTED_BOX_AXES_TOLERANCE = 1e-4;
constexpr size_t MAX_TRACK_HISTORY_POINTS = 256;

std::string NormalizePrefix(std::string prefix) {
    while (!prefix.empty() && prefix.back() == '/') {
        prefix.pop_back();
    }
    if (!prefix.empty() && prefix.front() != '/') {
        prefix.insert(prefix.begin(), '/');
    }
    return prefix.empty() ? "/algo" : prefix;
}

int64_t SecToMs(double ts_sec) {
    if (!std::isfinite(ts_sec) || ts_sec <= 0.0) {
        return 0;
    }
    return static_cast<int64_t>(std::llround(ts_sec * 1000.0));
}

uint32_t SecToU32Ms(double ts_sec) {
    if (!std::isfinite(ts_sec) || ts_sec <= 0.0) {
        return 0;
    }
    const double ms = std::min(ts_sec * 1000.0,
                               static_cast<double>(std::numeric_limits<uint32_t>::max()));
    return static_cast<uint32_t>(std::llround(ms));
}

bool PayloadContains(const message_t& message,
                     std::size_t offset,
                     std::size_t count,
                     std::size_t element_size) {
    return offset <= message.size && count <= (message.size - offset) / element_size;
}

// 轻量 JSON 字段提取辅助（避免独立子工程额外引入 jsoncpp 依赖）
std::string ExtractJsonStringField(const std::string& json, const std::string& key) {
    const std::string pattern = "\"" + key + "\"";
    const size_t key_pos = json.find(pattern);
    if (key_pos == std::string::npos) {
        return {};
    }
    const size_t colon = json.find(':', key_pos + pattern.size());
    if (colon == std::string::npos) {
        return {};
    }
    const size_t q1 = json.find('"', colon + 1);
    if (q1 == std::string::npos) {
        return {};
    }
    std::string out;
    for (size_t i = q1 + 1; i < json.size(); ++i) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            out.push_back(json[++i]);
        } else if (json[i] == '"') {
            return out;
        } else {
            out.push_back(json[i]);
        }
    }
    return {};
}

bool ExtractJsonBoolField(const std::string& json, const std::string& key, bool default_val) {
    const std::string pattern = "\"" + key + "\"";
    const size_t key_pos = json.find(pattern);
    if (key_pos == std::string::npos) {
        return default_val;
    }
    const size_t colon = json.find(':', key_pos + pattern.size());
    if (colon == std::string::npos) {
        return default_val;
    }
    const size_t val_start = json.find_first_not_of(" \t\r\n", colon + 1);
    if (val_start == std::string::npos) {
        return default_val;
    }
    if (json.compare(val_start, 4, "true") == 0) {
        return true;
    }
    if (json.compare(val_start, 5, "false") == 0) {
        return false;
    }
    return default_val;
}

// 校验 3x3 旋转矩阵正交性（行列式为 +1 右手基，若为 -1 则翻转第 3 列）并转换为单位四元数
bool RotationAxesToQuaternion(const real_t axes[3][3],
                                double& out_qx,
                                double& out_qy,
                                double& out_qz,
                                double& out_qw) {
    // axes[col][row]：第 col 列是局部轴在世界坐标系下的 XYZ 方向
    double m[3][3];
    for (int col = 0; col < 3; ++col) {
        for (int row = 0; row < 3; ++row) {
            const double v = static_cast<double>(axes[col][row]);
            if (!std::isfinite(v)) {
                return false;
            }
            m[row][col] = v;
        }
    }

    // 检查 R^T * R ≈ I
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            const double dot = m[0][i] * m[0][j] + m[1][i] * m[1][j] + m[2][i] * m[2][j];
            const double expected = (i == j) ? 1.0 : 0.0;
            if (std::abs(dot - expected) > ORIENTED_BOX_AXES_TOLERANCE) {
                return false;
            }
        }
    }

    const double det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
                       m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                       m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    if (det < 0.0) {
        m[0][2] = -m[0][2];
        m[1][2] = -m[1][2];
        m[2][2] = -m[2][2];
    }

    const double trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0.0) {
        const double s = std::sqrt(trace + 1.0) * 2.0;
        out_qw = 0.25 * s;
        out_qx = (m[2][1] - m[1][2]) / s;
        out_qy = (m[0][2] - m[2][0]) / s;
        out_qz = (m[1][0] - m[0][1]) / s;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const double s = std::sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2.0;
        out_qw = (m[2][1] - m[1][2]) / s;
        out_qx = 0.25 * s;
        out_qy = (m[0][1] + m[1][0]) / s;
        out_qz = (m[0][2] + m[2][0]) / s;
    } else if (m[1][1] > m[2][2]) {
        const double s = std::sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2.0;
        out_qw = (m[0][2] - m[2][0]) / s;
        out_qx = (m[0][1] + m[1][0]) / s;
        out_qy = 0.25 * s;
        out_qz = (m[1][2] + m[2][1]) / s;
    } else {
        const double s = std::sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2.0;
        out_qw = (m[1][0] - m[0][1]) / s;
        out_qx = (m[0][2] + m[2][0]) / s;
        out_qy = (m[1][2] + m[2][1]) / s;
        out_qz = 0.25 * s;
    }

    const double norm = std::sqrt(out_qx * out_qx + out_qy * out_qy +
                                  out_qz * out_qz + out_qw * out_qw);
    if (norm <= 1e-8) {
        return false;
    }
    out_qx /= norm;
    out_qy /= norm;
    out_qz /= norm;
    out_qw /= norm;
    return true;
}

const char* MapPerceptorLevelTag(int level) {
    if (level <= 2) return "FATAL";
    if (level == 3) return "ERROR";
    if (level == 4) return "WARN";
    if (level <= 6) return "INFO";
    return "DEBUG";
}

}  // namespace

TofDynamicObstacleSim::TofDynamicObstacleSim(std::string default_output_prefix,
                                             std::string default_tof_config_path)
    : default_output_prefix_(NormalizePrefix(std::move(default_output_prefix))),
      default_tof_config_path_(std::move(default_tof_config_path)) {
    if (default_tof_config_path_.empty()) {
#ifdef NEZHA_DEFAULT_TOF_CONFIG_PATH
        default_tof_config_path_ = NEZHA_DEFAULT_TOF_CONFIG_PATH;
#endif
    }
}

TofDynamicObstacleSim::~TofDynamicObstacleSim() {
    Shutdown();
}

robot_replay::algo::AlgoCapabilities TofDynamicObstacleSim::Capabilities() const {
    robot_replay::algo::AlgoCapabilities caps;
    caps.name = "tof_dynamic_obstacle_sim";
    caps.version = "0.1.0";
    caps.default_output_prefix = default_output_prefix_;
    caps.subscriptions.push_back({robot_replay::algo::DataType::Pose3D, "*"});
    caps.subscriptions.push_back({robot_replay::algo::DataType::MultiTofPoints, "*"});
    return caps;
}

bool TofDynamicObstacleSim::Init(const robot_replay::algo::AlgoInitConfig& config,
                                 OutputCallback on_output,
                                 std::string& out_error) {
    Shutdown();

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        output_prefix_ = config.output_prefix.empty() ? default_output_prefix_
                                                      : NormalizePrefix(config.output_prefix);
        on_output_ = std::move(on_output);
        enable_stair_detection_ =
            ExtractJsonBoolField(config.config_json, "enable_stair_detection", true);
    }
    {
        std::lock_guard<std::mutex> lock(track_mutex_);
        track_histories_.clear();
    }

    // 1. 解析并注入 ToF 配置文件路径（RRPERC_TOF_CONFIG_PATH）
    std::string tof_config_path = ExtractJsonStringField(config.config_json, "tof_config_path");
    if (tof_config_path.empty()) {
        tof_config_path = default_tof_config_path_;
    }
    if (!tof_config_path.empty()) {
        ::setenv("RRPERC_TOF_CONFIG_PATH", tof_config_path.c_str(), 1);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(tof_config_path, ec)) {
            EmitLog(0, "[WARN] tof_config_path does not exist: " + tof_config_path, "WARN");
        } else {
            EmitLog(0, "[INFO] RRPERC_TOF_CONFIG_PATH=" + tof_config_path, "INFO");
        }
    }

    active_instance_.store(this, std::memory_order_release);

    // 2. 劫持 SDK 时钟与日志回调（日志不做过滤，完整原文回传交由主工具动态解析与过滤）
    rock_perceptor_set_chrono(&TofDynamicObstacleSim::ChronoTrampoline);
    rock_perceptor_set_logger(&TofDynamicObstacleSim::LoggerTrampoline);
    rock_perceptor_set_log_level(log_level_);

    // 3. 初始化共享内存并启动 Nezha Perceptor 控制器
    stair_memory_ = {};
    rock_perceptor_controller_init_shared_memory(
        SharedMemoryType::StairDetectData, &stair_memory_, sizeof(stair_memory_));
    rock_perceptor_controller_init(&TofDynamicObstacleSim::PerceptorCallbackTrampoline);

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        perceptor_initialized_ = true;
    }

    // 4. 下发楼梯检测开关指令（AlgoRunner 会缓存早期输出并在建流后冲刷）
    auto* msg = static_cast<message_t*>(
        rock_perceptor_memory_allocate(sizeof(message_t) + sizeof(notify_stair_detect_t)));
    if (msg == nullptr) {
        out_error = "Failed to allocate NotifyStairDetect message";
        FinishPerceptor();
        return false;
    }
    msg->param = nullptr;
    msg->type = RockPerceptorMessageType::NotifyStairDetect;
    msg->size = sizeof(notify_stair_detect_t);
    *reinterpret_cast<notify_stair_detect_t*>(msg->data) = {enable_stair_detection_, 0};
    rock_perceptor_controller_dispatch(msg);

    EmitLog(0,
            std::string("[INFO] tof_dynamic_obstacle_sim initialized (stair_detect=") +
                (enable_stair_detection_ ? "true" : "false") + ")",
            "INFO");
    return true;
}

void TofDynamicObstacleSim::OnStreamReady() {
    EmitLog(0, "[INFO] StreamData ready, waiting for Pose3D & MultiTofPoints frames", "INFO");
}

void TofDynamicObstacleSim::OnInput(const robot_replay::algo::AlgoMessage& message) {
    if (const auto* pose = std::get_if<robot_replay::algo::Pose3D>(&message.payload)) {
        DispatchSlamPose3D(*pose, message.data_ts_ms);
    } else if (const auto* tof = std::get_if<robot_replay::algo::MultiTofPoints>(&message.payload)) {
        DispatchMultiTof(*tof, message.data_ts_ms);
    }
}

void TofDynamicObstacleSim::Flush() {
    // 给 libscheduler 异步 DAG 短暂排空窗口，确保尾部帧输出尽可能回传
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
}

void TofDynamicObstacleSim::Shutdown() {
    FinishPerceptor();
    std::lock_guard<std::mutex> lock(state_mutex_);
    on_output_ = nullptr;
}

void TofDynamicObstacleSim::FinishPerceptor() {
    bool need_finish = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        need_finish = perceptor_initialized_;
        perceptor_initialized_ = false;
    }
    if (need_finish) {
        rock_perceptor_controller_finish();
    }
    auto* expected = this;
    active_instance_.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
}

void TofDynamicObstacleSim::DispatchSlamPose3D(const robot_replay::algo::Pose3D& source_pose,
                                               int64_t data_ts_ms) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!perceptor_initialized_) {
            return;
        }
    }

    const auto payload_size = static_cast<uint_t>(sizeof(pose_3d_stamped_t));
    auto* msg = static_cast<message_t*>(
        rock_perceptor_memory_allocate(sizeof(message_t) + payload_size));
    if (msg == nullptr) {
        EmitLog(data_ts_ms, "[ERROR] Failed to allocate SimSlamPose3D message", "ERROR");
        return;
    }

    msg->param = nullptr;
    // x86 SDK 以 RR_SIMULATION_ENABLE 编译，只订阅 SimSlamPose3D
    msg->type = RockPerceptorMessageType::SimSlamPose3D;
    msg->size = payload_size;

    auto* dst = reinterpret_cast<pose_3d_stamped_t*>(msg->data);
    std::memset(dst, 0, sizeof(*dst));
    dst->timestamp = static_cast<double>(data_ts_ms) * 0.001;
    dst->pose.point.x.metre = static_cast<real_t>(source_pose.x);
    dst->pose.point.y.metre = static_cast<real_t>(source_pose.y);
    dst->pose.point.z.metre = static_cast<real_t>(source_pose.z);
    dst->pose.quaternion.qx = static_cast<real_t>(source_pose.qx);
    dst->pose.quaternion.qy = static_cast<real_t>(source_pose.qy);
    dst->pose.quaternion.qz = static_cast<real_t>(source_pose.qz);
    dst->pose.quaternion.qw = static_cast<real_t>(source_pose.qw);

    rock_perceptor_controller_dispatch(msg);
}

void TofDynamicObstacleSim::DispatchMultiTof(const robot_replay::algo::MultiTofPoints& source,
                                             int64_t data_ts_ms) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!perceptor_initialized_) {
            return;
        }
    }

    const double ts_sec = static_cast<double>(data_ts_ms) * 0.001;
    const uint32_t frame_ts_ms = SecToU32Ms(ts_sec);

    std::array<const robot_replay::algo::TofSubCloud*, TofNum> clouds{};
    for (const auto& sub : source.sub_clouds) {
        if (sub.sensor_id < TofNum && !sub.points.empty()) {
            clouds[sub.sensor_id] = &sub;
        }
    }

    std::array<std::size_t, TofNum> point_counts{};
    std::size_t payload_size = sizeof(multi_tof_point_cloud_data_t);
    for (std::size_t idx = 0; idx < TofNum; ++idx) {
        if (clouds[idx] == nullptr) {
            continue;
        }
        point_counts[idx] = std::min<std::size_t>(
            clouds[idx]->points.size(), std::numeric_limits<uint16_t>::max());
        if (point_counts[idx] > 0) {
            payload_size += sizeof(tof_point_cloud_data_t) +
                            point_counts[idx] * sizeof(point_tof_raw_t);
        }
    }
    if (payload_size == sizeof(multi_tof_point_cloud_data_t)) {
        return;
    }

    auto* msg = static_cast<message_t*>(
        rock_perceptor_memory_allocate(static_cast<uint_t>(sizeof(message_t) + payload_size)));
    if (msg == nullptr) {
        EmitLog(data_ts_ms, "[ERROR] Failed to allocate MultiTofPoints message", "ERROR");
        return;
    }
    std::memset(msg, 0, sizeof(message_t) + payload_size);

    msg->type = RockPerceptorMessageType::MultiTofPoints;
    msg->size = static_cast<uint_t>(payload_size);

    auto* multi_tof = reinterpret_cast<multi_tof_point_cloud_data_t*>(msg->data);
    multi_tof->exp_timestamp = ts_sec;

    uint8_t* cursor = msg->data + sizeof(multi_tof_point_cloud_data_t);
    for (std::size_t idx = 0; idx < TofNum; ++idx) {
        if (point_counts[idx] == 0) {
            continue;
        }
        const auto& src_sub = *clouds[idx];
        auto* dst_cloud = reinterpret_cast<tof_point_cloud_data_t*>(cursor);
        multi_tof->data[idx] = dst_cloud;

        dst_cloud->time_stamp = (src_sub.frame_timestamp_ms > 0) ? src_sub.frame_timestamp_ms
                                                                 : frame_ts_ms;
        dst_cloud->tof_id = static_cast<uint8_t>(idx);
        dst_cloud->type = src_sub.exposure;
        dst_cloud->exp_time = static_cast<uint16_t>(
            std::min<uint32_t>(src_sub.expose_time, std::numeric_limits<uint16_t>::max()));
        dst_cloud->point_num = static_cast<uint16_t>(point_counts[idx]);

        for (std::size_t pi = 0; pi < point_counts[idx]; ++pi) {
            const auto& spt = src_sub.points[pi];
            auto& dpt = dst_cloud->points[pi];
            dpt.x = spt.x;
            dpt.y = spt.y;
            dpt.z = spt.z;
            dpt.amplitude = spt.amplitude;
            const float conf = std::isfinite(spt.confidence) ? spt.confidence : 0.0f;
            dpt.confidence = static_cast<uint16_t>(std::clamp(
                conf, 0.0f, static_cast<float>(std::numeric_limits<uint16_t>::max())));
            dpt.row = spt.row;
            dpt.col = spt.col;
            dpt.flag = spt.flag;
        }

        cursor += sizeof(tof_point_cloud_data_t) + point_counts[idx] * sizeof(point_tof_raw_t);
    }

    rock_perceptor_controller_dispatch(msg);
}

timestamp_t TofDynamicObstacleSim::ChronoTrampoline() {
    auto* self = active_instance_.load(std::memory_order_acquire);
    if (self && self->VirtualClock()) {
        return self->VirtualClock()->NowSec();
    }
    return 0.0;
}

int TofDynamicObstacleSim::LoggerTrampoline(int module,
                                            int level,
                                            int line,
                                            const char* function,
                                            const char* format,
                                            ...) {
    char msg_buf[1024]{};
    va_list args;
    va_start(args, format);
    const int ret = std::vsnprintf(msg_buf, sizeof(msg_buf), format, args);
    va_end(args);

    auto* self = active_instance_.load(std::memory_order_acquire);
    if (self != nullptr) {
        const char* tag = MapPerceptorLevelTag(level);
        const int64_t ts_ms = self->VirtualClock() ? self->VirtualClock()->NowMs() : 0;
        std::ostringstream oss;
        oss << "[" << tag << "][Perceptor][" << module << "] "
            << (function ? function : "") << ":" << line << " " << msg_buf;
        self->EmitLog(ts_ms, oss.str(), tag);
    }
    return ret;
}

void TofDynamicObstacleSim::PerceptorCallbackTrampoline(const message_t* message) {
    auto* self = active_instance_.load(std::memory_order_acquire);
    if (self != nullptr) {
        self->HandlePerceptorMessage(message);
    }
}

void TofDynamicObstacleSim::EmitOutput(robot_replay::algo::AlgoMessage msg) {
    OutputCallback cb;
    std::string prefix;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cb = on_output_;
        prefix = output_prefix_;
    }
    if (!cb) {
        return;
    }
    if (!msg.topic.empty() && msg.topic.front() != '/') {
        msg.topic = prefix + "/" + msg.topic;
    } else if (msg.topic.empty()) {
        msg.topic = prefix;
    } else if (msg.topic.rfind(prefix, 0) != 0) {
        msg.topic = prefix + msg.topic;
    }
    cb(std::move(msg));
}

void TofDynamicObstacleSim::HandlePerceptorMessage(const message_t* message) {
    if (message == nullptr) {
        return;
    }

    switch (message->type) {
        case RockPerceptorMessageType::DynamicObstacleTofMergedFrameDebug3D: {
            using payload_t = dynamic_obstacle_tof_merged_frame_debug_3d_t;
            if (message->size < offsetof(payload_t, points)) {
                return;
            }
            const auto& frame = *reinterpret_cast<const payload_t*>(message->data);
            if (!PayloadContains(*message, offsetof(payload_t, points), frame.point_num,
                                 sizeof(point_3d_raw_t))) {
                return;
            }
            PublishSyncedFrame(frame);
            break;
        }
        case RockPerceptorMessageType::DynamicObstacleTofFilteredCloudDebug3D: {
            using payload_t = dynamic_obstacle_tof_filtered_cloud_debug_3d_t;
            if (message->size < offsetof(payload_t, points)) {
                return;
            }
            const auto& cloud = *reinterpret_cast<const payload_t*>(message->data);
            if (!PayloadContains(*message, offsetof(payload_t, points), cloud.point_num,
                                 sizeof(point_3d_raw_t))) {
                return;
            }
            PublishFilteredCloud(cloud);
            break;
        }
        case RockPerceptorMessageType::DynamicObstacleTofPointCountsDebug3D: {
            using payload_t = dynamic_obstacle_tof_point_counts_debug_3d_t;
            if (message->size < offsetof(payload_t, grids)) {
                return;
            }
            const auto& counts = *reinterpret_cast<const payload_t*>(message->data);
            if (!PayloadContains(*message, offsetof(payload_t, grids), counts.grid_num,
                                 sizeof(dynamic_obstacle_tof_grid_point_count_3d_t))) {
                return;
            }
            PublishOccupancyMap(counts);
            break;
        }
        case RockPerceptorMessageType::DynamicObstacleTofOrientedBoxDebug3D: {
            using payload_t = dynamic_obstacle_tof_oriented_box_debug_3d_t;
            if (message->size < offsetof(payload_t, objects)) {
                return;
            }
            const auto& result = *reinterpret_cast<const payload_t*>(message->data);
            if (!PayloadContains(*message, offsetof(payload_t, objects), result.object_num,
                                 sizeof(dynamic_obstacle_tof_oriented_box_object_debug_3d_t)) ||
                !std::isfinite(result.timestamp)) {
                return;
            }
            PublishOrientedBoxes(result);
            break;
        }
        case RockPerceptorMessageType::DynamicObstacleTofTrackerDebug3D: {
            if (message->size < sizeof(dynamic_obstacle_tof_tracker_debug_result_3d_t)) {
                return;
            }
            const auto& result =
                *reinterpret_cast<const dynamic_obstacle_tof_tracker_debug_result_3d_t*>(
                    message->data);
            PublishTrackerTrajectories(result);
            break;
        }
        case RockPerceptorMessageType::DynamicObstacleTofEnvironmentRectanglesDebug3D: {
            using payload_t = dynamic_obstacle_tof_environment_rectangles_debug_3d_t;
            if (message->size < offsetof(payload_t, rectangles)) {
                return;
            }
            const auto& result = *reinterpret_cast<const payload_t*>(message->data);
            if (!PayloadContains(*message, offsetof(payload_t, rectangles), result.rectangle_num,
                                 sizeof(dynamic_obstacle_tof_environment_rectangle_3d_t)) ||
                !std::isfinite(result.timestamp)) {
                return;
            }
            PublishStairRectangles(result);
            break;
        }
        case RockPerceptorMessageType::DynamicObstacleTofStairGeometryDebug3D: {
            using payload_t = dynamic_obstacle_tof_stair_geometry_debug_3d_t;
            if (message->size < offsetof(payload_t, shapes)) {
                return;
            }
            const auto& result = *reinterpret_cast<const payload_t*>(message->data);
            if (!PayloadContains(*message, offsetof(payload_t, shapes), result.shape_num,
                                 sizeof(dynamic_obstacle_tof_stair_shape_debug_3d_t)) ||
                !std::isfinite(result.timestamp)) {
                return;
            }
            PublishStairGeometry(result);
            break;
        }
        default:
            break;
    }
}

void TofDynamicObstacleSim::PublishSyncedFrame(
    const dynamic_obstacle_tof_merged_frame_debug_3d_t& frame) {
    const int64_t ts_ms = SecToMs(frame.timestamp);

    robot_replay::algo::Pose3D pose;
    pose.x = frame.pose.point.x.metre;
    pose.y = frame.pose.point.y.metre;
    pose.z = frame.pose.point.z.metre;
    pose.qx = frame.pose.quaternion.qx;
    pose.qy = frame.pose.quaternion.qy;
    pose.qz = frame.pose.quaternion.qz;
    pose.qw = frame.pose.quaternion.qw;

    robot_replay::algo::AlgoMessage pose_msg;
    pose_msg.topic = "/pose";
    pose_msg.data_type = robot_replay::algo::DataType::Pose3D;
    pose_msg.data_ts_ms = ts_ms;
    pose_msg.arrival_ts_ms = ts_ms;
    pose_msg.frame_id = "map";
    pose_msg.payload = pose;
    EmitOutput(std::move(pose_msg));

    robot_replay::algo::PointCloud3D cloud;
    cloud.points.reserve(frame.point_num);
    for (uint_t i = 0; i < frame.point_num; ++i) {
        const auto& pt = frame.points[i];
        cloud.points.push_back(robot_replay::algo::Point3f{
            static_cast<float>(pt.x.metre),
            static_cast<float>(pt.y.metre),
            static_cast<float>(pt.z.metre),
            1.0f
        });
    }

    robot_replay::algo::AlgoMessage cloud_msg;
    cloud_msg.topic = "/synced_tof_point_cloud";
    cloud_msg.data_type = robot_replay::algo::DataType::PointCloud3D;
    cloud_msg.data_ts_ms = ts_ms;
    cloud_msg.arrival_ts_ms = ts_ms;
    cloud_msg.frame_id = "base_link";
    cloud_msg.payload = std::move(cloud);
    EmitOutput(std::move(cloud_msg));
}

void TofDynamicObstacleSim::PublishFilteredCloud(
    const dynamic_obstacle_tof_filtered_cloud_debug_3d_t& cloud) {
    const int64_t ts_ms = SecToMs(cloud.timestamp);
    robot_replay::algo::PointCloud3D out_cloud;
    out_cloud.points.reserve(cloud.point_num);
    for (uint_t i = 0; i < cloud.point_num; ++i) {
        const auto& pt = cloud.points[i];
        out_cloud.points.push_back(robot_replay::algo::Point3f{
            static_cast<float>(pt.x.metre),
            static_cast<float>(pt.y.metre),
            static_cast<float>(pt.z.metre),
            1.0f
        });
    }

    robot_replay::algo::AlgoMessage msg;
    msg.topic = "/filtered_tof_point_cloud";
    msg.data_type = robot_replay::algo::DataType::PointCloud3D;
    msg.data_ts_ms = ts_ms;
    msg.arrival_ts_ms = ts_ms;
    msg.frame_id = "map";
    msg.payload = std::move(out_cloud);
    EmitOutput(std::move(msg));
}

void TofDynamicObstacleSim::PublishOccupancyMap(
    const dynamic_obstacle_tof_point_counts_debug_3d_t& point_counts) {
    if (!std::isfinite(point_counts.resolution) || point_counts.resolution <= 0.0f) {
        return;
    }
    const int64_t ts_ms = SecToMs(point_counts.timestamp);
    const float res = static_cast<float>(point_counts.resolution);

    robot_replay::algo::OccupancyMap3D occ;
    occ.voxel_size_x = res;
    occ.voxel_size_y = res;
    occ.voxel_size_z = res;
    occ.voxels.reserve(point_counts.grid_num);

    for (uint_t i = 0; i < point_counts.grid_num; ++i) {
        const auto& g = point_counts.grids[i];
        robot_replay::algo::Voxel3D voxel;
        voxel.x = (static_cast<float>(g.grid.x.grid) + 0.5f) * res;
        voxel.y = (static_cast<float>(g.grid.y.grid) + 0.5f) * res;
        voxel.z = (static_cast<float>(g.grid.z.grid) + 0.5f) * res;
        voxel.value = static_cast<float>(g.point_num);
        occ.voxels.push_back(voxel);
    }

    robot_replay::algo::AlgoMessage msg;
    msg.topic = "/occupancy_map_3d_point_counts";
    msg.data_type = robot_replay::algo::DataType::OccupancyMap3D;
    msg.data_ts_ms = ts_ms;
    msg.arrival_ts_ms = ts_ms;
    msg.frame_id = "map";
    msg.payload = std::move(occ);
    EmitOutput(std::move(msg));
}

void TofDynamicObstacleSim::PublishOrientedBoxes(
    const dynamic_obstacle_tof_oriented_box_debug_3d_t& result) {
    const int64_t ts_ms = SecToMs(result.timestamp);
    robot_replay::algo::MarkerArray arr;
    arr.markers.reserve(result.object_num);

    for (uint_t i = 0; i < result.object_num; ++i) {
        const auto& obj = result.objects[i];
        double qx = 0.0, qy = 0.0, qz = 0.0, qw = 1.0;
        if (!RotationAxesToQuaternion(obj.axes, qx, qy, qz, qw)) {
            continue;
        }

        robot_replay::algo::MarkerCube3D cube;
        cube.x = obj.center.x.metre;
        cube.y = obj.center.y.metre;
        cube.z = obj.center.z.metre;
        cube.size_x = std::max(0.01, static_cast<double>(obj.size.x.metre));
        cube.size_y = std::max(0.01, static_cast<double>(obj.size.y.metre));
        cube.size_z = std::max(0.01, static_cast<double>(obj.size.z.metre));
        cube.use_quaternion = true;
        cube.qx = qx;
        cube.qy = qy;
        cube.qz = qz;
        cube.qw = qw;
        cube.ns = obj.is_merged ? "Merged targets" : "Single targets";
        cube.id = obj.object_id;
        cube.color = obj.is_merged
                         ? robot_replay::algo::ColorRGBA{1.0f, 0.8f, 0.1f, 0.35f}
                         : robot_replay::algo::ColorRGBA{0.1f, 0.9f, 1.0f, 0.35f};
        cube.alpha = 0.35f;
        arr.markers.push_back(std::move(cube));
    }

    robot_replay::algo::AlgoMessage msg;
    msg.topic = "/dynamic_obstacle_tof_oriented_box_3d";
    msg.data_type = robot_replay::algo::DataType::MarkerArray;
    msg.data_ts_ms = ts_ms;
    msg.arrival_ts_ms = ts_ms;
    msg.frame_id = "map";
    msg.payload = std::move(arr);
    EmitOutput(std::move(msg));
}

void TofDynamicObstacleSim::PublishTrackerTrajectories(
    const dynamic_obstacle_tof_tracker_debug_result_3d_t& result) {
    if (result.track_num > DynamicObstacleTofMaxTrackCount) {
        return;
    }
    const int64_t ts_ms = SecToMs(result.timestamp);

    robot_replay::algo::Path path_payload;
    {
        std::lock_guard<std::mutex> lock(track_mutex_);
        for (uint_t i = 0; i < result.track_num; ++i) {
            const auto& tr = result.tracks[i];
            if (tr.state == DynamicObstacleTofTrackState3D::Removed) {
                track_histories_.erase(tr.track_id);
                continue;
            }
            auto& hist = track_histories_[tr.track_id];
            hist.push_back(robot_replay::algo::PathPoint{
                tr.center_x, tr.center_y, tr.center_z,
                tr.velocity_x, tr.velocity_y, tr.velocity_z
            });
            if (hist.size() > MAX_TRACK_HISTORY_POINTS) {
                hist.erase(hist.begin());
            }

            robot_replay::algo::SinglePath sp;
            sp.track_id = static_cast<int32_t>(tr.track_id);
            sp.label = "track_" + std::to_string(tr.track_id);
            sp.points = hist;
            path_payload.paths.push_back(std::move(sp));
        }
    }

    robot_replay::algo::AlgoMessage msg;
    msg.topic = "/dynamic_obstacle_tof_result_3d";
    msg.data_type = robot_replay::algo::DataType::Path;
    msg.data_ts_ms = ts_ms;
    msg.arrival_ts_ms = ts_ms;
    msg.frame_id = "map";
    msg.payload = std::move(path_payload);
    EmitOutput(std::move(msg));
}

void TofDynamicObstacleSim::PublishStairRectangles(
    const dynamic_obstacle_tof_environment_rectangles_debug_3d_t& result) {
    const int64_t ts_ms = SecToMs(result.timestamp);
    robot_replay::algo::MarkerArray arr;
    std::ostringstream detail_str;

    for (uint_t i = 0; i < result.rectangle_num; ++i) {
        const auto& rect = result.rectangles[i];
        const bool is_tread = (rect.surface == DynamicObstacleTofEnvironmentSurface3D::StairTread);
        if (!is_tread && rect.surface != DynamicObstacleTofEnvironmentSurface3D::StairRiser) {
            continue;
        }
        double qx = 0.0, qy = 0.0, qz = 0.0, qw = 1.0;
        if (!RotationAxesToQuaternion(rect.axes, qx, qy, qz, qw)) {
            continue;
        }

        robot_replay::algo::MarkerCube3D cube;
        cube.x = rect.center.x.metre;
        cube.y = rect.center.y.metre;
        cube.z = rect.center.z.metre;
        cube.size_x = std::max(0.005, static_cast<double>(rect.size.x.metre));
        cube.size_y = std::max(0.005, static_cast<double>(rect.size.y.metre));
        cube.size_z = std::max(0.005, static_cast<double>(rect.size.z.metre));
        cube.use_quaternion = true;
        cube.qx = qx;
        cube.qy = qy;
        cube.qz = qz;
        cube.qw = qw;
        cube.ns = is_tread ? "Stair treads" : "Stair risers";
        cube.id = static_cast<int32_t>(i);
        cube.color = is_tread
                         ? robot_replay::algo::ColorRGBA{0.1f, 0.7f, 1.0f, 0.45f}
                         : robot_replay::algo::ColorRGBA{1.0f, 0.4f, 0.1f, 0.45f};
        cube.alpha = 0.45f;
        arr.markers.push_back(std::move(cube));

        detail_str << (is_tread ? "Tread" : "Riser")
                   << " stair=" << rect.stair_id
                   << " tread=" << rect.tread_id
                   << " conf=" << rect.confidence << "\n";
    }

    robot_replay::algo::AlgoMessage marker_msg;
    marker_msg.topic = "/dynamic_obstacle_tof_stair_rectangles_3d";
    marker_msg.data_type = robot_replay::algo::DataType::MarkerArray;
    marker_msg.data_ts_ms = ts_ms;
    marker_msg.arrival_ts_ms = ts_ms;
    marker_msg.frame_id = "map";
    marker_msg.payload = std::move(arr);
    EmitOutput(std::move(marker_msg));

    robot_replay::algo::Details details;
    details.entries.emplace_back("shared_memory_initialized",
                                 std::to_string(result.shared_memory_initialized));
    details.entries.emplace_back("stair_count", std::to_string(result.stair_count));
    details.entries.emplace_back("rectangle_num", std::to_string(result.rectangle_num));
    details.entries.emplace_back("frame_id", std::to_string(result.frame_id));
    if (!detail_str.str().empty()) {
        details.entries.emplace_back("rectangles", detail_str.str());
    }

    robot_replay::algo::AlgoMessage det_msg;
    det_msg.topic = "/stair_detection";
    det_msg.data_type = robot_replay::algo::DataType::Details;
    det_msg.data_ts_ms = ts_ms;
    det_msg.arrival_ts_ms = ts_ms;
    det_msg.payload = std::move(details);
    EmitOutput(std::move(det_msg));
}

void TofDynamicObstacleSim::PublishStairGeometry(
    const dynamic_obstacle_tof_stair_geometry_debug_3d_t& result) {
    using shape_t = DynamicObstacleTofStairShape3D;
    constexpr std::array<const char*, 5> ROLE_NAMES{
        "Vertices", "Footprint", "Front edge", "Center", "Direction"};
    constexpr std::array<robot_replay::algo::ColorRGBA, 5> ROLE_COLORS{{
        {1.0f, 0.9f, 0.1f, 1.0f},
        {0.1f, 0.8f, 1.0f, 1.0f},
        {1.0f, 0.3f, 0.1f, 1.0f},
        {1.0f, 0.2f, 0.8f, 1.0f},
        {0.2f, 1.0f, 0.3f, 1.0f}
    }};

    const int64_t ts_ms = SecToMs(result.timestamp);
    robot_replay::algo::MarkerArray arr;
    std::ostringstream detail_str;

    for (uint_t i = 0; i < result.shape_num; ++i) {
        const auto& shape = result.shapes[i];
        const auto role = static_cast<size_t>(shape.role);
        if (role >= ROLE_NAMES.size() || shape.point_num == 0 ||
            shape.point_num > MaxTreadVertices) {
            continue;
        }
        const auto& color = ROLE_COLORS[role];
        const std::string ns = ROLE_NAMES[role];

        if (shape.shape == shape_t::Points) {
            for (uint_t pi = 0; pi < shape.point_num; ++pi) {
                const auto& p = shape.points[pi];
                robot_replay::algo::MarkerSphere3D sph;
                sph.x = p.x;
                sph.y = p.y;
                sph.z = p.z;
                sph.radius = 0.015;
                sph.color = color;
                sph.ns = ns;
                sph.id = static_cast<int32_t>(i * 100 + pi);
                arr.markers.push_back(std::move(sph));
            }
        } else if (shape.shape == shape_t::LineStrip && shape.point_num >= 2) {
            for (uint_t pi = 0; pi + 1 < shape.point_num; ++pi) {
                const auto& a = shape.points[pi];
                const auto& b = shape.points[pi + 1];
                robot_replay::algo::MarkerLine3D ln;
                ln.x0 = a.x;
                ln.y0 = a.y;
                ln.z0 = a.z;
                ln.x1 = b.x;
                ln.y1 = b.y;
                ln.z1 = b.z;
                ln.color = color;
                ln.ns = ns;
                ln.id = static_cast<int32_t>(i * 100 + pi);
                arr.markers.push_back(std::move(ln));
            }
        } else if (shape.shape == shape_t::Polygon && shape.point_num >= 3) {
            robot_replay::algo::MarkerPolygon3D poly;
            poly.vertices.reserve(shape.point_num);
            for (uint_t pi = 0; pi < shape.point_num; ++pi) {
                poly.vertices.push_back(robot_replay::algo::MarkerPoint3d{
                    shape.points[pi].x, shape.points[pi].y, shape.points[pi].z});
            }
            poly.color = color;
            poly.alpha = 0.6f;
            poly.ns = ns;
            poly.id = static_cast<int32_t>(i);
            arr.markers.push_back(std::move(poly));
        } else if (shape.shape == shape_t::Arrow && shape.point_num == 2) {
            robot_replay::algo::MarkerArrow3D arrow;
            arrow.x0 = shape.points[0].x;
            arrow.y0 = shape.points[0].y;
            arrow.z0 = shape.points[0].z;
            arrow.x1 = shape.points[1].x;
            arrow.y1 = shape.points[1].y;
            arrow.z1 = shape.points[1].z;
            arrow.color = color;
            arrow.ns = ns;
            arrow.id = static_cast<int32_t>(i);
            arr.markers.push_back(std::move(arrow));
        }

        detail_str << ns << " stair=" << shape.stair_id << " tread=" << shape.tread_id
                   << " pts=" << shape.point_num << " conf=" << shape.confidence << "\n";
    }

    robot_replay::algo::AlgoMessage marker_msg;
    marker_msg.topic = "/dynamic_obstacle_tof_stair_geometry_3d";
    marker_msg.data_type = robot_replay::algo::DataType::MarkerArray;
    marker_msg.data_ts_ms = ts_ms;
    marker_msg.arrival_ts_ms = ts_ms;
    marker_msg.frame_id = "map";
    marker_msg.payload = std::move(arr);
    EmitOutput(std::move(marker_msg));

    robot_replay::algo::Details details;
    details.entries.emplace_back("shared_memory_initialized",
                                 std::to_string(result.shared_memory_initialized));
    details.entries.emplace_back("stair_count", std::to_string(result.stair_count));
    details.entries.emplace_back("shape_num", std::to_string(result.shape_num));
    details.entries.emplace_back("frame_id", std::to_string(result.frame_id));
    if (!detail_str.str().empty()) {
        details.entries.emplace_back("shapes", detail_str.str());
    }

    robot_replay::algo::AlgoMessage det_msg;
    det_msg.topic = "/stair_geometry";
    det_msg.data_type = robot_replay::algo::DataType::Details;
    det_msg.data_ts_ms = ts_ms;
    det_msg.arrival_ts_ms = ts_ms;
    det_msg.payload = std::move(details);
    EmitOutput(std::move(det_msg));
}

}  // namespace robot_replay::sims
