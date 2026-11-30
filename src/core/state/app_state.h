#ifndef ROBOT_REPLAY_CORE_STATE_APP_STATE_H_
#define ROBOT_REPLAY_CORE_STATE_APP_STATE_H_

#include <cmath>
#include <string>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"
#include "core/selection/selection_types.h"
#include "core/state/renderer_config.h"
#include "core/storage/dual_buffer_loader.h"

namespace robot_replay {

// 视口与相机默认常量（按项目规范，常量不加 k 前缀）
constexpr double DEFAULT_CAMERA_YAW_DEG = -45.0;
constexpr double DEFAULT_CAMERA_PITCH_DEG = 32.0;
constexpr double DEFAULT_CAMERA_DISTANCE = 14.0;
constexpr double DEFAULT_CAMERA_FOV_DEG = 45.0;
constexpr double MIN_CAMERA_DISTANCE = 1.0;
constexpr double MAX_CAMERA_DISTANCE = 500.0;
constexpr double MIN_CAMERA_PITCH_DEG = -89.0;
constexpr double MAX_CAMERA_PITCH_DEG = 89.0;
constexpr double DEFAULT_GRID_HALF_EXTENT = 20.0;
constexpr double DEFAULT_GRID_SPACING = 1.0;
constexpr int DEFAULT_LEFT_PANEL_WIDTH = 272;
constexpr int DEFAULT_RIGHT_PANEL_WIDTH = 360;
constexpr int MIN_LEFT_PANEL_WIDTH = 210;
constexpr int MAX_LEFT_PANEL_WIDTH = 480;
constexpr int MIN_RIGHT_PANEL_WIDTH = 240;
constexpr int MAX_RIGHT_PANEL_WIDTH = 640;

// 显示坐标系枚举
enum class CoordFrame { BaseLink, Map };

// 界面与视口主题枚举（仅支持手动切换暗色、亮色）
enum class ThemeMode { Dark, Light };

// 应用图标表现形式枚举（圆角矩形底板 / 无边界悬浮）
enum class IconStyle { Rounded, Borderless };

// 3D 视口投影与视图模式枚举（常规透视 / 俯视正交 / 侧视正交）
enum class CameraViewMode { Perspective, TopOrtho, SideOrtho };

inline std::string CameraViewModeToString(CameraViewMode mode) {
    switch (mode) {
        case CameraViewMode::Perspective:
            return "perspective";
        case CameraViewMode::TopOrtho:
            return "top_ortho";
        case CameraViewMode::SideOrtho:
            return "side_ortho";
    }
    return "perspective";
}

inline bool TryParseCameraViewMode(const std::string& text, CameraViewMode& out_mode) {
    if (text == "perspective") {
        out_mode = CameraViewMode::Perspective;
        return true;
    }
    if (text == "top_ortho") {
        out_mode = CameraViewMode::TopOrtho;
        return true;
    }
    if (text == "side_ortho") {
        out_mode = CameraViewMode::SideOrtho;
        return true;
    }
    return false;
}

inline std::string CoordFrameToString(CoordFrame frame) {
    switch (frame) {
        case CoordFrame::BaseLink:
            return "base_link";
        case CoordFrame::Map:
            return "map";
    }
    return "base_link";
}

inline bool TryParseCoordFrame(const std::string& text, CoordFrame& out_frame) {
    if (text == "base_link") {
        out_frame = CoordFrame::BaseLink;
        return true;
    }
    if (text == "map") {
        out_frame = CoordFrame::Map;
        return true;
    }
    return false;
}

inline std::string ThemeModeToString(ThemeMode mode) {
    switch (mode) {
        case ThemeMode::Dark:
            return "dark";
        case ThemeMode::Light:
            return "light";
    }
    return "dark";
}

inline bool TryParseThemeMode(const std::string& text, ThemeMode& out_mode) {
    if (text == "dark") {
        out_mode = ThemeMode::Dark;
        return true;
    }
    if (text == "light") {
        out_mode = ThemeMode::Light;
        return true;
    }
    return false;
}

inline std::string IconStyleToString(IconStyle style) {
    switch (style) {
        case IconStyle::Rounded:
            return "rounded";
        case IconStyle::Borderless:
            return "borderless";
    }
    return "rounded";
}

inline bool TryParseIconStyle(const std::string& text, IconStyle& out_style) {
    if (text == "rounded") {
        out_style = IconStyle::Rounded;
        return true;
    }
    if (text == "borderless") {
        out_style = IconStyle::Borderless;
        return true;
    }
    return false;
}

// 3D 轨道相机状态（透视、俯视正交、侧视正交共享同一套焦点、方位角与缩放距离）
struct CameraState {
    double target_x = 0.0;
    double target_y = 0.0;
    double target_z = 0.0;
    double yaw_deg = DEFAULT_CAMERA_YAW_DEG;
    double pitch_deg = DEFAULT_CAMERA_PITCH_DEG;
    double distance = DEFAULT_CAMERA_DISTANCE;
    double fov_deg = DEFAULT_CAMERA_FOV_DEG;
    CameraViewMode view_mode = CameraViewMode::Perspective;

    // 判断两个相机视角是否一致（忽略微小浮点误差；投影浏览模式 view_mode 不视为视角变化）
    bool Equals(const CameraState& other) const {
        constexpr double EPS = 1e-4;
        return std::abs(target_x - other.target_x) < EPS &&
               std::abs(target_y - other.target_y) < EPS &&
               std::abs(target_z - other.target_z) < EPS &&
               std::abs(yaw_deg - other.yaw_deg) < EPS &&
               std::abs(pitch_deg - other.pitch_deg) < EPS &&
               std::abs(distance - other.distance) < EPS;
    }

    // 判断当前相机视角是否仍处于出厂初始默认状态
    bool IsDefault() const {
        return Equals(CameraState{});
    }

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();

        JsonValue target = JsonValue::MakeObject();
        target.SetField("x", target_x);
        target.SetField("y", target_y);
        target.SetField("z", target_z);

        root.SetField("target", std::move(target));
        root.SetField("yaw_deg", yaw_deg);
        root.SetField("pitch_deg", pitch_deg);
        root.SetField("distance", distance);
        root.SetField("fov_deg", fov_deg);
        root.SetField("view_mode", CameraViewModeToString(view_mode));
        root.SetField("is_default", IsDefault());
        return root;
    }
};

// 视口图层与显示配置
struct ViewportConfig {
    bool show_grid = true;
    bool show_axes = true;
    double grid_half_extent = DEFAULT_GRID_HALF_EXTENT;
    double grid_spacing = DEFAULT_GRID_SPACING;
    CoordFrame coord_frame = CoordFrame::Map;
    ThemeMode theme = ThemeMode::Dark;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("show_grid", show_grid);
        root.SetField("show_axes", show_axes);
        root.SetField("grid_half_extent", grid_half_extent);
        root.SetField("grid_spacing", grid_spacing);
        root.SetField("coord_frame", CoordFrameToString(coord_frame));
        root.SetField("theme", ThemeModeToString(theme));
        return root;
    }
};

// 应用全局核心状态（拆分为全局记忆状态 + 当前 Workspace 可视化状态）
struct AppState {
    // 1. 全局偏好与记忆状态（独立于具体 Workspace，持久化至 preferences.json）
    ThemeMode theme = ThemeMode::Dark;
    IconStyle icon_style = IconStyle::Rounded;
    AsyncLoadMode async_load_mode = AsyncLoadMode::FullSpeed;
    std::string active_workspace = "default";
    std::vector<std::string> available_workspaces = {"default"};
    std::vector<std::string> recent_log_directories;
    bool confirm_unsaved_workspace = false;  // 切换工作区或关闭窗口前，有未保存变更时是否弹窗提示
    bool settings_window_open = false;
    bool config_window_open = false;
    bool tracks_window_open = false;

    // 2. 当前 Workspace 状态（布局持久化至 workspaces/<name>/layout.json，参数持久化至 config.json）
    bool workspace_modified = false;  // 当前工作区的 layout.json 或 config.json 是否存在未保存修改
    JsonValue workspace_config = JsonValue::MakeObject();
    CameraState camera;
    CameraState default_camera;
    ViewportConfig viewport;
    bool camera_expanded = false;
    bool left_panel_visible = true;
    int left_panel_width = DEFAULT_LEFT_PANEL_WIDTH;
    int right_panel_width = DEFAULT_RIGHT_PANEL_WIDTH;
    bool status_bar_visible = true;
    bool debug_panel_visible = false;
    bool selection_panel_visible = false;
    std::vector<RendererConfigPtr> renderers;
    SelectionState selection;

    // 当前视角是否已偏离本工作区保存的默认视角
    bool IsCameraModified() const {
        return !camera.Equals(default_camera);
    }

    // 3. 运行时临时状态消息与非布局持久化面板运行时配置（不计入 layout.json，也不触发未保存脏标记）
    int64_t details_decay_ms = RendererConfig::DEFAULT_DECAY_MS;
    int64_t images_decay_ms = RendererConfig::DEFAULT_DECAY_MS;
    std::string status_message = "";
    std::string status_level = "info";

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("theme", ThemeModeToString(theme));
        root.SetField("icon_style", IconStyleToString(icon_style));
        root.SetField("async_load_mode", AsyncLoadModeToString(async_load_mode));
        root.SetField("active_workspace", active_workspace);

        JsonValue ws_arr = JsonValue::MakeArray();
        for (const auto& ws : available_workspaces) {
            ws_arr.PushBack(ws);
        }
        root.SetField("available_workspaces", std::move(ws_arr));

        JsonValue recent_arr = JsonValue::MakeArray();
        for (const auto& dir : recent_log_directories) {
            recent_arr.PushBack(dir);
        }
        root.SetField("recent_log_directories", std::move(recent_arr));

        root.SetField("camera", camera.ToJson());
        root.SetField("default_camera", default_camera.ToJson());
        root.SetField("camera_modified", IsCameraModified());
        root.SetField("camera_expanded", camera_expanded);
        root.SetField("viewport", viewport.ToJson());
        root.SetField("left_panel_visible", left_panel_visible);
        root.SetField("left_panel_width", left_panel_width);
        root.SetField("right_panel_width", right_panel_width);
        root.SetField("status_bar_visible", status_bar_visible);
        root.SetField("debug_panel_visible", debug_panel_visible);
        root.SetField("selection_panel_visible", selection_panel_visible);
        root.SetField("confirm_unsaved_workspace", confirm_unsaved_workspace);
        root.SetField("settings_window_open", settings_window_open);
        root.SetField("config_window_open", config_window_open);
        root.SetField("tracks_window_open", tracks_window_open);
        root.SetField("workspace_modified", workspace_modified);
        root.SetField("workspace_config", workspace_config);
        root.SetField("selection", selection.ToJson(false));

        JsonValue renderer_list = JsonValue::MakeArray();
        for (const auto& r : renderers) {
            if (r) {
                renderer_list.PushBack(r->ToJson());
            }
        }
        root.SetField("renderers", std::move(renderer_list));

        root.SetField("details_decay_ms", details_decay_ms);
        root.SetField("images_decay_ms", images_decay_ms);
        root.SetField("status_message", status_message);
        root.SetField("status_level", status_level);
        return root;
    }
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STATE_APP_STATE_H_
