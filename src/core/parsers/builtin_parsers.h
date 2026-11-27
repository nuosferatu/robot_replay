#ifndef ROBOT_REPLAY_CORE_PARSERS_BUILTIN_PARSERS_H_
#define ROBOT_REPLAY_CORE_PARSERS_BUILTIN_PARSERS_H_

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "core/parsers/file_parser.h"

namespace robot_replay {

// 二进制点云文件魔数与默认常量
constexpr uint32_t POINTCLOUD_BIN_MAGIC = 0x52525043;  // 'RRPC'
constexpr uint32_t POINTCLOUD_BIN_VERSION = 1;

// 1. 二进制点云文件解析器（解析 pointcloud.bin）
class PointCloudBinParser : public IFileParser {
public:
    std::string Name() const override { return "PointCloudBinParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    std::ifstream file_;
    std::string topic_ = "/lidar/front_ground";
};

// 2. 位姿文本文件解析器（解析 pose.txt）
class PoseTextParser : public IFileParser {
public:
    std::string Name() const override { return "PoseTextParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    std::ifstream file_;
    std::string topic_ = "/localization/pose";
};

// 3. 文本运行日志解析器（解析 runtime.log）
class RuntimeLogParser : public IFileParser {
public:
    std::string Name() const override { return "RuntimeLogParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    std::ifstream file_;
    std::string topic_ = "/system/log";
    uint64_t line_seq_ = 0;
};

// 工厂函数：创建所有内置文件解析器实例
std::vector<std::unique_ptr<IFileParser>> CreateBuiltinParsers();

// 模拟数据生成器：在目标目录生成一套包含局部轻微乱序、地面扇形抖动点云、
// 运动位姿轨迹与分发/调试/报错日志的标准测试数据集
bool GenerateSampleLogDirectory(const std::filesystem::path& target_dir,
                                int frame_count = 120,
                                int64_t start_ts_ms = 1700000000000LL);

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_PARSERS_BUILTIN_PARSERS_H_
