#include "core/storage/config_store.h"

#include <algorithm>
#include <fstream>
#include <sstream>

#include "core/api/json_value.h"
#include "core/storage/path_utf8.h"

namespace robot_replay {

namespace {

bool ReadFileToString(const std::filesystem::path& path, std::string& out_content) {
    std::ifstream in(path);
    if (!in.is_open()) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out_content = ss.str();
    return true;
}

bool WriteStringToFile(const std::filesystem::path& path, const std::string& content) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        return false;
    }

    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out << content;
    return out.good();
}

int ClampInt(int val, int low, int high) {
    return std::max(low, std::min(val, high));
}

}  // namespace

ConfigStore::ConfigStore(std::filesystem::path root_dir) : root_dir_(std::move(root_dir)) {}

std::filesystem::path ConfigStore::PreferencesPath() const {
    return root_dir_ / "preferences.json";
}

std::filesystem::path ConfigStore::WorkspacesDir() const {
    return root_dir_ / "workspaces";
}

std::filesystem::path ConfigStore::WorkspaceDir(const std::string& name) const {
    return WorkspacesDir() / PathFromUtf8(name);
}

std::filesystem::path ConfigStore::WorkspacePath(const std::string& name) const {
    return WorkspaceDir(name) / "layout.json";
}

std::filesystem::path ConfigStore::LegacyWorkspacePath(const std::string& name) const {
    return WorkspacesDir() / PathFromUtf8(name + ".json");
}

std::filesystem::path ConfigStore::WorkspaceParamsPath(const std::string& name) const {
    return WorkspaceDir(name) / "config.json";
}

bool ConfigStore::LoadPreferences(AppPreferences& out_prefs) const {
    if (!IsEnabled()) {
        return false;
    }

    std::string text;
    if (!ReadFileToString(PreferencesPath(), text)) {
        return false;
    }

    const auto parsed = JsonValue::Parse(text);
    if (!parsed.has_value() || !parsed->IsObject()) {
        return false;
    }

    if (const auto* v = parsed->FindField("theme"); v && v->AsString()) {
        ThemeMode mode = ThemeMode::Dark;
        if (TryParseThemeMode(*v->AsString(), mode)) {
            out_prefs.theme = mode;
        }
    }
    if (const auto* v = parsed->FindField("icon_style"); v && v->AsString()) {
        IconStyle style = IconStyle::Rounded;
        if (TryParseIconStyle(*v->AsString(), style)) {
            out_prefs.icon_style = style;
        }
    }
    if (const auto* v = parsed->FindField("async_load_mode"); v && v->AsString()) {
        AsyncLoadMode load_mode = AsyncLoadMode::FullSpeed;
        if (TryParseAsyncLoadMode(*v->AsString(), load_mode)) {
            out_prefs.async_load_mode = load_mode;
        }
    }
    if (const auto* v = parsed->FindField("last_speed"); v && v->AsString()) {
        out_prefs.last_speed = *v->AsString();
    }
    if (const auto* v = parsed->FindField("last_normal_speed"); v && v->AsString()) {
        out_prefs.last_normal_speed = *v->AsString();
    } else if (out_prefs.last_speed != "MAX" && !out_prefs.last_speed.empty()) {
        out_prefs.last_normal_speed = out_prefs.last_speed;
    }
    if (const auto* v = parsed->FindField("last_log_directory"); v && v->AsString()) {
        out_prefs.last_log_directory = *v->AsString();
    }
    if (const auto* v = parsed->FindField("last_workspace"); v && v->AsString() &&
        !v->AsString()->empty()) {
        out_prefs.last_workspace = *v->AsString();
    }
    if (const auto* v = parsed->FindField("confirm_unsaved_workspace"); v && v->AsBool()) {
        out_prefs.confirm_unsaved_workspace = *v->AsBool();
    }

    out_prefs.recent_log_directories.clear();
    if (const auto* arr = parsed->FindField("recent_log_directories"); arr && arr->AsArray()) {
        for (const auto& item : *arr->AsArray()) {
            if (item.AsString() && !item.AsString()->empty()) {
                out_prefs.recent_log_directories.push_back(*item.AsString());
            }
        }
    }

    return true;
}

bool ConfigStore::SavePreferences(const AppPreferences& prefs) const {
    if (!IsEnabled()) {
        return false;
    }

    JsonValue root = JsonValue::MakeObject();
    root.SetField("theme", ThemeModeToString(prefs.theme));
    root.SetField("icon_style", IconStyleToString(prefs.icon_style));
    root.SetField("async_load_mode", AsyncLoadModeToString(prefs.async_load_mode));
    root.SetField("last_speed", prefs.last_speed);
    root.SetField("last_normal_speed", prefs.last_normal_speed);
    root.SetField("last_log_directory", prefs.last_log_directory);
    root.SetField("last_workspace", prefs.last_workspace);
    root.SetField("confirm_unsaved_workspace", prefs.confirm_unsaved_workspace);

    JsonValue recent = JsonValue::MakeArray();
    for (const auto& dir : prefs.recent_log_directories) {
        recent.PushBack(dir);
    }
    root.SetField("recent_log_directories", std::move(recent));

    return WriteStringToFile(PreferencesPath(), root.ToJsonString(true, 4) + "\n");
}

std::vector<std::string> ConfigStore::ListWorkspaces() const {
    std::vector<std::string> names;
    if (!IsEnabled()) {
        return {"default"};
    }

    std::error_code ec;
    if (std::filesystem::exists(WorkspacesDir(), ec) &&
        std::filesystem::is_directory(WorkspacesDir(), ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(WorkspacesDir(), ec)) {
            if (entry.is_directory()) {
                names.push_back(PathToUtf8(entry.path().filename()));
            } else if (entry.is_regular_file() && entry.path().extension() == ".json") {
                names.push_back(PathToUtf8(entry.path().stem()));
            }
        }
    }

    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    if (names.empty()) {
        names.push_back("default");
    }
    return names;
}

bool ConfigStore::LoadWorkspace(const std::string& name, WorkspaceConfig& out_ws) const {
    if (!IsEnabled() || name.empty()) {
        return false;
    }

    // 优先读取 workspaces/<name>/layout.json，若不存在则兼容回退读取旧版 workspaces/<name>.json
    std::string text;
    if (!ReadFileToString(WorkspacePath(name), text) &&
        !ReadFileToString(LegacyWorkspacePath(name), text)) {
        return false;
    }

    const auto parsed = JsonValue::Parse(text);
    if (!parsed.has_value() || !parsed->IsObject()) {
        return false;
    }

    out_ws = WorkspaceConfig{};
    out_ws.name = name;

    if (const auto* v = parsed->FindField("coord_frame"); v && v->AsString()) {
        CoordFrame frame = CoordFrame::Map;
        if (TryParseCoordFrame(*v->AsString(), frame)) {
            out_ws.coord_frame = frame;
        }
    }

    if (const auto* cam = parsed->FindField("camera"); cam && cam->IsObject()) {
        if (const auto* t = cam->FindField("target"); t && t->IsObject()) {
            if (const auto* x = t->FindField("x"); x && x->AsDouble()) {
                out_ws.default_camera.target_x = *x->AsDouble();
            }
            if (const auto* y = t->FindField("y"); y && y->AsDouble()) {
                out_ws.default_camera.target_y = *y->AsDouble();
            }
            if (const auto* z = t->FindField("z"); z && z->AsDouble()) {
                out_ws.default_camera.target_z = *z->AsDouble();
            }
        }
        if (const auto* v = cam->FindField("yaw_deg"); v && v->AsDouble()) {
            out_ws.default_camera.yaw_deg = *v->AsDouble();
        }
        if (const auto* v = cam->FindField("pitch_deg"); v && v->AsDouble()) {
            out_ws.default_camera.pitch_deg = *v->AsDouble();
        }
        if (const auto* v = cam->FindField("distance"); v && v->AsDouble()) {
            out_ws.default_camera.distance = *v->AsDouble();
        }
        if (const auto* v = cam->FindField("fov_deg"); v && v->AsDouble()) {
            out_ws.default_camera.fov_deg = *v->AsDouble();
        }
        // 启动/加载工作区时始终保持默认透视投影，不从布局恢复俯视或侧视正交模式
        out_ws.default_camera.view_mode = CameraViewMode::Perspective;
    }

    if (const auto* v = parsed->FindField("camera_expanded"); v && v->AsBool()) {
        out_ws.camera_expanded = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("left_panel_visible"); v && v->AsBool()) {
        out_ws.left_panel_visible = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("left_panel_width"); v && v->AsInt()) {
        out_ws.left_panel_width = ClampInt(
            static_cast<int>(*v->AsInt()), MIN_LEFT_PANEL_WIDTH, MAX_LEFT_PANEL_WIDTH);
    }
    if (const auto* v = parsed->FindField("right_panel_width"); v && v->AsInt()) {
        out_ws.right_panel_width = ClampInt(
            static_cast<int>(*v->AsInt()), MIN_RIGHT_PANEL_WIDTH, MAX_RIGHT_PANEL_WIDTH);
    }
    if (const auto* v = parsed->FindField("status_bar_visible"); v && v->AsBool()) {
        out_ws.status_bar_visible = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("debug_panel_visible"); v && v->AsBool()) {
        out_ws.debug_panel_visible = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("selection_panel_visible"); v && v->AsBool()) {
        out_ws.selection_panel_visible = *v->AsBool();
    }

    out_ws.renderers.clear();
    if (const auto* arr = parsed->FindField("renderers"); arr && arr->AsArray()) {
        for (const auto& item : *arr->AsArray()) {
            if (RendererConfigPtr cfg = DeserializeRendererConfig(item)) {
                // Logs 窗口内的过滤与显示开关不从 layout.json 恢复，始终使用运行期默认值
                if (auto* log_cfg = dynamic_cast<LogViewRendererConfig*>(cfg.get())) {
                    log_cfg->tag_filter = "All";
                    log_cfg->rainbow_colors = true;
                    log_cfg->show_tag = true;
                    log_cfg->follow = true;
                }
                out_ws.renderers.push_back(std::move(cfg));
            }
        }
    }

    return true;
}

JsonValue ConfigStore::SerializeWorkspace(const WorkspaceConfig& ws) {
    JsonValue root = JsonValue::MakeObject();
    root.SetField("name", ws.name);
    root.SetField("coord_frame", CoordFrameToString(ws.coord_frame));
    root.SetField("camera", ws.default_camera.ToJson());
    root.SetField("camera_expanded", ws.camera_expanded);
    root.SetField("left_panel_visible", ws.left_panel_visible);
    root.SetField("left_panel_width", ws.left_panel_width);
    root.SetField("right_panel_width", ws.right_panel_width);
    root.SetField("status_bar_visible", ws.status_bar_visible);
    root.SetField("debug_panel_visible", ws.debug_panel_visible);
    root.SetField("selection_panel_visible", ws.selection_panel_visible);

    JsonValue arr = JsonValue::MakeArray();
    for (const auto& r : ws.renderers) {
        if (r) {
            arr.PushBack(r->ToLayoutJson());
        }
    }
    root.SetField("renderers", std::move(arr));
    return root;
}

bool ConfigStore::SaveWorkspace(const WorkspaceConfig& ws) const {
    if (!IsEnabled() || ws.name.empty()) {
        return false;
    }

    const JsonValue root = SerializeWorkspace(ws);
    return WriteStringToFile(WorkspacePath(ws.name), root.ToJsonString(true, 4) + "\n");
}

bool ConfigStore::LoadWorkspaceParams(const std::string& name, JsonValue& out_params) const {
    if (!IsEnabled() || name.empty()) {
        return false;
    }

    std::string text;
    if (!ReadFileToString(WorkspaceParamsPath(name), text)) {
        return false;
    }

    const auto parsed = JsonValue::Parse(text);
    if (!parsed.has_value() || !parsed->IsObject()) {
        return false;
    }

    out_params = *parsed;
    return true;
}

bool ConfigStore::SaveWorkspaceParams(const std::string& name, const JsonValue& params) const {
    if (!IsEnabled() || name.empty() || !params.IsObject()) {
        return false;
    }

    return WriteStringToFile(WorkspaceParamsPath(name), params.ToJsonString(true, 4) + "\n");
}

WorkspaceConfig ConfigStore::CreateDefaultWorkspaceConfig() {
    WorkspaceConfig ws;
    ws.name = "default";

    auto grid = std::make_shared<GridRendererConfig>();
    grid->id = "renderer_1";
    grid->name = "Grid";
    grid->enabled = true;
    grid->expanded = false;
    grid->color_name = "gray";
    grid->grid_resolution = 1.0;
    grid->grid_subdivisions = 5;
    grid->grid_major_cells = 8;
    ws.renderers.push_back(std::move(grid));

    auto axes = std::make_shared<AxesRendererConfig>();
    axes->id = "renderer_2";
    axes->name = "Axes";
    axes->enabled = true;
    axes->expanded = false;
    axes->shape_style = "flat";
    axes->axes_style = "rgb";
    axes->color_name = "cyan";
    axes->axis_x_color = "red";
    axes->axis_y_color = "green";
    axes->axis_z_color = "blue";
    axes->axis_length = 2.5f;
    axes->line_radius = 0.03f;
    axes->head_ratio = 0.2f;
    axes->head_radius = 0.08f;
    ws.renderers.push_back(std::move(axes));

    auto cloud = std::make_shared<PointCloudRendererConfig>();
    cloud->id = "renderer_3";
    cloud->name = "Point Cloud";
    cloud->enabled = true;
    cloud->expanded = false;
    cloud->topic = "/input/lidar/front_ground";
    cloud->sync_pose_type = "pose_3d";
    cloud->sync_pose_topic = "/input/localization/pose";
    cloud->color_mode = "solid";
    cloud->color_name = "cyan";
    cloud->color_channel = "intensity";
    cloud->colormap = "jet";
    cloud->min_value = 0.0f;
    cloud->max_value = 1.0f;
    cloud->point_size = 3.0f;
    ws.renderers.push_back(std::move(cloud));

    auto pose = std::make_shared<Pose3DRendererConfig>();
    pose->id = "renderer_4";
    pose->name = "Pose 3D";
    pose->enabled = true;
    pose->expanded = false;
    pose->topic = "/input/localization/pose";
    pose->pose_style = "arrow";
    pose->color_name = "amber";
    pose->length = 1.2f;
    pose->line_radius = 0.04f;
    pose->head_ratio = 0.25f;
    pose->head_radius = 0.12f;
    pose->origin_radius = 0.12f;
    pose->robot_color = "blue";
    pose->robot_radius = 0.35f;
    pose->robot_height = 0.5f;
    ws.renderers.push_back(std::move(pose));

    auto log_view = std::make_shared<LogViewRendererConfig>();
    log_view->id = "renderer_5";
    log_view->name = "Runtime Log";
    log_view->enabled = false;
    log_view->expanded = false;
    log_view->topic = "/input/system/log";
    ws.renderers.push_back(std::move(log_view));

    return ws;
}

WorkspaceConfig ConfigStore::CreateDefaultWorkspaceConfigFor(const std::string& name) {
    if (name != "tof_dynamic_obstacle") {
        WorkspaceConfig ws = CreateDefaultWorkspaceConfig();
        if (!name.empty()) {
            ws.name = name;
        }
        return ws;
    }

    WorkspaceConfig ws;
    ws.name = "tof_dynamic_obstacle";

    auto grid = std::make_shared<GridRendererConfig>();
    grid->id = "renderer_1";
    grid->name = "Grid";
    grid->enabled = true;
    grid->expanded = false;
    grid->color_name = "gray";
    grid->grid_resolution = 1.0;
    grid->grid_subdivisions = 5;
    grid->grid_major_cells = 8;
    ws.renderers.push_back(std::move(grid));

    auto axes = std::make_shared<AxesRendererConfig>();
    axes->id = "renderer_2";
    axes->name = "Axes";
    axes->enabled = true;
    axes->expanded = false;
    axes->shape_style = "flat";
    axes->axes_style = "rgb";
    axes->color_name = "cyan";
    axes->axis_x_color = "red";
    axes->axis_y_color = "green";
    axes->axis_z_color = "blue";
    axes->axis_length = 1.0f;
    axes->line_radius = 0.02f;
    axes->head_ratio = 0.2f;
    axes->head_radius = 0.05f;
    ws.renderers.push_back(std::move(axes));

    auto multi_tof = std::make_shared<MultiTofPointsRendererConfig>();
    multi_tof->id = "renderer_3";
    multi_tof->name = "Multi ToF Points";
    multi_tof->enabled = true;
    multi_tof->expanded = false;
    multi_tof->topic = "/input/tof/multi_points";
    multi_tof->sync_pose_type = "pose_3d";
    multi_tof->sync_pose_topic = "/input/localization/slam_pose_3d";
    multi_tof->top_color = "cyan";
    multi_tof->rear_color = "amber";
    multi_tof->bottom_color = "green";
    multi_tof->point_size = 3.0f;
    ws.renderers.push_back(std::move(multi_tof));

    auto slam_pose = std::make_shared<Pose3DRendererConfig>();
    slam_pose->id = "renderer_4";
    slam_pose->name = "SLAM Pose 3D";
    slam_pose->enabled = true;
    slam_pose->expanded = false;
    slam_pose->topic = "/input/localization/slam_pose_3d";
    slam_pose->pose_style = "robot";
    slam_pose->color_name = "amber";
    slam_pose->length = 0.4f;
    slam_pose->line_radius = 0.015f;
    slam_pose->head_ratio = 0.3f;
    slam_pose->head_radius = 0.04f;
    slam_pose->robot_color = "blue";
    slam_pose->robot_radius = 0.17f;
    slam_pose->robot_height = 0.15f;
    ws.renderers.push_back(std::move(slam_pose));

    auto make_split_cloud = [](const std::string& id,
                               const std::string& label,
                               const std::string& topic,
                               const std::string& color) {
        auto pc = std::make_shared<PointCloudRendererConfig>();
        pc->id = id;
        pc->name = label;
        pc->enabled = false;
        pc->expanded = false;
        pc->topic = topic;
        pc->sync_pose_type = "pose_3d";
        pc->sync_pose_topic = "/input/localization/slam_pose_3d";
        pc->color_mode = "solid";
        pc->color_name = color;
        pc->point_size = 3.0f;
        return pc;
    };
    ws.renderers.push_back(make_split_cloud("renderer_5", "ToF Top", "/sim/tof/top", "cyan"));
    ws.renderers.push_back(make_split_cloud("renderer_6", "ToF Rear", "/sim/tof/rear", "amber"));
    ws.renderers.push_back(make_split_cloud("renderer_7", "ToF Bottom", "/sim/tof/bottom", "green"));

    auto perceptor_log = std::make_shared<LogViewRendererConfig>();
    perceptor_log->id = "renderer_8";
    perceptor_log->name = "Perceptor Log";
    perceptor_log->enabled = false;
    perceptor_log->expanded = false;
    perceptor_log->topic = "/input/perceptor/log";
    ws.renderers.push_back(std::move(perceptor_log));

    return ws;
}

}  // namespace robot_replay
