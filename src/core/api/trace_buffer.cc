#include "core/api/trace_buffer.h"

namespace robot_replay {

JsonValue TraceEvent::ToJson() const {
    JsonValue root = JsonValue::MakeObject();
    root.SetField("seq", static_cast<int64_t>(seq));
    root.SetField("category", category);
    root.SetField("event", event);
    root.SetField("summary", summary);
    root.SetField("detail", detail);
    return root;
}

TraceBuffer::TraceBuffer(size_t capacity)
    : capacity_(capacity > 0 ? capacity : DEFAULT_TRACE_CAPACITY) {}

void TraceBuffer::Record(std::string category,
                         std::string event,
                         std::string summary,
                         JsonValue detail) {
    if (events_.size() >= capacity_) {
        events_.pop_front();
    }

    TraceEvent entry;
    entry.seq = next_seq_++;
    entry.category = std::move(category);
    entry.event = std::move(event);
    entry.summary = std::move(summary);
    entry.detail = std::move(detail);
    events_.push_back(std::move(entry));
}

void TraceBuffer::Clear() {
    events_.clear();
}

std::vector<TraceEvent> TraceBuffer::GetRecent(size_t max_count,
                                               const std::string& category_filter) const {
    std::vector<TraceEvent> matched;

    for (const auto& entry : events_) {
        if (!category_filter.empty() && entry.category != category_filter) {
            continue;
        }
        matched.push_back(entry);
    }

    if (max_count > 0 && matched.size() > max_count) {
        const auto start_it = matched.end() - static_cast<std::ptrdiff_t>(max_count);
        return std::vector<TraceEvent>(start_it, matched.end());
    }

    return matched;
}

JsonValue TraceBuffer::ToJson(size_t max_count, const std::string& category_filter) const {
    const auto recent = GetRecent(max_count, category_filter);

    JsonValue items = JsonValue::MakeArray();
    for (const auto& entry : recent) {
        items.PushBack(entry.ToJson());
    }

    JsonValue root = JsonValue::MakeObject();
    root.SetField("count", static_cast<int64_t>(recent.size()));
    root.SetField("capacity", static_cast<int64_t>(capacity_));
    root.SetField("events", std::move(items));
    return root;
}

}  // namespace robot_replay
