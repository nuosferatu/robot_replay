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
    // 约定：内置解析器默认发布到 /input/ 前缀下，便于与仿真实例二次发布数据区分
    std::string topic_ = "/input/lidar/front_ground";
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
    std::string topic_ = "/input/localization/pose";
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
    std::string topic_ = "/input/system/log";
};

// 工厂函数：创建所有内置文件解析器实例
std::vector<std::unique_ptr<IFileParser>> CreateBuiltinParsers();

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_PARSERS_BUILTIN_PARSERS_H_
