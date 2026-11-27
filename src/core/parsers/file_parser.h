#ifndef ROBOT_REPLAY_CORE_PARSERS_FILE_PARSER_H_
#define ROBOT_REPLAY_CORE_PARSERS_FILE_PARSER_H_

#include <filesystem>
#include <string>
#include <vector>

#include "core/model/data_types.h"

namespace robot_replay {

// 文件级独立解析器接口：每类日志文件对应一个实现，支持分块流式读取超大文件
class IFileParser {
public:
    virtual ~IFileParser() = default;

    // 解析器标识名（用于诊断日志与调试展示）
    virtual std::string Name() const = 0;

    // 判断当前解析器是否负责解析指定文件
    virtual bool CanParse(const std::filesystem::path& file_path) const = 0;

    // 打开文件并准备流式读取
    virtual bool Open(const std::filesystem::path& file_path) = 0;

    // 按批次读取至多 max_records 条记录；返回 false 表示文件已读完或出错
    virtual bool ReadNextBatch(size_t max_records, std::vector<DataRecord>& out_records) = 0;

    // 关闭文件并释放句柄
    virtual void Close() = 0;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_PARSERS_FILE_PARSER_H_
