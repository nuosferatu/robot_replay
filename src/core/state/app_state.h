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
constexpr int DEFAULT_UI_FONT_SIZE = 12;
constexpr int DEFAULT_MONO_FONT_SIZE = 12;
constexpr int MIN_FONT_SIZE = 8;
constexpr int MAX_FONT_SIZE = 24;

// 显示坐标系枚举
enum class CoordFrame { BaseLink, Map };

// 界面与视口主题枚举（仅支持手动切换暗色、亮色）
enum class ThemeMode { Dark, Light };

// 应用图标表现形式枚举（圆角矩形底板 / 无边界悬浮）
enum class IconStyle { Rounded, Borderless };

// 界面布局密度枚举（紧凑工业风 / 宽松舒适布局）
enum class LayoutDensity { Compact, Comfortable };

// 界面缩放比枚举（100% / 125% / 150%）
enum class UiScale { Scale100, Scale125, Scale150 };

// 界面语言枚举（英文 / 简体中文）
enum class UiLanguage { En, ZhCn };

// 校验并规范化非等宽 UI 字体预设 ID
inline bool TryParseUiFontId(const std::string& text, std::string& out_id) {
    if (text == "sarasa_ui_sc" || text == "ibm_plex_sans_sc" ||
        text == "glow_sans_sc" || text == "noto_sans_sc") {
        out_id = text;
        return true;
    }
    return false;
}

// 校验并规范化等宽字体预设 ID
inline bool TryParseMonoFontId(const std::string& text, std::string& out_id) {
    if (text == "maple_mono_cn" || text == "sarasa_mono_sc") {
        out_id = text;
        return true;
    }
    return false;
}

// 校验字体字号（单位：px）
inline bool TryParseFontSize(int raw, int& out_size) {
    if (raw >= MIN_FONT_SIZE && raw <= MAX_FONT_SIZE) {
        out_size = raw;
        return true;
    }
    return false;
}

// 面板停靠/独立窗口模式枚举
enum class PanelDockMode { Dock, Float };

inline std::string PanelDockModeToString(PanelDockMode mode) {
    switch (mode) {
        case PanelDockMode::Dock:
            return "dock";
        case PanelDockMode::Float:
            return "float";
    }
    return "dock";
}

inline bool TryParsePanelDockMode(const std::string& text, PanelDockMode& out_mode) {
    if (text == "dock") {
        out_mode = PanelDockMode::Dock;
        return true;
    }
    if (text == "float") {
        out_mode = PanelDockMode::Float;
        return true;
    }
    return false;
}

// 单个固定面板的窗口模式记忆状态
struct PanelWindowState {
    PanelDockMode mode = PanelDockMode::Dock;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("mode", PanelDockModeToString(mode));
        return root;
    }

    static PanelWindowState FromJson(const JsonValue& obj) {
        PanelWindowState st;
        if (!obj.IsObject()) {
            return st;
        }
        if (const auto* v = obj.FindField("mode"); v && v->AsString()) {
            PanelDockMode parsed = PanelDockMode::Dock;
            if (TryParsePanelDockMode(*v->AsString(), parsed)) {
                st.mode = parsed;
            }
        }
        return st;
    }
};

// 边栏内单个面板槽位的顺序与高度分配权重
struct SidebarPanelSlot {
    std::string id;
    double weight = 1.0;

    static double NormalizeWeight(double raw) {
        if (!std::isfinite(raw) || raw <= 0.0) {
            return 1.0;
        }
        const double clamped = std::max(0.01, std::min(raw, 100.0));
        return std::round(clamped * 10000.0) / 10000.0;
    }

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("id", id);
        root.SetField("weight", NormalizeWeight(weight));
        return root;
    }
};

// 单侧边栏完整布局状态（宽度、面板排列顺序及高度权重比例）
struct SidebarLayoutState {
    int width = DEFAULT_LEFT_PANEL_WIDTH;
    std::vector<SidebarPanelSlot> panels;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("width", width);
        JsonValue arr = JsonValue::MakeArray();
        for (const auto& slot : panels) {
            if (!slot.id.empty()) {
                arr.PushBack(slot.ToJson());
            }
        }
        root.SetField("panels", std::move(arr));
        return root;
    }
};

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

inline std::string LayoutDensityToString(LayoutDensity density) {
    switch (density) {
        case LayoutDensity::Compact:
            return "compact";
        case LayoutDensity::Comfortable:
            return "comfortable";
    }
    return "compact";
}

inline bool TryParseLayoutDensity(const std::string& text, LayoutDensity& out_density) {
    if (text == "compact") {
        out_density = LayoutDensity::Compact;
        return true;
    }
    if (text == "comfortable") {
        out_density = LayoutDensity::Comfortable;
        return true;
    }
    return false;
}

inline std::string UiScaleToString(UiScale scale) {
    switch (scale) {
        case UiScale::Scale100:
            return "100%";
        case UiScale::Scale125:
            return "125%";
        case UiScale::Scale150:
            return "150%";
    }
    return "100%";
}

inline double UiScaleToFactor(UiScale scale) {
    switch (scale) {
        case UiScale::Scale100:
            return 1.0;
        case UiScale::Scale125:
            return 1.25;
        case UiScale::Scale150:
            return 1.5;
    }
    return 1.0;
}

inline bool TryParseUiScale(const std::string& text, UiScale& out_scale) {
    if (text == "100%" || text == "100" || text == "1.0" || text == "1") {
        out_scale = UiScale::Scale100;
        return true;
    }
    if (text == "125%" || text == "125" || text == "1.25") {
        out_scale = UiScale::Scale125;
        return true;
    }
    if (text == "150%" || text == "150" || text == "1.5") {
        out_scale = UiScale::Scale150;
        return true;
    }
    return false;
}

inline std::string UiLanguageToString(UiLanguage lang) {
    switch (lang) {
        case UiLanguage::En:
            return "en";
        case UiLanguage::ZhCn:
            return "zh_CN";
    }
    return "en";
}

inline bool TryParseUiLanguage(const std::string& text, UiLanguage& out_lang) {
    if (text == "en" || text == "en_US") {
        out_lang = UiLanguage::En;
        return true;
    }
    if (text == "zh_CN" || text == "zh-CN" || text == "zh") {
        out_lang = UiLanguage::ZhCn;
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

// 应用全局核心状态（拆分为全局记忆状态 + 当前 Workspace 可视化与布局状态）
struct AppState {
    // 1. 全局偏好与记忆状态（独立于具体 Workspace，持久化至 config/preferences.json）
    ThemeMode theme = ThemeMode::Dark;
    IconStyle icon_style = IconStyle::Rounded;
    LayoutDensity layout_density = LayoutDensity::Compact;
    UiScale ui_scale = UiScale::Scale100;
    UiLanguage language = UiLanguage::En;
    AsyncLoadMode async_load_mode = AsyncLoadMode::FullSpeed;
    std::string ui_font = "sarasa_ui_sc";
    std::string mono_font = "maple_mono_cn";
    int ui_font_size = DEFAULT_UI_FONT_SIZE;
    int mono_font_size = DEFAULT_MONO_FONT_SIZE;
    std::string active_workspace = "default";
    std::vector<std::string> available_workspaces = {"default"};
    std::vector<std::string> recent_log_directories;
    bool confirm_unsaved_workspace = false;  // 切换工作区或关闭窗口前，有未保存变更时是否弹窗提示
    bool settings_window_open = false;
    bool config_window_open = false;

    // 2. 当前 Workspace 状态（布局持久化至 config/workspaces/<name>/layout.json，参数持久化至 config.json）
    bool workspace_modified = false;  // 当前工作区的 layout.json 或 config.json 是否存在未保存修改
    JsonValue workspace_config = JsonValue::MakeObject();
    CameraState camera;
    CameraState default_camera;
    ViewportConfig viewport;
    bool camera_expanded = false;
    bool left_panel_visible = true;
    int left_panel_width = DEFAULT_LEFT_PANEL_WIDTH;
    int right_panel_width = DEFAULT_RIGHT_PANEL_WIDTH;
    bool debug_panel_visible = false;
    bool selection_panel_visible = false;
    bool details_panel_visible = false;
    bool images_panel_visible = false;
    bool logs_panel_visible = false;
    bool tracks_window_open = false;
    std::string tracks_group_by = "renderer";
    int64_t details_decay_ms = RendererConfig::DEFAULT_DECAY_MS;
    int64_t images_decay_ms = RendererConfig::DEFAULT_DECAY_MS;
    PanelWindowState displays_panel;
    PanelWindowState selection_panel;
    PanelWindowState details_panel;
    PanelWindowState images_panel;
    PanelWindowState logs_panel;
    PanelWindowState debug_panel;
    SidebarLayoutState left_sidebar;
    SidebarLayoutState right_sidebar;
    std::vector<RendererConfigPtr> renderers;
    SelectionState selection;

    // 当前视角是否已偏离本工作区保存的默认视角
    bool IsCameraModified() const {
        return !camera.Equals(default_camera);
    }

    // 3. 运行时临时状态消息与布局同步版本号（不计入 layout.json，也不触发未保存脏标记）
    uint64_t layout_revision = 0;
    std::string status_message = "";
    std::string status_level = "info";

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("theme", ThemeModeToString(theme));
        root.SetField("icon_style", IconStyleToString(icon_style));
        root.SetField("layout_density", LayoutDensityToString(layout_density));
        root.SetField("ui_scale", UiScaleToString(ui_scale));
        root.SetField("language", UiLanguageToString(language));
        root.SetField("async_load_mode", AsyncLoadModeToString(async_load_mode));
        root.SetField("ui_font", ui_font);
        root.SetField("mono_font", mono_font);
        root.SetField("ui_font_size", ui_font_size);
        root.SetField("mono_font_size", mono_font_size);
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
        root.SetField("debug_panel_visible", debug_panel_visible);
        root.SetField("selection_panel_visible", selection_panel_visible);
        root.SetField("details_panel_visible", details_panel_visible);
        root.SetField("images_panel_visible", images_panel_visible);
        root.SetField("logs_panel_visible", logs_panel_visible);
        root.SetField("confirm_unsaved_workspace", confirm_unsaved_workspace);
        root.SetField("settings_window_open", settings_window_open);
        root.SetField("config_window_open", config_window_open);
        root.SetField("tracks_window_open", tracks_window_open);
        root.SetField("tracks_group_by", tracks_group_by);
        root.SetField("workspace_modified", workspace_modified);
        root.SetField("workspace_config", workspace_config);
        root.SetField("selection", selection.ToJson(false));

        JsonValue panels_obj = JsonValue::MakeObject();
        panels_obj.SetField("displays", displays_panel.ToJson());
        panels_obj.SetField("selection", selection_panel.ToJson());
        panels_obj.SetField("details", details_panel.ToJson());
        panels_obj.SetField("images", images_panel.ToJson());
        panels_obj.SetField("logs", logs_panel.ToJson());
        panels_obj.SetField("debug", debug_panel.ToJson());
        root.SetField("panels", std::move(panels_obj));

        JsonValue sidebars_obj = JsonValue::MakeObject();
        sidebars_obj.SetField("left", left_sidebar.ToJson());
        sidebars_obj.SetField("right", right_sidebar.ToJson());
        root.SetField("sidebars", std::move(sidebars_obj));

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
