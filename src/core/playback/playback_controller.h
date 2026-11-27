#ifndef ROBOT_REPLAY_CORE_PLAYBACK_PLAYBACK_CONTROLLER_H_
#define ROBOT_REPLAY_CORE_PLAYBACK_PLAYBACK_CONTROLLER_H_

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/snapshot.h"
#include "core/storage/dual_buffer_loader.h"
#include "core/storage/timeline_store.h"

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
    bool loading_finished = false;

    int64_t start_ts_ms = 0;
    int64_t current_ts_ms = 0;
    int64_t max_played_ts_ms = 0;     // 已播放并落入快照区间的最远时间戳
    int64_t loaded_end_ts_ms = 0;     // 后台当前已加载到的最靠后时间戳
    int64_t ready_until_ts_ms = 0;    // 双 Buffer 安全可播放水位线

    std::string target_speed = "1x";  // 目标速度档位字符串（如 0.1x ~ 128x / MAX）
    std::string last_normal_speed = "1x";  // 最近一次使用的常规速度档位（关闭 MAX 后恢复至此档位）
    double actual_speed = 0.0;        // 实际播放速度浮点数
    std::string actual_speed_text = "0.0x";  // 保留一位小数带小写 x 的展示字符串
    std::string step_filter = "any";  // 单步过滤类型（any 或快照中的具体 Topic / 数据类型）

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("log_directory", log_directory);
        root.SetField("status", PlaybackStatusToString(status));
        root.SetField("has_data", has_data);
        root.SetField("loading", loading);
        root.SetField("loading_finished", loading_finished);
        root.SetField("start_ts_ms", start_ts_ms);
        root.SetField("current_ts_ms", current_ts_ms);
        root.SetField("max_played_ts_ms", max_played_ts_ms);
        root.SetField("loaded_end_ts_ms", loaded_end_ts_ms);
        root.SetField("ready_until_ts_ms", ready_until_ts_ms);
        root.SetField("target_speed", target_speed);
        root.SetField("last_normal_speed", last_normal_speed);
        root.SetField("actual_speed", actual_speed);
        root.SetField("actual_speed_text", actual_speed_text);
        root.SetField("step_filter", step_filter);
        return root;
    }
};

// 独立解耦的回放控制器（零 UI/OpenGL 依赖）：
// 严格遵守“选目录不预加载、Play 启动异步双 Buffer 边载边播、Stop 彻底清缓存”的生命周期。
class PlaybackController {
public:
    using ChangeCallback = std::function<void()>;

    explicit PlaybackController(DualBufferConfig buffer_config = {});
    ~PlaybackController();

    void SetChangeCallback(ChangeCallback callback) { on_changed_ = std::move(callback); }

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

    // 外部时钟周期驱动（wall_dt_ms 为距上次 Tick 的墙钟毫秒间隔）
    void Tick(int64_t wall_dt_ms);

    const PlaybackState& GetState() const { return state_; }
    const WorldSnapshot& GetCurrentSnapshot() const { return current_snapshot_; }

    const TimelineStore& Store() const { return store_; }
    TimelineStore& Store() { return store_; }
    BufferStats GetBufferStats() const { return loader_.GetStats(); }

    // 列出当前快照中可选的单步目标列表（始终以 "any" 开头，后接已出现的所有 Topic）
    std::vector<std::string> ListStepOptions() const;

private:
    void SyncBoundsFromStore();
    void RefreshSnapshotAt(int64_t ts_ms);
    void UpdateActualSpeedMetrics(int64_t wall_dt_ms, int64_t advanced_data_ms);
    static bool ParseSpeedLabel(const std::string& label, double& out_multiplier, bool& out_is_max);
    static std::string FormatSpeedText(double speed);

    TimelineStore store_;
    DualBufferLoader loader_;
    PlaybackState state_;
    WorldSnapshot current_snapshot_;
    ChangeCallback on_changed_;

    double target_multiplier_ = 1.0;
    bool is_max_speed_ = false;
    double fractional_data_ms_ = 0.0;

    // 低频实际速度统计窗口（每 300ms 刷新一次实际播放速率）
    int64_t speed_window_wall_ms_ = 0;
    int64_t speed_window_data_ms_ = 0;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_PLAYBACK_PLAYBACK_CONTROLLER_H_
