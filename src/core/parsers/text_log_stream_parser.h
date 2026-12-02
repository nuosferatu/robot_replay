#ifndef ROBOT_REPLAY_CORE_PARSERS_TEXT_LOG_STREAM_PARSER_H_
#define ROBOT_REPLAY_CORE_PARSERS_TEXT_LOG_STREAM_PARSER_H_

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/data_types.h"

namespace robot_replay {

// Perceptor 日志行头解析结果："<log_id>, <timestamp_ms> <process_id> <func>:<line> <body>"
struct PerceptorLogLineMeta {
    int64_t timestamp_ms = 0;
    std::string process_id;
    std::string location;
    std::string body;
};

// 解析 PERCEPTOR_normal / perceptor_logger 行头；成功返回 true 并填充元信息
bool ParsePerceptorLogLineHeader(std::string_view line, PerceptorLogLineMeta& out_meta);

// 对日志行做规则匹配并提取标准标签（DISPATCH / RESPONSE / FATAL / ERROR / WARN / INFO / DEBUG / TRACE）
std::string ClassifyPerceptorLogLineTag(std::string_view text);

// 动态文本日志解析器统一接口：
// 接收来自算法进程注入 logger（或外部日志流）完整回传的原始 TextLog 记录，
// 动态解析每行文本（拆分多行、补全时间戳/标签/结构化字段，并可派生额外结构化数据记录）后统一交由主工具发布与过滤。
class ITextLogParser {
public:
    virtual ~ITextLogParser() = default;

    virtual std::string Name() const = 0;

    // 解析单条输入 TextLog 记录，将待发布的 1 条或多条记录追加到 out_records
    virtual void ParseRecord(const DataRecord& input, std::vector<DataRecord>& out_records) = 0;

    virtual void Reset() {}
};

// 专用 Perceptor 文本日志动态解析器：
// - 复用与离线 PerceptorLogParser 一致的头解析与标签分类规则；
// - 支持单次回调多行拆分、缺失时间戳时从行头提取、缺失 tag 时自动分类；
// - 支持注册自定义派生提取钩子，从特定文本行动态派生发布额外的数据记录（如 Details / MarkerArray）。
class PerceptorTextLogParser : public ITextLogParser {
public:
    // 自定义派生提取钩子：收到解析后的 TextLog 与可选行头元信息，可向 out_derived 追加额外待发布记录
    using LineDeriver = std::function<void(const DataRecord& parsed_log,
                                           const PerceptorLogLineMeta* meta,
                                           std::vector<DataRecord>& out_derived)>;

    explicit PerceptorTextLogParser(bool prefer_header_timestamp = true)
        : prefer_header_timestamp_(prefer_header_timestamp) {}

    std::string Name() const override { return "PerceptorTextLogParser"; }

    void AddLineDeriver(LineDeriver deriver) {
        if (deriver) {
            derivers_.push_back(std::move(deriver));
        }
    }

    void ParseRecord(const DataRecord& input, std::vector<DataRecord>& out_records) override;

    void Reset() override {}

private:
    bool prefer_header_timestamp_ = false;
    std::vector<LineDeriver> derivers_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_PARSERS_TEXT_LOG_STREAM_PARSER_H_
