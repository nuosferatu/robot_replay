#ifndef ROBOT_REPLAY_CORE_STORAGE_TIMELINE_STORE_H_
#define ROBOT_REPLAY_CORE_STORAGE_TIMELINE_STORE_H_

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"
#include "core/model/snapshot.h"

namespace robot_replay {

// 单条轨道（按 DataType + topic 区分）的消息计数与载荷内存占用统计
struct TrackMemoryStat {
    DataType data_type = DataType::Unknown;
    std::string topic;
    int64_t record_count = 0;
    uint64_t payload_bytes = 0;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("data_type", DataTypeToString(data_type));
        root.SetField("topic", topic);
        root.SetField("record_count", record_count);
        root.SetField("payload_bytes", static_cast<int64_t>(payload_bytes));
        return root;
    }
};

// 单个存储区（待分发缓冲队列 或 快照仓库）的统计明细
struct StorageAreaStats {
    int64_t total_records = 0;
    uint64_t payload_bytes = 0;
    uint64_t record_overhead_bytes = 0;
    std::vector<TrackMemoryStat> tracks;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("total_records", total_records);
        root.SetField("payload_bytes", static_cast<int64_t>(payload_bytes));
        root.SetField("record_overhead_bytes", static_cast<int64_t>(record_overhead_bytes));

        JsonValue arr = JsonValue::MakeArray();
        for (const auto& t : tracks) {
            arr.PushBack(t.ToJson());
        }
        root.SetField("tracks", std::move(arr));
        return root;
    }
};

// 待分发队列 + 快照仓库联合去重内存统计快照（共用 payload 指针只计一次物理内存）
struct CombinedMemoryStats {
    StorageAreaStats staging_queue;
    StorageAreaStats snapshot_store;
    uint64_t deduplicated_payload_bytes = 0;
    uint64_t total_record_overhead_bytes = 0;
    uint64_t total_estimated_bytes = 0;
    int64_t unique_payload_count = 0;
    int64_t total_payload_refs = 0;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("staging_queue", staging_queue.ToJson());
        root.SetField("snapshot_store", snapshot_store.ToJson());
        root.SetField("deduplicated_payload_bytes",
                      static_cast<int64_t>(deduplicated_payload_bytes));
        root.SetField("total_record_overhead_bytes",
                      static_cast<int64_t>(total_record_overhead_bytes));
        root.SetField("total_estimated_bytes", static_cast<int64_t>(total_estimated_bytes));
        root.SetField("unique_payload_count", unique_payload_count);
        root.SetField("total_payload_refs", total_payload_refs);
        return root;
    }
};

// 时间轴范围与加载进度摘要
struct TimelineBounds {
    bool has_data = false;
    int64_t start_ts_ms = 0;
    int64_t loaded_end_ts_ms = 0;     // 当前已加载到的最靠后时间戳
    int64_t ready_until_ts_ms = 0;    // 双 Buffer 重排后的安全可播放水位线
    int64_t total_records = 0;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("has_data", has_data);
        root.SetField("start_ts_ms", start_ts_ms);
        root.SetField("loaded_end_ts_ms", loaded_end_ts_ms);
        root.SetField("ready_until_ts_ms", ready_until_ts_ms);
        root.SetField("total_records", total_records);
        return root;
    }
};

// 虚拟日志列表窗口元数据（供 QAbstractListModel 零拷贝增量同步使用）
struct LogWindowMeta {
    uint64_t store_generation = 0;         // TimelineStore::Clear() 单调代数
    uint64_t bucket_structure_rev = 0;     // 仅在发生非尾插重排时递增，正常尾插保持不变
    size_t count = 0;                      // 截至 upper_ts_ms 且满足 tag_filter 的总条数
    int active_first = -1;                 // 匹配当前时刻高亮的首行索引（无匹配为 -1）
    int active_last = -1;                  // 匹配当前时刻高亮的末行索引（无匹配为 -1）
};

// 单行文本日志只读视图（仅在屏幕可见行渲染时按行号按需读取）
struct LogRowView {
    int64_t ts_ms = 0;
    std::string tag;
    std::string content;
};

// 集中式时间轴数据仓库（线程安全）：
// 按 Topic 维护毫秒级有序索引，支持同毫秒多条数据、按需组装轻量快照、
// 纯数据时间差 Decay 过滤以及全局/按类型单步时间戳查询。
class TimelineStore {
public:
    // 批量写入已排序记录，并更新安全可播放水位线
    void AppendSortedBatch(std::vector<DataRecord> batch, int64_t ready_until_ts_ms);

    // 线程安全单条写入接口：供仿真工作区（含异步算法后台线程）随时向快照中心发布派生数据
    void AppendRecord(DataRecord record);

    // 清空所有数据与索引（停止播放时必须彻底释放缓存，保证二次播放一致性）
    void Clear();

    // 设置指定轨道 (data_type, topic) 的 Decay 过期时间窗口（毫秒；0 表示永不过期；
    // 若 data_type 为 Unknown 则匹配该 topic 下的所有数据类型）
    void SetTopicDecayWindow(DataType data_type,
                             const std::string& topic,
                             int64_t decay_window_ms);

    // 按需组装给定时刻 t 的轻量世界快照（零数据拷贝，同时按各数据帧自身时间戳预解析历史同步位姿）
    WorldSnapshot BuildSnapshot(int64_t timestamp_ms) const;

    // 查询指定轨道在 <= target_ts_ms 时的最新一条有效记录（用于精确回溯任意数据时间戳对应的历史位姿）
    std::optional<DataRecord> FindLatestRecordAtOrBefore(DataType data_type,
                                                         const std::string& topic,
                                                         int64_t target_ts_ms) const;

    // 查询截至 timestamp_ms 的最新 N 条文本日志（支持 "All" / "Tagged" / 具体原始 tag，零拷贝复用载荷）
    std::vector<DataRecord> QueryLogsUpTo(const std::string& topic,
                                          int64_t timestamp_ms,
                                          size_t max_count,
                                          const std::string& tag_filter = "") const;

    // O(log N) 查询虚拟日志列表窗口元数据（总条数、结构版本号及当前时刻高亮行区间）
    LogWindowMeta QueryLogWindowMeta(const std::string& topic,
                                     int64_t upper_ts_ms,
                                     const std::string& tag_filter,
                                     bool has_matched_ts,
                                     int64_t matched_ts_ms) const;

    // O(1) 按行号读取单条文本日志（供虚拟列表 QAbstractListModel::data 按需调用）
    bool ReadLogRowAt(const std::string& topic,
                      const std::string& tag_filter,
                      size_t row_index,
                      LogRowView& out_row) const;

    // O(log N) 在前 max_count 条记录中查找 <= ts_ms 的最后一条日志索引（供 Locate 兜底定位）
    int FindLastLogIndexAtOrBefore(const std::string& topic,
                                   const std::string& tag_filter,
                                   int64_t ts_ms,
                                   size_t max_count) const;

    // 列出指定日志 Topic 在 <= timestamp_ms 范围内已出现过的所有原始 tag（保留原始大小写、去重有序）
    std::vector<std::string> ListLogTagsUpTo(const std::string& topic,
                                             int64_t timestamp_ms) const;

    // 单步定位：查询严格大于 timestamp_ms 的下一毫秒（type_filter 为空或 "any" 表示全局单步）
    std::optional<int64_t> FindNextTimestamp(int64_t timestamp_ms,
                                             const std::string& type_or_topic_filter = "any") const;

    // 单步定位：查询严格小于 timestamp_ms 的上一毫秒（type_filter 为空或 "any" 表示全局单步）
    std::optional<int64_t> FindPrevTimestamp(int64_t timestamp_ms,
                                             const std::string& type_or_topic_filter = "any") const;

    TimelineBounds GetBounds() const;
    std::vector<TopicDescriptor> ListTopics() const;
    std::vector<std::string> ListTopicsByType(DataType type) const;
    std::vector<std::string> ListCompatibleSyncTopics(DataType source_type) const;

    // 列出指定轨道已入库的去重升序时间戳列表（供单元测试与调试观测）
    std::vector<int64_t> ListUniqueTimestamps(DataType data_type,
                                              const std::string& topic) const;

    // 将指定轨道在快照仓库中的时间戳投影到 [0, pixel_bins - 1] 像素占用数组（仅投影 [start_ts_ms, end_ts_ms] 内的点，仅置 1）
    void MarkOccupiedPixels(DataType data_type,
                            const std::string& topic,
                            int64_t start_ts_ms,
                            int64_t end_ts_ms,
                            int pixel_bins,
                            std::vector<uint8_t>& occupied) const;

    // O(log N) 查询指定轨道在 [min_ts_ms, max_ts_ms] 内距 target_ts_ms 最近的去重时间戳
    std::optional<int64_t> FindNearestTimestamp(DataType data_type,
                                                const std::string& topic,
                                                int64_t target_ts_ms,
                                                int64_t min_ts_ms,
                                                int64_t max_ts_ms) const;

    // O(log N) 查询指定轨道在精确时间戳 ts_ms 下的全部数据记录（零载荷拷贝）
    std::vector<DataRecord> QueryRecordsAtTimestamp(DataType data_type,
                                                    const std::string& topic,
                                                    int64_t ts_ms) const;

    JsonValue SummaryToJson() const;

    // 快速估算当前仓库总内存（O(1)，供状态栏低开销读取）
    uint64_t ApproxMemoryBytes() const;

    // 精确采集仓库明细并将 payload 指针并入全局去重集合（用于 Debug Memory 标签页与探针）
    void CollectMemoryStats(StorageAreaStats& out_area,
                            std::unordered_set<const DataPayload*>& seen_payloads,
                            uint64_t& out_dedup_payload_bytes,
                            int64_t& out_total_payload_refs) const;

private:
    struct TopicBucket {
        TopicDescriptor desc;
        std::vector<DataRecord> records;    // 按 data_ts_ms 升序存储（允许同毫秒多条；全库唯一载荷存储）
        std::vector<int64_t> unique_timestamps;  // 严格升序去重时间戳索引，供 Tracks 时间轴高速投影
        // 仅用于 TextLog 轨道的轻量下标索引（只存主数组下标，不复制任何日志载荷）：
        // - tagged_indices 记录全部带非空 tag 的日志下标（供 "Tagged" 过滤器零拷贝二分查询）
        // - tag_indices 按原始 tag 分组记录下标（供单 tag 过滤器零拷贝二分查询）
        std::vector<size_t> tagged_indices;
        std::map<std::string, std::vector<size_t>> tag_indices;
        uint64_t structure_revision = 0;
        uint64_t payload_bytes = 0;
    };

    void InsertRecordLocked(DataRecord record);
    bool MatchesFilter(const TopicBucket& bucket, const std::string& filter) const;

    mutable std::mutex mutex_;
    std::map<TopicKey, TopicBucket> buckets_;
    std::map<TopicKey, int64_t> decay_overrides_;
    std::map<std::string, int64_t> topic_only_decay_overrides_;
    uint64_t store_generation_ = 1;
    bool has_data_ = false;
    int64_t start_ts_ms_ = 0;
    int64_t loaded_end_ts_ms_ = 0;
    int64_t ready_until_ts_ms_ = 0;
    int64_t total_records_ = 0;
    uint64_t approx_payload_bytes_ = 0;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STORAGE_TIMELINE_STORE_H_
