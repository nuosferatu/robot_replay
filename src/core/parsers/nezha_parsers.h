#ifndef ROBOT_REPLAY_CORE_PARSERS_NEZHA_PARSERS_H_
#define ROBOT_REPLAY_CORE_PARSERS_NEZHA_PARSERS_H_

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/parsers/file_parser.h"

namespace robot_replay {

// 8. NAV_binId10 多路 ToF 点云解析器（解析 NAV_binId10*，按时间戳聚合 tof_id 0/1/2 为 MultiTofPoints）
class MultiTofPointsParser : public IFileParser {
public:
    std::string Name() const override { return "MultiTofPointsParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    bool ReadNextBinaryRecord();

    std::ifstream file_;
    bool eof_ = false;
    int64_t max_ts_seen_ms_ = 0;
    std::map<int64_t, std::shared_ptr<MultiTofPointsPayload>> pending_frames_;
    std::vector<uint8_t> scratch_bytes_;
    std::string topic_ = "/input/tof/multi_points";
};

// 9. PERCEPTOR_slamPose3D 位姿解析器（解析 PERCEPTOR_slamPose3D*，输出 Pose3D）
class SlamPose3DParser : public IFileParser {
public:
    std::string Name() const override { return "SlamPose3DParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    std::ifstream file_;
    std::string topic_ = "/input/localization/slam_pose_3d";
};

// 10. PerceptorLog 文本日志解析器（解析 PERCEPTOR_normal*，输出 TextLog）
class PerceptorLogParser : public IFileParser {
public:
    std::string Name() const override { return "PerceptorLogParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    std::ifstream file_;
    std::string topic_ = "/input/perceptor/log";
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_PARSERS_NEZHA_PARSERS_H_
