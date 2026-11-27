#include "core/storage/config_store.h"

#include <algorithm>
#include <fstream>
#include <sstream>

#include "core/api/json_value.h"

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

std::filesystem::path ConfigStore::WorkspacePath(const std::string& name) const {
    return WorkspacesDir() / (name + ".json");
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
    root.SetField("last_speed", prefs.last_speed);
    root.SetField("last_normal_speed", prefs.last_normal_speed);
    root.SetField("last_log_directory", prefs.last_log_directory);
    root.SetField("last_workspace", prefs.last_workspace);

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
            if (entry.is_regular_file() && entry.path().extension() == ".json") {
                names.push_back(entry.path().stem().string());
            }
        }
    }

    std::sort(names.begin(), names.end());
    if (names.empty()) {
        names.push_back("default");
    }
    return names;
}

bool ConfigStore::LoadWorkspace(const std::string& name, WorkspaceConfig& out_ws) const {
    if (!IsEnabled() || name.empty()) {
        return false;
    }

    std::string text;
    if (!ReadFileToString(WorkspacePath(name), text)) {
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

    out_ws.renderers.clear();
    if (const auto* arr = parsed->FindField("renderers"); arr && arr->AsArray()) {
        for (const auto& item : *arr->AsArray()) {
            if (!item.IsObject()) {
                continue;
            }

            RendererConfig cfg;
            if (const auto* v = item.FindField("id"); v && v->AsString()) {
                cfg.id = *v->AsString();
            }
            if (const auto* v = item.FindField("kind"); v && v->AsString()) {
                RendererKind kind = RendererKind::PointCloud;
                if (!TryParseRendererKind(*v->AsString(), kind)) {
                    continue;
                }
                cfg.kind = kind;
            }
            if (const auto* v = item.FindField("name"); v && v->AsString()) {
                cfg.name = *v->AsString();
            }
            if (const auto* v = item.FindField("enabled"); v && v->AsBool()) {
                cfg.enabled = *v->AsBool();
            }
            if (const auto* v = item.FindField("expanded"); v && v->AsBool()) {
                cfg.expanded = *v->AsBool();
            }
            if (const auto* v = item.FindField("topic"); v && v->AsString()) {
                cfg.topic = *v->AsString();
            }
            if (const auto* v = item.FindField("sync_pose_type"); v && v->AsString()) {
                cfg.sync_pose_type = *v->AsString();
            }
            if (const auto* v = item.FindField("sync_pose_topic"); v && v->AsString()) {
                cfg.sync_pose_topic = *v->AsString();
            }
            if (const auto* v = item.FindField("color_name"); v && v->AsString()) {
                cfg.color_name = *v->AsString();
            }
            if (const auto* v = item.FindField("point_size"); v && v->AsDouble()) {
                cfg.point_size = static_cast<float>(*v->AsDouble());
            }
            if (const auto* v = item.FindField("grid_resolution"); v && v->AsDouble()) {
                cfg.grid_resolution = *v->AsDouble();
            }
            if (const auto* v = item.FindField("grid_subdivisions"); v && v->AsInt()) {
                cfg.grid_subdivisions = static_cast<int>(*v->AsInt());
            }
            if (const auto* v = item.FindField("grid_major_cells"); v && v->AsInt()) {
                cfg.grid_major_cells = static_cast<int>(*v->AsInt());
            }
            if (const auto* v = item.FindField("axes_style"); v && v->AsString()) {
                cfg.axes_style = *v->AsString();
            }
            if (const auto* v = item.FindField("axis_x_color"); v && v->AsString()) {
                cfg.axis_x_color = *v->AsString();
            }
            if (const auto* v = item.FindField("axis_y_color"); v && v->AsString()) {
                cfg.axis_y_color = *v->AsString();
            }
            if (const auto* v = item.FindField("axis_z_color"); v && v->AsString()) {
                cfg.axis_z_color = *v->AsString();
            }

            out_ws.renderers.push_back(std::move(cfg));
        }
    }

    return true;
}

bool ConfigStore::SaveWorkspace(const WorkspaceConfig& ws) const {
    if (!IsEnabled() || ws.name.empty()) {
        return false;
    }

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

    JsonValue arr = JsonValue::MakeArray();
    for (const auto& r : ws.renderers) {
        arr.PushBack(r.ToJson());
    }
    root.SetField("renderers", std::move(arr));

    return WriteStringToFile(WorkspacePath(ws.name), root.ToJsonString(true, 4) + "\n");
}

WorkspaceConfig ConfigStore::CreateDefaultWorkspaceConfig() {
    WorkspaceConfig ws;
    ws.name = "default";

    RendererConfig grid;
    grid.id = "renderer_1";
    grid.kind = RendererKind::Grid;
    grid.name = "Grid";
    grid.enabled = true;
    grid.expanded = false;
    grid.color_name = "gray";
    grid.grid_resolution = 1.0;
    grid.grid_subdivisions = 5;
    grid.grid_major_cells = 8;
    ws.renderers.push_back(std::move(grid));

    RendererConfig axes;
    axes.id = "renderer_2";
    axes.kind = RendererKind::Axes;
    axes.name = "Axes";
    axes.enabled = true;
    axes.expanded = false;
    axes.axes_style = "rgb";
    axes.color_name = "cyan";
    axes.axis_x_color = "red";
    axes.axis_y_color = "green";
    axes.axis_z_color = "blue";
    axes.point_size = 2.5f;
    ws.renderers.push_back(std::move(axes));

    RendererConfig cloud;
    cloud.id = "renderer_3";
    cloud.kind = RendererKind::PointCloud;
    cloud.name = "Point Cloud";
    cloud.enabled = true;
    cloud.expanded = false;
    cloud.topic = "/lidar/front_ground";
    cloud.sync_pose_type = "pose_3d";
    cloud.sync_pose_topic = "/localization/pose";
    cloud.color_name = "cyan";
    cloud.point_size = 3.0f;
    ws.renderers.push_back(std::move(cloud));

    RendererConfig pose;
    pose.id = "renderer_4";
    pose.kind = RendererKind::Pose;
    pose.name = "Pose";
    pose.enabled = true;
    pose.expanded = false;
    pose.topic = "/localization/pose";
    pose.color_name = "amber";
    pose.point_size = 1.2f;
    ws.renderers.push_back(std::move(pose));

    RendererConfig log_view;
    log_view.id = "renderer_5";
    log_view.kind = RendererKind::LogView;
    log_view.name = "Runtime Log";
    log_view.enabled = false;
    log_view.expanded = false;
    log_view.topic = "/system/log";
    ws.renderers.push_back(std::move(log_view));

    return ws;
}

}  // namespace robot_replay
