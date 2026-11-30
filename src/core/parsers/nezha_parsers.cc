#include "core/parsers/nezha_parsers.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <numeric>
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

// -------------------- StereoPointsParser (NAV_binId19) --------------------

namespace {

constexpr size_t BIN10_HEADER_CORRECT_Z_SIZE = 80;
constexpr size_t BIN10_CORRECT_Z_STRIDE_NO_CLUSTER = 8;
constexpr size_t BIN10_CORRECT_Z_STRIDE_WITH_CLUSTER = 12;
constexpr uint16_t STEREO_CLUSTER_ITEM_TYPE = 2;
constexpr uint16_t STEREO_DISPARITY_ITEM_TYPE = 3;
constexpr size_t BIN10_HEADER_CLUSTER_SIZE = 4;
constexpr size_t BIN10_CLUSTER_ENTRY_SIZE = 76;
constexpr size_t BIN10_HEADER_DISPARITY_SIZE = 12;

bool ParseStereoClusterOptional(const std::vector<uint8_t>& raw,
                                uint16_t item_version,
                                StereoPointsPayload& payload) {
    if (raw.size() < BIN10_HEADER_CLUSTER_SIZE) {
        return false;
    }
    const uint8_t cluster_count = raw[0];
    const uint8_t detection_cluster_count = raw[1];
    const uint8_t led_state = raw[2];
    const uint8_t version = raw[3];
    if (version != 0 || led_state > 1 || detection_cluster_count > cluster_count ||
        raw.size() != BIN10_HEADER_CLUSTER_SIZE +
                          static_cast<size_t>(cluster_count) * BIN10_CLUSTER_ENTRY_SIZE) {
        return false;
    }

    StereoClusterInfo info;
    info.item_version = item_version;
    info.detection_cluster_count = detection_cluster_count;
    info.led_on = (led_state != 0);
    info.version = version;
    info.clusters.reserve(cluster_count);

    for (size_t i = 0; i < cluster_count; ++i) {
        const uint8_t* p = raw.data() + BIN10_HEADER_CLUSTER_SIZE + i * BIN10_CLUSTER_ENTRY_SIZE;
        StereoCluster c;
        c.classify = p[0];
        c.object_class = p[1];
        c.room_class = p[2];
        const uint8_t corners_valid = p[3];
        c.begin_index = DecodeLittleEndian<uint16_t>(p + 4);
        c.point_count = DecodeLittleEndian<uint16_t>(p + 6);
        if (c.classify >= STEREO_CLASSIFY_COUNT || corners_valid > 1 ||
            static_cast<size_t>(c.begin_index) + c.point_count > payload.points.size()) {
            return false;
        }
        c.corners_valid = (corners_valid != 0);
        for (size_t k = 0; k < 4; ++k) {
            c.detection_box[k] = DecodeLittleEndian<int16_t>(p + 8 + k * 2);
        }
        c.confidence = DecodeLittleEndian<float>(p + 16);
        for (size_t k = 0; k < 4; ++k) {
            c.pixel_range[k] = DecodeLittleEndian<int16_t>(p + 20 + k * 2);
        }
        for (size_t k = 0; k < 4; ++k) {
            const uint8_t* cp = p + 28 + k * 12;
            c.corners[k].x = DecodeLittleEndian<float>(cp + 0);
            c.corners[k].y = DecodeLittleEndian<float>(cp + 4);
            c.corners[k].z = DecodeLittleEndian<float>(cp + 8);
            c.corners[k].intensity = 1.0f;
        }
        info.clusters.push_back(c);
    }

    // 与 base_tools_2 parse_tof_clusters 保持一致：按 cluster 范围更新点分类
    for (const auto& c : info.clusters) {
        for (size_t idx = c.begin_index;
             idx < static_cast<size_t>(c.begin_index) + c.point_count; ++idx) {
            payload.points[idx].classify = c.classify;
        }
    }
    payload.cluster_info = std::move(info);
    return true;
}

bool ParseStereoDisparityOptional(const std::vector<uint8_t>& raw,
                                  uint16_t item_version,
                                  const std::string& source_path,
                                  uint64_t disparity_data_offset,
                                  StereoPointsPayload& payload) {
    if (raw.size() < BIN10_HEADER_DISPARITY_SIZE) {
        return false;
    }
    const int16_t width = DecodeLittleEndian<int16_t>(raw.data() + 0);
    const int16_t height = DecodeLittleEndian<int16_t>(raw.data() + 2);
    const int16_t h_off = DecodeLittleEndian<int16_t>(raw.data() + 4);
    const int16_t v_off = DecodeLittleEndian<int16_t>(raw.data() + 6);
    const int32_t data_size = DecodeLittleEndian<int32_t>(raw.data() + 8);
    if (width <= 0 || height <= 0 || data_size < 0 ||
        static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * sizeof(float) !=
            static_cast<uint64_t>(data_size) ||
        raw.size() - BIN10_HEADER_DISPARITY_SIZE != static_cast<size_t>(data_size)) {
        return false;
    }

    StereoDisparityMeta meta;
    meta.item_version = item_version;
    meta.width = width;
    meta.height = height;
    meta.horizontal_offset = h_off;
    meta.vertical_offset = v_off;
    meta.source_path = source_path;
    meta.source_offset = disparity_data_offset;
    payload.disparity_info = std::move(meta);
    return true;
}

}  // namespace

bool StereoPointsParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file_path, ec)) {
        return false;
    }
    const std::string name = PathToUtf8(file_path.filename());
    return name.starts_with("NAV_binId19");
}

bool StereoPointsParser::Open(const std::filesystem::path& file_path) {
    Close();
    file_.open(file_path, std::ios::binary | std::ios::ate);
    if (!file_.is_open()) {
        return false;
    }
    file_size_ = static_cast<std::streamoff>(file_.tellg());
    pos_ = 0;
    file_.seekg(0, std::ios::beg);

    std::error_code ec;
    const auto abs_path = std::filesystem::absolute(file_path, ec);
    source_path_ = PathToUtf8(ec ? file_path : abs_path);
    return true;
}

bool StereoPointsParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (!file_.is_open() || pos_ >= file_size_) {
        return false;
    }

    size_t read_count = 0;
    while (read_count < max_records && file_size_ - pos_ >= static_cast<std::streamoff>(sizeof(uint32_t))) {
        file_.clear();
        file_.seekg(pos_, std::ios::beg);

        std::array<uint8_t, 4> magic_buf{};
        if (!file_.read(reinterpret_cast<char*>(magic_buf.data()), 4)) {
            pos_ = file_size_;
            break;
        }
        const uint32_t magic = DecodeLittleEndian<uint32_t>(magic_buf.data());

        if (magic == BIN10_TYPE_TOF_WITH_CORRECT_Z &&
            file_size_ - pos_ >= static_cast<std::streamoff>(BIN10_HEADER_CORRECT_Z_SIZE)) {
            file_.seekg(pos_, std::ios::beg);
            std::array<uint8_t, BIN10_HEADER_CORRECT_Z_SIZE> hdr{};
            if (!file_.read(reinterpret_cast<char*>(hdr.data()),
                            static_cast<std::streamsize>(hdr.size()))) {
                pos_ = file_size_;
                break;
            }

            const uint32_t ts_ms = DecodeLittleEndian<uint32_t>(hdr.data() + 4);
            const int32_t robot_x = DecodeLittleEndian<int32_t>(hdr.data() + 8);
            const int32_t robot_y = DecodeLittleEndian<int32_t>(hdr.data() + 12);
            const double robot_theta = DecodeLittleEndian<double>(hdr.data() + 16);
            const int32_t odo_x = DecodeLittleEndian<int32_t>(hdr.data() + 24);
            const int32_t odo_y = DecodeLittleEndian<int32_t>(hdr.data() + 28);
            const double odo_theta = DecodeLittleEndian<double>(hdr.data() + 32);
            const float yaw_speed = DecodeLittleEndian<float>(hdr.data() + 40);

            std::array<uint16_t, STEREO_CLASSIFY_COUNT> counts{};
            for (size_t i = 0; i < 8; ++i) {
                counts[i] = DecodeLittleEndian<uint16_t>(hdr.data() + 44 + i * 2);
            }
            const uint8_t sub_ver = hdr[74];
            const uint8_t point_stride = hdr[75];
            const int32_t point_count = DecodeLittleEndian<int32_t>(hdr.data() + 76);

            bool valid_header =
                (sub_ver == 5 || sub_ver == 6) &&
                (point_stride == BIN10_CORRECT_Z_STRIDE_NO_CLUSTER ||
                 point_stride == BIN10_CORRECT_Z_STRIDE_WITH_CLUSTER) &&
                point_count >= 0;
            if (valid_header) {
                const size_t extra = (sub_ver == 5) ? 2 : 3;
                for (size_t i = 0; i < extra; ++i) {
                    counts[8 + i] = DecodeLittleEndian<uint16_t>(hdr.data() + 60 + i * 2);
                }
                const uint32_t sum_counts =
                    std::accumulate(counts.begin(), counts.end(), uint32_t{0});
                const std::streamoff payload_bytes =
                    static_cast<std::streamoff>(point_count) * point_stride;
                valid_header =
                    (sum_counts == static_cast<uint32_t>(point_count)) &&
                    (payload_bytes <=
                     file_size_ - pos_ - static_cast<std::streamoff>(BIN10_HEADER_CORRECT_Z_SIZE));
            }

            if (!valid_header) {
                pos_ += 1;
                continue;
            }

            const size_t raw_bytes = static_cast<size_t>(point_count) * point_stride;
            scratch_bytes_.resize(raw_bytes);
            if (raw_bytes > 0 &&
                !file_.read(reinterpret_cast<char*>(scratch_bytes_.data()),
                            static_cast<std::streamsize>(raw_bytes))) {
                pos_ = file_size_;
                break;
            }

            auto payload = std::make_shared<StereoPointsPayload>();
            payload->slam_pose_x = static_cast<double>(robot_x) / 1000.0;
            payload->slam_pose_y = static_cast<double>(robot_y) / 1000.0;
            payload->slam_pose_yaw_rad = robot_theta;
            payload->odom_pose_x = static_cast<double>(odo_x) / 1000.0;
            payload->odom_pose_y = static_cast<double>(odo_y) / 1000.0;
            payload->odom_pose_yaw_rad = odo_theta;
            payload->yaw_speed = yaw_speed;
            payload->sub_version = sub_ver;
            payload->point_size = point_stride;
            payload->classify_counts = counts;
            payload->points.resize(static_cast<size_t>(point_count));

            size_t classify = 0;
            uint32_t class_end = counts[0];
            for (size_t idx = 0; idx < static_cast<size_t>(point_count); ++idx) {
                while (idx >= class_end && classify + 1 < counts.size()) {
                    class_end += counts[++classify];
                }
                const uint8_t* p = scratch_bytes_.data() + idx * point_stride;
                auto& dst = payload->points[idx];
                dst.x = static_cast<float>(DecodeLittleEndian<int16_t>(p + 0)) / 1000.0f;
                dst.y = static_cast<float>(DecodeLittleEndian<int16_t>(p + 2)) / 1000.0f;
                dst.z = static_cast<float>(DecodeLittleEndian<int16_t>(p + 4)) / 1000.0f;
                dst.correct_z = static_cast<float>(DecodeLittleEndian<int16_t>(p + 6)) / 1000.0f;
                dst.classify = static_cast<uint8_t>(classify);
                dst.cluster_id =
                    (point_stride >= BIN10_CORRECT_Z_STRIDE_WITH_CLUSTER)
                        ? static_cast<int32_t>(DecodeLittleEndian<uint16_t>(p + 8))
                        : -1;
            }

            pos_ += static_cast<std::streamoff>(BIN10_HEADER_CORRECT_Z_SIZE) +
                    static_cast<std::streamoff>(raw_bytes);

            // 挂载紧随其后的同时间戳 OptionalItem（Cluster / Disparity），跳过其余辅助类型
            while (file_size_ - pos_ >= static_cast<std::streamoff>(BIN10_HEADER_OPTIONAL_ITEM_SIZE)) {
                file_.clear();
                file_.seekg(pos_, std::ios::beg);
                std::array<uint8_t, BIN10_HEADER_OPTIONAL_ITEM_SIZE> opt_hdr{};
                if (!file_.read(reinterpret_cast<char*>(opt_hdr.data()),
                                static_cast<std::streamsize>(opt_hdr.size()))) {
                    break;
                }
                const uint32_t opt_magic = DecodeLittleEndian<uint32_t>(opt_hdr.data() + 0);
                if (opt_magic != BIN10_TYPE_OPTIONAL_ITEM) {
                    break;
                }
                const uint32_t opt_ts = DecodeLittleEndian<uint32_t>(opt_hdr.data() + 4);
                const uint16_t item_type = DecodeLittleEndian<uint16_t>(opt_hdr.data() + 8);
                const uint16_t item_ver = DecodeLittleEndian<uint16_t>(opt_hdr.data() + 10);
                const uint32_t data_len = DecodeLittleEndian<uint32_t>(opt_hdr.data() + 12);
                const std::streamoff total_opt =
                    static_cast<std::streamoff>(BIN10_HEADER_OPTIONAL_ITEM_SIZE) +
                    static_cast<std::streamoff>(data_len);
                if (total_opt > file_size_ - pos_) {
                    break;
                }
                if (std::abs(static_cast<int64_t>(opt_ts) - static_cast<int64_t>(ts_ms)) > 1) {
                    break;
                }

                if (item_type == STEREO_CLUSTER_ITEM_TYPE ||
                    item_type == STEREO_DISPARITY_ITEM_TYPE) {
                    scratch_bytes_.resize(data_len);
                    if (data_len == 0 ||
                        file_.read(reinterpret_cast<char*>(scratch_bytes_.data()),
                                   static_cast<std::streamsize>(data_len))) {
                        if (item_type == STEREO_CLUSTER_ITEM_TYPE) {
                            ParseStereoClusterOptional(scratch_bytes_, item_ver, *payload);
                        } else {
                            const uint64_t disp_offset =
                                static_cast<uint64_t>(pos_) + BIN10_HEADER_OPTIONAL_ITEM_SIZE +
                                BIN10_HEADER_DISPARITY_SIZE;
                            ParseStereoDisparityOptional(
                                scratch_bytes_, item_ver, source_path_, disp_offset, *payload);
                        }
                    }
                }
                pos_ += total_opt;
            }

            DataRecord rec;
            rec.topic = topic_;
            rec.data_type = DataType::StereoPoints;
            rec.data_ts_ms = static_cast<int64_t>(ts_ms);
            rec.arrival_ts_ms = static_cast<int64_t>(ts_ms);
            rec.payload = std::move(payload);

            out_records.push_back(std::move(rec));
            ++read_count;
            continue;
        }

        // 跳过孤立的 OptionalItem 或其他 Bin10 记录；若魔数不合法则按单字节重同步
        file_.clear();
        file_.seekg(pos_, std::ios::beg);
        if (SkipOtherBin10Record(file_, magic)) {
            const std::streamoff next_pos = static_cast<std::streamoff>(file_.tellg());
            if (next_pos > pos_ && next_pos <= file_size_) {
                pos_ = next_pos;
                continue;
            }
        }
        pos_ += 1;
    }

    return read_count > 0;
}

void StereoPointsParser::Close() {
    if (file_.is_open()) {
        file_.close();
    }
    file_size_ = 0;
    pos_ = 0;
    source_path_.clear();
    scratch_bytes_.clear();
}

// -------------------- RrldrFprintfParser (RRLDR_fprintf) --------------------

namespace {

void SplitLaserValue(int laser_version,
                     uint16_t raw_value,
                     uint16_t& out_intensity,
                     uint16_t& out_flag) {
    if (laser_version == 1) {
        constexpr uint16_t LASER_FLAG_VALID_CONFIDENCE = 0x8000U;
        out_intensity = (raw_value & LASER_FLAG_VALID_CONFIDENCE) != 0 ? 1U : 0U;
        out_flag = static_cast<uint16_t>(raw_value & static_cast<uint16_t>(~LASER_FLAG_VALID_CONFIDENCE));
    } else {
        out_intensity = static_cast<uint16_t>(raw_value & 0x0FFFU);
        out_flag = static_cast<uint16_t>(raw_value >> 12);
    }
}

bool ParseMouseLine(std::istringstream& iss, GyroOdoMouse& out_mouse) {
    if (!(iss >> out_mouse.x >> out_mouse.y)) {
        return false;
    }
    uint32_t image_quality = 0;
    uint32_t shutter = 0;
    uint32_t lt_src = 0;
    uint32_t init_ok = 0;
    uint32_t frame_avg = 0;
    uint32_t qrd = 0;
    uint32_t dirty = 0;
    int32_t valid_cnt = 0;
    if (iss >> image_quality >> shutter >> lt_src >> init_ok >> frame_avg >> qrd >> dirty >> valid_cnt) {
        out_mouse.image_quality = static_cast<uint16_t>(image_quality);
        out_mouse.shutter = static_cast<uint8_t>(shutter);
        out_mouse.lt_src = static_cast<uint8_t>(lt_src);
        out_mouse.init_ok = static_cast<uint8_t>(init_ok);
        out_mouse.frame_avg = static_cast<uint8_t>(frame_avg);
        out_mouse.qrd = static_cast<uint8_t>(qrd);
        out_mouse.dirty = static_cast<uint8_t>(dirty);
        out_mouse.mouse_valid_cnt = valid_cnt;
    }
    return true;
}

bool ParseGyroOdoLine(std::istringstream& iss, GyroOdoPayload& dest) {
    if (!(iss >> dest.pose.x >> dest.pose.y >> dest.pose.yaw_rad >>
          dest.odo_gyro_pose.x >> dest.odo_gyro_pose.y >> dest.odo_gyro_pose.yaw_rad >>
          dest.revised_pose.x >> dest.revised_pose.y >> dest.revised_pose.yaw_rad >>
          dest.acceleration.x >> dest.acceleration.y >> dest.acceleration.z >>
          dest.euler.x >> dest.euler.y >> dest.euler.z >>
          dest.angular_vel.x >> dest.angular_vel.y >> dest.angular_vel.z >>
          dest.actual_v >> dest.actual_w >>
          dest.desired_v >> dest.desired_w >>
          dest.wheel_left >> dest.wheel_right)) {
        return false;
    }

    uint64_t mcu_ts = 0;
    double cur_l = 0.0;
    double cur_r = 0.0;
    if (iss >> mcu_ts >> cur_l >> cur_r) {
        dest.mcu_timestamp = mcu_ts;
        dest.current_left = cur_l;
        dest.current_right = cur_r;
    }
    return true;
}

std::string FormatFixed3(double val) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3) << val;
    return oss.str();
}

}  // namespace

bool RrldrFprintfParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file_path, ec)) {
        return false;
    }
    const std::string name = PathToUtf8(file_path.filename());
    return name.starts_with("RRLDR_fprintf");
}

bool RrldrFprintfParser::Open(const std::filesystem::path& file_path) {
    Close();
    file_.open(file_path);
    if (!file_.is_open()) {
        return false;
    }

    // 预扫描前 20 行检测 laserVersion（与 base_tools_2 RegularLogParser 一致）
    constexpr int MAX_HEADLINES = 20;
    std::string line;
    for (int i = 0; i < MAX_HEADLINES && std::getline(file_, line); ++i) {
        std::istringstream iss(line);
        std::string token;
        while (iss >> token) {
            if (token == "laserVersion") {
                int ver = 0;
                if (iss >> ver) {
                    laser_version_ = ver;
                }
                break;
            }
        }
    }
    file_.clear();
    file_.seekg(0, std::ios::beg);
    return true;
}

bool RrldrFprintfParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (!file_.is_open()) {
        return false;
    }

    size_t read_count = 0;
    std::string line;
    while (read_count < max_records && std::getline(file_, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        size_t first_non_ws = 0;
        while (first_non_ws < line.size() &&
               std::isspace(static_cast<unsigned char>(line[first_non_ws])) != 0) {
            ++first_non_ws;
        }
        if (first_non_ws == line.size() || line[first_non_ws] == '#') {
            continue;
        }

        std::istringstream iss(line);
        double ts_raw = 0.0;
        std::string iface;
        if (!(iss >> ts_raw >> iface) || !std::isfinite(ts_raw) || ts_raw < 0.0) {
            continue;
        }
        const int64_t ts_ms = static_cast<int64_t>(std::llround(ts_raw));

        if (iface == "mouse") {
            GyroOdoMouse mouse;
            if (ParseMouseLine(iss, mouse)) {
                prev_mouse_ = mouse;
                prev_mouse_ts_ms_ = ts_ms;
            }
            continue;
        }

        if (iface == "gyroOdo") {
            auto payload = std::make_shared<GyroOdoPayload>();
            if (!ParseGyroOdoLine(iss, *payload)) {
                continue;
            }
            if (prev_mouse_.has_value() && std::abs(ts_ms - prev_mouse_ts_ms_) <= 0) {
                payload->mouse = prev_mouse_;
            }

            DataRecord rec;
            rec.topic = gyro_odo_topic_;
            rec.data_type = DataType::GyroOdo;
            rec.data_ts_ms = ts_ms;
            rec.arrival_ts_ms = ts_ms;
            rec.payload = std::move(payload);

            out_records.push_back(std::move(rec));
            ++read_count;
            continue;
        }

        if (iface == "slamLaserMulti") {
            pending_multi_laser_ = PendingMultiLaser{};
            uint32_t id = 0;
            int64_t laser_count = 0;
            if (!(iss >> id >> laser_count) || laser_count < 0 || laser_count > 256) {
                continue;
            }
            std::vector<std::pair<float, float>> ranges;
            ranges.reserve(static_cast<size_t>(laser_count));
            bool ok = true;
            for (int64_t i = 0; i < laser_count; ++i) {
                float z_min = 0.0f;
                float z_max = 0.0f;
                if (!(iss >> z_min >> z_max)) {
                    ok = false;
                    break;
                }
                ranges.emplace_back(z_min, z_max);
            }
            if (!ok) {
                continue;
            }

            pending_multi_laser_.id = id;
            pending_multi_laser_.timestamp_ms = ts_ms;
            pending_multi_laser_.laser_count = static_cast<uint32_t>(laser_count);
            pending_multi_laser_.has_header = true;
            pending_multi_laser_.scans.clear();

            auto details = std::make_shared<DetailsPayload>();
            details->entries.emplace_back("ID", std::to_string(id));
            details->entries.emplace_back("Laser Count", std::to_string(laser_count));
            for (size_t i = 0; i < ranges.size(); ++i) {
                details->entries.emplace_back(
                    "slamLaser" + std::to_string(i),
                    "[" + FormatFixed3(ranges[i].first) + ", " + FormatFixed3(ranges[i].second) + "] m"
                );
            }

            DataRecord rec;
            rec.topic = multi_laser_info_topic_;
            rec.data_type = DataType::Details;
            rec.data_ts_ms = ts_ms;
            rec.arrival_ts_ms = ts_ms;
            rec.payload = std::move(details);

            out_records.push_back(std::move(rec));
            ++read_count;
            continue;
        }

        constexpr std::string_view LAYER_PREFIX = "slamLaser";
        if (iface.size() > LAYER_PREFIX.size() &&
            iface.compare(0, LAYER_PREFIX.size(), LAYER_PREFIX) == 0) {
            uint32_t layer_index = 0;
            const char* begin = iface.data() + LAYER_PREFIX.size();
            const char* end = iface.data() + iface.size();
            const auto parse_res = std::from_chars(begin, end, layer_index);
            if (parse_res.ec != std::errc{} || parse_res.ptr != end) {
                continue;
            }

            if (layer_index == 0 && !pending_multi_laser_.has_header) {
                pending_multi_laser_ = PendingMultiLaser{};
                pending_multi_laser_.timestamp_ms = ts_ms;
            }
            if (layer_index >= pending_multi_laser_.laser_count ||
                layer_index != pending_multi_laser_.scans.size() ||
                std::abs(ts_ms - pending_multi_laser_.timestamp_ms) > 1) {
                pending_multi_laser_ = PendingMultiLaser{};
                continue;
            }

            uint32_t id = 0;
            float max_range = 0.0f;
            size_t beam_count = 0;
            if (!(iss >> id >> max_range >> beam_count) || beam_count > 1000000) {
                pending_multi_laser_ = PendingMultiLaser{};
                continue;
            }
            if ((pending_multi_laser_.has_header || layer_index != 0) &&
                pending_multi_laser_.id != id) {
                pending_multi_laser_ = PendingMultiLaser{};
                continue;
            }
            pending_multi_laser_.id = id;
            pending_multi_laser_.max_range = max_range;

            MultiLaserPayload::Scan scan;
            scan.resize(beam_count);
            bool beams_ok = true;
            for (size_t i = 0; i < beam_count; ++i) {
                uint16_t raw_val = 0;
                if (!(iss >> scan[i].theta >> scan[i].rho >> raw_val)) {
                    beams_ok = false;
                    break;
                }
                SplitLaserValue(laser_version_, raw_val, scan[i].intensity, scan[i].flag);
            }
            if (!beams_ok) {
                pending_multi_laser_ = PendingMultiLaser{};
                continue;
            }

            pending_multi_laser_.scans.push_back(std::move(scan));
            if (pending_multi_laser_.scans.size() == pending_multi_laser_.laser_count) {
                auto payload = std::make_shared<MultiLaserPayload>();
                payload->id = pending_multi_laser_.id;
                payload->max_range = pending_multi_laser_.max_range;
                payload->scans = std::move(pending_multi_laser_.scans);
                pending_multi_laser_ = PendingMultiLaser{};

                DataRecord rec;
                rec.topic = multi_laser_topic_;
                rec.data_type = DataType::MultiLaser;
                rec.data_ts_ms = ts_ms;
                rec.arrival_ts_ms = ts_ms;
                rec.payload = std::move(payload);

                out_records.push_back(std::move(rec));
                ++read_count;
            }
        }
    }

    return read_count > 0;
}

void RrldrFprintfParser::Close() {
    if (file_.is_open()) {
        file_.close();
    }
    laser_version_ = 0;
    pending_multi_laser_ = PendingMultiLaser{};
    prev_mouse_.reset();
    prev_mouse_ts_ms_ = 0;
}

}  // namespace robot_replay
