#include "core/state/app_controller.h"

#include <algorithm>

namespace robot_replay {

namespace {

double ClampValue(double value, double low, double high) {
    return std::max(low, std::min(value, high));
}

}  // namespace

AppController::AppController(DualBufferConfig buffer_config, std::filesystem::path config_dir)
    : playback_(buffer_config), config_store_(std::move(config_dir)) {
    InitializeFromConfigStore();
    RegisterBuiltinCommands();
    RegisterBuiltinProbes();
    playback_.SetChangeCallback([this]() {
        NotifyStateChanged();
    });
    trace_.Record("system", "initialized", "AppController ready");
}

void AppController::TickPlayback(int64_t wall_dt_ms) {
    playback_.Tick(wall_dt_ms);
}

void AppController::InitializeFromConfigStore() {
    AppPreferences prefs;
    const bool loaded_prefs = config_store_.LoadPreferences(prefs);

    state_.theme = prefs.theme;
    state_.viewport.theme = prefs.theme;
    state_.icon_style = prefs.icon_style;
    state_.active_workspace = prefs.last_workspace.empty() ? "default" : prefs.last_workspace;
    state_.recent_log_directories = prefs.recent_log_directories;

    if (!prefs.last_normal_speed.empty()) {
        playback_.SetLastNormalSpeed(prefs.last_normal_speed);
    }
    if (!prefs.last_speed.empty()) {
        playback_.SetTargetSpeed(prefs.last_speed);
    }
    if (!prefs.last_log_directory.empty()) {
        // 仅恢复路径显示，严守“点击 Play 前不预加载”原则
        playback_.SetDirectory(prefs.last_log_directory);
        TouchRecentDirectory(prefs.last_log_directory);
    }

    WorkspaceConfig ws;
    if (!config_store_.LoadWorkspace(state_.active_workspace, ws)) {
        ws = ConfigStore::CreateDefaultWorkspaceConfig();
        ws.name = state_.active_workspace;
        config_store_.SaveWorkspace(ws);
    }
    ApplyWorkspaceConfig(ws);

    state_.available_workspaces = config_store_.ListWorkspaces();
    if (std::find(state_.available_workspaces.begin(),
                  state_.available_workspaces.end(),
                  state_.active_workspace) == state_.available_workspaces.end()) {
        state_.available_workspaces.push_back(state_.active_workspace);
    }

    if (config_store_.IsEnabled() && !loaded_prefs) {
        PersistPreferences();
    }
}

void AppController::ApplyWorkspaceConfig(const WorkspaceConfig& ws) {
    state_.active_workspace = ws.name.empty() ? "default" : ws.name;
    state_.viewport.coord_frame = ws.coord_frame;
    state_.default_camera = ws.default_camera;
    state_.camera = ws.default_camera;
    state_.camera_expanded = ws.camera_expanded;
    state_.left_panel_visible = ws.left_panel_visible;
    state_.left_panel_width = ws.left_panel_width;
    state_.right_panel_width = ws.right_panel_width;
    state_.status_bar_visible = ws.status_bar_visible;
    state_.debug_panel_visible = ws.debug_panel_visible;
    state_.renderers = ws.renderers;

    // 同步递增渲染器 ID 序列号，避免后续新增/复制渲染器产生重名 ID
    uint64_t max_seq = 0;
    for (auto& r : state_.renderers) {
        if (r.id.rfind("renderer_", 0) == 0) {
            try {
                const uint64_t num = std::stoull(r.id.substr(9));
                max_seq = std::max(max_seq, num);
            } catch (...) {
            }
        }
    }
    next_renderer_seq_ = std::max(next_renderer_seq_, max_seq + 1);
    for (auto& r : state_.renderers) {
        if (r.id.empty()) {
            r.id = "renderer_" + std::to_string(next_renderer_seq_++);
        }
    }
}

WorkspaceConfig AppController::CaptureWorkspaceConfig() const {
    WorkspaceConfig ws;
    ws.name = state_.active_workspace;
    ws.coord_frame = state_.viewport.coord_frame;
    ws.default_camera = state_.default_camera;
    ws.camera_expanded = state_.camera_expanded;
    ws.left_panel_visible = state_.left_panel_visible;
    ws.left_panel_width = state_.left_panel_width;
    ws.right_panel_width = state_.right_panel_width;
    ws.status_bar_visible = state_.status_bar_visible;
    ws.debug_panel_visible = state_.debug_panel_visible;
    ws.renderers = state_.renderers;
    return ws;
}

AppPreferences AppController::CapturePreferences() const {
    AppPreferences prefs;
    prefs.theme = state_.theme;
    prefs.icon_style = state_.icon_style;
    prefs.last_speed = playback_.GetState().target_speed;
    prefs.last_normal_speed = playback_.GetState().last_normal_speed;
    prefs.last_log_directory = playback_.GetState().log_directory;
    prefs.recent_log_directories = state_.recent_log_directories;
    prefs.last_workspace = state_.active_workspace;
    return prefs;
}

void AppController::PersistPreferences() const {
    config_store_.SavePreferences(CapturePreferences());
}

void AppController::PersistActiveWorkspace() const {
    config_store_.SaveWorkspace(CaptureWorkspaceConfig());
}

std::string AppController::MakeUniqueRendererName(const std::string& base_name) const {
    auto exists = [&](const std::string& candidate) {
        for (const auto& r : state_.renderers) {
            if (r.name == candidate) {
                return true;
            }
        }
        return false;
    };

    // 基础名称本身未被占用时直接使用；若已被占用则从 (1) 起逐个查找最小未占用编号
    if (!exists(base_name)) {
        return base_name;
    }

    for (int idx = 1; idx < 10000; ++idx) {
        const std::string candidate = base_name + "(" + std::to_string(idx) + ")";
        if (!exists(candidate)) {
            return candidate;
        }
    }
    return base_name + "(" + std::to_string(next_renderer_seq_) + ")";
}

void AppController::TouchRecentDirectory(const std::string& path) {
    if (path.empty()) {
        return;
    }

    auto& list = state_.recent_log_directories;
    list.erase(std::remove(list.begin(), list.end(), path), list.end());
    list.insert(list.begin(), path);
    constexpr size_t MAX_RECENT_DIRECTORIES = 20;
    if (list.size() > MAX_RECENT_DIRECTORIES) {
        list.resize(MAX_RECENT_DIRECTORIES);
    }
}

CommandResult AppController::ExecuteCommand(const std::string& name, const JsonValue& args) {
    const CommandResult result = commands_.Execute(name, args);

    if (result.ok) {
        // 按命令类别自动落盘全局偏好记忆（preferences.json）或当前工作区（workspaces/<name>.json）
        if (name == "ui.set_theme" || name == "ui.set_icon_style" ||
            name == "playback.set_speed" || name == "data.set_directory" ||
            name == "data.remove_recent_directory" || name == "workspace.select") {
            PersistPreferences();
        }
        if (name == "viewport.set_grid_visible" || name == "viewport.set_axes_visible" ||
            name == "viewport.set_coord_frame" || name == "viewport.save_default_camera" ||
            name.rfind("renderer.", 0) == 0 || name == "ui.set_left_panel_visible" ||
            name == "ui.set_status_bar_visible" || name == "ui.set_debug_panel_visible" ||
            name == "ui.set_panel_widths" || name == "ui.set_camera_expanded") {
            PersistActiveWorkspace();
        }
    }

    if (name != "system.clear_trace") {
        JsonValue detail = JsonValue::MakeObject();
        detail.SetField("args", args);
        detail.SetField("ok", result.ok);
        if (!result.ok) {
            detail.SetField("error", result.error_message);
        }

        const std::string summary = result.ok
                                        ? ("OK: " + name)
                                        : ("FAIL: " + name + " (" + result.error_message + ")");
        trace_.Record("command", name, summary, std::move(detail));
    }

    NotifyStateChanged();
    return result;
}

ProbeResult AppController::QueryProbe(const std::string& name, const JsonValue& query) const {
    return probes_.Query(name, query);
}

uint64_t AppController::AddStateListener(StateChangeCallback callback) {
    const uint64_t id = next_listener_id_++;
    listeners_.emplace(id, std::move(callback));
    return id;
}

void AppController::RemoveStateListener(uint64_t listener_id) {
    listeners_.erase(listener_id);
}

void AppController::NotifyStateChanged() {
    for (const auto& [id, callback] : listeners_) {
        if (callback) {
            callback(state_);
        }
    }
}

void AppController::RegisterBuiltinCommands() {
    commands_.RegisterCommand(
        CommandDescriptor{
            "viewport.set_grid_visible",
            "Show or hide the reference ground grid in the 3D OpenGL viewport.",
            {{"visible", "bool", "Whether the ground grid is visible.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("visible");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: visible");
            }

            state_.viewport.show_grid = *field->AsBool();
            for (auto& r : state_.renderers) {
                if (r.kind == RendererKind::Grid) {
                    r.enabled = state_.viewport.show_grid;
                }
            }
            state_.status_message = state_.viewport.show_grid
                                        ? "Reference grid enabled"
                                        : "Reference grid hidden";
            state_.status_level = "info";
            return CommandResult::Success(state_.viewport.ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "viewport.set_axes_visible",
            "Show or hide the XYZ origin coordinate axes in the 3D OpenGL viewport.",
            {{"visible", "bool", "Whether the origin axes are visible.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("visible");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: visible");
            }

            state_.viewport.show_axes = *field->AsBool();
            for (auto& r : state_.renderers) {
                if (r.kind == RendererKind::Axes) {
                    r.enabled = state_.viewport.show_axes;
                }
            }
            state_.status_message = state_.viewport.show_axes
                                        ? "Origin axes enabled"
                                        : "Origin axes hidden";
            state_.status_level = "info";
            return CommandResult::Success(state_.viewport.ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "viewport.set_coord_frame",
            "Switch active display coordinate frame between 'map' and 'base_link'.",
            {{"frame", "string", "Target frame name: 'map' or 'base_link'.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("frame");
            if (field == nullptr || !field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: frame");
            }

            CoordFrame parsed = CoordFrame::Map;
            if (!TryParseCoordFrame(*field->AsString(), parsed)) {
                return CommandResult::Failure("Invalid coordinate frame: " + *field->AsString());
            }

            state_.viewport.coord_frame = parsed;
            state_.status_message = "Coordinate frame switched to " + CoordFrameToString(parsed);
            state_.status_level = "info";
            return CommandResult::Success(state_.viewport.ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "viewport.set_camera",
            "Update 3D viewport orbit camera parameters (all fields optional).",
            {
                {"yaw_deg", "number", "Camera azimuth angle in degrees.", false},
                {"pitch_deg", "number", "Camera elevation angle in degrees (-89 to 89).", false},
                {"distance", "number", "Distance from camera to look-at target.", false},
                {"target_x", "number", "Look-at target X coordinate.", false},
                {"target_y", "number", "Look-at target Y coordinate.", false},
                {"target_z", "number", "Look-at target Z coordinate.", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            if (const auto* val = args.FindField("yaw_deg"); val && val->AsDouble()) {
                state_.camera.yaw_deg = *val->AsDouble();
            }
            if (const auto* val = args.FindField("pitch_deg"); val && val->AsDouble()) {
                state_.camera.pitch_deg = ClampValue(
                    *val->AsDouble(), MIN_CAMERA_PITCH_DEG, MAX_CAMERA_PITCH_DEG);
            }
            if (const auto* val = args.FindField("distance"); val && val->AsDouble()) {
                state_.camera.distance = ClampValue(
                    *val->AsDouble(), MIN_CAMERA_DISTANCE, MAX_CAMERA_DISTANCE);
            }
            if (const auto* val = args.FindField("target_x"); val && val->AsDouble()) {
                state_.camera.target_x = *val->AsDouble();
            }
            if (const auto* val = args.FindField("target_y"); val && val->AsDouble()) {
                state_.camera.target_y = *val->AsDouble();
            }
            if (const auto* val = args.FindField("target_z"); val && val->AsDouble()) {
                state_.camera.target_z = *val->AsDouble();
            }

            return CommandResult::Success(state_.camera.ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "viewport.reset_camera",
            "Reset the 3D viewport orbit camera to the active workspace's saved default view.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            state_.camera = state_.default_camera;
            state_.status_message = "Viewport camera reset";
            state_.status_level = "info";
            return CommandResult::Success(state_.camera.ToJson());
        }
    );

    // 将当前视口相机保存为当前工作区的新默认视角，并自动落盘至工作区配置文件
    commands_.RegisterCommand(
        CommandDescriptor{
            "viewport.save_default_camera",
            "Save the current 3D viewport camera pose as the active workspace's default view.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            state_.default_camera = state_.camera;
            state_.status_message = "Default view saved";
            state_.status_level = "info";
            return CommandResult::Success(state_.default_camera.ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_left_panel_visible",
            "Show or hide the left inspector panel.",
            {{"visible", "bool", "Whether the left panel is visible.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("visible");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: visible");
            }

            state_.left_panel_visible = *field->AsBool();

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("left_panel_visible", state_.left_panel_visible);
            return CommandResult::Success(std::move(payload));
        }
    );

    // 控制底部状态条显示或隐藏
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_status_bar_visible",
            "Show or hide the bottom status bar.",
            {{"visible", "bool", "Whether the bottom status bar is visible.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("visible");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: visible");
            }

            state_.status_bar_visible = *field->AsBool();

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("status_bar_visible", state_.status_bar_visible);
            return CommandResult::Success(std::move(payload));
        }
    );

    // 控制右侧调试与 AI 探针面板显示或隐藏
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_debug_panel_visible",
            "Show or hide the right debug and AI probe inspector panel.",
            {{"visible", "bool", "Whether the debug panel is visible.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("visible");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: visible");
            }

            state_.debug_panel_visible = *field->AsBool();

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("debug_panel_visible", state_.debug_panel_visible);
            return CommandResult::Success(std::move(payload));
        }
    );

    // 切换全局与视口主题（dark / light）
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_theme",
            "Switch UI and viewport color theme between 'dark' and 'light'.",
            {{"theme", "string", "Target theme name: 'dark' or 'light'.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("theme");
            if (field == nullptr || !field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: theme");
            }

            ThemeMode parsed = ThemeMode::Dark;
            if (!TryParseThemeMode(*field->AsString(), parsed)) {
                return CommandResult::Failure("Invalid theme mode: " + *field->AsString());
            }

            state_.theme = parsed;
            state_.viewport.theme = parsed;
            state_.status_message = "Theme switched to " + ThemeModeToString(parsed);
            state_.status_level = "info";

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("theme", ThemeModeToString(parsed));
            return CommandResult::Success(std::move(payload));
        }
    );

    // 切换应用图标显示样式（rounded 圆角矩形 / borderless 无边界）
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_icon_style",
            "Switch application icon presentation style between 'rounded' and 'borderless'.",
            {{"style", "string", "Target icon style: 'rounded' or 'borderless'.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("style");
            if (field == nullptr || !field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: style");
            }

            IconStyle parsed = IconStyle::Rounded;
            if (!TryParseIconStyle(*field->AsString(), parsed)) {
                return CommandResult::Failure("Invalid icon style: " + *field->AsString());
            }

            state_.icon_style = parsed;
            state_.status_message = "App icon style switched to " + IconStyleToString(parsed);
            state_.status_level = "info";

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("icon_style", IconStyleToString(parsed));
            return CommandResult::Success(std::move(payload));
        }
    );

    // 控制偏好设置窗口的打开或关闭
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_settings_window_open",
            "Open or close the application preferences window.",
            {{"open", "bool", "Whether the preferences window should be open.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("open");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: open");
            }

            state_.settings_window_open = *field->AsBool();

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("settings_window_open", state_.settings_window_open);
            return CommandResult::Success(std::move(payload));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_status",
            "Publish a status message and severity level to the custom status strip.",
            {
                {"message", "string", "Human-readable status text.", true},
                {"level", "string", "Severity level: info, warn, or error.", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* msg = args.FindField("message");
            if (msg == nullptr || !msg->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: message");
            }

            state_.status_message = *msg->AsString();
            if (const auto* lvl = args.FindField("level"); lvl && lvl->AsString()) {
                state_.status_level = *lvl->AsString();
            } else {
                state_.status_level = "info";
            }

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("status_message", state_.status_message);
            payload.SetField("status_level", state_.status_level);
            return CommandResult::Success(std::move(payload));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "system.clear_trace",
            "Clear all recorded diagnostic trace events in the internal ring buffer.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            trace_.Clear();
            return CommandResult::Success();
        }
    );

    // -------------------- M1 数据目录、回放控制与渲染器管理命令 --------------------

    commands_.RegisterCommand(
        CommandDescriptor{
            "data.set_directory",
            "Select a local log directory without triggering preload until playback starts.",
            {{"path", "string", "Absolute or relative path to the log directory.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("path");
            if (field == nullptr || !field->AsString().has_value() || field->AsString()->empty()) {
                return CommandResult::Failure("Missing non-empty string parameter: path");
            }

            const std::string path = *field->AsString();
            if (!playback_.SetDirectory(path)) {
                return CommandResult::Failure("Failed to set log directory");
            }

            TouchRecentDirectory(path);
            state_.status_message = "Log directory selected";
            state_.status_level = "info";
            return CommandResult::Success(playback_.GetState().ToJson());
        }
    );

    // 删除单条历史日志目录记录
    commands_.RegisterCommand(
        CommandDescriptor{
            "data.remove_recent_directory",
            "Remove a directory entry from the persisted recent log directory history.",
            {{"path", "string", "Directory path to remove from history.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("path");
            if (field == nullptr || !field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: path");
            }

            const std::string target = *field->AsString();
            auto& list = state_.recent_log_directories;
            const auto it = std::find(list.begin(), list.end(), target);
            if (it == list.end()) {
                return CommandResult::Failure("Directory not found in recent history");
            }

            const size_t removed_idx = static_cast<size_t>(std::distance(list.begin(), it));
            list.erase(it);

            // 若删除的是当前选中的日志目录，自动切换到它下方的条目；全部删空后清空当前目录
            if (playback_.GetState().log_directory == target) {
                if (list.empty()) {
                    playback_.ClearDirectory();
                } else {
                    const size_t next_idx = std::min(removed_idx, list.size() - 1);
                    playback_.SetDirectory(list[next_idx]);
                }
            }

            return CommandResult::Success();
        }
    );

    // 切换当前 Workspace（自动先保存旧 Workspace，再加载目标 Workspace）
    commands_.RegisterCommand(
        CommandDescriptor{
            "workspace.select",
            "Switch active workspace configuration file.",
            {{"name", "string", "Workspace name (without .json extension).", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("name");
            if (field == nullptr || !field->AsString().has_value() || field->AsString()->empty()) {
                return CommandResult::Failure("Missing non-empty string parameter: name");
            }

            const std::string target = *field->AsString();
            PersistActiveWorkspace();

            WorkspaceConfig ws;
            if (!config_store_.LoadWorkspace(target, ws)) {
                ws = ConfigStore::CreateDefaultWorkspaceConfig();
                ws.name = target;
                config_store_.SaveWorkspace(ws);
            }
            ApplyWorkspaceConfig(ws);
            state_.available_workspaces = config_store_.ListWorkspaces();
            if (std::find(state_.available_workspaces.begin(),
                          state_.available_workspaces.end(),
                          state_.active_workspace) == state_.available_workspaces.end()) {
                state_.available_workspaces.push_back(state_.active_workspace);
            }

            state_.status_message = "Workspace switched to " + state_.active_workspace;
            state_.status_level = "info";
            return CommandResult::Success(state_.ToJson());
        }
    );

    // 更新并保存左右可停靠边栏宽度
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_panel_widths",
            "Update persisted left and/or right dockable panel widths.",
            {
                {"left_width", "int", "Left sidebar width in pixels.", false},
                {"right_width", "int", "Right dock width in pixels.", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            if (const auto* v = args.FindField("left_width"); v && v->AsInt()) {
                state_.left_panel_width = static_cast<int>(ClampValue(
                    static_cast<double>(*v->AsInt()),
                    static_cast<double>(MIN_LEFT_PANEL_WIDTH),
                    static_cast<double>(MAX_LEFT_PANEL_WIDTH)
                ));
            }
            if (const auto* v = args.FindField("right_width"); v && v->AsInt()) {
                state_.right_panel_width = static_cast<int>(ClampValue(
                    static_cast<double>(*v->AsInt()),
                    static_cast<double>(MIN_RIGHT_PANEL_WIDTH),
                    static_cast<double>(MAX_RIGHT_PANEL_WIDTH)
                ));
            }

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("left_panel_width", state_.left_panel_width);
            payload.SetField("right_panel_width", state_.right_panel_width);
            return CommandResult::Success(std::move(payload));
        }
    );

    // 更新并保存左侧 Camera 信息条的展开/折叠状态
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_camera_expanded",
            "Expand or collapse the Camera info section in the sidebar.",
            {{"expanded", "bool", "Whether the Camera section is expanded.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("expanded");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: expanded");
            }

            state_.camera_expanded = *field->AsBool();
            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("camera_expanded", state_.camera_expanded);
            return CommandResult::Success(std::move(payload));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "playback.play",
            "Start or resume playback (triggers async dual-buffer loading when starting from stopped).",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            if (!playback_.Play()) {
                return CommandResult::Failure(
                    "Cannot start playback: log directory is missing or unreadable");
            }
            state_.status_message = "Playing";
            state_.status_level = "info";
            return CommandResult::Success(playback_.GetState().ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "playback.pause",
            "Pause playback while preserving loaded snapshots for scrubbing and stepping.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            playback_.Pause();
            state_.status_message = "Paused";
            state_.status_level = "info";
            return CommandResult::Success(playback_.GetState().ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "playback.stop",
            "Stop playback and clear all preloaded buffers and cached snapshots.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            playback_.Stop();
            state_.status_message = "Stopped (cache cleared)";
            state_.status_level = "info";
            return CommandResult::Success(playback_.GetState().ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "playback.seek",
            "Seek to a millisecond timestamp within the played snapshot interval.",
            {{"timestamp_ms", "int", "Target timestamp in milliseconds.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("timestamp_ms");
            if (field == nullptr || !field->AsInt().has_value()) {
                return CommandResult::Failure("Missing integer parameter: timestamp_ms");
            }

            if (!playback_.Seek(*field->AsInt())) {
                return CommandResult::Failure("Seek failed: no loaded data available");
            }
            return CommandResult::Success(playback_.GetState().ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "playback.step_next",
            "Step forward to the next snapshot matching the active step filter.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            if (!playback_.StepNext()) {
                return CommandResult::Failure("No next frame available for current step filter");
            }
            return CommandResult::Success(playback_.GetState().ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "playback.step_prev",
            "Step backward to the previous snapshot matching the active step filter.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            if (!playback_.StepPrev()) {
                return CommandResult::Failure("No previous frame available for current step filter");
            }
            return CommandResult::Success(playback_.GetState().ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "playback.set_speed",
            "Set target playback speed label (e.g. '0.1x', '1x', '2x', '4x', '8x', '16x', '32x', '64x', '128x', 'MAX').",
            {{"speed", "string", "Target speed label.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("speed");
            if (field == nullptr || !field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: speed");
            }

            if (!playback_.SetTargetSpeed(*field->AsString())) {
                return CommandResult::Failure("Invalid speed label: " + *field->AsString());
            }
            return CommandResult::Success(playback_.GetState().ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "playback.set_step_filter",
            "Set step filter to 'any' or a specific topic/data type present in snapshots.",
            {{"filter", "string", "Step filter name.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("filter");
            if (field == nullptr || !field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: filter");
            }

            playback_.SetStepFilter(*field->AsString());
            return CommandResult::Success(playback_.GetState().ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "channel.set_decay",
            "Configure display decay window in milliseconds for a topic (0 = keep forever).",
            {
                {"topic", "string", "Target topic name.", true},
                {"decay_ms", "int", "Decay window in milliseconds.", true}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* topic = args.FindField("topic");
            const JsonValue* decay = args.FindField("decay_ms");
            if (topic == nullptr || !topic->AsString().has_value() ||
                decay == nullptr || !decay->AsInt().has_value()) {
                return CommandResult::Failure("Missing topic or decay_ms parameter");
            }

            playback_.Store().SetTopicDecayWindow(*topic->AsString(), *decay->AsInt());
            return CommandResult::Success(playback_.Store().SummaryToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "renderer.add",
            "Add a new layer renderer (grid, axes, point_cloud, pose, or log_view) to the sidebar.",
            {
                {"kind", "string", "Renderer kind: grid, axes, point_cloud, pose, or log_view.", true},
                {"name", "string", "Optional display name.", false},
                {"topic", "string", "Optional bound topic.", false},
                {"sync_pose_type", "string", "Optional sync pose type: None, pose_2d, or pose_3d.", false},
                {"sync_pose_topic", "string", "Optional pose topic for map synchronization.", false},
                {"color_name", "string", "Optional color preset.", false},
                {"point_size", "number", "Optional point size, arrow scale, or axis length.", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* kind_field = args.FindField("kind");
            if (kind_field == nullptr || !kind_field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: kind");
            }

            RendererKind kind = RendererKind::PointCloud;
            if (!TryParseRendererKind(*kind_field->AsString(), kind)) {
                return CommandResult::Failure("Invalid renderer kind: " + *kind_field->AsString());
            }

            RendererConfig cfg;
            cfg.id = "renderer_" + std::to_string(next_renderer_seq_++);
            cfg.kind = kind;
            cfg.enabled = true;
            cfg.expanded = true;

            if (kind == RendererKind::Grid) {
                cfg.name = MakeUniqueRendererName("Grid");
                cfg.color_name = "gray";
                cfg.grid_resolution = 1.0;
                cfg.grid_subdivisions = 5;
                cfg.grid_major_cells = 8;
            } else if (kind == RendererKind::Axes) {
                cfg.name = MakeUniqueRendererName("Axes");
                cfg.axes_style = "rgb";
                cfg.color_name = "cyan";
                cfg.axis_x_color = "red";
                cfg.axis_y_color = "green";
                cfg.axis_z_color = "blue";
                cfg.point_size = 2.5f;
            } else if (kind == RendererKind::PointCloud) {
                // 新增点云渲染器默认 topic、pose type 与 pose topic 一律为空（即 None）
                cfg.name = MakeUniqueRendererName("Point Cloud");
                cfg.topic.clear();
                cfg.sync_pose_type.clear();
                cfg.sync_pose_topic.clear();
                cfg.color_name = "cyan";
                cfg.point_size = 3.0f;
            } else if (kind == RendererKind::Pose) {
                cfg.name = MakeUniqueRendererName("Pose");
                cfg.topic.clear();
                cfg.color_name = "amber";
                cfg.point_size = 1.2f;
            } else {
                cfg.name = MakeUniqueRendererName("Log View");
                cfg.topic.clear();
            }

            if (const auto* v = args.FindField("name"); v && v->AsString()) {
                cfg.name = *v->AsString();
            }
            if (const auto* v = args.FindField("topic"); v && v->AsString()) {
                const std::string raw_topic = *v->AsString();
                cfg.topic = (raw_topic == "None") ? "" : raw_topic;
            }
            if (const auto* v = args.FindField("sync_pose_type"); v && v->AsString()) {
                const std::string raw = *v->AsString();
                if (raw.empty() || raw == "None") {
                    cfg.sync_pose_type.clear();
                } else {
                    DataType dt = DataType::Unknown;
                    if (!TryParseDataType(raw, dt) || !IsSyncCompatible(DataType::PointCloud3D, dt)) {
                        return CommandResult::Failure("Unsupported sync pose type: " + raw);
                    }
                    cfg.sync_pose_type = raw;
                }
            }
            if (const auto* v = args.FindField("sync_pose_topic"); v && v->AsString()) {
                cfg.sync_pose_topic = (*v->AsString() == "None") ? "" : *v->AsString();
            }
            if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
                cfg.color_name = *v->AsString();
            }
            if (const auto* v = args.FindField("point_size"); v && v->AsDouble()) {
                cfg.point_size = static_cast<float>(ClampValue(*v->AsDouble(), 0.2, 50.0));
            }

            JsonValue created_json = cfg.ToJson();
            state_.renderers.push_back(std::move(cfg));
            return CommandResult::Success(std::move(created_json));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "renderer.remove",
            "Remove an existing layer renderer by its id.",
            {{"id", "string", "Renderer identifier.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* id_field = args.FindField("id");
            if (id_field == nullptr || !id_field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: id");
            }

            const auto it = std::find_if(
                state_.renderers.begin(),
                state_.renderers.end(),
                [&](const RendererConfig& r) { return r.id == *id_field->AsString(); }
            );
            if (it == state_.renderers.end()) {
                return CommandResult::Failure("Unknown renderer id: " + *id_field->AsString());
            }

            state_.renderers.erase(it);
            return CommandResult::Success();
        }
    );

    // 复制指定渲染器：属性完全一致，自动从 (1) 起选取最小未占用后缀并追加至列表底部
    commands_.RegisterCommand(
        CommandDescriptor{
            "renderer.duplicate",
            "Duplicate an existing renderer with identical settings and append it at the bottom.",
            {{"id", "string", "Source renderer identifier to duplicate.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* id_field = args.FindField("id");
            if (id_field == nullptr || !id_field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: id");
            }

            const auto it = std::find_if(
                state_.renderers.begin(),
                state_.renderers.end(),
                [&](const RendererConfig& r) { return r.id == *id_field->AsString(); }
            );
            if (it == state_.renderers.end()) {
                return CommandResult::Failure("Unknown renderer id: " + *id_field->AsString());
            }

            RendererConfig copy = *it;
            copy.id = "renderer_" + std::to_string(next_renderer_seq_++);
            copy.name = MakeUniqueRendererName(it->name);

            JsonValue created_json = copy.ToJson();
            state_.renderers.push_back(std::move(copy));
            return CommandResult::Success(std::move(created_json));
        }
    );

    // 上移/下移指定渲染器位置（自动持久化至当前工作区）
    commands_.RegisterCommand(
        CommandDescriptor{
            "renderer.move",
            "Move an existing layer renderer up or down by one slot in the sidebar list.",
            {
                {"id", "string", "Renderer identifier.", true},
                {"direction", "string", "Move direction: 'up' or 'down'.", true}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* id_field = args.FindField("id");
            const JsonValue* dir_field = args.FindField("direction");
            if (id_field == nullptr || !id_field->AsString().has_value() ||
                dir_field == nullptr || !dir_field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: id or direction");
            }

            const std::string target_id = *id_field->AsString();
            const std::string direction = *dir_field->AsString();
            if (direction != "up" && direction != "down") {
                return CommandResult::Failure("Invalid move direction: " + direction);
            }

            const auto it = std::find_if(
                state_.renderers.begin(),
                state_.renderers.end(),
                [&](const RendererConfig& r) { return r.id == target_id; }
            );
            if (it == state_.renderers.end()) {
                return CommandResult::Failure("Unknown renderer id: " + target_id);
            }

            const size_t idx = static_cast<size_t>(std::distance(state_.renderers.begin(), it));
            if (direction == "up") {
                if (idx == 0) {
                    return CommandResult::Failure("Renderer is already at the top");
                }
                std::swap(state_.renderers[idx], state_.renderers[idx - 1]);
            } else {
                if (idx + 1 >= state_.renderers.size()) {
                    return CommandResult::Failure("Renderer is already at the bottom");
                }
                std::swap(state_.renderers[idx], state_.renderers[idx + 1]);
            }

            return CommandResult::Success(state_.ToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "renderer.update",
            "Update properties of an existing layer renderer.",
            {
                {"id", "string", "Renderer identifier.", true},
                {"name", "string", "Updated display name.", false},
                {"enabled", "bool", "Enable or disable rendering.", false},
                {"expanded", "bool", "Expand or collapse sidebar card.", false},
                {"topic", "string", "Bound data topic (dynamic or custom preset).", false},
                {"sync_pose_type", "string", "Unique sync pose type: None, pose_2d, or pose_3d.", false},
                {"sync_pose_topic", "string", "Bound sync pose topic or 'None'.", false},
                {"color_name", "string", "Color preset name.", false},
                {"point_size", "number", "Point size, arrow scale, or axis length.", false},
                {"grid_resolution", "number", "Grid minor cell resolution in meters.", false},
                {"grid_subdivisions", "int", "Minor cells per major grid cell.", false},
                {"grid_major_cells", "int", "Total number of major grid cells along each axis.", false},
                {"axes_style", "string", "Axes style: rgb, solid, or custom.", false},
                {"axis_x_color", "string", "Custom X axis color preset.", false},
                {"axis_y_color", "string", "Custom Y axis color preset.", false},
                {"axis_z_color", "string", "Custom Z axis color preset.", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* id_field = args.FindField("id");
            if (id_field == nullptr || !id_field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: id");
            }

            const auto it = std::find_if(
                state_.renderers.begin(),
                state_.renderers.end(),
                [&](const RendererConfig& r) { return r.id == *id_field->AsString(); }
            );
            if (it == state_.renderers.end()) {
                return CommandResult::Failure("Unknown renderer id: " + *id_field->AsString());
            }

            if (const auto* v = args.FindField("name"); v && v->AsString()) {
                it->name = *v->AsString();
            }
            if (const auto* v = args.FindField("enabled"); v && v->AsBool()) {
                it->enabled = *v->AsBool();
            }
            if (const auto* v = args.FindField("expanded"); v && v->AsBool()) {
                it->expanded = *v->AsBool();
            }
            if (const auto* v = args.FindField("topic"); v && v->AsString()) {
                const std::string raw_topic = *v->AsString();
                it->topic = (raw_topic == "None") ? "" : raw_topic;
            }
            if (const auto* v = args.FindField("sync_pose_type"); v && v->AsString()) {
                const std::string raw = *v->AsString();
                if (raw.empty() || raw == "None") {
                    it->sync_pose_type.clear();
                    it->sync_pose_topic.clear();
                } else {
                    DataType dt = DataType::Unknown;
                    if (!TryParseDataType(raw, dt) || !IsSyncCompatible(DataType::PointCloud3D, dt)) {
                        return CommandResult::Failure("Unsupported sync pose type: " + raw);
                    }
                    if (it->sync_pose_type != raw) {
                        it->sync_pose_type = raw;
                        // 切换 Pose 类型后，若已有 topic 与新类型不匹配可保留给用户或清空；此处默认重置为未选以便明确指定
                        it->sync_pose_topic.clear();
                    }
                }
            }
            if (const auto* v = args.FindField("sync_pose_topic"); v && v->AsString()) {
                it->sync_pose_topic = (*v->AsString() == "None") ? "" : *v->AsString();
            }
            if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
                it->color_name = *v->AsString();
            }
            if (const auto* v = args.FindField("point_size"); v && v->AsDouble()) {
                it->point_size = static_cast<float>(ClampValue(*v->AsDouble(), 0.2, 50.0));
            }
            if (const auto* v = args.FindField("grid_resolution"); v && v->AsDouble()) {
                it->grid_resolution = ClampValue(*v->AsDouble(), 0.05, 100.0);
            }
            if (const auto* v = args.FindField("grid_subdivisions"); v && v->AsInt()) {
                it->grid_subdivisions = static_cast<int>(
                    ClampValue(static_cast<double>(*v->AsInt()), 1.0, 50.0));
            }
            if (const auto* v = args.FindField("grid_major_cells"); v && v->AsInt()) {
                it->grid_major_cells = static_cast<int>(
                    ClampValue(static_cast<double>(*v->AsInt()), 1.0, 100.0));
            }
            if (const auto* v = args.FindField("axes_style"); v && v->AsString()) {
                const std::string style = *v->AsString();
                if (style == "rgb" || style == "solid" || style == "custom") {
                    it->axes_style = style;
                } else {
                    return CommandResult::Failure("Invalid axes style: " + style);
                }
            }
            if (const auto* v = args.FindField("axis_x_color"); v && v->AsString()) {
                it->axis_x_color = *v->AsString();
            }
            if (const auto* v = args.FindField("axis_y_color"); v && v->AsString()) {
                it->axis_y_color = *v->AsString();
            }
            if (const auto* v = args.FindField("axis_z_color"); v && v->AsString()) {
                it->axis_z_color = *v->AsString();
            }

            return CommandResult::Success(it->ToJson());
        }
    );
}

void AppController::RegisterBuiltinProbes() {
    probes_.RegisterProbe(
        ProbeDescriptor{
            "app.state",
            "Inspect the complete current application state snapshot as structured JSON."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            return ProbeResult::Success(state_.ToJson());
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "viewport.camera",
            "Inspect current 3D orbit camera pose and projection parameters."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            return ProbeResult::Success(state_.camera.ToJson());
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "system.trace_events",
            "Inspect recent internal execution and data-flow trace events."
        },
        [this](const JsonValue& query) -> ProbeResult {
            size_t limit = 50;
            if (const auto* val = query.FindField("limit"); val && val->AsInt()) {
                if (*val->AsInt() >= 0) {
                    limit = static_cast<size_t>(*val->AsInt());
                }
            }

            std::string category;
            if (const auto* val = query.FindField("category"); val && val->AsString()) {
                category = *val->AsString();
            }

            return ProbeResult::Success(trace_.ToJson(limit, category));
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "system.list_commands",
            "List all registered AI-native control commands and their parameter schemas."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("commands", commands_.DescribeAllAsJson());
            return ProbeResult::Success(std::move(payload));
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "system.list_probes",
            "List all registered read-only structured data and state probes."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("probes", probes_.DescribeAllAsJson());
            return ProbeResult::Success(std::move(payload));
        }
    );

    // -------------------- M1 数据、快照、缓冲与回放结构化探针 --------------------

    probes_.RegisterProbe(
        ProbeDescriptor{
            "playback.state",
            "Inspect current playback status, cursor, played range, speed, and step options."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            JsonValue root = playback_.GetState().ToJson();
            JsonValue step_opts = JsonValue::MakeArray();
            for (const auto& opt : playback_.ListStepOptions()) {
                step_opts.PushBack(opt);
            }
            root.SetField("step_options", std::move(step_opts));
            return ProbeResult::Success(std::move(root));
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "timeline.summary",
            "Inspect all discovered topics, record counts, and timeline bounds."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            return ProbeResult::Success(playback_.Store().SummaryToJson());
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "timeline.snapshot",
            "Inspect the active millisecond WorldSnapshot (matched records & decay flags)."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            return ProbeResult::Success(playback_.GetCurrentSnapshot().ToJson());
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "storage.buffer_stats",
            "Inspect dual-buffer async loader watermark, flush counts, and out-of-order fixes."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            return ProbeResult::Success(playback_.GetBufferStats().ToJson());
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "renderers.list",
            "Inspect all configured sidebar layer renderers and their sync bindings."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            JsonValue arr = JsonValue::MakeArray();
            for (const auto& r : state_.renderers) {
                arr.PushBack(r.ToJson());
            }
            JsonValue root = JsonValue::MakeObject();
            root.SetField("renderers", std::move(arr));
            return ProbeResult::Success(std::move(root));
        }
    );
}

}  // namespace robot_replay
