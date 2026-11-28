#include "core/parsers/builtin_parsers.h"

#include <sstream>

namespace robot_replay {

namespace {

// 二进制点云帧头结构（紧凑固定布局）
struct PointCloudFrameHeader {
    int64_t data_ts_ms = 0;
    uint64_t frame_id = 0;
    uint32_t point_count = 0;
    uint32_t reserved = 0;
};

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
        record.topic = topic_;
        record.data_type = DataType::PointCloud3D;
        record.data_ts_ms = header.data_ts_ms;
        record.arrival_ts_ms = header.data_ts_ms;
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

        auto payload = std::make_shared<Pose3DPayload>(
            Pose3DPayload::FromPositionYaw(x, y, z, yaw)
        );

        DataRecord record;
        record.topic = topic_;
        record.data_type = DataType::Pose3D;
        record.data_ts_ms = ts_ms;
        record.arrival_ts_ms = ts_ms;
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

namespace {

struct LogTagPatternRule {
    const char* tag;
    std::initializer_list<const char*> patterns;
};

// 对整行日志执行严格区分大小写的子串匹配；按规则顺序返回首个命中的 tag，全未命中则返回空串
std::string MatchLogTagFromLine(const std::string& full_line) {
    static const LogTagPatternRule TAG_RULES[] = {
        {"ERROR", {"ERROR", "Error", "error", "ERR", "Err", "err",
                   "FATAL", "Fatal", "fatal", "CRITICAL", "Critical", "critical"}},
        {"WARN", {"WARNING", "Warning", "warning", "WARN", "Warn", "warn"}},
        {"DISPATCH", {"DISPATCH", "Dispatch", "dispatch"}},
        {"INFO", {"INFO", "Info", "info"}},
        {"DEBUG", {"DEBUG", "Debug", "debug"}}
    };

    for (const auto& rule : TAG_RULES) {
        for (const char* pat : rule.patterns) {
            if (full_line.find(pat) != std::string::npos) {
                return rule.tag;
            }
        }
    }
    return "";
}

}  // namespace

bool RuntimeLogParser::CanParse(const std::filesystem::path& file_path) const {
    return file_path.filename() == "runtime.log";
}

bool RuntimeLogParser::Open(const std::filesystem::path& file_path) {
    Close();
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
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }

        // 唯一严格位置规则：行首至首个 '|' 之前必须为合法整数毫秒时间戳，否则视为异常行直接丢弃
        const size_t p1 = line.find('|');
        if (p1 == std::string::npos || p1 == 0) {
            continue;
        }

        int64_t ts_ms = 0;
        try {
            const std::string ts_token = line.substr(0, p1);
            size_t parsed_len = 0;
            ts_ms = std::stoll(ts_token, &parsed_len);
            if (parsed_len != ts_token.size()) {
                continue;
            }
        } catch (...) {
            continue;
        }

        auto payload = std::make_shared<TextLogPayload>();
        // 整行严格区分大小写子串匹配 tag（未命中任何规则时留空，仍保留该条有效日志）
        payload->tag = MatchLogTagFromLine(line);
        payload->content = line;

        DataRecord record;
        record.topic = topic_;
        record.data_type = DataType::TextLog;
        record.data_ts_ms = ts_ms;
        record.arrival_ts_ms = ts_ms;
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

}  // namespace robot_replay
