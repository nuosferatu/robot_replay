#include "core/parsers/builtin_parsers.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace robot_replay {

namespace {

constexpr double PI = 3.14159265358979323846;

// 二进制点云帧头结构（紧凑固定布局）
struct PointCloudFrameHeader {
    int64_t data_ts_ms = 0;
    uint64_t frame_id = 0;
    uint32_t point_count = 0;
    uint32_t reserved = 0;
};

// 轻量确定性伪随机数，保证每次生成的测试数据可复现
class DeterministicRng {
public:
    explicit DeterministicRng(uint64_t seed) : state_(seed) {}

    double NextSignedUnit() {
        state_ = state_ * 6364136223846793005ULL + 1442695040888963407ULL;
        const uint32_t bits = static_cast<uint32_t>(state_ >> 32);
        return (static_cast<double>(bits) / static_cast<double>(UINT32_MAX)) * 2.0 - 1.0;
    }

private:
    uint64_t state_ = 1;
};

// 故意在局部相邻 2~3 帧之间交换顺序，用于真实检验双层 Buffer 滑动重排能力
template <typename T>
void ApplyLocalOutOfOrder(std::vector<T>& items) {
    for (size_t i = 3; i + 2 < items.size(); i += 7) {
        std::swap(items[i], items[i + 2]);
    }
    for (size_t i = 5; i + 1 < items.size(); i += 11) {
        std::swap(items[i], items[i + 1]);
    }
}

}  // namespace

// -------------------- PointCloudBinParser --------------------

bool PointCloudBinParser::CanParse(const std::filesystem::path& file_path) const {
    return file_path.filename() == "pointcloud.bin";
}

bool PointCloudBinParser::Open(const std::filesystem::path& file_path) {
    Close();
    file_.open(file_path, std::ios::binary);
    if (!file_.is_open()) {
        return false;
    }

    uint32_t magic = 0;
    uint32_t version = 0;
    file_.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    file_.read(reinterpret_cast<char*>(&version), sizeof(version));

    if (!file_.good() || magic != POINTCLOUD_BIN_MAGIC || version != POINTCLOUD_BIN_VERSION) {
        Close();
        return false;
    }

    return true;
}

bool PointCloudBinParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (!file_.is_open()) {
        return false;
    }

    size_t read_count = 0;
    while (read_count < max_records) {
        PointCloudFrameHeader header;
        file_.read(reinterpret_cast<char*>(&header), sizeof(header));
        if (!file_.good()) {
            break;
        }

        auto payload = std::make_shared<PointCloudPayload>();
        payload->points.resize(header.point_count);

        if (header.point_count > 0) {
            file_.read(
                reinterpret_cast<char*>(payload->points.data()),
                static_cast<std::streamsize>(header.point_count * sizeof(Point3f))
            );
            if (!file_.good()) {
                break;
            }
        }

        DataRecord record;
        record.track = "input";
        record.topic = topic_;
        record.data_type = DataType::PointCloud3D;
        record.data_ts_ms = header.data_ts_ms;
        record.arrival_ts_ms = header.data_ts_ms;
        record.frame_id = header.frame_id;
        record.payload = std::move(payload);

        out_records.push_back(std::move(record));
        ++read_count;
    }

    return read_count > 0;
}

void PointCloudBinParser::Close() {
    if (file_.is_open()) {
        file_.close();
    }
}

// -------------------- PoseTextParser --------------------

bool PoseTextParser::CanParse(const std::filesystem::path& file_path) const {
    return file_path.filename() == "pose.txt";
}

bool PoseTextParser::Open(const std::filesystem::path& file_path) {
    Close();
    file_.open(file_path);
    return file_.is_open();
}

bool PoseTextParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (!file_.is_open()) {
        return false;
    }

    size_t read_count = 0;
    std::string line;
    while (read_count < max_records && std::getline(file_, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }

        std::istringstream iss(line);
        int64_t ts_ms = 0;
        uint64_t frame_id = 0;
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        double yaw = 0.0;

        if (!(iss >> ts_ms >> frame_id >> x >> y >> z >> yaw)) {
            continue;
        }

        auto payload = std::make_shared<PosePayload>();
        payload->pose_type = DataType::Pose3D;
        payload->x = x;
        payload->y = y;
        payload->z = z;
        payload->yaw_rad = yaw;

        DataRecord record;
        record.track = "input";
        record.topic = topic_;
        record.data_type = DataType::Pose3D;
        record.data_ts_ms = ts_ms;
        record.arrival_ts_ms = ts_ms;
        record.frame_id = frame_id;
        record.payload = std::move(payload);

        out_records.push_back(std::move(record));
        ++read_count;
    }

    return read_count > 0;
}

void PoseTextParser::Close() {
    if (file_.is_open()) {
        file_.close();
    }
}

// -------------------- RuntimeLogParser --------------------

bool RuntimeLogParser::CanParse(const std::filesystem::path& file_path) const {
    return file_path.filename() == "runtime.log";
}

bool RuntimeLogParser::Open(const std::filesystem::path& file_path) {
    Close();
    line_seq_ = 0;
    file_.open(file_path);
    return file_.is_open();
}

bool RuntimeLogParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (!file_.is_open()) {
        return false;
    }

    size_t read_count = 0;
    std::string line;
    while (read_count < max_records && std::getline(file_, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }

        // 格式：timestamp_ms|LEVEL|source|message
        const size_t p1 = line.find('|');
        const size_t p2 = (p1 == std::string::npos) ? std::string::npos : line.find('|', p1 + 1);
        const size_t p3 = (p2 == std::string::npos) ? std::string::npos : line.find('|', p2 + 1);
        if (p1 == std::string::npos || p2 == std::string::npos || p3 == std::string::npos) {
            continue;
        }

        int64_t ts_ms = 0;
        try {
            ts_ms = std::stoll(line.substr(0, p1));
        } catch (...) {
            continue;
        }

        auto payload = std::make_shared<TextLogPayload>();
        payload->level = line.substr(p1 + 1, p2 - p1 - 1);
        payload->source = line.substr(p2 + 1, p3 - p2 - 1);
        payload->message = line.substr(p3 + 1);

        DataRecord record;
        record.track = "input";
        record.topic = topic_;
        record.data_type = DataType::TextLog;
        record.data_ts_ms = ts_ms;
        record.arrival_ts_ms = ts_ms;
        record.frame_id = ++line_seq_;
        record.payload = std::move(payload);

        out_records.push_back(std::move(record));
        ++read_count;
    }

    return read_count > 0;
}

void RuntimeLogParser::Close() {
    if (file_.is_open()) {
        file_.close();
    }
}

std::vector<std::unique_ptr<IFileParser>> CreateBuiltinParsers() {
    std::vector<std::unique_ptr<IFileParser>> parsers;
    parsers.push_back(std::make_unique<PointCloudBinParser>());
    parsers.push_back(std::make_unique<PoseTextParser>());
    parsers.push_back(std::make_unique<RuntimeLogParser>());
    return parsers;
}

// -------------------- 模拟测试数据生成器 --------------------

bool GenerateSampleLogDirectory(const std::filesystem::path& target_dir,
                                int frame_count,
                                int64_t start_ts_ms) {
    std::error_code ec;
    std::filesystem::create_directories(target_dir, ec);
    if (ec) {
        return false;
    }

    DeterministicRng rng(20261128ULL);

    struct RawCloudFrame {
        PointCloudFrameHeader header;
        std::vector<Point3f> points;
    };

    struct RawPoseRow {
        int64_t ts_ms = 0;
        uint64_t frame_id = 0;
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        double yaw = 0.0;
    };

    struct RawLogRow {
        int64_t ts_ms = 0;
        std::string level;
        std::string source;
        std::string message;
    };

    std::vector<RawCloudFrame> clouds;
    std::vector<RawPoseRow> poses;
    std::vector<RawLogRow> logs;

    // 1. 生成机器人前方小扇形地面点云（10Hz，每帧带微小扰动便于 base_link 观察差异）
    constexpr int64_t CLOUD_PERIOD_MS = 100;
    constexpr int RING_COUNT = 10;
    constexpr int SECTOR_RAYS = 22;

    for (int i = 0; i < frame_count; ++i) {
        const int64_t ts_ms = start_ts_ms + static_cast<int64_t>(i) * CLOUD_PERIOD_MS;

        RawCloudFrame frame;
        frame.header.data_ts_ms = ts_ms;
        frame.header.frame_id = static_cast<uint64_t>(i + 1);
        frame.points.reserve(static_cast<size_t>(RING_COUNT * SECTOR_RAYS));

        // 每帧整体微小抖动 + 逐点高频扰动，定格 base_link 时肉眼可辨每一帧变化
        const float frame_jitter_x = static_cast<float>(rng.NextSignedUnit() * 0.04);
        const float frame_jitter_y = static_cast<float>(rng.NextSignedUnit() * 0.04);

        for (int r_idx = 0; r_idx < RING_COUNT; ++r_idx) {
            const float radius = 1.2f + static_cast<float>(r_idx) * 0.55f;
            for (int a_idx = 0; a_idx < SECTOR_RAYS; ++a_idx) {
                const float ratio = static_cast<float>(a_idx) / static_cast<float>(SECTOR_RAYS - 1);
                const float angle = static_cast<float>((-55.0 + ratio * 110.0) * PI / 180.0);

                const float noise_r = static_cast<float>(rng.NextSignedUnit() * 0.035);
                const float noise_z = static_cast<float>(rng.NextSignedUnit() * 0.025);

                Point3f pt;
                pt.x = (radius + noise_r) * std::cos(angle) + frame_jitter_x;
                pt.y = (radius + noise_r) * std::sin(angle) + frame_jitter_y;
                pt.z = 0.04f + noise_z + 0.015f * std::sin(static_cast<float>(i) * 0.3f + radius);
                pt.intensity = 0.5f + 0.5f * ratio;
                frame.points.push_back(pt);
            }
        }

        frame.header.point_count = static_cast<uint32_t>(frame.points.size());
        clouds.push_back(std::move(frame));

        // 对应点云到达时的消息分发日志
        logs.push_back({
            ts_ms,
            "DISPATCH",
            "lidar_driver.cc:142",
            "dispatch /lidar/front_ground frame=" + std::to_string(i + 1) +
                " points=" + std::to_string(RING_COUNT * SECTOR_RAYS)
        });
    }

    // 2. 生成平滑 S 形轨迹 Pose（20Hz，每 50ms 一帧，覆盖完整回放时段）
    constexpr int64_t POSE_PERIOD_MS = 50;
    const int pose_count = frame_count * 2;
    for (int i = 0; i < pose_count; ++i) {
        const int64_t ts_ms = start_ts_ms + static_cast<int64_t>(i) * POSE_PERIOD_MS;
        const double t_sec = static_cast<double>(i) * 0.05;

        const double x = t_sec * 0.75;
        const double y = 2.6 * std::sin(t_sec * 0.45);
        const double dx = 0.75;
        const double dy = 2.6 * 0.45 * std::cos(t_sec * 0.45);
        const double yaw = std::atan2(dy, dx);

        poses.push_back({ts_ms, static_cast<uint64_t>(i + 1), x, y, 0.0, yaw});

        // 对应位姿到达时的消息分发日志（在偶数索引处与点云同毫秒，验证同毫秒多数据）
        std::ostringstream msg;
        msg << std::fixed << std::setprecision(2)
            << "dispatch /localization/pose frame=" << (i + 1)
            << " x=" << x << " y=" << y << " yaw=" << yaw;
        logs.push_back({ts_ms, "DISPATCH", "localization_node.cc:88", msg.str()});

        // 夹杂模拟的 DEBUG / INFO / WARN / ERROR 日志（含同毫秒多条日志）
        if (i % 5 == 0) {
            logs.push_back({
                ts_ms,
                "DEBUG",
                "planner_core.cc:214",
                "debug horizon check ok, active_waypoints=12"
            });
        }
        if (i % 10 == 0) {
            logs.push_back({
                ts_ms,
                "INFO",
                "state_machine.cc:64",
                "broadcast robot_state=CRUISING speed=0.75m/s"
            });
        }
        if (i % 23 == 7) {
            logs.push_back({
                ts_ms + 10,
                "WARN",
                "imu_sync.cc:119",
                "jitter exceeded threshold (14ms), using nearest pose"
            });
        }
        if (i % 37 == 19) {
            logs.push_back({
                ts_ms + 15,
                "ERROR",
                "obstacle_tracker.cc:308",
                "tracking timeout on cluster_id=4, fallback triggered"
            });
        }
    }

    // 3. 故意在相邻 2~3 帧内注入轻微乱序，测试双 Buffer 重排纠序能力
    ApplyLocalOutOfOrder(clouds);
    ApplyLocalOutOfOrder(poses);
    ApplyLocalOutOfOrder(logs);

    // 4. 写出二进制点云文件 pointcloud.bin
    {
        std::ofstream out(target_dir / "pointcloud.bin", std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        out.write(reinterpret_cast<const char*>(&POINTCLOUD_BIN_MAGIC), sizeof(POINTCLOUD_BIN_MAGIC));
        out.write(
            reinterpret_cast<const char*>(&POINTCLOUD_BIN_VERSION),
            sizeof(POINTCLOUD_BIN_VERSION)
        );

        for (const auto& frame : clouds) {
            out.write(reinterpret_cast<const char*>(&frame.header), sizeof(frame.header));
            if (!frame.points.empty()) {
                out.write(
                    reinterpret_cast<const char*>(frame.points.data()),
                    static_cast<std::streamsize>(frame.points.size() * sizeof(Point3f))
                );
            }
        }
    }

    // 5. 写出文本位姿文件 pose.txt
    {
        std::ofstream out(target_dir / "pose.txt", std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        out << "# timestamp_ms frame_id x y z yaw_rad\n";
        out << std::fixed << std::setprecision(5);
        for (const auto& p : poses) {
            out << p.ts_ms << ' ' << p.frame_id << ' '
                << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.yaw << '\n';
        }
    }

    // 6. 写出文本日志文件 runtime.log
    {
        std::ofstream out(target_dir / "runtime.log", std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        out << "# timestamp_ms|LEVEL|source|message\n";
        for (const auto& l : logs) {
            out << l.ts_ms << '|' << l.level << '|' << l.source << '|' << l.message << '\n';
        }
    }

    return true;
}

}  // namespace robot_replay
