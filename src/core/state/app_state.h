#ifndef ROBOT_REPLAY_CORE_STATE_APP_STATE_H_
#define ROBOT_REPLAY_CORE_STATE_APP_STATE_H_

#include <cmath>
#include <string>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"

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

// 界面与视口主题枚举
enum class ThemeMode { Dark, Light };

// 应用图标表现形式枚举（圆角矩形底板 / 无边界悬浮）
enum class IconStyle { Rounded, Borderless };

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

// 3D 轨道相机状态
struct CameraState {
    double target_x = 0.0;
    double target_y = 0.0;
    double target_z = 0.0;
    double yaw_deg = DEFAULT_CAMERA_YAW_DEG;
    double pitch_deg = DEFAULT_CAMERA_PITCH_DEG;
    double distance = DEFAULT_CAMERA_DISTANCE;
    double fov_deg = DEFAULT_CAMERA_FOV_DEG;

    // 判断两个相机视角是否一致（忽略微小浮点误差）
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

// 左侧边栏统一图层渲染器种类（Grid、Axes、PointCloud、Pose、LogView 均作为可多实例添加的渲染器）
enum class RendererKind { Grid, Axes, PointCloud, Pose, LogView };

inline std::string RendererKindToString(RendererKind kind) {
    switch (kind) {
        case RendererKind::Grid:
            return "grid";
        case RendererKind::Axes:
            return "axes";
        case RendererKind::PointCloud:
            return "point_cloud";
        case RendererKind::Pose:
            return "pose";
        case RendererKind::LogView:
            return "log_view";
    }
    return "point_cloud";
}

inline bool TryParseRendererKind(const std::string& text, RendererKind& out_kind) {
    if (text == "grid") {
        out_kind = RendererKind::Grid;
        return true;
    }
    if (text == "axes") {
        out_kind = RendererKind::Axes;
        return true;
    }
    if (text == "point_cloud") {
        out_kind = RendererKind::PointCloud;
        return true;
    }
    if (text == "pose") {
        out_kind = RendererKind::Pose;
        return true;
    }
    if (text == "log_view") {
        out_kind = RendererKind::LogView;
        return true;
    }
    return false;
}

inline DataType ExpectedDataTypeForRenderer(RendererKind kind) {
    switch (kind) {
        case RendererKind::PointCloud:
            return DataType::PointCloud3D;
        case RendererKind::Pose:
            return DataType::Pose3D;
        case RendererKind::LogView:
            return DataType::TextLog;
        case RendererKind::Grid:
        case RendererKind::Axes:
            return DataType::Unknown;
    }
    return DataType::Unknown;
}

// 单个可视化渲染器配置（支持同类型多实例与显式 Pose 类型+Topic 严格同步绑定）
struct RendererConfig {
    std::string id;
    RendererKind kind = RendererKind::PointCloud;
    std::string name;
    bool enabled = true;
    bool expanded = false;

    // 通用数据绑定属性（点云 / 位姿 / 日志）
    std::string topic;
    std::string sync_pose_type;  // 仅点云有效：为空或 "None" 表示不同步；否则必须为唯一合法 Pose
                                 // 类型（如 pose_2d / pose_3d）
    std::string
        sync_pose_topic;  // 仅点云且选中 sync_pose_type 时有效：支持动态 Topic 或手动预设自定义名
    std::string color_name = "cyan";  // 预设颜色：gray / cyan / green / amber / red / blue / white
    float point_size = 3.0f;          // 点云为点尺寸（px），Pose 为箭头缩放，Axes 为轴长度（m）

    // Grid 网格专用属性
    double grid_resolution = 1.0;  // 最小小格子边长（米）
    int grid_subdivisions = 5;     // 每个大格内包含的小格子数
    int grid_major_cells = 8;      // 总共大格子数（沿 X/Y 轴总跨度，围绕原点对称分布）

    // Axes 坐标轴专用属性
    std::string axes_style =
        "rgb";  // rgb（红绿蓝三色） / solid（纯色） / custom（三轴各自独立选色）
    std::string axis_x_color = "red";
    std::string axis_y_color = "green";
    std::string axis_z_color = "blue";

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("id", id);
        root.SetField("kind", RendererKindToString(kind));
        root.SetField("name", name);
        root.SetField("enabled", enabled);
        root.SetField("expanded", expanded);
        root.SetField("topic", topic);
        root.SetField("sync_pose_type", sync_pose_type);
        root.SetField("sync_pose_topic", sync_pose_topic);
        root.SetField("color_name", color_name);
        root.SetField("point_size", static_cast<double>(point_size));
        root.SetField("grid_resolution", grid_resolution);
        root.SetField("grid_subdivisions", grid_subdivisions);
        root.SetField("grid_major_cells", grid_major_cells);
        root.SetField("axes_style", axes_style);
        root.SetField("axis_x_color", axis_x_color);
        root.SetField("axis_y_color", axis_y_color);
        root.SetField("axis_z_color", axis_z_color);
        return root;
    }
};

// 应用全局核心状态（拆分为全局记忆状态 + 当前 Workspace 可视化状态）
struct AppState {
    // 1. 全局偏好与记忆状态（独立于具体 Workspace，持久化至 preferences.json）
    ThemeMode theme = ThemeMode::Dark;
    IconStyle icon_style = IconStyle::Rounded;
    std::string active_workspace = "default";
    std::vector<std::string> available_workspaces = {"default"};
    std::vector<std::string> recent_log_directories;
    bool settings_window_open = false;

    // 2. 当前 Workspace 状态（类似 .rviz，持久化至 workspaces/<name>.json）
    CameraState camera;
    CameraState default_camera;
    ViewportConfig viewport;
    bool camera_expanded = false;
    bool left_panel_visible = true;
    int left_panel_width = DEFAULT_LEFT_PANEL_WIDTH;
    int right_panel_width = DEFAULT_RIGHT_PANEL_WIDTH;
    bool status_bar_visible = true;
    bool debug_panel_visible = false;
    std::vector<RendererConfig> renderers;

    // 当前视角是否已偏离本工作区保存的默认视角
    bool IsCameraModified() const {
        return !camera.Equals(default_camera);
    }

    // 3. 运行时临时状态消息
    std::string status_message = "";
    std::string status_level = "info";

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("theme", ThemeModeToString(theme));
        root.SetField("icon_style", IconStyleToString(icon_style));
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
        root.SetField("settings_window_open", settings_window_open);

        JsonValue renderer_list = JsonValue::MakeArray();
        for (const auto& r : renderers) {
            renderer_list.PushBack(r.ToJson());
        }
        root.SetField("renderers", std::move(renderer_list));

        root.SetField("status_message", status_message);
        root.SetField("status_level", status_level);
        return root;
    }
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STATE_APP_STATE_H_
