#include "core/state/app_controller.h"

#include <algorithm>

#include "core/selection/scene_picker.h"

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
    playback_.SetSessionFactory([this]() {
        LoadSessionOptions session;
        session.workspace_config = state_.workspace_config;
        session.workspace = workspace_registry_.Create(state_.active_workspace);
        return session;
    });
    playback_.SetChangeCallback([this]() {
        NotifyStateChanged();
    });
    trace_.Record("system", "initialized", "AppController ready");
}

void AppController::TickPlayback(int64_t wall_dt_ms) {
    playback_.Tick(wall_dt_ms);
}

WorkspaceConfigSchema AppController::ActiveWorkspaceSchema() const {
    auto ws_instance = workspace_registry_.Create(state_.active_workspace);
    return ws_instance ? ws_instance->ConfigSchema() : BuildDefaultWorkspaceSchema();
}

void AppController::InitializeFromConfigStore() {
    AppPreferences prefs;
    const bool loaded_prefs = config_store_.LoadPreferences(prefs);

    state_.theme = prefs.theme;
    state_.viewport.theme = prefs.theme;
    state_.icon_style = prefs.icon_style;
    state_.async_load_mode = prefs.async_load_mode;
    playback_.SetAsyncLoadMode(prefs.async_load_mode);
    state_.active_workspace = prefs.last_workspace.empty() ? "default" : prefs.last_workspace;
    state_.recent_log_directories = prefs.recent_log_directories;
    state_.confirm_unsaved_workspace = prefs.confirm_unsaved_workspace;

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
        ws = ConfigStore::CreateDefaultWorkspaceConfigFor(state_.active_workspace);
        config_store_.SaveWorkspace(ws);
    }
    ApplyWorkspaceConfig(ws);
    LoadActiveWorkspaceParams();
    CaptureSavedWorkspaceBaseline();
    RefreshAvailableWorkspaces();

    if (config_store_.IsEnabled() && !loaded_prefs) {
        PersistPreferences();
    }
}

void AppController::LoadActiveWorkspaceParams() {
    auto ws_instance = workspace_registry_.Create(state_.active_workspace);
    const JsonValue defaults = ws_instance ? ws_instance->DefaultConfig() : BuildDefaultParserConfig();

    JsonValue persisted = JsonValue::MakeObject();
    const bool loaded = config_store_.LoadWorkspaceParams(state_.active_workspace, persisted);
    state_.workspace_config = MergeWorkspaceConfig(defaults, persisted);

    if (config_store_.IsEnabled() && !loaded) {
        PersistActiveWorkspaceParams();
    }
}

void AppController::RefreshAvailableWorkspaces() {
    std::vector<std::string> names = config_store_.ListWorkspaces();
    for (const auto& reg_name : workspace_registry_.ListRegisteredNames()) {
        names.push_back(reg_name);
    }
    if (!state_.active_workspace.empty()) {
        names.push_back(state_.active_workspace);
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    state_.available_workspaces = std::move(names);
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
    state_.selection_panel_visible = ws.selection_panel_visible;
    state_.renderers = CloneRendererList(ws.renderers);

    // 同步递增渲染器 ID 序列号，避免后续新增/复制渲染器产生重名 ID
    uint64_t max_seq = 0;
    for (auto& r : state_.renderers) {
        if (r && r->id.rfind("renderer_", 0) == 0) {
            try {
                const uint64_t num = std::stoull(r->id.substr(9));
                max_seq = std::max(max_seq, num);
            } catch (...) {
            }
        }
    }
    next_renderer_seq_ = std::max(next_renderer_seq_, max_seq + 1);
    for (auto& r : state_.renderers) {
        if (r && r->id.empty()) {
            r->id = "renderer_" + std::to_string(next_renderer_seq_++);
        }
    }
}

WorkspaceConfig AppController::CaptureWorkspaceConfig() const {
    WorkspaceConfig ws;
    ws.name = state_.active_workspace;
    ws.coord_frame = state_.viewport.coord_frame;
    ws.default_camera = state_.camera;
    // 透视/俯视/侧视仅属于临时浏览方式，不随布局持久化，下次打开始终默认透视视角
    ws.default_camera.view_mode = CameraViewMode::Perspective;
    ws.camera_expanded = state_.camera_expanded;
    ws.left_panel_visible = state_.left_panel_visible;
    ws.left_panel_width = state_.left_panel_width;
    ws.right_panel_width = state_.right_panel_width;
    ws.status_bar_visible = state_.status_bar_visible;
    ws.debug_panel_visible = state_.debug_panel_visible;
    ws.selection_panel_visible = state_.selection_panel_visible;
    ws.renderers = CloneRendererList(state_.renderers);
    return ws;
}

AppPreferences AppController::CapturePreferences() const {
    AppPreferences prefs;
    prefs.theme = state_.theme;
    prefs.icon_style = state_.icon_style;
    prefs.async_load_mode = state_.async_load_mode;
    prefs.last_speed = playback_.GetState().target_speed;
    prefs.last_normal_speed = playback_.GetState().last_normal_speed;
    prefs.last_log_directory = playback_.GetState().log_directory;
    prefs.recent_log_directories = state_.recent_log_directories;
    prefs.last_workspace = state_.active_workspace;
    prefs.confirm_unsaved_workspace = state_.confirm_unsaved_workspace;
    return prefs;
}

void AppController::PersistPreferences() const {
    config_store_.SavePreferences(CapturePreferences());
}

void AppController::PersistActiveWorkspace() const {
    config_store_.SaveWorkspace(CaptureWorkspaceConfig());
}

void AppController::PersistActiveWorkspaceParams() const {
    config_store_.SaveWorkspaceParams(state_.active_workspace, state_.workspace_config);
}

void AppController::CaptureSavedWorkspaceBaseline() {
    saved_workspace_baseline_ = CaptureWorkspaceConfig();
    saved_workspace_params_baseline_ = state_.workspace_config;
    saved_workspace_layout_json_ =
        ConfigStore::SerializeWorkspace(saved_workspace_baseline_).ToJsonString(false);
    saved_workspace_params_json_ = saved_workspace_params_baseline_.ToJsonString(false);
    state_.workspace_modified = false;
}

void AppController::RefreshWorkspaceModifiedFlag() {
    const std::string cur_layout_json =
        ConfigStore::SerializeWorkspace(CaptureWorkspaceConfig()).ToJsonString(false);
    const std::string cur_params_json = state_.workspace_config.ToJsonString(false);
    state_.workspace_modified = (cur_layout_json != saved_workspace_layout_json_) ||
                                (cur_params_json != saved_workspace_params_json_);
}

std::string AppController::MakeUniqueRendererName(const std::string& base_name) const {
    auto exists = [&](const std::string& candidate) {
        for (const auto& r : state_.renderers) {
            if (r && r->name == candidate) {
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
        // 全局偏好记忆项实时落盘至 preferences.json
        if (name == "ui.set_theme" || name == "ui.set_icon_style" ||
            name == "ui.set_async_load_mode" ||
            name == "ui.set_confirm_unsaved_workspace" ||
            name == "playback.set_speed" || name == "data.set_directory" ||
            name == "data.remove_recent_directory" || name == "workspace.select") {
            PersistPreferences();
        }
        // 工作区布局（layout.json，含相机视角）与参数（config.json）变更不再自动覆盖磁盘，
        // 仅在内存更新未保存脏标记，由用户显式执行 Save Layout 或 Revert Layout Changes。
        if (name == "viewport.set_grid_visible" || name == "viewport.set_axes_visible" ||
            name == "viewport.set_coord_frame" || name == "viewport.set_camera" ||
            name == "viewport.reset_camera" ||
            name.rfind("renderer.", 0) == 0 ||
            name == "ui.set_left_panel_visible" || name == "ui.set_status_bar_visible" ||
            name == "ui.set_debug_panel_visible" || name == "ui.set_selection_panel_visible" ||
            name == "ui.set_panel_widths" ||
            name == "ui.set_camera_expanded" || name == "workspace.set_config_bool" ||
            name == "workspace.set_config_value") {
            RefreshWorkspaceModifiedFlag();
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
                if (r && r->Kind() == RendererKind::Grid) {
                    r->enabled = state_.viewport.show_grid;
                }
            }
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
                if (r && r->Kind() == RendererKind::Axes) {
                    r->enabled = state_.viewport.show_axes;
                }
            }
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
                {"target_z", "number", "Look-at target Z coordinate.", false},
                {"view_mode", "string", "Projection view mode: perspective, top_ortho, or side_ortho.", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            if (const auto* val = args.FindField("view_mode"); val && val->AsString()) {
                CameraViewMode mode = CameraViewMode::Perspective;
                if (!TryParseCameraViewMode(*val->AsString(), mode)) {
                    return CommandResult::Failure("Invalid view_mode: " + *val->AsString());
                }
                state_.camera.view_mode = mode;
            }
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
            "viewport.set_view_mode",
            "Switch 3D viewport projection mode between perspective, top_ortho, and side_ortho while preserving shared camera orientation and zoom.",
            {{"view_mode", "string", "Target view mode: perspective, top_ortho, or side_ortho.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("view_mode");
            if (field == nullptr || !field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: view_mode");
            }
            CameraViewMode parsed = CameraViewMode::Perspective;
            if (!TryParseCameraViewMode(*field->AsString(), parsed)) {
                return CommandResult::Failure("Invalid view_mode: " + *field->AsString());
            }
            state_.camera.view_mode = parsed;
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
            const CameraViewMode current_mode = state_.camera.view_mode;
            state_.camera = state_.default_camera;
            state_.camera.view_mode = current_mode;
            return CommandResult::Success(state_.camera.ToJson());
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

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("icon_style", IconStyleToString(parsed));
            return CommandResult::Success(std::move(payload));
        }
    );

    // 控制存在未保存工作区修改时，切换工作区或关闭窗口是否弹窗提示（默认关闭）
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_confirm_unsaved_workspace",
            "Enable or disable confirmation prompt when switching workspaces or closing with unsaved changes.",
            {{"enabled", "bool", "Whether to show an unsaved-changes confirmation dialog.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("enabled");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: enabled");
            }

            state_.confirm_unsaved_workspace = *field->AsBool();
            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("confirm_unsaved_workspace", state_.confirm_unsaved_workspace);
            return CommandResult::Success(std::move(payload));
        }
    );

    // 切换异步增量数据加载模式（full_speed 全速加载 / adaptive 自适应按需加载）
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_async_load_mode",
            "Switch background async incremental data loading mode between 'full_speed' and 'adaptive'.",
            {{"mode", "string", "Target loading mode: 'full_speed' or 'adaptive'.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("mode");
            if (field == nullptr || !field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: mode");
            }

            AsyncLoadMode parsed = AsyncLoadMode::FullSpeed;
            if (!TryParseAsyncLoadMode(*field->AsString(), parsed)) {
                return CommandResult::Failure("Invalid async load mode: " + *field->AsString());
            }

            state_.async_load_mode = parsed;
            playback_.SetAsyncLoadMode(parsed);

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("async_load_mode", AsyncLoadModeToString(parsed));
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

    // 控制当前工作区参数配置模态窗口的打开或关闭
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_config_window_open",
            "Open or close the active workspace configuration modal window.",
            {{"open", "bool", "Whether the workspace configuration window should be open.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("open");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: open");
            }

            const bool open = *field->AsBool();
            if (open && playback_.GetState().status != PlaybackStatus::Stopped) {
                return CommandResult::Failure(
                    "Cannot open configuration window while playback is active");
            }

            state_.config_window_open = open;

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("config_window_open", state_.config_window_open);
            return CommandResult::Success(std::move(payload));
        }
    );

    // 控制 Tracks 非模态时间轴轨道窗口的打开或关闭
    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_tracks_window_open",
            "Open or close the non-modal Tracks timeline window.",
            {{"open", "bool", "Whether the Tracks window should be open.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("open");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: open");
            }

            state_.tracks_window_open = *field->AsBool();

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("tracks_window_open", state_.tracks_window_open);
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
            if (playback_.GetState().status != PlaybackStatus::Stopped) {
                return CommandResult::Failure(
                    "Cannot change log directory while playback is active");
            }

            const JsonValue* field = args.FindField("path");
            if (field == nullptr || !field->AsString().has_value() || field->AsString()->empty()) {
                return CommandResult::Failure("Missing non-empty string parameter: path");
            }

            const std::string path = *field->AsString();
            if (!playback_.SetDirectory(path)) {
                return CommandResult::Failure("Failed to set log directory");
            }

            TouchRecentDirectory(path);
            state_.status_message = "Directory selected";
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
            if (playback_.GetState().status != PlaybackStatus::Stopped) {
                return CommandResult::Failure(
                    "Cannot modify log directory history while playback is active");
            }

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

    // 切换当前 Workspace（不自动覆盖旧工作区未保存变更；保存或丢弃由上层显式决定）
    commands_.RegisterCommand(
        CommandDescriptor{
            "workspace.select",
            "Switch active workspace configuration.",
            {{"name", "string", "Workspace name.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            if (playback_.GetState().status != PlaybackStatus::Stopped) {
                return CommandResult::Failure(
                    "Cannot switch workspace while playback is active");
            }

            const JsonValue* field = args.FindField("name");
            if (field == nullptr || !field->AsString().has_value() || field->AsString()->empty()) {
                return CommandResult::Failure("Missing non-empty string parameter: name");
            }

            const std::string target = *field->AsString();

            WorkspaceConfig ws;
            if (!config_store_.LoadWorkspace(target, ws)) {
                ws = ConfigStore::CreateDefaultWorkspaceConfigFor(target);
                config_store_.SaveWorkspace(ws);
            }
            ApplyWorkspaceConfig(ws);
            LoadActiveWorkspaceParams();
            CaptureSavedWorkspaceBaseline();
            RefreshAvailableWorkspaces();

            state_.status_message = "Workspace: " + state_.active_workspace;
            state_.status_level = "info";
            return CommandResult::Success(state_.ToJson());
        }
    );

    // 显式保存当前工作区的布局文件（layout.json，含当前相机视角）与参数配置文件（config.json）并清除未保存标记
    commands_.RegisterCommand(
        CommandDescriptor{
            "workspace.save_layout",
            "Save the active workspace layout (layout.json) and configuration (config.json) to disk.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            state_.default_camera = state_.camera;
            state_.default_camera.view_mode = CameraViewMode::Perspective;
            PersistActiveWorkspace();
            PersistActiveWorkspaceParams();
            CaptureSavedWorkspaceBaseline();
            state_.status_message = "Layout saved";
            state_.status_level = "info";
            return CommandResult::Success(state_.ToJson());
        }
    );

    // 撤销当前工作区尚未保存的全部布局与参数修改，回滚至上次保存基线
    commands_.RegisterCommand(
        CommandDescriptor{
            "workspace.revert_layout",
            "Revert unsaved layout and configuration changes for the active workspace.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            ApplyWorkspaceConfig(saved_workspace_baseline_);
            state_.workspace_config = saved_workspace_params_baseline_;
            state_.workspace_modified = false;
            state_.status_message = "Layout reverted";
            state_.status_level = "info";
            return CommandResult::Success(state_.ToJson());
        }
    );

    // 更新当前工作区独立参数配置文件（config.json）中指定分组下的布尔开关
    commands_.RegisterCommand(
        CommandDescriptor{
            "workspace.set_config_bool",
            "Update a boolean configuration parameter under a group in the active workspace config.json.",
            {
                {"group", "string", "Top-level configuration group name (e.g. 'parser').", true},
                {"key", "string", "Parameter key inside the group.", true},
                {"value", "bool", "Target boolean value.", true}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* group_field = args.FindField("group");
            const JsonValue* key_field = args.FindField("key");
            const JsonValue* val_field = args.FindField("value");
            if (group_field == nullptr || !group_field->AsString().has_value() ||
                group_field->AsString()->empty() ||
                key_field == nullptr || !key_field->AsString().has_value() ||
                key_field->AsString()->empty() ||
                val_field == nullptr || !val_field->AsBool().has_value()) {
                return CommandResult::Failure("Missing required parameters: group, key, value");
            }

            const std::string group = *group_field->AsString();
            const std::string key = *key_field->AsString();
            const bool value = *val_field->AsBool();

            if (!state_.workspace_config.IsObject()) {
                state_.workspace_config = JsonValue::MakeObject();
            }

            JsonValue updated_group = JsonValue::MakeObject();
            if (const auto* existing = state_.workspace_config.FindField(group);
                existing != nullptr && existing->IsObject()) {
                updated_group = *existing;
            }
            updated_group.SetField(key, value);
            state_.workspace_config.SetField(group, std::move(updated_group));

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("workspace", state_.active_workspace);
            payload.SetField("group", group);
            payload.SetField("key", key);
            payload.SetField("value", value);
            payload.SetField("config", state_.workspace_config);
            return CommandResult::Success(std::move(payload));
        }
    );

    // 通用工作区参数修改命令（支持 bool / string / number，按当前工作区 C++ Schema 校验合法性）
    commands_.RegisterCommand(
        CommandDescriptor{
            "workspace.set_config_value",
            "Update a typed configuration value under a group in the active workspace config.json.",
            {
                {"group", "string", "Top-level configuration group name (e.g. 'parser', 'simulation').", true},
                {"key", "string", "Parameter key inside the group.", true},
                {"value", "any", "Target value (bool, string, or number matching workspace schema).", true}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* group_field = args.FindField("group");
            const JsonValue* key_field = args.FindField("key");
            const JsonValue* val_field = args.FindField("value");
            if (group_field == nullptr || !group_field->AsString().has_value() ||
                group_field->AsString()->empty() ||
                key_field == nullptr || !key_field->AsString().has_value() ||
                key_field->AsString()->empty() ||
                val_field == nullptr || val_field->IsNull()) {
                return CommandResult::Failure("Missing required parameters: group, key, value");
            }

            const std::string group = *group_field->AsString();
            const std::string key = *key_field->AsString();

            const WorkspaceConfigSchema schema = ActiveWorkspaceSchema();
            if (const ConfigFieldSpec* spec = schema.FindField(group, key)) {
                std::string validation_err;
                if (!spec->ValidateValue(*val_field, validation_err)) {
                    return CommandResult::Failure(validation_err);
                }
            }

            if (!state_.workspace_config.IsObject()) {
                state_.workspace_config = JsonValue::MakeObject();
            }

            JsonValue updated_group = JsonValue::MakeObject();
            if (const auto* existing = state_.workspace_config.FindField(group);
                existing != nullptr && existing->IsObject()) {
                updated_group = *existing;
            }
            updated_group.SetField(key, *val_field);
            state_.workspace_config.SetField(group, std::move(updated_group));

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("workspace", state_.active_workspace);
            payload.SetField("group", group);
            payload.SetField("key", key);
            payload.SetField("value", *val_field);
            payload.SetField("config", state_.workspace_config);
            return CommandResult::Success(std::move(payload));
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
            // 开始播放时自动关闭工作区参数配置窗口与框选工具（已选元素的冻结残影保持不变）
            state_.config_window_open = false;
            state_.selection.tool_active = false;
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
            state_.selection.tool_active = false;
            state_.status_message = "Stopped";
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
                {"decay_ms", "int", "Decay window in milliseconds.", true},
                {"data_type", "string", "Optional data type to disambiguate same-name topics.", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* topic = args.FindField("topic");
            const JsonValue* decay = args.FindField("decay_ms");
            if (topic == nullptr || !topic->AsString().has_value() ||
                decay == nullptr || !decay->AsInt().has_value()) {
                return CommandResult::Failure("Missing topic or decay_ms parameter");
            }

            DataType target_type = DataType::Unknown;
            if (const auto* dt_field = args.FindField("data_type");
                dt_field != nullptr && dt_field->AsString().has_value() &&
                !dt_field->AsString()->empty()) {
                if (!TryParseDataType(*dt_field->AsString(), target_type)) {
                    return CommandResult::Failure("Invalid data_type: " + *dt_field->AsString());
                }
            }

            playback_.Store().SetTopicDecayWindow(target_type, *topic->AsString(), *decay->AsInt());
            return CommandResult::Success(playback_.Store().SummaryToJson());
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "renderer.add",
            "Add a new layer renderer (grid, axes, point_cloud, multi_tof_points, multi_laser, pose_2d, pose_3d, path, marker_array, log_view, details, or images) to the sidebar.",
            {
                {"kind", "string", "Renderer kind: grid, axes, point_cloud, multi_tof_points, multi_laser, pose_2d, pose_3d, path, marker_array, log_view, details, or images.", true},
                {"name", "string", "Optional display name.", false},
                {"topic", "string", "Optional bound topic.", false},
                {"decay_ms", "int", "Optional decay window in milliseconds (default 100; 0 requires exact timestamp match; PointCloud / MultiTofPoints / MultiLaser / Pose2D / Pose3D / Path / MarkerArray).", false},
                {"sync_pose_type", "string", "Optional sync pose type: None, pose_2d, pose_3d, or gyro_odo (PointCloud / MultiLaser / Path / MarkerArray; MultiTofPoints and StereoPoints support pose_3d only).", false},
                {"sync_pose_topic", "string", "Optional pose topic for map synchronization.", false},
                {"color_name", "string", "Optional color preset.", false},
                {"top_color", "string", "Optional tof_id=0 (Top) color preset (MultiTofPoints).", false},
                {"rear_color", "string", "Optional tof_id=1 (Rear) color preset (MultiTofPoints).", false},
                {"bottom_color", "string", "Optional tof_id=2 (Bottom) color preset (MultiTofPoints).", false},
                {"layer_height_step", "number", "Optional vertical spacing in meters between layers (MultiLaser).", false},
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

            RendererConfigPtr cfg = CreateDefaultRendererConfig(kind);
            cfg->id = "renderer_" + std::to_string(next_renderer_seq_++);
            cfg->name = MakeUniqueRendererName(DefaultDisplayNameForRenderer(kind));
            cfg->enabled = true;
            cfg->expanded = true;

            std::string patch_err;
            if (!cfg->ApplyPatch(args, patch_err)) {
                return CommandResult::Failure(patch_err);
            }

            JsonValue created_json = cfg->ToJson();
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

            const std::string target_id = *id_field->AsString();
            const auto it = std::find_if(
                state_.renderers.begin(),
                state_.renderers.end(),
                [&](const RendererConfigPtr& r) { return r && r->id == target_id; }
            );
            if (it == state_.renderers.end()) {
                return CommandResult::Failure("Unknown renderer id: " + target_id);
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

            const std::string source_id = *id_field->AsString();
            const auto it = std::find_if(
                state_.renderers.begin(),
                state_.renderers.end(),
                [&](const RendererConfigPtr& r) { return r && r->id == source_id; }
            );
            if (it == state_.renderers.end()) {
                return CommandResult::Failure("Unknown renderer id: " + source_id);
            }

            RendererConfigPtr copy = (*it)->Clone();
            copy->id = "renderer_" + std::to_string(next_renderer_seq_++);
            copy->name = MakeUniqueRendererName((*it)->name);

            JsonValue created_json = copy->ToJson();
            state_.renderers.push_back(std::move(copy));
            return CommandResult::Success(std::move(created_json));
        }
    );

    // 上移/下移指定渲染器位置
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
                [&](const RendererConfigPtr& r) { return r && r->id == target_id; }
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
            "Update properties of an existing layer renderer (dispatched to its kind-specific config).",
            {
                {"id", "string", "Renderer identifier.", true},
                {"name", "string", "Updated display name.", false},
                {"enabled", "bool", "Enable or disable rendering.", false},
                {"expanded", "bool", "Expand or collapse sidebar card.", false},
                {"topic", "string", "Bound data topic (PointCloud / MultiTofPoints / MultiLaser / Pose / Path / MarkerArray / LogView / Details / Images).", false},
                {"decay_ms", "int", "Display decay window in milliseconds (0 requires exact timestamp match; PointCloud / MultiTofPoints / MultiLaser / Pose2D / Pose3D / Path / MarkerArray).", false},
                {"sync_pose_type", "string", "Unique sync pose type (None, pose_2d, pose_3d, or gyro_odo; MultiTofPoints and StereoPoints support pose_3d only).", false},
                {"sync_pose_topic", "string", "Bound sync pose topic (PointCloud / MultiTofPoints / MultiLaser / Path / MarkerArray).", false},
                {"color_name", "string", "Color preset name (Grid / Axes / PointCloud / MultiLaser / Pose / Path / MarkerArray).", false},
                {"top_color", "string", "Color preset for tof_id=0 (Top) sub-cloud (MultiTofPoints).", false},
                {"rear_color", "string", "Color preset for tof_id=1 (Rear) sub-cloud (MultiTofPoints).", false},
                {"bottom_color", "string", "Color preset for tof_id=2 (Bottom) sub-cloud (MultiTofPoints).", false},
                {"layer_height_step", "number", "Vertical spacing in meters between laser layers (MultiLaser).", false},
                {"line_width", "number", "Line width in meters (Path / MarkerArray).", false},
                {"show_orientation", "bool", "Render heading arrows at path waypoints (Path).", false},
                {"arrow_length", "number", "Heading arrow length in meters (Path).", false},
                {"arrow_line_radius", "number", "Heading arrow shaft radius in meters (Path).", false},
                {"arrow_head_ratio", "number", "Heading arrow head length ratio in [0, 1] (Path).", false},
                {"arrow_head_radius", "number", "Heading arrow head cone radius in meters (Path).", false},
                {"alpha", "number", "Opacity in [0.05, 1.0] (MarkerArray).", false},
                {"render_mode", "string", "Render style: fill or wireframe (MarkerArray).", false},
                {"color_mode", "string", "Color mode: solid/colormap (PointCloud), per_layer/uniform (MultiLaser), or rgb/solid/custom (Axes).", false},
                {"color_channel", "string", "Colormap field channel (PointCloud, e.g. intensity).", false},
                {"colormap", "string", "Colormap palette: jet, turbo, viridis, plasma, rainbow, grayscale (PointCloud).", false},
                {"min_value", "number", "Colormap range minimum (PointCloud).", false},
                {"max_value", "number", "Colormap range maximum (PointCloud).", false},
                {"point_size", "number", "Point size in px (PointCloud; legacy alias for Axes/Pose).", false},
                {"shape_style", "string", "Axes geometric style: flat or arrow (Axes).", false},
                {"axis_length", "number", "Axis length in meters (Axes).", false},
                {"pose_style", "string", "Pose geometric style: arrow, ray, or robot (Pose2D / Pose3D).", false},
                {"length", "number", "Pose length in meters (Pose2D / Pose3D).", false},
                {"line_radius", "number", "Shaft/line radius in meters (Axes / Pose2D / Pose3D).", false},
                {"head_ratio", "number", "Arrowhead length ratio in [0, 1] (Axes / Pose2D / Pose3D).", false},
                {"head_radius", "number", "Arrowhead cone/triangle radius in meters (Axes / Pose2D / Pose3D).", false},
                {"origin_radius", "number", "Origin circle/sphere radius in meters for ray mode (Pose2D / Pose3D).", false},
                {"robot_color", "string", "Robot body color preset for robot mode (Pose2D / Pose3D).", false},
                {"robot_radius", "number", "Robot circle/cylinder radius in meters for robot mode (Pose2D / Pose3D).", false},
                {"robot_height", "number", "Robot cylinder height in meters for robot mode (Pose3D).", false},
                {"arrow_scale", "number", "Legacy alias for Pose length.", false},
                {"grid_resolution", "number", "Grid minor cell resolution in meters (Grid).", false},
                {"grid_subdivisions", "int", "Minor cells per major grid cell (Grid).", false},
                {"grid_major_cells", "int", "Total number of major grid cells along each axis (Grid).", false},
                {"axes_style", "string", "Axes color style: rgb, solid, or custom (Axes).", false},
                {"axis_x_color", "string", "Custom X axis color preset (Axes).", false},
                {"axis_y_color", "string", "Custom Y axis color preset (Axes).", false},
                {"axis_z_color", "string", "Custom Z axis color preset (Axes).", false},
                {"tag_filter", "string", "Tag filter: 'All', 'Tagged', or specific original-case tag (LogView).", false},
                {"rainbow_colors", "bool", "Colorize different tags when Tag Filter is All or Tagged (LogView).", false},
                {"show_tag", "bool", "Show inline capsule tag badge at start of log line (LogView).", false},
                {"follow", "bool", "Continuously follow current snapshot log slice (LogView).", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* id_field = args.FindField("id");
            if (id_field == nullptr || !id_field->AsString().has_value()) {
                return CommandResult::Failure("Missing string parameter: id");
            }

            const std::string target_id = *id_field->AsString();
            const auto it = std::find_if(
                state_.renderers.begin(),
                state_.renderers.end(),
                [&](const RendererConfigPtr& r) { return r && r->id == target_id; }
            );
            if (it == state_.renderers.end()) {
                return CommandResult::Failure("Unknown renderer id: " + target_id);
            }

            std::string patch_err;
            if (!(*it)->ApplyPatch(args, patch_err)) {
                return CommandResult::Failure(patch_err);
            }

            return CommandResult::Success((*it)->ToJson());
        }
    );

    // Details / Images 窗口统一 Decay 配置（纯运行期状态，不计入 layout.json，也不触发未保存脏标记）
    commands_.RegisterCommand(
        CommandDescriptor{
            "details.set_decay_ms",
            "Set unified runtime decay window in milliseconds for the Details panel (not saved to workspace layout).",
            {{"decay_ms", "int", "Decay window in milliseconds (default 100; 0 requires exact timestamp match).", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("decay_ms");
            if (field == nullptr) {
                return CommandResult::Failure("Missing parameter: decay_ms");
            }
            int64_t next_val = state_.details_decay_ms;
            if (const auto iv = field->AsInt(); iv.has_value()) {
                next_val = *iv;
            } else if (const auto dv = field->AsDouble(); dv.has_value() && std::isfinite(*dv)) {
                const double clamped_d =
                    ClampValue(*dv, 0.0, static_cast<double>(RendererConfig::MAX_DECAY_MS));
                next_val = static_cast<int64_t>(std::llround(clamped_d));
            } else {
                return CommandResult::Failure("Invalid numeric parameter: decay_ms");
            }
            state_.details_decay_ms = std::max<int64_t>(
                0, std::min<int64_t>(next_val, RendererConfig::MAX_DECAY_MS));

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("details_decay_ms", state_.details_decay_ms);
            return CommandResult::Success(std::move(payload));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "images.set_decay_ms",
            "Set unified runtime decay window in milliseconds for the Images panel (not saved to workspace layout).",
            {{"decay_ms", "int", "Decay window in milliseconds (default 100; 0 requires exact timestamp match).", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("decay_ms");
            if (field == nullptr) {
                return CommandResult::Failure("Missing parameter: decay_ms");
            }
            int64_t next_val = state_.images_decay_ms;
            if (const auto iv = field->AsInt(); iv.has_value()) {
                next_val = *iv;
            } else if (const auto dv = field->AsDouble(); dv.has_value() && std::isfinite(*dv)) {
                const double clamped_d =
                    ClampValue(*dv, 0.0, static_cast<double>(RendererConfig::MAX_DECAY_MS));
                next_val = static_cast<int64_t>(std::llround(clamped_d));
            } else {
                return CommandResult::Failure("Invalid numeric parameter: decay_ms");
            }
            state_.images_decay_ms = std::max<int64_t>(
                0, std::min<int64_t>(next_val, RendererConfig::MAX_DECAY_MS));

            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("images_decay_ms", state_.images_decay_ms);
            return CommandResult::Success(std::move(payload));
        }
    );

    // -------------------- 3D 视口框选与 Selection 面板 AI-Native 命令 --------------------

    commands_.RegisterCommand(
        CommandDescriptor{
            "ui.set_selection_panel_visible",
            "Show or hide the dockable Selection inspector panel.",
            {{"visible", "bool", "Whether the Selection panel is visible.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("visible");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: visible");
            }

            state_.selection_panel_visible = *field->AsBool();
            JsonValue payload = JsonValue::MakeObject();
            payload.SetField("selection_panel_visible", state_.selection_panel_visible);
            return CommandResult::Success(std::move(payload));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "selection.set_tool_active",
            "Switch 3D viewport between Play mode (active=false) and Select mode (active=true). Entering Select mode pauses playback and opens Selection Panel if closed; returning to Play mode keeps playback paused and panel visibility unchanged.",
            {{"active", "bool", "True for Select mode, false for Play mode.", true}}
        },
        [this](const JsonValue& args) -> CommandResult {
            const JsonValue* field = args.FindField("active");
            if (field == nullptr || !field->AsBool().has_value()) {
                return CommandResult::Failure("Missing boolean parameter: active");
            }

            const bool target_active = *field->AsBool();
            if (target_active) {
                if (playback_.GetState().status == PlaybackStatus::Playing) {
                    playback_.Pause();
                    state_.status_message = "Paused";
                    state_.status_level = "info";
                }
                state_.selection.tool_active = true;
                if (!state_.selection_panel_visible) {
                    state_.selection_panel_visible = true;
                }
            } else {
                // 回到 Play 模式：保持当前暂停状态与 Selection Panel 显隐状态不变，仅关闭视口选择能力
                state_.selection.tool_active = false;
            }

            return CommandResult::Success(state_.selection.ToJson(false));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "selection.set_options",
            "Configure 3D viewport selection options (granularity, containment, occlusion, and highlight_style).",
            {
                {"granularity", "string", "Selection level: 'object' (message-level) or 'element' (primitive-level).", false},
                {"containment", "string", "Box match rule: 'intersect' or 'contain'.", false},
                {"occlusion", "string", "Depth rule: 'pass_through' or 'visible_only'.", false},
                {"highlight_style", "string", "Highlight rendering strategy: 'outline', 'translucent_tint', or 'bounding_box'.", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            SelectionOptions next = state_.selection.options;
            if (const auto* v = args.FindField("granularity"); v && v->AsString()) {
                if (!TryParseSelectionGranularity(*v->AsString(), next.granularity)) {
                    return CommandResult::Failure("Invalid selection granularity: " + *v->AsString());
                }
            }
            if (const auto* v = args.FindField("containment"); v && v->AsString()) {
                if (!TryParseSelectionContainment(*v->AsString(), next.containment)) {
                    return CommandResult::Failure("Invalid selection containment: " + *v->AsString());
                }
            }
            if (const auto* v = args.FindField("occlusion"); v && v->AsString()) {
                if (!TryParseSelectionOcclusion(*v->AsString(), next.occlusion)) {
                    return CommandResult::Failure("Invalid selection occlusion: " + *v->AsString());
                }
            }
            if (const auto* v = args.FindField("highlight_style"); v && v->AsString()) {
                if (!TryParseSelectionHighlightStyle(*v->AsString(), next.highlight_style)) {
                    return CommandResult::Failure("Invalid selection highlight_style: " + *v->AsString());
                }
            }

            const bool style_changed = (state_.selection.options.highlight_style != next.highlight_style);
            state_.selection.options = next;
            if (style_changed) {
                ++state_.selection.revision;
                state_.selection.highlight_snapshot.revision = state_.selection.revision;
                state_.selection.highlight_snapshot.highlight_style = next.highlight_style;
            }
            return CommandResult::Success(state_.selection.ToJson(false));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "selection.box_select",
            "Execute a 3D viewport box selection while paused using either pixel rect (x0,y0,x1,y1,viewport_width,viewport_height) or NDC rect (ndc_x_min,ndc_y_min,ndc_x_max,ndc_y_max).",
            {
                {"x0", "number", "Start X in viewport pixels.", false},
                {"y0", "number", "Start Y in viewport pixels.", false},
                {"x1", "number", "End X in viewport pixels.", false},
                {"y1", "number", "End Y in viewport pixels.", false},
                {"viewport_width", "number", "Viewport width in pixels.", false},
                {"viewport_height", "number", "Viewport height in pixels.", false},
                {"ndc_x_min", "number", "Normalized OpenGL NDC min X in [-1, 1].", false},
                {"ndc_y_min", "number", "Normalized OpenGL NDC min Y in [-1, 1].", false},
                {"ndc_x_max", "number", "Normalized OpenGL NDC max X in [-1, 1].", false},
                {"ndc_y_max", "number", "Normalized OpenGL NDC max Y in [-1, 1].", false}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            if (playback_.GetState().status == PlaybackStatus::Playing) {
                return CommandResult::Failure(
                    "Box selection is not available while playback is actively running");
            }

            ScreenSelectionBox box;
            const auto* nx0 = args.FindField("ndc_x_min");
            const auto* ny0 = args.FindField("ndc_y_min");
            const auto* nx1 = args.FindField("ndc_x_max");
            const auto* ny1 = args.FindField("ndc_y_max");
            if (nx0 && ny0 && nx1 && ny1 &&
                nx0->AsDouble() && ny0->AsDouble() && nx1->AsDouble() && ny1->AsDouble()) {
                box.use_ndc = true;
                box.x0 = *nx0->AsDouble();
                box.y0 = *ny0->AsDouble();
                box.x1 = *nx1->AsDouble();
                box.y1 = *ny1->AsDouble();
                if (const auto* vw = args.FindField("viewport_width"); vw && vw->AsDouble()) {
                    box.viewport_width = std::max(1.0, *vw->AsDouble());
                } else {
                    box.viewport_width = 1280.0;
                }
                if (const auto* vh = args.FindField("viewport_height"); vh && vh->AsDouble()) {
                    box.viewport_height = std::max(1.0, *vh->AsDouble());
                } else {
                    box.viewport_height = 720.0;
                }
            } else {
                const auto* x0 = args.FindField("x0");
                const auto* y0 = args.FindField("y0");
                const auto* x1 = args.FindField("x1");
                const auto* y1 = args.FindField("y1");
                const auto* vw = args.FindField("viewport_width");
                const auto* vh = args.FindField("viewport_height");
                if (!x0 || !y0 || !x1 || !y1 || !vw || !vh ||
                    !x0->AsDouble() || !y0->AsDouble() || !x1->AsDouble() || !y1->AsDouble() ||
                    !vw->AsDouble() || !vh->AsDouble()) {
                    return CommandResult::Failure(
                        "Missing box parameters: provide (x0,y0,x1,y1,viewport_width,viewport_height) or NDC bounds");
                }
                box.use_ndc = false;
                box.x0 = *x0->AsDouble();
                box.y0 = *y0->AsDouble();
                box.x1 = *x1->AsDouble();
                box.y1 = *y1->AsDouble();
                box.viewport_width = std::max(1.0, *vw->AsDouble());
                box.viewport_height = std::max(1.0, *vh->AsDouble());
            }

            const WorldSnapshot snapshot = playback_.GetCurrentSnapshot();
            BoxSelectionResult picked = ExecuteBoxSelection(
                snapshot,
                state_.renderers,
                state_.viewport.coord_frame,
                state_.camera,
                box,
                state_.selection.options
            );

            state_.selection.items = std::move(picked.items);
            state_.selection.total_matched_count = picked.total_matched_count;
            state_.selection.captured_snapshot_ts_ms = picked.snapshot_ts_ms;
            ++state_.selection.revision;
            picked.highlight_snapshot.revision = state_.selection.revision;
            state_.selection.highlight_snapshot = std::move(picked.highlight_snapshot);

            if (state_.selection.total_matched_count > 0) {
                state_.status_message =
                    "Selected " + std::to_string(state_.selection.total_matched_count) +
                    (state_.selection.options.granularity == SelectionGranularity::Object
                         ? " object(s)"
                         : " element(s)");
            } else {
                state_.status_message = "Selection empty";
            }
            state_.status_level = "info";

            return CommandResult::Success(state_.selection.ToJson(true));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "selection.clear",
            "Clear all currently selected objects/elements and remove frozen viewport highlight outlines.",
            {}
        },
        [this](const JsonValue& /*args*/) -> CommandResult {
            state_.selection.ClearSelection();
            return CommandResult::Success(state_.selection.ToJson(false));
        }
    );

    commands_.RegisterCommand(
        CommandDescriptor{
            "selection.set_item_expanded",
            "Expand or collapse a selected item's read-only inspector card in the Selection panel.",
            {
                {"key", "string", "Stable provenance key of the selected item.", true},
                {"expanded", "bool", "Whether the card should be expanded.", true}
            }
        },
        [this](const JsonValue& args) -> CommandResult {
            const auto* key_field = args.FindField("key");
            const auto* exp_field = args.FindField("expanded");
            if (!key_field || !key_field->AsString() || !exp_field || !exp_field->AsBool()) {
                return CommandResult::Failure("Missing required parameters: key, expanded");
            }
            const std::string key = *key_field->AsString();
            const bool expanded = *exp_field->AsBool();
            for (auto& item : state_.selection.items) {
                if (item.id.key == key) {
                    item.expanded = expanded;
                    ++state_.selection.revision;
                    return CommandResult::Success(item.ToJson());
                }
            }
            return CommandResult::Failure("Unknown selected item key: " + key);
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
            "storage.memory_stats",
            "Inspect deduplicated memory footprint and per-track record counts across staging queue and snapshot store."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            return ProbeResult::Success(playback_.GetMemoryStats().ToJson());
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
                if (r) {
                    arr.PushBack(r->ToJson());
                }
            }
            JsonValue root = JsonValue::MakeObject();
            root.SetField("renderers", std::move(arr));
            return ProbeResult::Success(std::move(root));
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "workspace.config",
            "Inspect the active workspace's independent parameter configuration (config.json)."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            JsonValue root = JsonValue::MakeObject();
            root.SetField("workspace", state_.active_workspace);
            root.SetField("config", state_.workspace_config);
            return ProbeResult::Success(std::move(root));
        }
    );

    probes_.RegisterProbe(
        ProbeDescriptor{
            "selection.state",
            "Inspect active viewport selection tool state, options, and full traceable metadata of all selected objects/elements."
        },
        [this](const JsonValue& /*query*/) -> ProbeResult {
            return ProbeResult::Success(state_.selection.ToJson(true));
        }
    );
}

}  // namespace robot_replay
