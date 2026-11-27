#ifndef ROBOT_REPLAY_CORE_STORAGE_DUAL_BUFFER_LOADER_H_
#define ROBOT_REPLAY_CORE_STORAGE_DUAL_BUFFER_LOADER_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"
#include "core/storage/timeline_store.h"

namespace robot_replay {

// 双层滑动重排 Buffer 配置参数
struct DualBufferConfig {
    size_t front_window_capacity = 64;   // 前台小容量重排窗口大小（条数）
    double flush_ratio = 0.8;            // 每次推出前 80% 已排序安全数据，保留尾部 20% 吸收后续轻微乱序
    size_t read_batch_per_file = 12;     // 每轮从单个文件读取的记录数
    int64_t throttle_delay_ms = 8;       // 可选温和节流，方便在 UI 中直观观察边加载边播放效果（测试可设 0）
};

// 双层 Buffer 运行态统计探针数据
struct BufferStats {
    bool running = false;
    bool finished = false;
    int64_t files_opened = 0;
    int64_t records_read = 0;
    int64_t records_committed = 0;
    int64_t reorder_flushes = 0;
    int64_t out_of_order_fixed = 0;
    int64_t watermark_ts_ms = 0;
    std::string active_directory;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("running", running);
        root.SetField("finished", finished);
        root.SetField("files_opened", files_opened);
        root.SetField("records_read", records_read);
        root.SetField("records_committed", records_committed);
        root.SetField("reorder_flushes", reorder_flushes);
        root.SetField("out_of_order_fixed", out_of_order_fixed);
        root.SetField("watermark_ts_ms", watermark_ts_ms);
        root.SetField("active_directory", active_directory);
        return root;
    }
};

// 异步双层滑动重排加载器：
// - 后台线程并行/轮询读取目录内匹配解析器的多份日志文件进后备 Buffer；
// - 前台小容量排序窗口满载后排序，推出前 80% 安全有序数据进入 TimelineStore，
//   保留后 20% 与下一批新数据合并重排，自然纠正相邻数帧的轻微乱序；
// - Stop() 立即中止后台线程并清空双 Buffer，保证下次重新播放与首次行为完全一致。
class DualBufferLoader {
public:
    using ProgressCallback = std::function<void(const BufferStats&)>;

    explicit DualBufferLoader(TimelineStore& store, DualBufferConfig config = {});
    ~DualBufferLoader();

    // 启动后台异步加载（仅在用户点击 Play 时调用，选目录时绝不预加载）
    bool Start(const std::filesystem::path& directory, ProgressCallback on_progress = nullptr);

    // 停止后台线程并彻底清理内部后备与前台 Buffer
    void StopAndReset();

    bool IsRunning() const { return running_.load(); }
    bool IsFinished() const { return finished_.load(); }
    BufferStats GetStats() const;

private:
    void WorkerLoop(std::filesystem::path directory, ProgressCallback on_progress);

    TimelineStore& store_;
    DualBufferConfig config_;

    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> finished_{false};
    std::thread worker_;

    mutable std::mutex stats_mutex_;
    BufferStats stats_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STORAGE_DUAL_BUFFER_LOADER_H_
