#include "core/storage/timeline_store.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace robot_replay {

namespace {

// 在有序记录数组内按 data_ts_ms 稳定插入（绝大多数情况下直接尾插，O(1)），返回实际插入下标
size_t InsertRecordOrdered(std::vector<DataRecord>& records, DataRecord record) {
    if (records.empty() || records.back().data_ts_ms <= record.data_ts_ms) {
        records.push_back(std::move(record));
        return records.size() - 1;
    }

    const auto pos = std::upper_bound(
        records.begin(),
        records.end(),
        record.data_ts_ms,
        [](int64_t ts, const DataRecord& item) {
            return ts < item.data_ts_ms;
        }
    );
    const size_t idx = static_cast<size_t>(pos - records.begin());
    records.insert(pos, std::move(record));
    return idx;
}

}  // namespace

void TimelineStore::InsertRecordLocked(DataRecord record) {
    if (record.topic.empty()) {
        return;
    }

    const uint64_t payload_sz =
        record.payload ? static_cast<uint64_t>(record.payload->EstimateMemoryBytes()) : 0ULL;

    const TopicKey key{record.data_type, record.topic};
    auto& bucket = buckets_[key];
    if (bucket.records.empty()) {
        bucket.desc.topic = record.topic;
        bucket.desc.data_type = record.data_type;
        bucket.desc.first_ts_ms = record.data_ts_ms;
        bucket.desc.last_ts_ms = record.data_ts_ms;
        if (const auto ov_it = decay_overrides_.find(key); ov_it != decay_overrides_.end()) {
            bucket.desc.decay_window_ms = ov_it->second;
        } else if (const auto wild_it = topic_only_decay_overrides_.find(record.topic);
                   wild_it != topic_only_decay_overrides_.end()) {
            bucket.desc.decay_window_ms = wild_it->second;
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

    std::string log_tag;
    const bool is_text_log = (record.data_type == DataType::TextLog);
    if (is_text_log && record.payload) {
        if (const auto* text_payload = dynamic_cast<const TextLogPayload*>(record.payload.get())) {
            log_tag = text_payload->tag;
        }
    }

    const int64_t rec_ts = record.data_ts_ms;
    const size_t inserted_idx = InsertRecordOrdered(bucket.records, std::move(record));
    const bool was_tail_append = (inserted_idx + 1 == bucket.records.size());
    if (!was_tail_append) {
        ++bucket.structure_revision;
    }

    // 维护严格升序去重时间戳列表（绝大多数场景直接尾插 O(1)）
    if (bucket.unique_timestamps.empty() || bucket.unique_timestamps.back() < rec_ts) {
        bucket.unique_timestamps.push_back(rec_ts);
    } else if (bucket.unique_timestamps.back() > rec_ts) {
        const auto pos = std::lower_bound(
            bucket.unique_timestamps.begin(), bucket.unique_timestamps.end(), rec_ts);
        if (pos == bucket.unique_timestamps.end() || *pos != rec_ts) {
            bucket.unique_timestamps.insert(pos, rec_ts);
        }
    }

    // 为 TextLog 轨道维护带标签汇总下标（Tagged）与按原始 tag 分组下标（只存主数组下标，零载荷拷贝）
    if (is_text_log) {
        if (!was_tail_append) {
            for (size_t& existing_idx : bucket.tagged_indices) {
                if (existing_idx >= inserted_idx) {
                    ++existing_idx;
                }
            }
            for (auto& [_, indices] : bucket.tag_indices) {
                for (size_t& existing_idx : indices) {
                    if (existing_idx >= inserted_idx) {
                        ++existing_idx;
                    }
                }
            }
        }
        if (!log_tag.empty()) {
            auto insert_sorted_index = [was_tail_append, inserted_idx](std::vector<size_t>& vec) {
                if (was_tail_append || vec.empty() || vec.back() < inserted_idx) {
                    vec.push_back(inserted_idx);
                } else {
                    const auto pos = std::upper_bound(vec.begin(), vec.end(), inserted_idx);
                    vec.insert(pos, inserted_idx);
                }
            };
            insert_sorted_index(bucket.tagged_indices);
            insert_sorted_index(bucket.tag_indices[log_tag]);
        }
    }

    bucket.desc.record_count = static_cast<int64_t>(bucket.records.size());
    bucket.payload_bytes += payload_sz;
    approx_payload_bytes_ += payload_sz;
    ++total_records_;
}

void TimelineStore::AppendSortedBatch(std::vector<DataRecord> batch, int64_t ready_until_ts_ms) {
    std::lock_guard<std::mutex> lock(mutex_);

    for (auto& record : batch) {
        InsertRecordLocked(std::move(record));
    }

    if (has_data_) {
        ready_until_ts_ms_ = std::max(ready_until_ts_ms_, ready_until_ts_ms);
        if (ready_until_ts_ms_ < start_ts_ms_) {
            ready_until_ts_ms_ = start_ts_ms_;
        }
    }
}

void TimelineStore::AppendRecord(DataRecord record) {
    std::lock_guard<std::mutex> lock(mutex_);
    const int64_t ts = record.data_ts_ms;
    InsertRecordLocked(std::move(record));
    if (has_data_ && ready_until_ts_ms_ < start_ts_ms_) {
        ready_until_ts_ms_ = std::max(start_ts_ms_, ts);
    }
}

void TimelineStore::Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    buckets_.clear();
    ++store_generation_;
    has_data_ = false;
    start_ts_ms_ = 0;
    loaded_end_ts_ms_ = 0;
    ready_until_ts_ms_ = 0;
    total_records_ = 0;
    approx_payload_bytes_ = 0;
}

void TimelineStore::SetTopicDecayWindow(DataType data_type,
                                        const std::string& topic,
                                        int64_t decay_window_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    const int64_t clamped = std::max<int64_t>(0, decay_window_ms);

    if (data_type == DataType::Unknown) {
        topic_only_decay_overrides_[topic] = clamped;
        for (auto& [key, bucket] : buckets_) {
            if (key.second == topic) {
                bucket.desc.decay_window_ms = clamped;
            }
        }
        return;
    }

    const TopicKey key{data_type, topic};
    decay_overrides_[key] = clamped;
    const auto it = buckets_.find(key);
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

    for (const auto& [key, bucket] : buckets_) {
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
        slice.topic = key.second;
        slice.data_type = key.first;
        slice.matched_ts_ms = matched_ts;

        // 纯数据时间差 Decay 过期判断
        if (bucket.desc.decay_window_ms > 0 &&
            (timestamp_ms - matched_ts) > bucket.desc.decay_window_ms) {
            slice.expired_by_decay = true;
        } else {
            slice.expired_by_decay = false;
            slice.records_at_ts.assign(first_same_ts, upper);
        }

        snapshot.topics.emplace(key, std::move(slice));
    }

    // 收集所有支持位姿同步且未过期的数据帧的 matched_ts_ms，为每个位姿轨道精确预解析 <= matched_ts_ms 的历史同步位姿
    std::set<int64_t> sync_target_timestamps;
    for (const auto& [key, slice] : snapshot.topics) {
        if (!slice.expired_by_decay && !ListSupportedSyncPoseTypes(key.first).empty()) {
            sync_target_timestamps.insert(slice.matched_ts_ms);
        }
    }

    snapshot.has_resolved_sync_poses = true;
    if (!sync_target_timestamps.empty()) {
        for (const auto& [key, bucket] : buckets_) {
            if (!IsPoseLikeDataType(key.first) || bucket.records.empty()) {
                continue;
            }
            for (int64_t target_ts : sync_target_timestamps) {
                const auto upper = std::upper_bound(
                    bucket.records.begin(),
                    bucket.records.end(),
                    target_ts,
                    [](int64_t ts, const DataRecord& item) {
                        return ts < item.data_ts_ms;
                    }
                );
                if (upper == bucket.records.begin()) {
                    continue;
                }
                const auto last_it = upper - 1;
                if (bucket.desc.decay_window_ms > 0 &&
                    (target_ts - last_it->data_ts_ms) > bucket.desc.decay_window_ms) {
                    continue;
                }
                snapshot.sync_poses_by_ts.emplace(
                    SyncPoseLookupKey{key.first, key.second, target_ts},
                    *last_it
                );
            }
        }
    }

    return snapshot;
}

std::optional<DataRecord> TimelineStore::FindLatestRecordAtOrBefore(
    DataType data_type,
    const std::string& topic,
    int64_t target_ts_ms) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = buckets_.find(TopicKey{data_type, topic});
    if (it == buckets_.end() || it->second.records.empty()) {
        return std::nullopt;
    }

    const auto& bucket = it->second;
    const auto upper = std::upper_bound(
        bucket.records.begin(),
        bucket.records.end(),
        target_ts_ms,
        [](int64_t ts, const DataRecord& item) {
            return ts < item.data_ts_ms;
        }
    );
    if (upper == bucket.records.begin()) {
        return std::nullopt;
    }
    const auto last_it = upper - 1;
    if (bucket.desc.decay_window_ms > 0 &&
        (target_ts_ms - last_it->data_ts_ms) > bucket.desc.decay_window_ms) {
        return std::nullopt;
    }
    return *last_it;
}

std::vector<DataRecord> TimelineStore::QueryLogsUpTo(const std::string& topic,
                                                     int64_t timestamp_ms,
                                                     size_t max_count,
                                                     const std::string& tag_filter) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<DataRecord> result;

    const auto it = buckets_.find(TopicKey{DataType::TextLog, topic});
    if (it == buckets_.end() || it->second.records.empty()) {
        return result;
    }

    const auto& records = it->second.records;
    if (tag_filter.empty() || tag_filter == "All") {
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

    // 过滤 "Tagged"（全部已打标签日志）或单个具体 tag：直接在轻量下标索引上二分查找，共享同一份 shared_ptr 载荷
    const std::vector<size_t>* indices_ptr = nullptr;
    if (tag_filter == "Tagged") {
        indices_ptr = &it->second.tagged_indices;
    } else {
        const auto tag_it = it->second.tag_indices.find(tag_filter);
        if (tag_it != it->second.tag_indices.end()) {
            indices_ptr = &tag_it->second;
        }
    }
    if (indices_ptr == nullptr || indices_ptr->empty()) {
        return result;
    }

    const auto& indices = *indices_ptr;
    const auto upper = std::upper_bound(
        indices.begin(),
        indices.end(),
        timestamp_ms,
        [&records](int64_t ts, size_t idx) {
            return ts < records[idx].data_ts_ms;
        }
    );

    const auto count = static_cast<size_t>(upper - indices.begin());
    if (count == 0) {
        return result;
    }

    const size_t take = (max_count > 0 && count > max_count) ? max_count : count;
    const auto start_it = upper - static_cast<std::ptrdiff_t>(take);
    result.reserve(take);
    for (auto cur = start_it; cur != upper; ++cur) {
        result.push_back(records[*cur]);
    }
    return result;
}

LogWindowMeta TimelineStore::QueryLogWindowMeta(const std::string& topic,
                                                int64_t upper_ts_ms,
                                                const std::string& tag_filter,
                                                bool has_matched_ts,
                                                int64_t matched_ts_ms) const {
    std::lock_guard<std::mutex> lock(mutex_);
    LogWindowMeta meta;
    meta.store_generation = store_generation_;

    const auto it = buckets_.find(TopicKey{DataType::TextLog, topic});
    if (it == buckets_.end() || it->second.records.empty()) {
        return meta;
    }

    const auto& bucket = it->second;
    const auto& records = bucket.records;
    meta.bucket_structure_rev = bucket.structure_revision;

    if (tag_filter.empty() || tag_filter == "All") {
        const auto upper = std::upper_bound(
            records.begin(),
            records.end(),
            upper_ts_ms,
            [](int64_t ts, const DataRecord& item) {
                return ts < item.data_ts_ms;
            }
        );
        meta.count = static_cast<size_t>(upper - records.begin());
        if (has_matched_ts && meta.count > 0) {
            const auto range_end = records.begin() + static_cast<std::ptrdiff_t>(meta.count);
            const auto low = std::lower_bound(
                records.begin(),
                range_end,
                matched_ts_ms,
                [](const DataRecord& item, int64_t ts) {
                    return item.data_ts_ms < ts;
                }
            );
            const auto high = std::upper_bound(
                low,
                range_end,
                matched_ts_ms,
                [](int64_t ts, const DataRecord& item) {
                    return ts < item.data_ts_ms;
                }
            );
            if (low < high) {
                meta.active_first = static_cast<int>(low - records.begin());
                meta.active_last = static_cast<int>((high - records.begin()) - 1);
            }
        }
        return meta;
    }

    const std::vector<size_t>* indices_ptr = nullptr;
    if (tag_filter == "Tagged") {
        indices_ptr = &bucket.tagged_indices;
    } else {
        const auto tag_it = bucket.tag_indices.find(tag_filter);
        if (tag_it != bucket.tag_indices.end()) {
            indices_ptr = &tag_it->second;
        }
    }
    if (indices_ptr == nullptr || indices_ptr->empty()) {
        return meta;
    }

    const auto& indices = *indices_ptr;
    const auto upper = std::upper_bound(
        indices.begin(),
        indices.end(),
        upper_ts_ms,
        [&records](int64_t ts, size_t idx) {
            return ts < records[idx].data_ts_ms;
        }
    );
    meta.count = static_cast<size_t>(upper - indices.begin());
    if (has_matched_ts && meta.count > 0) {
        const auto range_end = indices.begin() + static_cast<std::ptrdiff_t>(meta.count);
        const auto low = std::lower_bound(
            indices.begin(),
            range_end,
            matched_ts_ms,
            [&records](size_t idx, int64_t ts) {
                return records[idx].data_ts_ms < ts;
            }
        );
        const auto high = std::upper_bound(
            low,
            range_end,
            matched_ts_ms,
            [&records](int64_t ts, size_t idx) {
                return ts < records[idx].data_ts_ms;
            }
        );
        if (low < high) {
            meta.active_first = static_cast<int>(low - indices.begin());
            meta.active_last = static_cast<int>((high - indices.begin()) - 1);
        }
    }
    return meta;
}

bool TimelineStore::ReadLogRowAt(const std::string& topic,
                                 const std::string& tag_filter,
                                 size_t row_index,
                                 LogRowView& out_row) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = buckets_.find(TopicKey{DataType::TextLog, topic});
    if (it == buckets_.end() || it->second.records.empty()) {
        return false;
    }

    const auto& bucket = it->second;
    const auto& records = bucket.records;
    const DataRecord* rec = nullptr;

    if (tag_filter.empty() || tag_filter == "All") {
        if (row_index >= records.size()) {
            return false;
        }
        rec = &records[row_index];
    } else {
        const std::vector<size_t>* indices_ptr = nullptr;
        if (tag_filter == "Tagged") {
            indices_ptr = &bucket.tagged_indices;
        } else {
            const auto tag_it = bucket.tag_indices.find(tag_filter);
            if (tag_it != bucket.tag_indices.end()) {
                indices_ptr = &tag_it->second;
            }
        }
        if (indices_ptr == nullptr || row_index >= indices_ptr->size()) {
            return false;
        }
        const size_t rec_idx = (*indices_ptr)[row_index];
        if (rec_idx >= records.size()) {
            return false;
        }
        rec = &records[rec_idx];
    }

    const auto* payload = dynamic_cast<const TextLogPayload*>(rec->payload.get());
    if (payload == nullptr) {
        return false;
    }
    out_row.ts_ms = rec->data_ts_ms;
    out_row.tag = payload->tag;
    out_row.content = payload->content;
    return true;
}

int TimelineStore::FindLastLogIndexAtOrBefore(const std::string& topic,
                                              const std::string& tag_filter,
                                              int64_t ts_ms,
                                              size_t max_count) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = buckets_.find(TopicKey{DataType::TextLog, topic});
    if (it == buckets_.end() || it->second.records.empty()) {
        return -1;
    }

    const auto& bucket = it->second;
    const auto& records = bucket.records;

    if (tag_filter.empty() || tag_filter == "All") {
        const size_t limit = (max_count > 0 && max_count < records.size()) ? max_count : records.size();
        const auto end_it = records.begin() + static_cast<std::ptrdiff_t>(limit);
        const auto upper = std::upper_bound(
            records.begin(),
            end_it,
            ts_ms,
            [](int64_t ts, const DataRecord& item) {
                return ts < item.data_ts_ms;
            }
        );
        if (upper == records.begin()) {
            return -1;
        }
        return static_cast<int>((upper - records.begin()) - 1);
    }

    const std::vector<size_t>* indices_ptr = nullptr;
    if (tag_filter == "Tagged") {
        indices_ptr = &bucket.tagged_indices;
    } else {
        const auto tag_it = bucket.tag_indices.find(tag_filter);
        if (tag_it != bucket.tag_indices.end()) {
            indices_ptr = &tag_it->second;
        }
    }
    if (indices_ptr == nullptr || indices_ptr->empty()) {
        return -1;
    }

    const auto& indices = *indices_ptr;
    const size_t limit = (max_count > 0 && max_count < indices.size()) ? max_count : indices.size();
    const auto end_it = indices.begin() + static_cast<std::ptrdiff_t>(limit);
    const auto upper = std::upper_bound(
        indices.begin(),
        end_it,
        ts_ms,
        [&records](int64_t ts, size_t idx) {
            return ts < records[idx].data_ts_ms;
        }
    );
    if (upper == indices.begin()) {
        return -1;
    }
    return static_cast<int>((upper - indices.begin()) - 1);
}

std::vector<std::string> TimelineStore::ListLogTagsUpTo(const std::string& topic,
                                                        int64_t timestamp_ms) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> tags;

    const auto it = buckets_.find(TopicKey{DataType::TextLog, topic});
    if (it == buckets_.end() || it->second.records.empty()) {
        return tags;
    }

    const auto& records = it->second.records;
    for (const auto& [tag_name, indices] : it->second.tag_indices) {
        if (!indices.empty() && records[indices.front()].data_ts_ms <= timestamp_ms) {
            tags.push_back(tag_name);
        }
    }
    return tags;
}

bool TimelineStore::MatchesFilter(const TopicBucket& bucket, const std::string& filter) const {
    if (filter.empty() || filter == "any" || filter == "Any") {
        return true;
    }
    const std::string type_str = DataTypeToString(bucket.desc.data_type);
    if (filter == (type_str + ":" + bucket.desc.topic)) {
        return true;
    }
    if (bucket.desc.topic == filter) {
        return true;
    }
    return type_str == filter;
}

std::optional<int64_t> TimelineStore::FindNextTimestamp(
    int64_t timestamp_ms,
    const std::string& type_or_topic_filter) const {
    std::lock_guard<std::mutex> lock(mutex_);

    bool found = false;
    int64_t best_ts = std::numeric_limits<int64_t>::max();

    for (const auto& [key, bucket] : buckets_) {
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

    for (const auto& [key, bucket] : buckets_) {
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
    for (const auto& [key, bucket] : buckets_) {
        list.push_back(bucket.desc);
    }
    return list;
}

std::vector<std::string> TimelineStore::ListTopicsByType(DataType type) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> topics;
    for (const auto& [key, bucket] : buckets_) {
        if (key.first == type) {
            topics.push_back(key.second);
        }
    }
    return topics;
}

std::vector<std::string> TimelineStore::ListCompatibleSyncTopics(DataType source_type) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> topics;
    for (const auto& [key, bucket] : buckets_) {
        if (IsSyncCompatible(source_type, key.first) &&
            std::find(topics.begin(), topics.end(), key.second) == topics.end()) {
            topics.push_back(key.second);
        }
    }
    return topics;
}

std::vector<int64_t> TimelineStore::ListUniqueTimestamps(DataType data_type,
                                                         const std::string& topic) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = buckets_.find(TopicKey{data_type, topic});
    if (it == buckets_.end()) {
        return {};
    }
    return it->second.unique_timestamps;
}

void TimelineStore::MarkOccupiedPixels(DataType data_type,
                                       const std::string& topic,
                                       int64_t start_ts_ms,
                                       int64_t end_ts_ms,
                                       int pixel_bins,
                                       std::vector<uint8_t>& occupied) const {
    if (pixel_bins <= 0 || occupied.size() < static_cast<size_t>(pixel_bins)) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = buckets_.find(TopicKey{data_type, topic});
    if (it == buckets_.end() || it->second.unique_timestamps.empty()) {
        return;
    }

    const auto& ts_list = it->second.unique_timestamps;
    if (end_ts_ms < start_ts_ms) {
        return;
    }

    const auto range_begin = std::lower_bound(ts_list.begin(), ts_list.end(), start_ts_ms);
    const auto range_end = std::upper_bound(range_begin, ts_list.end(), end_ts_ms);
    if (range_begin == range_end) {
        return;
    }

    if (end_ts_ms == start_ts_ms || pixel_bins == 1) {
        occupied[0] = 1;
        return;
    }

    const double span = static_cast<double>(end_ts_ms - start_ts_ms);
    const double usable_span = static_cast<double>(pixel_bins - 1);
    const size_t visible_count = static_cast<size_t>(std::distance(range_begin, range_end));

    if (visible_count <= static_cast<size_t>(pixel_bins) * 2U) {
        for (auto cur = range_begin; cur != range_end; ++cur) {
            const double ratio = std::clamp(static_cast<double>(*cur - start_ts_ms) / span, 0.0, 1.0);
            const int px = static_cast<int>(std::llround(ratio * usable_span));
            occupied[static_cast<size_t>(std::clamp(px, 0, pixel_bins - 1))] = 1;
        }
        return;
    }

    for (int px = 0; px < pixel_bins; ++px) {
        if (occupied[static_cast<size_t>(px)] != 0) {
            continue;
        }
        const double lo_ratio = std::max(0.0, (static_cast<double>(px) - 0.5) / usable_span);
        const double hi_ratio = std::min(1.0, (static_cast<double>(px) + 0.5) / usable_span);
        const int64_t lo_ts = start_ts_ms + static_cast<int64_t>(std::floor(lo_ratio * span));
        const int64_t hi_ts = start_ts_ms + static_cast<int64_t>(std::ceil(hi_ratio * span));

        auto cur = std::lower_bound(range_begin, range_end, lo_ts);
        while (cur != range_end && *cur <= hi_ts) {
            const double ratio =
                std::clamp(static_cast<double>(*cur - start_ts_ms) / span, 0.0, 1.0);
            const int mapped =
                std::clamp(static_cast<int>(std::llround(ratio * usable_span)), 0, pixel_bins - 1);
            if (mapped == px) {
                occupied[static_cast<size_t>(px)] = 1;
                break;
            }
            if (mapped > px) {
                break;
            }
            ++cur;
        }
    }
}

std::optional<int64_t> TimelineStore::FindNearestTimestamp(DataType data_type,
                                                           const std::string& topic,
                                                           int64_t target_ts_ms,
                                                           int64_t min_ts_ms,
                                                           int64_t max_ts_ms) const {
    if (max_ts_ms < min_ts_ms || topic.empty()) {
        return std::nullopt;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = buckets_.find(TopicKey{data_type, topic});
    if (it == buckets_.end() || it->second.unique_timestamps.empty()) {
        return std::nullopt;
    }

    const auto& ts_list = it->second.unique_timestamps;
    auto pos = std::lower_bound(ts_list.begin(), ts_list.end(), target_ts_ms);

    std::optional<int64_t> best;
    int64_t best_dist = 0;

    auto consider = [&](int64_t candidate) {
        if (candidate < min_ts_ms || candidate > max_ts_ms) {
            return;
        }
        const int64_t dist = std::llabs(candidate - target_ts_ms);
        if (!best.has_value() || dist < best_dist) {
            best = candidate;
            best_dist = dist;
        }
    };

    if (pos != ts_list.end()) {
        consider(*pos);
    }
    if (pos != ts_list.begin()) {
        consider(*std::prev(pos));
    }
    return best;
}

std::vector<DataRecord> TimelineStore::QueryRecordsAtTimestamp(DataType data_type,
                                                               const std::string& topic,
                                                               int64_t ts_ms) const {
    std::vector<DataRecord> out;
    if (topic.empty()) {
        return out;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = buckets_.find(TopicKey{data_type, topic});
    if (it == buckets_.end() || it->second.records.empty()) {
        return out;
    }

    const auto& records = it->second.records;
    auto begin_it = std::lower_bound(
        records.begin(),
        records.end(),
        ts_ms,
        [](const DataRecord& rec, int64_t value) { return rec.data_ts_ms < value; }
    );
    auto end_it = std::upper_bound(
        begin_it,
        records.end(),
        ts_ms,
        [](int64_t value, const DataRecord& rec) { return value < rec.data_ts_ms; }
    );

    out.reserve(static_cast<size_t>(std::distance(begin_it, end_it)));
    for (auto cur = begin_it; cur != end_it; ++cur) {
        out.push_back(*cur);
    }
    return out;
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

uint64_t TimelineStore::ApproxMemoryBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return approx_payload_bytes_ +
           static_cast<uint64_t>(total_records_) * sizeof(DataRecord);
}

void TimelineStore::CollectMemoryStats(StorageAreaStats& out_area,
                                       std::unordered_set<const DataPayload*>& seen_payloads,
                                       uint64_t& out_dedup_payload_bytes,
                                       int64_t& out_total_payload_refs) const {
    std::lock_guard<std::mutex> lock(mutex_);
    out_area = StorageAreaStats{};
    out_area.total_records = total_records_;
    out_area.record_overhead_bytes =
        static_cast<uint64_t>(total_records_) * sizeof(DataRecord);

    for (const auto& [key, bucket] : buckets_) {
        TrackMemoryStat track;
        track.data_type = key.first;
        track.topic = key.second;
        track.record_count = static_cast<int64_t>(bucket.records.size());
        track.payload_bytes = bucket.payload_bytes;
        out_area.payload_bytes += bucket.payload_bytes;
        out_area.tracks.push_back(std::move(track));

        for (const auto& rec : bucket.records) {
            if (rec.payload) {
                ++out_total_payload_refs;
                if (seen_payloads.insert(rec.payload.get()).second) {
                    out_dedup_payload_bytes +=
                        static_cast<uint64_t>(rec.payload->EstimateMemoryBytes());
                }
            }
        }
    }
}

}  // namespace robot_replay
