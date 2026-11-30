#include "core/parsers/nezha_parsers.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <sstream>
#include <string_view>

#include "core/storage/path_utf8.h"

namespace robot_replay {

namespace {

// -------------------- NAV_binId10 二进制格式常量与安全解码辅助 --------------------

constexpr uint32_t BIN10_TYPE_OLD = 0xF0DC0132U;
constexpr uint32_t BIN10_TYPE_WIDTH_BRIGHTNESS = 0xF2DC0132U;
constexpr uint32_t BIN10_TYPE_FLAG_STATUS = 0xF3DC0132U;
constexpr uint32_t BIN10_TYPE_PIXEL_XY = 0xF4DC0132U;
constexpr uint32_t BIN10_TYPE_FLAG_STATUS_PIXEL_XY = 0xF7DC0132U;
constexpr uint32_t BIN10_TYPE_TOF_WITH_STRUCTURE = 0xF8DC0132U;
constexpr uint32_t BIN10_TYPE_TOF_PERC = 0xF9DC0132U;
constexpr uint32_t BIN10_TYPE_TOF_WITH_EXPOSE = 0xFADC0132U;
constexpr uint32_t BIN10_TYPE_TOF_WITH_CLASS = 0xFCDC0132U;
constexpr uint32_t BIN10_TYPE_TOF_WITH_CLUSTER_ID = 0xFDDC0132U;
constexpr uint32_t BIN10_TYPE_TOF_LOOSE_WIRE = 0xFEDC0132U;
constexpr uint32_t BIN10_TYPE_TOF_WITH_CORRECT_Z = 0xFFDC0132U;
constexpr uint32_t BIN10_TYPE_TOF_LOOSE_WIRE_WITH_CLASSIFY = 0x00DC0132U;
constexpr uint32_t BIN10_TYPE_OPTIONAL_ITEM = 0x01DC0132U;
constexpr uint32_t BIN10_TYPE_FRAME_FLAG_PIXEL_XY = 0x02DC0132U;
constexpr uint32_t BIN10_TYPE_FRAME_FLAG_STATUS_PIXEL_XY = 0x03DC0132U;
constexpr uint32_t BIN10_TYPE_SPECIAL_PERC = 0x11DC0132U;
constexpr uint32_t BIN10_TYPE_3D_MAP = 0x22DC0132U;
constexpr uint32_t BIN10_TYPE_PERC_TOP_ITOF = 0x33DC0132U;

constexpr size_t BIN10_HEADER_TOF_WITH_EXPOSE_SIZE = 56;
constexpr size_t BIN10_POINT_TOF_COMPACT_WITH_CONFIDENCE_SIZE = 14;
constexpr size_t BIN10_HEADER_OPTIONAL_ITEM_SIZE = 16;
constexpr int32_t BIN10_MAX_POINT_COUNT = 10000000;
constexpr int64_t MULTI_TOF_COALESCE_WINDOW_MS = 500;

template <typename T>
T DecodeLittleEndian(const uint8_t* ptr) {
    T value{};
    std::memcpy(&value, ptr, sizeof(T));
    return value;
}

bool PeekUint32(std::ifstream& fs, uint32_t& out_value) {
    const auto pos = fs.tellg();
    if (pos == std::streampos(-1)) {
        return false;
    }
    std::array<uint8_t, 4> buf{};
    if (!fs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
        fs.clear();
        fs.seekg(pos);
        return false;
    }
    fs.seekg(pos);
    out_value = DecodeLittleEndian<uint32_t>(buf.data());
    return true;
}

// 跳过非 ToFWithExpose 的其他 Bin10 记录，兼容混合内容的 NAV_binId10 文件
bool SkipOtherBin10Record(std::ifstream& fs, uint32_t record_type) {
    size_t header_size = 0;
    size_t count_offset = 0;
    size_t point_stride = 0;
    bool count_is_unsigned = false;
    bool use_dynamic_point_size = false;

    switch (record_type) {
        case BIN10_TYPE_OPTIONAL_ITEM: {
            std::array<uint8_t, BIN10_HEADER_OPTIONAL_ITEM_SIZE> hdr{};
            if (!fs.read(reinterpret_cast<char*>(hdr.data()),
                         static_cast<std::streamsize>(hdr.size()))) {
                return false;
            }
            const uint32_t data_len = DecodeLittleEndian<uint32_t>(hdr.data() + 12);
            fs.seekg(static_cast<std::streamoff>(data_len), std::ios::cur);
            return fs.good();
        }
        case BIN10_TYPE_OLD:
            header_size = 48;
            count_offset = 44;
            point_stride = 12;
            break;
        case BIN10_TYPE_WIDTH_BRIGHTNESS:
            header_size = 52;
            count_offset = 48;
            point_stride = 14;
            break;
        case BIN10_TYPE_FLAG_STATUS:
            header_size = 52;
            count_offset = 48;
            point_stride = 16;
            break;
        case BIN10_TYPE_PIXEL_XY:
            header_size = 52;
            count_offset = 48;
            point_stride = 22;
            break;
        case BIN10_TYPE_FLAG_STATUS_PIXEL_XY:
            header_size = 52;
            count_offset = 48;
            point_stride = 24;
            break;
        case BIN10_TYPE_FRAME_FLAG_PIXEL_XY:
            header_size = 53;
            count_offset = 49;
            point_stride = 22;
            break;
        case BIN10_TYPE_FRAME_FLAG_STATUS_PIXEL_XY:
            header_size = 53;
            count_offset = 49;
            point_stride = 24;
            break;
        case BIN10_TYPE_TOF_WITH_STRUCTURE:
            header_size = 52;
            count_offset = 48;
            point_stride = 14;
            break;
        case BIN10_TYPE_TOF_PERC:
            header_size = 52;
            count_offset = 48;
            point_stride = 8;
            break;
        case BIN10_TYPE_TOF_WITH_CLASS:
            header_size = 80;
            count_offset = 76;
            point_stride = 6;
            break;
        case BIN10_TYPE_TOF_WITH_CLUSTER_ID:
            header_size = 80;
            count_offset = 76;
            point_stride = 8;
            break;
        case BIN10_TYPE_TOF_LOOSE_WIRE:
            header_size = 48;
            count_offset = 44;
            point_stride = 6;
            break;
        case BIN10_TYPE_TOF_WITH_CORRECT_Z:
            header_size = 80;
            count_offset = 76;
            use_dynamic_point_size = true;
            break;
        case BIN10_TYPE_TOF_LOOSE_WIRE_WITH_CLASSIFY:
            header_size = 80;
            count_offset = 76;
            point_stride = 6;
            break;
        case BIN10_TYPE_SPECIAL_PERC:
            header_size = 80;
            count_offset = 76;
            point_stride = 6;
            count_is_unsigned = true;
            break;
        case BIN10_TYPE_3D_MAP:
            header_size = 52;
            count_offset = 48;
            point_stride = 8;
            count_is_unsigned = true;
            break;
        case BIN10_TYPE_PERC_TOP_ITOF:
            header_size = 80;
            count_offset = 76;
            point_stride = 6;
            break;
        default:
            return false;
    }

    std::array<uint8_t, 80> hdr{};
    if (!fs.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(header_size))) {
        return false;
    }

    uint64_t point_count = 0;
    if (count_is_unsigned) {
        point_count = DecodeLittleEndian<uint32_t>(hdr.data() + count_offset);
    } else {
        const int32_t signed_count = DecodeLittleEndian<int32_t>(hdr.data() + count_offset);
        if (signed_count < 0) {
            return false;
        }
        point_count = static_cast<uint64_t>(signed_count);
    }

    if (use_dynamic_point_size) {
        // Bin10HeaderToFWithCorrectZ 中 sizeofPoint 位于偏移 75
        point_stride = hdr[75];
        if (point_stride == 0) {
            point_stride = 10;
        }
    }

    if (point_count > static_cast<uint64_t>(BIN10_MAX_POINT_COUNT)) {
        return false;
    }

    const uint64_t skip_bytes = point_count * static_cast<uint64_t>(point_stride);
    fs.seekg(static_cast<std::streamoff>(skip_bytes), std::ios::cur);
    return fs.good();
}

TofExposureType DecodeExposureType(uint8_t raw) {
    if (raw <= static_cast<uint8_t>(TofExposureType::Wire)) {
        return static_cast<TofExposureType>(raw);
    }
    return TofExposureType::Unknown;
}

// -------------------- PERCEPTOR_slamPose3D 辅助 --------------------

constexpr double SLAM_POSE_MS_THRESHOLD = 10000000.0;
constexpr double SLAM_POSE_LEGACY_POS_THRESHOLD = 10000.0;

std::optional<int64_t> ConvertSlamPoseTimestampToMs(double timestamp) {
    if (!std::isfinite(timestamp) || timestamp < 0.0) {
        return std::nullopt;
    }
    const double ms = (timestamp >= SLAM_POSE_MS_THRESHOLD) ? timestamp : (timestamp * 1000.0);
    if (!std::isfinite(ms) || ms > static_cast<double>(std::numeric_limits<uint32_t>::max())) {
        return std::nullopt;
    }
    return static_cast<int64_t>(std::llround(ms));
}

// Z-Y-X 欧拉角转单位四元数（与 base_tools_2 euler_to_quaternion(yaw, pitch, roll) 严格一致）
void EulerZyxToQuaternion(double yaw,
                          double pitch,
                          double roll,
                          double& out_qx,
                          double& out_qy,
                          double& out_qz,
                          double& out_qw) {
    const double cy = std::cos(yaw * 0.5);
    const double sy = std::sin(yaw * 0.5);
    const double cp = std::cos(pitch * 0.5);
    const double sp = std::sin(pitch * 0.5);
    const double cr = std::cos(roll * 0.5);
    const double sr = std::sin(roll * 0.5);

    out_qw = cr * cp * cy + sr * sp * sy;
    out_qx = sr * cp * cy - cr * sp * sy;
    out_qy = cr * sp * cy + sr * cp * sy;
    out_qz = cr * cp * sy - sr * sp * cy;
}

// -------------------- PERCEPTOR_normal 日志解析与标签分类辅助 --------------------

std::string_view TakeWhitespaceWord(std::string_view& text) {
    const size_t start = text.find_first_not_of(" \t");
    if (start == std::string_view::npos) {
        text = {};
        return {};
    }
    text.remove_prefix(start);
    const size_t end = text.find_first_of(" \t");
    const std::string_view word = (end == std::string_view::npos) ? text : text.substr(0, end);
    text.remove_prefix(word.size());
    return word;
}

bool ParseUnsignedInt64(std::string_view word, int64_t& out_value) {
    if (word.empty()) {
        return false;
    }
    uint64_t parsed = 0;
    const char* begin = word.data();
    const char* end = word.data() + word.size();
    const auto res = std::from_chars(begin, end, parsed);
    if (res.ec != std::errc{} || res.ptr != end ||
        parsed > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return false;
    }
    out_value = static_cast<int64_t>(parsed);
    return true;
}

// 解析 PERCEPTOR_normal 日志行头："<log_id>, <timestamp_ms> <process_id> <func>:<line> <body>"
bool ParsePerceptorLogHeader(std::string_view& inout_body, int64_t& out_timestamp_ms) {
    const size_t comma = inout_body.find_first_not_of("0123456789");
    if (comma == 0 || comma == std::string_view::npos || inout_body[comma] != ',') {
        return false;
    }
    inout_body.remove_prefix(comma + 1);

    const std::string_view time_word = TakeWhitespaceWord(inout_body);
    const std::string_view process_word = TakeWhitespaceWord(inout_body);
    const std::string_view location_word = TakeWhitespaceWord(inout_body);
    if (process_word.empty()) {
        return false;
    }

    const size_t colon = location_word.rfind(':');
    if (colon == 0 || colon == std::string_view::npos) {
        return false;
    }

    int64_t ts_ms = 0;
    int64_t line_no = 0;
    if (!ParseUnsignedInt64(time_word, ts_ms) ||
        !ParseUnsignedInt64(location_word.substr(colon + 1), line_no)) {
        return false;
    }

    out_timestamp_ms = ts_ms;
    return true;
}

std::string ToLowerAsciiView(std::string_view text) {
    std::string lower;
    lower.resize(text.size());
    std::transform(text.begin(), text.end(), lower.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return lower;
}

// 对齐 base_tools_2 PerceptorLogRules 分类优先级（先命中优先，忽略大小写）
std::string ClassifyPerceptorLogTag(std::string_view body) {
    const std::string lower = ToLowerAsciiView(body);

    if (lower.find("dispatching rockperceptormessagetype message") != std::string::npos) {
        return "DISPATCH";
    }
    if (lower.find("broadcasting message type") != std::string::npos) {
        return "RESPONSE";
    }
    if (lower.find("[fatal]") != std::string::npos ||
        lower.find("[critical]") != std::string::npos ||
        lower.find("[crit]") != std::string::npos) {
        return "FATAL";
    }
    if (lower.find("[err]") != std::string::npos ||
        lower.find("[error]") != std::string::npos) {
        return "ERROR";
    }
    if (lower.find("[warn]") != std::string::npos ||
        lower.find("[warning]") != std::string::npos) {
        return "WARN";
    }
    if (lower.find("[info]") != std::string::npos) {
        return "INFO";
    }
    if (lower.find("[debug]") != std::string::npos) {
        return "DEBUG";
    }
    return "";
}

}  // namespace

// -------------------- MultiTofPointsParser --------------------

bool MultiTofPointsParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file_path, ec)) {
        return false;
    }
    const std::string name = PathToUtf8(file_path.filename());
    return name.starts_with("NAV_binId10");
}

bool MultiTofPointsParser::Open(const std::filesystem::path& file_path) {
    Close();
    file_.open(file_path, std::ios::binary);
    if (!file_.is_open()) {
        return false;
    }
    eof_ = false;
    max_ts_seen_ms_ = 0;
    return true;
}

bool MultiTofPointsParser::ReadNextBinaryRecord() {
    if (!file_.is_open() || eof_) {
        return false;
    }

    uint32_t record_type = 0;
    if (!PeekUint32(file_, record_type)) {
        eof_ = true;
        return false;
    }

    if (record_type != BIN10_TYPE_TOF_WITH_EXPOSE) {
        if (!SkipOtherBin10Record(file_, record_type)) {
            eof_ = true;
            return false;
        }
        return true;
    }

    std::array<uint8_t, BIN10_HEADER_TOF_WITH_EXPOSE_SIZE> hdr{};
    if (!file_.read(reinterpret_cast<char*>(hdr.data()),
                    static_cast<std::streamsize>(hdr.size()))) {
        eof_ = true;
        return false;
    }

    const uint32_t ts_ms = DecodeLittleEndian<uint32_t>(hdr.data() + 4);
    const uint32_t flags_bits = DecodeLittleEndian<uint32_t>(hdr.data() + 44);
    const uint8_t exposure_raw = static_cast<uint8_t>(flags_bits & 0x0FU);
    const uint8_t tof_id = static_cast<uint8_t>((flags_bits >> 4) & 0x0FU);
    const uint32_t expose_time = DecodeLittleEndian<uint32_t>(hdr.data() + 48);
    const int32_t point_count = DecodeLittleEndian<int32_t>(hdr.data() + 52);

    if (point_count < 0 || point_count > BIN10_MAX_POINT_COUNT) {
        eof_ = true;
        return false;
    }

    const size_t raw_bytes =
        static_cast<size_t>(point_count) * BIN10_POINT_TOF_COMPACT_WITH_CONFIDENCE_SIZE;
    scratch_bytes_.resize(raw_bytes);
    if (raw_bytes > 0) {
        if (!file_.read(reinterpret_cast<char*>(scratch_bytes_.data()),
                        static_cast<std::streamsize>(raw_bytes))) {
            eof_ = true;
            return false;
        }
    }

    TofSubCloud sub_cloud;
    if (tof_id < MULTI_TOF_SENSOR_COUNT) {
        sub_cloud.sensor_id = static_cast<TofSensorId>(tof_id);
        sub_cloud.exposure = DecodeExposureType(exposure_raw);
        sub_cloud.expose_time = expose_time;
        sub_cloud.frame_timestamp_ms = ts_ms;
        sub_cloud.points.resize(static_cast<size_t>(point_count));

        for (size_t i = 0; i < static_cast<size_t>(point_count); ++i) {
            const uint8_t* p = scratch_bytes_.data() + i * BIN10_POINT_TOF_COMPACT_WITH_CONFIDENCE_SIZE;
            auto& dst = sub_cloud.points[i];
            dst.x = static_cast<float>(DecodeLittleEndian<int16_t>(p + 0)) / 1000.0f;
            dst.y = static_cast<float>(DecodeLittleEndian<int16_t>(p + 2)) / 1000.0f;
            dst.z = static_cast<float>(DecodeLittleEndian<int16_t>(p + 4)) / 1000.0f;
            dst.amplitude = DecodeLittleEndian<uint16_t>(p + 6);
            dst.row = p[8];
            dst.col = p[9];
            dst.confidence = DecodeLittleEndian<float>(p + 10);
            dst.flag = 0;
        }
    }

    // 处理紧随其后的可选 Flag 扩展项（与 base_tools_2 TofItemParser 保持一致）
    uint32_t next_type = 0;
    if (PeekUint32(file_, next_type) && next_type == BIN10_TYPE_OPTIONAL_ITEM) {
        const auto opt_pos = file_.tellg();
        std::array<uint8_t, BIN10_HEADER_OPTIONAL_ITEM_SIZE> opt_hdr{};
        if (file_.read(reinterpret_cast<char*>(opt_hdr.data()),
                       static_cast<std::streamsize>(opt_hdr.size()))) {
            const uint32_t opt_ts = DecodeLittleEndian<uint32_t>(opt_hdr.data() + 4);
            const uint32_t opt_len = DecodeLittleEndian<uint32_t>(opt_hdr.data() + 12);
            if (tof_id < MULTI_TOF_SENSOR_COUNT &&
                std::abs(static_cast<int64_t>(opt_ts) - static_cast<int64_t>(ts_ms)) <= 1 &&
                opt_len == static_cast<uint32_t>(point_count)) {
                scratch_bytes_.resize(opt_len);
                if (opt_len > 0 &&
                    file_.read(reinterpret_cast<char*>(scratch_bytes_.data()),
                               static_cast<std::streamsize>(opt_len))) {
                    for (size_t i = 0; i < opt_len; ++i) {
                        sub_cloud.points[i].flag = scratch_bytes_[i];
                    }
                }
            } else {
                file_.clear();
                file_.seekg(opt_pos);
            }
        } else {
            file_.clear();
            file_.seekg(opt_pos);
        }
    }

    if (tof_id < MULTI_TOF_SENSOR_COUNT) {
        const int64_t ts_key = static_cast<int64_t>(ts_ms);
        auto& frame_ptr = pending_frames_[ts_key];
        if (!frame_ptr) {
            frame_ptr = std::make_shared<MultiTofPointsPayload>();
        }
        // 与 base_tools_2 MultiTofPointsLogParser::index_frame 的 map::emplace 语义一致：同时间戳同 tof_id 保留首帧
        if (!frame_ptr->sub_clouds[tof_id].has_value()) {
            frame_ptr->sub_clouds[tof_id] = std::move(sub_cloud);
        }
        max_ts_seen_ms_ = std::max(max_ts_seen_ms_, ts_key);
    }

    return true;
}

bool MultiTofPointsParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (!file_.is_open() && pending_frames_.empty()) {
        return false;
    }

    size_t emitted = 0;
    while (emitted < max_records) {
        while (!eof_ &&
               (pending_frames_.empty() ||
                pending_frames_.begin()->first + MULTI_TOF_COALESCE_WINDOW_MS > max_ts_seen_ms_)) {
            if (!ReadNextBinaryRecord()) {
                break;
            }
        }

        if (pending_frames_.empty()) {
            break;
        }

        const auto oldest = pending_frames_.begin();
        if (!eof_ && oldest->first + MULTI_TOF_COALESCE_WINDOW_MS > max_ts_seen_ms_) {
            break;
        }

        DataRecord rec;
        rec.topic = topic_;
        rec.data_type = DataType::MultiTofPoints;
        rec.data_ts_ms = oldest->first;
        rec.arrival_ts_ms = oldest->first;
        rec.payload = std::move(oldest->second);

        pending_frames_.erase(oldest);
        out_records.push_back(std::move(rec));
        ++emitted;
    }

    return emitted > 0;
}

void MultiTofPointsParser::Close() {
    if (file_.is_open()) {
        file_.close();
    }
    eof_ = false;
    max_ts_seen_ms_ = 0;
    pending_frames_.clear();
    scratch_bytes_.clear();
}

// -------------------- SlamPose3DParser --------------------

bool SlamPose3DParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file_path, ec)) {
        return false;
    }
    const std::string name = PathToUtf8(file_path.filename());
    return name.starts_with("PERCEPTOR_slamPose3D");
}

bool SlamPose3DParser::Open(const std::filesystem::path& file_path) {
    Close();
    file_.open(file_path);
    return file_.is_open();
}

bool SlamPose3DParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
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

        double timestamp = 0.0;
        std::string data_name;
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        double qx = 0.0;
        double qy = 0.0;
        double qz = 0.0;
        double qw = 0.0;

        std::istringstream iss(line);
        if (!(iss >> timestamp >> data_name >> x >> y >> z >> qx >> qy >> qz >> qw) ||
            data_name != "slamPose3D") {
            continue;
        }

        // 兼容旧版 log_id + RPY 欧拉角格式（与 base_tools_2 SlamPose3DLogParser 对齐）
        const bool legacy_format =
            (timestamp >= SLAM_POSE_MS_THRESHOLD) &&
            (std::abs(x) >= SLAM_POSE_LEGACY_POS_THRESHOLD);
        if (legacy_format) {
            const double legacy_ts = x;
            const double px = y;
            const double py = z;
            const double pz = qx;
            const double roll = qy;
            const double pitch = qz;
            const double yaw = qw;

            timestamp = legacy_ts;
            x = px;
            y = py;
            z = pz;
            EulerZyxToQuaternion(yaw, pitch, roll, qx, qy, qz, qw);
        }

        const auto ts_ms = ConvertSlamPoseTimestampToMs(timestamp);
        if (!ts_ms.has_value()) {
            continue;
        }

        const double quat_norm = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
            !std::isfinite(quat_norm) || quat_norm < 1e-6) {
            continue;
        }

        auto payload = std::make_shared<Pose3DPayload>();
        payload->x = x;
        payload->y = y;
        payload->z = z;
        payload->qx = qx / quat_norm;
        payload->qy = qy / quat_norm;
        payload->qz = qz / quat_norm;
        payload->qw = qw / quat_norm;

        DataRecord rec;
        rec.topic = topic_;
        rec.data_type = DataType::Pose3D;
        rec.data_ts_ms = *ts_ms;
        rec.arrival_ts_ms = *ts_ms;
        rec.payload = std::move(payload);

        out_records.push_back(std::move(rec));
        ++read_count;
    }

    return read_count > 0;
}

void SlamPose3DParser::Close() {
    if (file_.is_open()) {
        file_.close();
    }
}

// -------------------- PerceptorLogParser --------------------

bool PerceptorLogParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file_path, ec)) {
        return false;
    }
    const std::string name = PathToUtf8(file_path.filename());
    return name.starts_with("PERCEPTOR_normal");
}

bool PerceptorLogParser::Open(const std::filesystem::path& file_path) {
    Close();
    file_.open(file_path);
    return file_.is_open();
}

bool PerceptorLogParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (!file_.is_open()) {
        return false;
    }

    size_t read_count = 0;
    std::string line;
    while (read_count < max_records && std::getline(file_, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }

        std::string_view body(line);
        int64_t ts_ms = 0;
        if (!ParsePerceptorLogHeader(body, ts_ms)) {
            continue;
        }

        auto payload = std::make_shared<TextLogPayload>();
        payload->tag = ClassifyPerceptorLogTag(body);
        payload->content = std::move(line);

        DataRecord rec;
        rec.topic = topic_;
        rec.data_type = DataType::TextLog;
        rec.data_ts_ms = ts_ms;
        rec.arrival_ts_ms = ts_ms;
        rec.payload = std::move(payload);

        out_records.push_back(std::move(rec));
        ++read_count;
    }

    return read_count > 0;
}

void PerceptorLogParser::Close() {
    if (file_.is_open()) {
        file_.close();
    }
}

}  // namespace robot_replay
