#ifndef ROBOT_REPLAY_CORE_STORAGE_DUAL_BUFFER_LOADER_H_
#define ROBOT_REPLAY_CORE_STORAGE_DUAL_BUFFER_LOADER_H_

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"
#include "core/storage/staging_queue.h"
#include "core/workspace/simulation_workspace.h"

namespace robot_replay {

// 阶段一异步增量数据加载模式（全局偏好）：
// - FullSpeed：启动播放后全速在后台加载并重排整份日志；
// - Adaptive：根据回放与仿真中推进更快的一方动态调整前瞻缓冲窗口，够用时休眠暂停，不足时按需加载一批。
enum class AsyncLoadMode { FullSpeed, Adaptive };

inline std::string AsyncLoadModeToString(AsyncLoadMode mode) {
    switch (mode) {
        case AsyncLoadMode::FullSpeed:
            return "full_speed";
        case AsyncLoadMode::Adaptive:
            return "adaptive";
    }
    return "full_speed";
}

inline bool TryParseAsyncLoadMode(const std::string& text, AsyncLoadMode& out_mode) {
    if (text == "full_speed") {
        out_mode = AsyncLoadMode::FullSpeed;
        return true;
    }
    if (text == "adaptive") {
        out_mode = AsyncLoadMode::Adaptive;
        return true;
    }
    return false;
}

// 后台加载器的动态自适应预算（由 PlaybackController 按回放/仿真速率实时下发）
struct AdaptiveLoadBudget {
    AsyncLoadMode mode = AsyncLoadMode::FullSpeed;
    bool unlimited = true;               // 全速模式或驱动方处于 MAX 档位时置 true（不限流）
    bool has_target = false;             // 首帧尚未就绪前为 false，由加载器按首条记录 + initial_lookahead_ms 兜底
    int64_t resume_watermark_ts_ms = 0;  // 低水位：已提交安全水位低于该值时唤醒加载
    int64_t target_watermark_ts_ms = 0;  // 高水位：已提交安全水位达到该值后暂停休眠
    int64_t initial_lookahead_ms = 4000; // 首个 Tick 同步前用于防止过冲加载整份日志的默认前瞻窗口
};

// 单次播放会话携带的工作区参数与 C++ 仿真实例（由 PlaybackController 在 Play -> Stop 期间持有）
struct LoadSessionOptions {
    JsonValue workspace_config = JsonValue::MakeObject();
    std::unique_ptr<ISimulationWorkspace> workspace;
};

// 双层滑动重排 Buffer 配置参数
struct DualBufferConfig {
    size_t front_window_capacity = 256;  // 前台小容量重排窗口大小（条数）
    double flush_ratio = 0.8;            // 每次推出前 80% 已排序安全数据，保留尾部 20% 吸收后续轻微乱序
    size_t read_batch_per_file = 64;     // 每轮从单个文件批量预读的记录数
    int64_t throttle_delay_ms = 0;       // 后台加载节流间隔（默认 0ms 全速按时间前沿对齐读取）
};

// 双层 Buffer 运行态统计探针数据
struct BufferStats {
    bool running = false;
    bool finished = false;
    bool adaptive_paused = false;
    std::string load_mode = "full_speed";
    int64_t adaptive_target_ts_ms = 0;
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
        root.SetField("adaptive_paused", adaptive_paused);
        root.SetField("load_mode", load_mode);
        root.SetField("adaptive_target_ts_ms", adaptive_target_ts_ms);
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

// 阶段一异步全速双层滑动重排加载器：
// - 后台线程全速读取目录内所有已启用解析器的日志文件进后备 Buffer；
// - 前台小容量排序窗口满载后排序，推出前 80% 安全有序数据进入 OrderedStagingQueue（待分发队列），
//   保留后 20% 吸收后续局部乱序；
// - 不直接触碰 TimelineStore 与 ISimulationWorkspace，由阶段二统一分发闸门按节拍放行；
// - Stop() 立即中止后台线程并清空双 Buffer，保证二次播放行为与首次完全一致。
class DualBufferLoader {
public:
    using ProgressCallback = std::function<void(const BufferStats&)>;

    explicit DualBufferLoader(OrderedStagingQueue& staging_queue, DualBufferConfig config = {});
    ~DualBufferLoader();

    // 启动后台异步全速加载（仅在用户点击 Play 时调用，选目录时绝不预加载）
    bool Start(const std::filesystem::path& directory,
               JsonValue workspace_config = JsonValue::MakeObject(),
               ProgressCallback on_progress = nullptr);

    // 动态更新异步加载模式与自适应前瞻预算（线程安全，立即唤醒或放行后台加载线程）
    void UpdateAdaptiveBudget(const AdaptiveLoadBudget& budget);

    // 停止后台线程并彻底清理内部后备与前台 Buffer
    void StopAndReset();

    bool IsRunning() const { return running_.load(); }
    bool IsFinished() const { return finished_.load(); }
    bool IsAdaptivePaused() const { return adaptive_paused_.load(); }
    BufferStats GetStats() const;

private:
    void WorkerLoop(std::filesystem::path directory,
                    JsonValue workspace_config,
                    ProgressCallback on_progress);

    OrderedStagingQueue& staging_queue_;
    DualBufferConfig config_;

    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> finished_{false};
    std::atomic<bool> adaptive_paused_{false};
    std::thread worker_;

    mutable std::mutex budget_mutex_;
    std::condition_variable budget_cv_;
    AdaptiveLoadBudget budget_;

    mutable std::mutex stats_mutex_;
    BufferStats stats_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STORAGE_DUAL_BUFFER_LOADER_H_
