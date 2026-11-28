#ifndef ROBOT_REPLAY_CORE_STORAGE_STAGING_QUEUE_H_
#define ROBOT_REPLAY_CORE_STORAGE_STAGING_QUEUE_H_

#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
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
        if (filter.empty() || filter == "any") {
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

        const auto it = track_stats_.find(TopicKey{rec.data_type, rec.topic});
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
    }

    mutable std::mutex mutex_;
    std::deque<DataRecord> queue_;
    std::map<TopicKey, TrackMemoryStat> track_stats_;
    bool has_ever_received_ = false;
    bool finished_ = false;
    int64_t first_ts_ms_ = 0;
    int64_t loaded_end_ts_ms_ = 0;
    int64_t ready_until_ts_ms_ = 0;
    uint64_t approx_payload_bytes_ = 0;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STORAGE_STAGING_QUEUE_H_
