#ifndef ROBOT_REPLAY_CORE_PLAYBACK_PLAYBACK_CONTROLLER_H_
#define ROBOT_REPLAY_CORE_PLAYBACK_PLAYBACK_CONTROLLER_H_

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/snapshot.h"
#include "core/storage/dual_buffer_loader.h"
#include "core/storage/staging_queue.h"
#include "core/storage/timeline_store.h"
#include "core/workspace/simulation_workspace.h"

namespace robot_replay {

// 播放状态枚举
enum class PlaybackStatus {
    Stopped,
    Playing,
    Paused
};

inline std::string PlaybackStatusToString(PlaybackStatus status) {
    switch (status) {
        case PlaybackStatus::Stopped:
            return "stopped";
        case PlaybackStatus::Playing:
            return "playing";
        case PlaybackStatus::Paused:
            return "paused";
    }
    return "stopped";
}

// 播放控制器只读状态快照（供 UI 绑定与 AI 探针观测）
struct PlaybackState {
    std::string log_directory;
    PlaybackStatus status = PlaybackStatus::Stopped;
    bool has_data = false;
    bool loading = false;
    bool loading_paused = false;
    bool loading_finished = false;
    std::string async_load_mode = "full_speed";

    int64_t start_ts_ms = 0;
    int64_t current_ts_ms = 0;
    int64_t max_viewed_ts_ms = 0;     // 回放游标实际到达过的最远时间戳（驱动日志视图追加上限，不受后台加载/模拟推进影响）
    int64_t max_played_ts_ms = 0;     // 已生成快照并可自由回看的最远时间戳（同步于模拟投喂进度）
    int64_t sim_cursor_ts_ms = 0;     // 阶段二统一分发闸门当前推进时间戳（不超过阶段一加载水位线）
    int64_t loaded_end_ts_ms = 0;     // 阶段一后台当前已加载到的最靠后时间戳
    int64_t ready_until_ts_ms = 0;    // 阶段一双 Buffer 重排后的安全可投喂水位线

    std::string feed_mode = FEED_MODE_FOLLOW_PLAYBACK;  // 当前会话投喂模式
    std::string sim_speed = "1x";                       // 固定模拟模式下的设定速率
    int64_t staging_queue_records = 0;                  // 待分发队列中尚未放行的记录数
    uint64_t approx_memory_bytes = 0;                   // 待分发队列 + 快照仓库的近似内存字节数

    std::string target_speed = "1x";  // 目标速度档位字符串（如 0.1x ~ 128x / MAX）
    std::string last_normal_speed = "1x";  // 最近一次使用的常规速度档位（关闭 MAX 后恢复至此档位）
    double actual_speed = 0.0;            // 实际回放速度浮点数
    std::string actual_speed_text = "0.0x";      // 实际回放速度展示字符串
    double actual_sim_speed = 0.0;        // 实际模拟投喂速度（待分发队列下发至 Workspace 的速率）
    std::string actual_sim_speed_text = "0.0x";  // 实际模拟速度展示字符串
    std::string step_filter = "any";      // 单步过滤类型（any 或快照中的具体 Topic / 数据类型）

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("log_directory", log_directory);
        root.SetField("status", PlaybackStatusToString(status));
        root.SetField("has_data", has_data);
        root.SetField("loading", loading);
        root.SetField("loading_paused", loading_paused);
        root.SetField("loading_finished", loading_finished);
        root.SetField("async_load_mode", async_load_mode);
        root.SetField("start_ts_ms", start_ts_ms);
        root.SetField("current_ts_ms", current_ts_ms);
        root.SetField("max_viewed_ts_ms", max_viewed_ts_ms);
        root.SetField("max_played_ts_ms", max_played_ts_ms);
        root.SetField("sim_cursor_ts_ms", sim_cursor_ts_ms);
        root.SetField("loaded_end_ts_ms", loaded_end_ts_ms);
        root.SetField("ready_until_ts_ms", ready_until_ts_ms);
        root.SetField("feed_mode", feed_mode);
        root.SetField("sim_speed", sim_speed);
        root.SetField("staging_queue_records", staging_queue_records);
        root.SetField("approx_memory_bytes", static_cast<int64_t>(approx_memory_bytes));
        root.SetField("target_speed", target_speed);
        root.SetField("last_normal_speed", last_normal_speed);
        root.SetField("actual_speed", actual_speed);
        root.SetField("actual_speed_text", actual_speed_text);
        root.SetField("actual_sim_speed", actual_sim_speed);
        root.SetField("actual_sim_speed_text", actual_sim_speed_text);
        root.SetField("step_filter", step_filter);
        return root;
    }
};

// 独立解耦的回放控制器（零 UI/OpenGL 依赖）：
// 严格遵守“选目录不预加载、Play 启动异步双 Buffer 边载边播、Stop 彻底清缓存”的生命周期。
class PlaybackController {
public:
    using ChangeCallback = std::function<void()>;
    using SessionFactory = std::function<LoadSessionOptions()>;

    explicit PlaybackController(DualBufferConfig buffer_config = {});
    ~PlaybackController();

    void SetChangeCallback(ChangeCallback callback) { on_changed_ = std::move(callback); }
    void SetSessionFactory(SessionFactory factory) { session_factory_ = std::move(factory); }

    // 选择日志目录：仅记录路径，绝不触发任何预加载或显示动作
    bool SetDirectory(const std::string& directory);

    // 清空当前日志目录（若正在播放或暂停会先彻底停止并清缓存）
    void ClearDirectory();

    // 开始/继续播放：若从 Stopped 启动，先清缓存再拉起后台异步双 Buffer 加载
    bool Play();

    // 暂停推进（保持已加载数据与快照区间供拖动、单步回看）
    void Pause();

    // 停止播放并彻底清空所有预加载 Buffer、TimelineStore 与快照状态
    void Stop();

    // 跳转到指定毫秒（允许在已播快照区间 [start_ts_ms, max_played_ts_ms] 内任意回看）
    bool Seek(int64_t target_ts_ms);

    // 按当前 step_filter 前进/后退一帧快照（若处于 Stopped 状态会自动先启动加载）
    bool StepNext();
    bool StepPrev();

    // 设置目标速度档位字符串（如 0.1x ~ 128x / MAX）
    bool SetTargetSpeed(const std::string& speed_label);

    // 设置关闭 MAX 模式后要恢复的常规速度档位（启动恢复偏好时使用）
    bool SetLastNormalSpeed(const std::string& speed_label);

    // 设置单步类型过滤（any 或具体 Topic / 数据类型）
    void SetStepFilter(const std::string& filter);

    // 设置异步增量数据加载模式（全速加载 / 自适应按需加载；支持在播放或暂停期间即时切换生效）
    void SetAsyncLoadMode(AsyncLoadMode mode);
    AsyncLoadMode GetAsyncLoadMode() const { return async_load_mode_; }

    // 外部时钟周期驱动（wall_dt_ms 为距上次 Tick 的墙钟毫秒间隔）
    void Tick(int64_t wall_dt_ms);

    const PlaybackState& GetState() const { return state_; }
    const WorldSnapshot& GetCurrentSnapshot() const { return current_snapshot_; }

    const TimelineStore& Store() const { return store_; }
    TimelineStore& Store() { return store_; }
    const OrderedStagingQueue& StagingQueue() const { return staging_queue_; }
    BufferStats GetBufferStats() const { return loader_.GetStats(); }

    // 采集待分发队列与快照仓库的联合去重内存明细（共用 payload 仅计一次物理内存）
    CombinedMemoryStats GetMemoryStats() const;

    // 列出当前快照中可选的单步目标列表（始终以 "any" 开头，后接已出现的所有 Topic）
    std::vector<std::string> ListStepOptions() const;

private:
    enum class FeedMode { FollowPlayback, FixedSpeed };

    void SyncBoundsFromPipeline();
    AdaptiveLoadBudget BuildAdaptiveLoadBudget() const;
    void SyncAdaptiveLoadBudget();
    bool EmitThroughGateUpTo(int64_t target_ts_ms);
    void RefreshSnapshotAt(int64_t ts_ms);
    void TeardownWorkspaceSession();
    void FlushPendingInitLogs(int64_t anchor_ts_ms);
    void UpdateActualSpeedMetrics(int64_t wall_dt_ms, int64_t advanced_data_ms);
    void UpdateActualSimSpeedMetrics(int64_t wall_dt_ms, int64_t advanced_sim_ms);
    static bool ParseSpeedLabel(const std::string& label, double& out_multiplier, bool& out_is_max);
    static std::string FormatSpeedText(double speed);

    OrderedStagingQueue staging_queue_;
    TimelineStore store_;
    DualBufferLoader loader_;
    PlaybackState state_;
    WorldSnapshot current_snapshot_;
    ChangeCallback on_changed_;
    SessionFactory session_factory_;

    // 会话级仿真实例（存活于 Play -> Stop 全程，支持异步算法线程任意时刻安全调用 Publish）
    std::atomic<bool> session_active_{false};
    std::atomic<uint64_t> async_publish_seq_{0};
    std::atomic<int64_t> sim_cursor_atomic_ts_ms_{0};
    uint64_t last_seen_async_seq_ = 0;
    std::mutex pending_init_logs_mutex_;
    std::vector<DataRecord> pending_init_logs_;
    std::unique_ptr<SimulationContext> active_sim_ctx_;
    std::unique_ptr<ISimulationWorkspace> active_workspace_;

    // 阶段二统一分发闸门配置与时钟状态
    FeedMode feed_mode_ = FeedMode::FollowPlayback;
    double fixed_sim_multiplier_ = 1.0;
    bool fixed_sim_is_max_ = false;
    int64_t sim_cursor_ts_ms_ = 0;
    double fractional_sim_ms_ = 0.0;

    double target_multiplier_ = 1.0;
    bool is_max_speed_ = false;
    double fractional_data_ms_ = 0.0;
    AsyncLoadMode async_load_mode_ = AsyncLoadMode::FullSpeed;
    int64_t step_demand_ts_ms_ = 0;

    // 低频实际速度统计窗口（每 300ms 分别刷新回放速度与模拟投喂速度）
    int64_t speed_window_wall_ms_ = 0;
    int64_t speed_window_data_ms_ = 0;
    int64_t sim_speed_window_wall_ms_ = 0;
    int64_t sim_speed_window_data_ms_ = 0;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_PLAYBACK_PLAYBACK_CONTROLLER_H_
