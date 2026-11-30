#include "core/parsers/builtin_parsers.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <sstream>

#include "core/storage/path_utf8.h"

namespace robot_replay {

namespace {

// 二进制点云帧头结构（紧凑固定布局）
struct PointCloudFrameHeader {
    int64_t data_ts_ms = 0;
    uint64_t frame_id = 0;
    uint32_t point_count = 0;
    uint32_t reserved = 0;
};

std::string TrimWhitespace(const std::string& text) {
    size_t start = 0;
    while (start < text.size() &&
           std::isspace(static_cast<unsigned char>(text[start])) != 0) {
        ++start;
    }
    size_t end = text.size();
    while (end > start &&
           std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return text.substr(start, end - start);
}

std::string ToLowerAscii(std::string text) {
    for (char& ch : text) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return text;
}

bool IsSupportedImageExtension(const std::filesystem::path& file_path) {
    const std::string ext = ToLowerAscii(file_path.extension().string());
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".webp";
}

// 解析形如 "<timestamp_ms>_<tag>" 的图片主文件名（时间戳必须为严格正整数，标签非空）
bool ParseTimestampedImageStem(const std::string& stem,
                               int64_t& out_ts_ms,
                               std::string& out_tag) {
    const size_t sep = stem.find('_');
    if (sep == std::string::npos || sep == 0 || sep + 1 >= stem.size()) {
        return false;
    }
    const std::string ts_str = stem.substr(0, sep);
    for (char ch : ts_str) {
        if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
            return false;
        }
    }
    try {
        size_t parsed_len = 0;
        const int64_t ts_val = std::stoll(ts_str, &parsed_len);
        if (parsed_len != ts_str.size()) {
            return false;
        }
        out_ts_ms = ts_val;
    } catch (...) {
        return false;
    }

    out_tag = ToLowerAscii(stem.substr(sep + 1));
    return !out_tag.empty();
}

}  // namespace

// -------------------- PointCloudBinParser --------------------

bool PointCloudBinParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    return std::filesystem::is_regular_file(file_path, ec) &&
           file_path.filename() == "pointcloud.bin";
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
    std::error_code ec;
    return std::filesystem::is_regular_file(file_path, ec) &&
           file_path.filename() == "pose.txt";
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
    std::error_code ec;
    return std::filesystem::is_regular_file(file_path, ec) &&
           file_path.filename() == "runtime.log";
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

// -------------------- DetailsTextParser --------------------

bool DetailsTextParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    return std::filesystem::is_regular_file(file_path, ec) &&
           file_path.filename() == "details.txt";
}

bool DetailsTextParser::Open(const std::filesystem::path& file_path) {
    Close();
    file_.open(file_path);
    return file_.is_open();
}

bool DetailsTextParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (!file_.is_open()) {
        return false;
    }

    size_t read_count = 0;
    std::string line;
    while (read_count < max_records && std::getline(file_, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::string trimmed = TrimWhitespace(line);
        if (trimmed.empty() || trimmed[0] == '#') {
            continue;
        }

        // 行格式：timestamp_ms|topic|key1=val1|key2=val2|...（每行键值对数量不固定）
        const size_t p1 = trimmed.find('|');
        if (p1 == std::string::npos || p1 == 0) {
            continue;
        }
        const size_t p2 = trimmed.find('|', p1 + 1);
        if (p2 == std::string::npos || p2 == p1 + 1) {
            continue;
        }

        int64_t ts_ms = 0;
        try {
            const std::string ts_token = TrimWhitespace(trimmed.substr(0, p1));
            size_t parsed_len = 0;
            ts_ms = std::stoll(ts_token, &parsed_len);
            if (ts_token.empty() || parsed_len != ts_token.size()) {
                continue;
            }
        } catch (...) {
            continue;
        }

        const std::string topic = TrimWhitespace(trimmed.substr(p1 + 1, p2 - p1 - 1));
        if (topic.empty()) {
            continue;
        }

        auto payload = std::make_shared<DetailsPayload>();
        size_t seg_start = p2 + 1;
        while (seg_start <= trimmed.size()) {
            const size_t next_bar = trimmed.find('|', seg_start);
            const std::string segment = (next_bar == std::string::npos)
                                            ? trimmed.substr(seg_start)
                                            : trimmed.substr(seg_start, next_bar - seg_start);
            const size_t eq_pos = segment.find('=');
            if (eq_pos != std::string::npos && eq_pos > 0) {
                const std::string key = TrimWhitespace(segment.substr(0, eq_pos));
                const std::string val = TrimWhitespace(segment.substr(eq_pos + 1));
                if (!key.empty()) {
                    payload->entries.emplace_back(key, val);
                }
            }
            if (next_bar == std::string::npos) {
                break;
            }
            seg_start = next_bar + 1;
        }

        if (payload->entries.empty()) {
            continue;
        }

        DataRecord record;
        record.topic = topic;
        record.data_type = DataType::Details;
        record.data_ts_ms = ts_ms;
        record.arrival_ts_ms = ts_ms;
        record.payload = std::move(payload);

        out_records.push_back(std::move(record));
        ++read_count;
    }

    return read_count > 0;
}

void DetailsTextParser::Close() {
    if (file_.is_open()) {
        file_.close();
    }
}

// -------------------- MonoImageDirParser --------------------

bool MonoImageDirParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    return std::filesystem::is_directory(file_path, ec) &&
           file_path.filename() == "cam_front";
}

bool MonoImageDirParser::Open(const std::filesystem::path& file_path) {
    Close();
    std::error_code ec;
    if (!std::filesystem::is_directory(file_path, ec)) {
        return false;
    }

    std::vector<std::pair<int64_t, std::string>> matched_files;
    for (const auto& entry : std::filesystem::directory_iterator(file_path, ec)) {
        if (!entry.is_regular_file(ec) || !IsSupportedImageExtension(entry.path())) {
            continue;
        }
        int64_t ts_ms = 0;
        std::string tag;
        if (!ParseTimestampedImageStem(PathToUtf8(entry.path().stem()), ts_ms, tag)) {
            continue;
        }
        if (tag != "front") {
            continue;
        }
        const auto abs_path = std::filesystem::absolute(entry.path(), ec);
        matched_files.emplace_back(
            ts_ms,
            PathToUtf8(ec ? entry.path() : abs_path)
        );
    }

    std::sort(
        matched_files.begin(),
        matched_files.end(),
        [](const auto& a, const auto& b) {
            if (a.first != b.first) {
                return a.first < b.first;
            }
            return a.second < b.second;
        }
    );

    records_.reserve(matched_files.size());
    for (const auto& [ts_ms, img_path] : matched_files) {
        auto payload = std::make_shared<ImagesPayload>();
        payload->items.emplace_back("front", img_path);

        DataRecord rec;
        rec.topic = topic_;
        rec.data_type = DataType::Images;
        rec.data_ts_ms = ts_ms;
        rec.arrival_ts_ms = ts_ms;
        rec.payload = std::move(payload);
        records_.push_back(std::move(rec));
    }
    cursor_ = 0;
    return true;
}

bool MonoImageDirParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (cursor_ >= records_.size()) {
        return false;
    }
    const size_t count = std::min(max_records, records_.size() - cursor_);
    for (size_t i = 0; i < count; ++i) {
        out_records.push_back(records_[cursor_ + i]);
    }
    cursor_ += count;
    return count > 0;
}

void MonoImageDirParser::Close() {
    records_.clear();
    cursor_ = 0;
}

// -------------------- StereoImageDirParser --------------------

bool StereoImageDirParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    return std::filesystem::is_directory(file_path, ec) &&
           file_path.filename() == "cam_stereo";
}

bool StereoImageDirParser::Open(const std::filesystem::path& file_path) {
    Close();
    std::error_code ec;
    if (!std::filesystem::is_directory(file_path, ec)) {
        return false;
    }

    struct StereoPaths {
        std::string left;
        std::string right;
    };
    std::map<int64_t, StereoPaths> grouped;

    for (const auto& entry : std::filesystem::directory_iterator(file_path, ec)) {
        if (!entry.is_regular_file(ec) || !IsSupportedImageExtension(entry.path())) {
            continue;
        }
        int64_t ts_ms = 0;
        std::string side;
        if (!ParseTimestampedImageStem(PathToUtf8(entry.path().stem()), ts_ms, side)) {
            continue;
        }
        if (side != "left" && side != "right") {
            continue;
        }
        const auto abs_path = std::filesystem::absolute(entry.path(), ec);
        const std::string resolved = PathToUtf8(ec ? entry.path() : abs_path);
        if (side == "left") {
            grouped[ts_ms].left = resolved;
        } else {
            grouped[ts_ms].right = resolved;
        }
    }

    records_.reserve(grouped.size());
    for (const auto& [ts_ms, pair_paths] : grouped) {
        auto payload = std::make_shared<ImagesPayload>();
        if (!pair_paths.left.empty()) {
            payload->items.emplace_back("left", pair_paths.left);
        }
        if (!pair_paths.right.empty()) {
            payload->items.emplace_back("right", pair_paths.right);
        }
        if (payload->items.empty()) {
            continue;
        }

        DataRecord rec;
        rec.topic = topic_;
        rec.data_type = DataType::Images;
        rec.data_ts_ms = ts_ms;
        rec.arrival_ts_ms = ts_ms;
        rec.payload = std::move(payload);
        records_.push_back(std::move(rec));
    }
    cursor_ = 0;
    return true;
}

bool StereoImageDirParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (cursor_ >= records_.size()) {
        return false;
    }
    const size_t count = std::min(max_records, records_.size() - cursor_);
    for (size_t i = 0; i < count; ++i) {
        out_records.push_back(records_[cursor_ + i]);
    }
    cursor_ += count;
    return count > 0;
}

void StereoImageDirParser::Close() {
    records_.clear();
    cursor_ = 0;
}

// -------------------- MarkerArrayTextParser --------------------

namespace {

// 将文本行内的 "\n" 显式转义序列还原为实际换行符，便于单行文本文件表达多行 2D/3D 文本图元
std::string DecodeEscapedNewlines(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            if (raw[i + 1] == 'n') {
                out.push_back('\n');
                ++i;
                continue;
            }
            if (raw[i + 1] == '\\') {
                out.push_back('\\');
                ++i;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    return out;
}

std::string ReadRemainingText(std::istringstream& iss) {
    std::string rest;
    std::getline(iss, rest);
    // 仅剔除数字参数与正文之间的前导空白及行尾 '\r'，保留正文内部空格
    size_t start = 0;
    while (start < rest.size() && (rest[start] == ' ' || rest[start] == '\t')) {
        ++start;
    }
    if (!rest.empty() && rest.back() == '\r') {
        rest.pop_back();
    }
    if (start >= rest.size()) {
        return "";
    }
    return DecodeEscapedNewlines(rest.substr(start));
}

bool ParseMarkerLine(const std::string& raw_line, int64_t& out_ts_ms, MarkerPrimitive& out_marker) {
    const std::string trimmed = TrimWhitespace(raw_line);
    if (trimmed.empty() || trimmed[0] == '#') {
        return false;
    }

    std::istringstream iss(trimmed);
    int64_t ts_ms = 0;
    std::string type_token;
    if (!(iss >> ts_ms >> type_token)) {
        return false;
    }
    const std::string kind = ToLowerAscii(type_token);

    if (kind == "rect_2d") {
        MarkerRect2D m;
        if (!(iss >> m.x >> m.y >> m.width >> m.height)) {
            return false;
        }
        if (!(iss >> m.yaw_rad)) {
            m.yaw_rad = 0.0;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "circle_2d") {
        MarkerCircle2D m;
        if (!(iss >> m.x >> m.y >> m.radius)) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "line_2d") {
        MarkerLine2D m;
        if (!(iss >> m.x0 >> m.y0 >> m.x1 >> m.y1)) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "arrow_2d") {
        MarkerArrow2D m;
        if (!(iss >> m.x0 >> m.y0 >> m.x1 >> m.y1)) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "text_2d") {
        MarkerText2D m;
        if (!(iss >> m.x >> m.y >> m.height >> m.yaw_rad)) {
            return false;
        }
        m.text = ReadRemainingText(iss);
        if (m.text.empty()) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = std::move(m);
        return true;
    }
    if (kind == "triangle_2d") {
        MarkerTriangle2D m;
        if (!(iss >> m.x0 >> m.y0 >> m.x1 >> m.y1 >> m.x2 >> m.y2)) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "polygon_2d") {
        std::vector<double> vals;
        double v = 0.0;
        while (iss >> v) {
            vals.push_back(v);
        }
        if (vals.size() < 6 || (vals.size() % 2) != 0) {
            return false;
        }
        MarkerPolygon2D m;
        m.vertices.reserve(vals.size() / 2);
        for (size_t i = 0; i < vals.size(); i += 2) {
            m.vertices.push_back({vals[i], vals[i + 1]});
        }
        out_ts_ms = ts_ms;
        out_marker = std::move(m);
        return true;
    }
    if (kind == "sphere_3d") {
        MarkerSphere3D m;
        if (!(iss >> m.x >> m.y >> m.z >> m.radius)) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "cube_3d") {
        MarkerCube3D m;
        if (!(iss >> m.x >> m.y >> m.z >> m.size_x >> m.size_y >> m.size_z)) {
            return false;
        }
        if (!(iss >> m.roll_rad >> m.pitch_rad >> m.yaw_rad)) {
            m.roll_rad = 0.0;
            m.pitch_rad = 0.0;
            m.yaw_rad = 0.0;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "cone_3d") {
        MarkerCone3D m;
        if (!(iss >> m.x0 >> m.y0 >> m.z0 >> m.x1 >> m.y1 >> m.z1 >> m.base_radius)) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "cylinder_3d") {
        MarkerCylinder3D m;
        if (!(iss >> m.x0 >> m.y0 >> m.z0 >> m.x1 >> m.y1 >> m.z1 >> m.radius)) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "line_3d") {
        MarkerLine3D m;
        if (!(iss >> m.x0 >> m.y0 >> m.z0 >> m.x1 >> m.y1 >> m.z1)) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "arrow_3d") {
        MarkerArrow3D m;
        if (!(iss >> m.x0 >> m.y0 >> m.z0 >> m.x1 >> m.y1 >> m.z1)) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = m;
        return true;
    }
    if (kind == "text_3d") {
        MarkerText3D m;
        if (!(iss >> m.x >> m.y >> m.z >> m.height)) {
            return false;
        }
        m.text = ReadRemainingText(iss);
        if (m.text.empty()) {
            return false;
        }
        out_ts_ms = ts_ms;
        out_marker = std::move(m);
        return true;
    }
    if (kind == "polygon_3d") {
        std::vector<double> vals;
        double v = 0.0;
        while (iss >> v) {
            vals.push_back(v);
        }
        if (vals.size() < 9 || (vals.size() % 3) != 0) {
            return false;
        }
        MarkerPolygon3D m;
        m.vertices.reserve(vals.size() / 3);
        for (size_t i = 0; i < vals.size(); i += 3) {
            m.vertices.push_back({vals[i], vals[i + 1], vals[i + 2]});
        }
        out_ts_ms = ts_ms;
        out_marker = std::move(m);
        return true;
    }
    return false;
}

}  // namespace

bool MarkerArrayTextParser::CanParse(const std::filesystem::path& file_path) const {
    std::error_code ec;
    return std::filesystem::is_regular_file(file_path, ec) &&
           file_path.filename() == "markers.txt";
}

bool MarkerArrayTextParser::Open(const std::filesystem::path& file_path) {
    Close();
    std::ifstream in(file_path);
    if (!in.is_open()) {
        return false;
    }

    // 按时间戳将同毫秒内的所有几何图元聚合成一个完整的 MarkerArrayPayload
    std::map<int64_t, std::vector<MarkerPrimitive>> grouped;
    std::string line;
    while (std::getline(in, line)) {
        int64_t ts_ms = 0;
        MarkerPrimitive primitive;
        if (ParseMarkerLine(line, ts_ms, primitive)) {
            grouped[ts_ms].push_back(std::move(primitive));
        }
    }

    records_.reserve(grouped.size());
    for (auto& [ts_ms, markers] : grouped) {
        if (markers.empty()) {
            continue;
        }
        auto payload = std::make_shared<MarkerArrayPayload>();
        payload->markers = std::move(markers);

        DataRecord rec;
        rec.topic = topic_;
        rec.data_type = DataType::MarkerArray;
        rec.data_ts_ms = ts_ms;
        rec.arrival_ts_ms = ts_ms;
        rec.payload = std::move(payload);
        records_.push_back(std::move(rec));
    }
    cursor_ = 0;
    return true;
}

bool MarkerArrayTextParser::ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) {
    if (cursor_ >= records_.size()) {
        return false;
    }
    const size_t count = std::min(max_records, records_.size() - cursor_);
    for (size_t i = 0; i < count; ++i) {
        out_records.push_back(records_[cursor_ + i]);
    }
    cursor_ += count;
    return count > 0;
}

void MarkerArrayTextParser::Close() {
    records_.clear();
    cursor_ = 0;
}

std::vector<std::unique_ptr<IFileParser>> CreateBuiltinParsers() {
    std::vector<std::unique_ptr<IFileParser>> parsers;
    parsers.push_back(std::make_unique<PointCloudBinParser>());
    parsers.push_back(std::make_unique<PoseTextParser>());
    parsers.push_back(std::make_unique<RuntimeLogParser>());
    parsers.push_back(std::make_unique<DetailsTextParser>());
    parsers.push_back(std::make_unique<MonoImageDirParser>());
    parsers.push_back(std::make_unique<StereoImageDirParser>());
    parsers.push_back(std::make_unique<MarkerArrayTextParser>());
    parsers.push_back(std::make_unique<MultiTofPointsParser>());
    parsers.push_back(std::make_unique<SlamPose3DParser>());
    parsers.push_back(std::make_unique<PerceptorLogParser>());
    parsers.push_back(std::make_unique<StereoPointsParser>());
    parsers.push_back(std::make_unique<RrldrFprintfParser>());
    return parsers;
}

}  // namespace robot_replay
