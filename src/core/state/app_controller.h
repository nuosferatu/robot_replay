#ifndef ROBOT_REPLAY_CORE_STATE_APP_CONTROLLER_H_
#define ROBOT_REPLAY_CORE_STATE_APP_CONTROLLER_H_

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>

#include "core/api/command_registry.h"
#include "core/api/probe_registry.h"
#include "core/api/trace_buffer.h"
#include "core/playback/playback_controller.h"
#include "core/state/app_state.h"
#include "core/storage/config_store.h"

namespace robot_replay {

// 核心应用状态的中枢协调器：统一持有 CommandRegistry、ProbeRegistry 与 TraceBuffer，
// 确保 UI 操作与未来 AI / MCP 调用共享同一套执行与观测入口。
class AppController {
public:
    using StateChangeCallback = std::function<void(const AppState&)>;

    explicit AppController(DualBufferConfig buffer_config = {},
                           std::filesystem::path config_dir = {});

    const AppState& GetState() const { return state_; }

    PlaybackController& Playback() { return playback_; }
    const PlaybackController& Playback() const { return playback_; }

    // 周期驱动回放时钟（由应用层定时器定期调用）
    void TickPlayback(int64_t wall_dt_ms);

    CommandRegistry& Commands() { return commands_; }
    const CommandRegistry& Commands() const { return commands_; }

    ProbeRegistry& Probes() { return probes_; }
    const ProbeRegistry& Probes() const { return probes_; }

    TraceBuffer& Trace() { return trace_; }
    const TraceBuffer& Trace() const { return trace_; }

    CommandResult ExecuteCommand(const std::string& name,
                                 const JsonValue& args = JsonValue::MakeObject());

    ProbeResult QueryProbe(const std::string& name,
                           const JsonValue& query = JsonValue::MakeObject()) const;

    uint64_t AddStateListener(StateChangeCallback callback);
    void RemoveStateListener(uint64_t listener_id);

private:
    void InitializeFromConfigStore();
    void ApplyWorkspaceConfig(const WorkspaceConfig& ws);
    WorkspaceConfig CaptureWorkspaceConfig() const;
    AppPreferences CapturePreferences() const;
    void PersistPreferences() const;
    void PersistActiveWorkspace() const;
    std::string MakeUniqueRendererName(const std::string& base_name) const;
    void TouchRecentDirectory(const std::string& path);

    void RegisterBuiltinCommands();
    void RegisterBuiltinProbes();
    void NotifyStateChanged();

    AppState state_;
    PlaybackController playback_;
    ConfigStore config_store_;
    CommandRegistry commands_;
    ProbeRegistry probes_;
    TraceBuffer trace_;

    uint64_t next_renderer_seq_ = 1;
    uint64_t next_listener_id_ = 1;
    std::map<uint64_t, StateChangeCallback> listeners_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STATE_APP_CONTROLLER_H_
