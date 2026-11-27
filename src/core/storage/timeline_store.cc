#include "core/storage/timeline_store.h"

#include <algorithm>
#include <limits>

namespace robot_replay {

namespace {

// 在有序记录数组内按 data_ts_ms 稳定插入（绝大多数情况下直接尾插，O(1)）
void InsertRecordOrdered(std::vector<DataRecord>& records, DataRecord record) {
    if (records.empty() || records.back().data_ts_ms <= record.data_ts_ms) {
        records.push_back(std::move(record));
        return;
    }

    const auto pos = std::upper_bound(
        records.begin(),
        records.end(),
        record.data_ts_ms,
        [](int64_t ts, const DataRecord& item) {
            return ts < item.data_ts_ms;
        }
    );
    records.insert(pos, std::move(record));
}

}  // namespace

void TimelineStore::AppendSortedBatch(std::vector<DataRecord> batch, int64_t ready_until_ts_ms) {
    std::lock_guard<std::mutex> lock(mutex_);

    for (auto& record : batch) {
        if (record.topic.empty()) {
            continue;
        }

        auto& bucket = buckets_[record.topic];
        if (bucket.records.empty()) {
            bucket.desc.track = record.track;
            bucket.desc.topic = record.topic;
            bucket.desc.data_type = record.data_type;
            bucket.desc.first_ts_ms = record.data_ts_ms;
            bucket.desc.last_ts_ms = record.data_ts_ms;
            const auto ov_it = decay_overrides_.find(record.topic);
            if (ov_it != decay_overrides_.end()) {
                bucket.desc.decay_window_ms = ov_it->second;
            }
        } else {
            bucket.desc.first_ts_ms = std::min(bucket.desc.first_ts_ms, record.data_ts_ms);
            bucket.desc.last_ts_ms = std::max(bucket.desc.last_ts_ms, record.data_ts_ms);
        }

        if (!has_data_) {
            has_data_ = true;
            start_ts_ms_ = record.data_ts_ms;
            loaded_end_ts_ms_ = record.data_ts_ms;
        } else {
            start_ts_ms_ = std::min(start_ts_ms_, record.data_ts_ms);
            loaded_end_ts_ms_ = std::max(loaded_end_ts_ms_, record.data_ts_ms);
        }

        InsertRecordOrdered(bucket.records, std::move(record));
        bucket.desc.record_count = static_cast<int64_t>(bucket.records.size());
        ++total_records_;
    }

    if (has_data_) {
        ready_until_ts_ms_ = std::max(ready_until_ts_ms_, ready_until_ts_ms);
        if (ready_until_ts_ms_ < start_ts_ms_) {
            ready_until_ts_ms_ = start_ts_ms_;
        }
    }
}

void TimelineStore::Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    buckets_.clear();
    has_data_ = false;
    start_ts_ms_ = 0;
    loaded_end_ts_ms_ = 0;
    ready_until_ts_ms_ = 0;
    total_records_ = 0;
}

void TimelineStore::SetTopicDecayWindow(const std::string& topic, int64_t decay_window_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    const int64_t clamped = std::max<int64_t>(0, decay_window_ms);
    decay_overrides_[topic] = clamped;

    const auto it = buckets_.find(topic);
    if (it != buckets_.end()) {
        it->second.desc.decay_window_ms = clamped;
    }
}

WorldSnapshot TimelineStore::BuildSnapshot(int64_t timestamp_ms) const {
    std::lock_guard<std::mutex> lock(mutex_);

    WorldSnapshot snapshot;
    snapshot.timestamp_ms = timestamp_ms;
    snapshot.valid = has_data_;

    if (!has_data_) {
        return snapshot;
    }

    for (const auto& [topic_name, bucket] : buckets_) {
        if (bucket.records.empty()) {
            continue;
        }

        // 查找 <= timestamp_ms 的最后一条记录
        const auto upper = std::upper_bound(
            bucket.records.begin(),
            bucket.records.end(),
            timestamp_ms,
            [](int64_t ts, const DataRecord& item) {
                return ts < item.data_ts_ms;
            }
        );

        if (upper == bucket.records.begin()) {
            continue;
        }

        const auto last_it = upper - 1;
        const int64_t matched_ts = last_it->data_ts_ms;

        // 收集该毫秒内的全部记录（同毫秒多条记录一并收录进快照）
        auto first_same_ts = last_it;
        while (first_same_ts != bucket.records.begin() &&
               (first_same_ts - 1)->data_ts_ms == matched_ts) {
            --first_same_ts;
        }

        TopicSlice slice;
        slice.topic = topic_name;
        slice.data_type = bucket.desc.data_type;
        slice.matched_ts_ms = matched_ts;

        // 纯数据时间差 Decay 过期判断
        if (bucket.desc.decay_window_ms > 0 &&
            (timestamp_ms - matched_ts) > bucket.desc.decay_window_ms) {
            slice.expired_by_decay = true;
        } else {
            slice.expired_by_decay = false;
            slice.records_at_ts.assign(first_same_ts, upper);
        }

        snapshot.topics.emplace(topic_name, std::move(slice));
    }

    return snapshot;
}

std::vector<DataRecord> TimelineStore::QueryLogsUpTo(const std::string& topic,
                                                     int64_t timestamp_ms,
                                                     size_t max_count) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<DataRecord> result;

    const auto it = buckets_.find(topic);
    if (it == buckets_.end() || it->second.records.empty()) {
        return result;
    }

    const auto& records = it->second.records;
    const auto upper = std::upper_bound(
        records.begin(),
        records.end(),
        timestamp_ms,
        [](int64_t ts, const DataRecord& item) {
            return ts < item.data_ts_ms;
        }
    );

    const auto count = static_cast<size_t>(upper - records.begin());
    if (count == 0) {
        return result;
    }

    const size_t take = (max_count > 0 && count > max_count) ? max_count : count;
    const auto start_it = upper - static_cast<std::ptrdiff_t>(take);
    result.assign(start_it, upper);
    return result;
}

bool TimelineStore::MatchesFilter(const TopicBucket& bucket, const std::string& filter) const {
    if (filter.empty() || filter == "any") {
        return true;
    }
    if (bucket.desc.topic == filter) {
        return true;
    }
    return DataTypeToString(bucket.desc.data_type) == filter;
}

std::optional<int64_t> TimelineStore::FindNextTimestamp(
    int64_t timestamp_ms,
    const std::string& type_or_topic_filter) const {
    std::lock_guard<std::mutex> lock(mutex_);

    bool found = false;
    int64_t best_ts = std::numeric_limits<int64_t>::max();

    for (const auto& [topic_name, bucket] : buckets_) {
        if (!MatchesFilter(bucket, type_or_topic_filter) || bucket.records.empty()) {
            continue;
        }

        const auto it = std::upper_bound(
            bucket.records.begin(),
            bucket.records.end(),
            timestamp_ms,
            [](int64_t ts, const DataRecord& item) {
                return ts < item.data_ts_ms;
            }
        );

        if (it != bucket.records.end() && it->data_ts_ms <= ready_until_ts_ms_) {
            if (!found || it->data_ts_ms < best_ts) {
                found = true;
                best_ts = it->data_ts_ms;
            }
        }
    }

    if (!found) {
        return std::nullopt;
    }
    return best_ts;
}

std::optional<int64_t> TimelineStore::FindPrevTimestamp(
    int64_t timestamp_ms,
    const std::string& type_or_topic_filter) const {
    std::lock_guard<std::mutex> lock(mutex_);

    bool found = false;
    int64_t best_ts = std::numeric_limits<int64_t>::min();

    for (const auto& [topic_name, bucket] : buckets_) {
        if (!MatchesFilter(bucket, type_or_topic_filter) || bucket.records.empty()) {
            continue;
        }

        const auto it = std::lower_bound(
            bucket.records.begin(),
            bucket.records.end(),
            timestamp_ms,
            [](const DataRecord& item, int64_t ts) {
                return item.data_ts_ms < ts;
            }
        );

        if (it != bucket.records.begin()) {
            const int64_t candidate = (it - 1)->data_ts_ms;
            if (!found || candidate > best_ts) {
                found = true;
                best_ts = candidate;
            }
        }
    }

    if (!found) {
        return std::nullopt;
    }
    return best_ts;
}

TimelineBounds TimelineStore::GetBounds() const {
    std::lock_guard<std::mutex> lock(mutex_);
    TimelineBounds bounds;
    bounds.has_data = has_data_;
    bounds.start_ts_ms = start_ts_ms_;
    bounds.loaded_end_ts_ms = loaded_end_ts_ms_;
    bounds.ready_until_ts_ms = ready_until_ts_ms_;
    bounds.total_records = total_records_;
    return bounds;
}

std::vector<TopicDescriptor> TimelineStore::ListTopics() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<TopicDescriptor> list;
    list.reserve(buckets_.size());
    for (const auto& [name, bucket] : buckets_) {
        list.push_back(bucket.desc);
    }
    return list;
}

std::vector<std::string> TimelineStore::ListTopicsByType(DataType type) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> topics;
    for (const auto& [name, bucket] : buckets_) {
        if (bucket.desc.data_type == type) {
            topics.push_back(name);
        }
    }
    return topics;
}

std::vector<std::string> TimelineStore::ListCompatibleSyncTopics(DataType source_type) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> topics;
    for (const auto& [name, bucket] : buckets_) {
        if (IsSyncCompatible(source_type, bucket.desc.data_type)) {
            topics.push_back(name);
        }
    }
    return topics;
}

JsonValue TimelineStore::SummaryToJson() const {
    const TimelineBounds bounds = GetBounds();
    const auto topics = ListTopics();

    JsonValue root = JsonValue::MakeObject();
    root.SetField("bounds", bounds.ToJson());

    JsonValue topic_arr = JsonValue::MakeArray();
    for (const auto& t : topics) {
        topic_arr.PushBack(t.ToJson());
    }
    root.SetField("topics", std::move(topic_arr));
    return root;
}

}  // namespace robot_replay
