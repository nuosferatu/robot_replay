#ifndef ROBOT_REPLAY_CORE_PARSERS_BUILTIN_PARSERS_H_
#define ROBOT_REPLAY_CORE_PARSERS_BUILTIN_PARSERS_H_

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "core/parsers/file_parser.h"
#include "core/parsers/nezha_parsers.h"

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

// 4. 键值对文本详情解析器（解析 details.txt，支持单文件向多个不同 Topic 发布变长 key-value）
class DetailsTextParser : public IFileParser {
public:
    std::string Name() const override { return "DetailsTextParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    std::ifstream file_;
};

// 5. 单目图片目录解析器（扫描 cam_front 目录，每帧存单张图片路径并发布到 /input/camera/front）
class MonoImageDirParser : public IFileParser {
public:
    std::string Name() const override { return "MonoImageDirParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    std::vector<DataRecord> records_;
    size_t cursor_ = 0;
    std::string topic_ = "/input/camera/front";
};

// 6. 双目图片目录解析器（扫描 cam_stereo 目录，按时间戳配对左右目图片；缺单侧时不丢弃，仅保留存在的一张）
class StereoImageDirParser : public IFileParser {
public:
    std::string Name() const override { return "StereoImageDirParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    std::vector<DataRecord> records_;
    size_t cursor_ = 0;
    std::string topic_ = "/input/camera/stereo";
};

// 7. 通用几何图元文本解析器（解析 markers.txt，按相同时间戳聚合成 MarkerArray 发布到 /input/markers/all）
class MarkerArrayTextParser : public IFileParser {
public:
    std::string Name() const override { return "MarkerArrayTextParser"; }
    bool CanParse(const std::filesystem::path& file_path) const override;
    bool Open(const std::filesystem::path& file_path) override;
    bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) override;
    void Close() override;

private:
    std::vector<DataRecord> records_;
    size_t cursor_ = 0;
    std::string topic_ = "/input/markers/all";
};

// 工厂函数：创建所有内置文件/目录解析器实例
std::vector<std::unique_ptr<IFileParser>> CreateBuiltinParsers();

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_PARSERS_BUILTIN_PARSERS_H_
