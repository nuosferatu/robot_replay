#ifndef ROBOT_REPLAY_CORE_API_TRACE_BUFFER_H_
#define ROBOT_REPLAY_CORE_API_TRACE_BUFFER_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "core/api/json_value.h"

namespace robot_replay {

constexpr size_t DEFAULT_TRACE_CAPACITY = 200;

struct TraceEvent {
    uint64_t seq = 0;
    std::string category;
    std::string event;
    std::string summary;
    JsonValue detail = JsonValue::MakeObject();

    JsonValue ToJson() const;
};

// 定长环形轨迹缓冲，记录关键内部数据流转与状态切换事件，让开发者和 AI 探针无需
// 临时添加大量打印语句，即可直接回看系统内部的真实运行过程。
class TraceBuffer {
public:
    explicit TraceBuffer(size_t capacity = DEFAULT_TRACE_CAPACITY);

    void Record(std::string category,
                std::string event,
                std::string summary,
                JsonValue detail = JsonValue::MakeObject());

    void Clear();

    size_t Size() const { return events_.size(); }
    size_t Capacity() const { return capacity_; }

    std::vector<TraceEvent> GetRecent(size_t max_count = 0,
                                      const std::string& category_filter = "") const;

    JsonValue ToJson(size_t max_count = 0, const std::string& category_filter = "") const;

private:
    size_t capacity_ = DEFAULT_TRACE_CAPACITY;
    uint64_t next_seq_ = 1;
    std::deque<TraceEvent> events_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_API_TRACE_BUFFER_H_
