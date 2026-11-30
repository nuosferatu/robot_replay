#ifndef ROBOT_REPLAY_CORE_STORAGE_STAGING_QUEUE_H_
#define ROBOT_REPLAY_CORE_STORAGE_STAGING_QUEUE_H_

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "core/model/data_types.h"
#include "core/model/snapshot.h"
#include "core/storage/timeline_store.h"

namespace robot_replay {

// 阶段一与阶段二之间的线程安全有序待分发缓冲队列：
// - 后台 DualBufferLoader 全速将重排后的有序记录推入本队列（暂不设内存上限）；
// - 阶段二统一分发闸门按“跟随回放”或“独立模拟倍速”从队首弹出记录，同时写入快照中心并投喂 Workspace；
// - 内置实时条数与载荷内存统计，供状态栏与 Debug Memory 面板透明观测。
class OrderedStagingQueue {
public:
    void PushSortedBatch(std::vector<DataRecord> batch, int64_t watermark_ts_ms) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& rec : batch) {
            if (rec.topic.empty()) {
                continue;
            }

            if (!has_ever_received_) {
                has_ever_received_ = true;
                first_ts_ms_ = rec.data_ts_ms;
                loaded_end_ts_ms_ = rec.data_ts_ms;
            } else {
                first_ts_ms_ = std::min(first_ts_ms_, rec.data_ts_ms);
                loaded_end_ts_ms_ = std::max(loaded_end_ts_ms_, rec.data_ts_ms);
            }

            const uint64_t payload_sz =
                rec.payload ? static_cast<uint64_t>(rec.payload->EstimateMemoryBytes()) : 0ULL;
            const TopicKey key{rec.data_type, rec.topic};
            auto& stat = track_stats_[key];
            stat.data_type = key.first;
            stat.topic = key.second;
            ++stat.record_count;
            stat.payload_bytes += payload_sz;
            approx_payload_bytes_ += payload_sz;

            // 维护按轨道分组的严格升序去重时间戳计数队列（绝大多数场景直接尾插 O(1)）
            auto& ts_dq = topic_timestamps_[key];
            if (!ts_dq.empty() && ts_dq.back().first == rec.data_ts_ms) {
                ++ts_dq.back().second;
            } else if (ts_dq.empty() || ts_dq.back().first < rec.data_ts_ms) {
                ts_dq.emplace_back(rec.data_ts_ms, 1U);
            } else {
                const auto pos = std::lower_bound(
                    ts_dq.begin(),
                    ts_dq.end(),
                    rec.data_ts_ms,
                    [](const std::pair<int64_t, uint32_t>& entry, int64_t ts) {
                        return entry.first < ts;
                    }
                );
                if (pos != ts_dq.end() && pos->first == rec.data_ts_ms) {
                    ++pos->second;
                } else {
                    ts_dq.emplace(pos, rec.data_ts_ms, 1U);
                }
            }

            // 绝大多数情况下按序尾插；若局部跨窗出现极少数逆序则向前插回有序位置
            if (queue_.empty() || queue_.back().data_ts_ms <= rec.data_ts_ms) {
                queue_.push_back(std::move(rec));
            } else {
                const auto pos = std::upper_bound(
                    queue_.begin(),
                    queue_.end(),
                    rec.data_ts_ms,
                    [](int64_t ts, const DataRecord& item) {
                        return ts < item.data_ts_ms;
                    }
                );
                queue_.insert(pos, std::move(rec));
            }
        }

        if (has_ever_received_) {
            ready_until_ts_ms_ = std::max(ready_until_ts_ms_, watermark_ts_ms);
            if (ready_until_ts_ms_ < first_ts_ms_) {
                ready_until_ts_ms_ = first_ts_ms_;
            }
        }
    }

    void MarkFinished() {
        std::lock_guard<std::mutex> lock(mutex_);
        finished_ = true;
        if (has_ever_received_) {
            ready_until_ts_ms_ = std::max(ready_until_ts_ms_, loaded_end_ts_ms_);
        }
    }

    void Clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.clear();
        track_stats_.clear();
        topic_timestamps_.clear();
        has_ever_received_ = false;
        finished_ = false;
        first_ts_ms_ = 0;
        loaded_end_ts_ms_ = 0;
        ready_until_ts_ms_ = 0;
        approx_payload_bytes_ = 0;
    }

    // 弹出队首所有 data_ts_ms <= max_ts_ms 的有序记录（严格受已重排安全水位线限制）
    std::vector<DataRecord> PopUpTo(int64_t max_ts_ms) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<DataRecord> out;
        const int64_t safe_limit = finished_ ? max_ts_ms : std::min(max_ts_ms, ready_until_ts_ms_);

        while (!queue_.empty() && queue_.front().data_ts_ms <= safe_limit) {
            DataRecord rec = std::move(queue_.front());
            queue_.pop_front();
            DecrementTrackStatLocked(rec);
            out.push_back(std::move(rec));
        }
        return out;
    }

    // 查询队内严格大于 after_ts_ms 且匹配过滤条件的下一条安全时间戳（用于 FollowPlayback 模式下单步向前）
    std::optional<int64_t> PeekNextMatchingTimestamp(int64_t after_ts_ms,
                                                     const std::string& filter) const {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& rec : queue_) {
            if (!finished_ && rec.data_ts_ms > ready_until_ts_ms_) {
                break;
            }
            if (rec.data_ts_ms > after_ts_ms && MatchesRecordFilter(rec, filter)) {
                return rec.data_ts_ms;
            }
        }
        return std::nullopt;
    }

    std::optional<int64_t> FirstTsMs() const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!has_ever_received_) {
            return std::nullopt;
        }
        return first_ts_ms_;
    }

    int64_t LoadedEndTsMs() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return loaded_end_ts_ms_;
    }

    int64_t ReadyUntilTsMs() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return ready_until_ts_ms_;
    }

    bool IsFinished() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return finished_;
    }

    bool Empty() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.empty();
    }

    size_t Size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }

    std::vector<int64_t> ListUniqueTimestamps(DataType data_type,
                                              const std::string& topic) const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<int64_t> out;
        const auto it = topic_timestamps_.find(TopicKey{data_type, topic});
        if (it == topic_timestamps_.end()) {
            return out;
        }
        out.reserve(it->second.size());
        for (const auto& entry : it->second) {
            out.push_back(entry.first);
        }
        return out;
    }

    // 将待分发队列中指定轨道在 [start_ts_ms, end_ts_ms] 内的已加载时间戳投影到 [0, pixel_bins - 1] 像素占用数组（仅置 1）
    void MarkOccupiedPixels(DataType data_type,
                            const std::string& topic,
                            int64_t start_ts_ms,
                            int64_t end_ts_ms,
                            int pixel_bins,
                            std::vector<uint8_t>& occupied) const {
        if (pixel_bins <= 0 || occupied.size() < static_cast<size_t>(pixel_bins)) {
            return;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = topic_timestamps_.find(TopicKey{data_type, topic});
        if (it == topic_timestamps_.end() || it->second.empty()) {
            return;
        }

        const auto& ts_dq = it->second;
        if (end_ts_ms < start_ts_ms) {
            return;
        }

        const auto range_begin = std::lower_bound(
            ts_dq.begin(),
            ts_dq.end(),
            start_ts_ms,
            [](const std::pair<int64_t, uint32_t>& entry, int64_t ts) {
                return entry.first < ts;
            }
        );
        const auto range_end = std::upper_bound(
            range_begin,
            ts_dq.end(),
            end_ts_ms,
            [](int64_t ts, const std::pair<int64_t, uint32_t>& entry) {
                return ts < entry.first;
            }
        );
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
                const double ratio =
                    std::clamp(static_cast<double>(cur->first - start_ts_ms) / span, 0.0, 1.0);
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

            auto cur = std::lower_bound(
                range_begin,
                range_end,
                lo_ts,
                [](const std::pair<int64_t, uint32_t>& entry, int64_t ts) {
                    return entry.first < ts;
                }
            );
            while (cur != range_end && cur->first <= hi_ts) {
                const double ratio =
                    std::clamp(static_cast<double>(cur->first - start_ts_ms) / span, 0.0, 1.0);
                const int mapped = std::clamp(
                    static_cast<int>(std::llround(ratio * usable_span)), 0, pixel_bins - 1);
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

    // O(log N) 查询待分发队列中指定轨道在 [min_ts_ms, max_ts_ms] 内距 target_ts_ms 最近的去重时间戳
    std::optional<int64_t> FindNearestTimestamp(DataType data_type,
                                                const std::string& topic,
                                                int64_t target_ts_ms,
                                                int64_t min_ts_ms,
                                                int64_t max_ts_ms) const {
        if (max_ts_ms < min_ts_ms || topic.empty()) {
            return std::nullopt;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = topic_timestamps_.find(TopicKey{data_type, topic});
        if (it == topic_timestamps_.end() || it->second.empty()) {
            return std::nullopt;
        }

        const auto& ts_dq = it->second;
        auto pos = std::lower_bound(
            ts_dq.begin(),
            ts_dq.end(),
            target_ts_ms,
            [](const std::pair<int64_t, uint32_t>& entry, int64_t ts) {
                return entry.first < ts;
            }
        );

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

        if (pos != ts_dq.end()) {
            consider(pos->first);
        }
        if (pos != ts_dq.begin()) {
            consider(std::prev(pos)->first);
        }
        return best;
    }

    // O(log N) 查询待分发队列中指定轨道在精确时间戳 ts_ms 下的全部数据记录（零载荷拷贝）
    std::vector<DataRecord> QueryRecordsAtTimestamp(DataType data_type,
                                                    const std::string& topic,
                                                    int64_t ts_ms) const {
        std::vector<DataRecord> out;
        if (topic.empty()) {
            return out;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (queue_.empty()) {
            return out;
        }

        auto begin_it = std::lower_bound(
            queue_.begin(),
            queue_.end(),
            ts_ms,
            [](const DataRecord& rec, int64_t value) { return rec.data_ts_ms < value; }
        );
        auto end_it = std::upper_bound(
            begin_it,
            queue_.end(),
            ts_ms,
            [](int64_t value, const DataRecord& rec) { return value < rec.data_ts_ms; }
        );

        for (auto cur = begin_it; cur != end_it; ++cur) {
            if (cur->data_type == data_type && cur->topic == topic) {
                out.push_back(*cur);
            }
        }
        return out;
    }

    uint64_t ApproxMemoryBytes() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return approx_payload_bytes_ + static_cast<uint64_t>(queue_.size()) * sizeof(DataRecord);
    }

    void CollectMemoryStats(StorageAreaStats& out_area,
                            std::unordered_set<const DataPayload*>& seen_payloads,
                            uint64_t& out_dedup_payload_bytes,
                            int64_t& out_total_payload_refs) const {
        std::lock_guard<std::mutex> lock(mutex_);
        out_area = StorageAreaStats{};
        out_area.total_records = static_cast<int64_t>(queue_.size());
        out_area.payload_bytes = approx_payload_bytes_;
        out_area.record_overhead_bytes =
            static_cast<uint64_t>(queue_.size()) * sizeof(DataRecord);

        for (const auto& [key, stat] : track_stats_) {
            if (stat.record_count > 0) {
                out_area.tracks.push_back(stat);
            }
        }

        for (const auto& rec : queue_) {
            if (rec.payload) {
                ++out_total_payload_refs;
                if (seen_payloads.insert(rec.payload.get()).second) {
                    out_dedup_payload_bytes +=
                        static_cast<uint64_t>(rec.payload->EstimateMemoryBytes());
                }
            }
        }
    }

private:
    static bool MatchesRecordFilter(const DataRecord& rec, const std::string& filter) {
        if (filter.empty() || filter == "any" || filter == "Any") {
            return true;
        }
        const std::string type_str = DataTypeToString(rec.data_type);
        if (filter == (type_str + ":" + rec.topic)) {
            return true;
        }
        return rec.topic == filter || type_str == filter;
    }

    void DecrementTrackStatLocked(const DataRecord& rec) {
        const uint64_t payload_sz =
            rec.payload ? static_cast<uint64_t>(rec.payload->EstimateMemoryBytes()) : 0ULL;
        if (approx_payload_bytes_ >= payload_sz) {
            approx_payload_bytes_ -= payload_sz;
        } else {
            approx_payload_bytes_ = 0;
        }

        const TopicKey key{rec.data_type, rec.topic};
        const auto it = track_stats_.find(key);
        if (it != track_stats_.end()) {
            if (it->second.record_count > 0) {
                --it->second.record_count;
            }
            if (it->second.payload_bytes >= payload_sz) {
                it->second.payload_bytes -= payload_sz;
            } else {
                it->second.payload_bytes = 0;
            }
            if (it->second.record_count == 0) {
                track_stats_.erase(it);
            }
        }

        const auto ts_it = topic_timestamps_.find(key);
        if (ts_it != topic_timestamps_.end() && !ts_it->second.empty()) {
            auto& ts_dq = ts_it->second;
            if (ts_dq.front().first == rec.data_ts_ms) {
                if (ts_dq.front().second > 1U) {
                    --ts_dq.front().second;
                } else {
                    ts_dq.pop_front();
                }
            } else {
                const auto pos = std::lower_bound(
                    ts_dq.begin(),
                    ts_dq.end(),
                    rec.data_ts_ms,
                    [](const std::pair<int64_t, uint32_t>& entry, int64_t ts) {
                        return entry.first < ts;
                    }
                );
                if (pos != ts_dq.end() && pos->first == rec.data_ts_ms) {
                    if (pos->second > 1U) {
                        --pos->second;
                    } else {
                        ts_dq.erase(pos);
                    }
                }
            }
            if (ts_dq.empty()) {
                topic_timestamps_.erase(ts_it);
            }
        }
    }

    mutable std::mutex mutex_;
    std::deque<DataRecord> queue_;
    std::map<TopicKey, TrackMemoryStat> track_stats_;
    std::map<TopicKey, std::deque<std::pair<int64_t, uint32_t>>> topic_timestamps_;
    bool has_ever_received_ = false;
    bool finished_ = false;
    int64_t first_ts_ms_ = 0;
    int64_t loaded_end_ts_ms_ = 0;
    int64_t ready_until_ts_ms_ = 0;
    uint64_t approx_payload_bytes_ = 0;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STORAGE_STAGING_QUEUE_H_
