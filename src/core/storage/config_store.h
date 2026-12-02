#ifndef ROBOT_REPLAY_CORE_STORAGE_CONFIG_STORE_H_
#define ROBOT_REPLAY_CORE_STORAGE_CONFIG_STORE_H_

#include <filesystem>
#include <string>
#include <vector>

#include "core/state/app_state.h"

namespace robot_replay {

// 软件全局记忆数据结构（独立于具体 Workspace，保存至 config/preferences.json）
// - recent_log_directories 的第 0 条即为当前选中的日志目录（空数组表示未选择）；
// - normal_speed 记录常规回放速度档位，max_speed_mode 记录当前是否处于极速模式。
struct AppPreferences {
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
    std::string normal_speed = "1x";
    bool max_speed_mode = false;
    std::vector<std::string> recent_log_directories;
    std::string last_workspace = "default";
    bool confirm_unsaved_workspace = false;
};

// 单个 Workspace 可视化与布局状态文件结构（类似 .rviz，保存至 config/workspaces/<name>/layout.json）
struct WorkspaceConfig {
    std::string name = "default";
    CoordFrame coord_frame = CoordFrame::Map;
    CameraState default_camera;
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
    SelectionOptions selection_options;
    PanelWindowState displays_panel;
    PanelWindowState selection_panel;
    PanelWindowState details_panel;
    PanelWindowState images_panel;
    PanelWindowState logs_panel;
    PanelWindowState debug_panel;
    SidebarLayoutState left_sidebar;
    SidebarLayoutState right_sidebar;
    std::vector<RendererConfigPtr> renderers;
};

// 规范化左右边栏的宽度、面板列表顺序与权重，确保与当前 LogView 渲染器列表保持严格同步
void NormalizeWorkspaceSidebarLayouts(WorkspaceConfig& ws);

// 配置文件持久化读写器：
// - <root_dir>/preferences.json 保存全局偏好与历史记忆；
// - <root_dir>/workspaces/<name>/layout.json 保存对应工作区的可视化与面板布局（兼容读取旧版 <name>.json）；
// - <root_dir>/workspaces/<name>/config.json 独立保存该工作区的参数配置（解析器开关、后续算法参数等）。
class ConfigStore {
public:
    explicit ConfigStore(std::filesystem::path root_dir = {});

    bool IsEnabled() const { return !root_dir_.empty(); }
    const std::filesystem::path& RootDir() const { return root_dir_; }

    // 读取与保存全局记忆文件 preferences.json
    bool LoadPreferences(AppPreferences& out_prefs) const;
    bool SavePreferences(const AppPreferences& prefs) const;

    // 扫描 workspaces/ 目录下所有可用工作区名称
    std::vector<std::string> ListWorkspaces() const;

    // 读取与保存指定名称的 Workspace 布局配置文件（layout.json）
    bool LoadWorkspace(const std::string& name, WorkspaceConfig& out_ws) const;
    bool SaveWorkspace(const WorkspaceConfig& ws) const;

    // 读取与保存指定名称的 Workspace 独立参数配置文件（config.json）
    bool LoadWorkspaceParams(const std::string& name, JsonValue& out_params) const;
    bool SaveWorkspaceParams(const std::string& name, const JsonValue& params) const;

    // 生成首次启动时的默认初始 Workspace 配置
    static WorkspaceConfig CreateDefaultWorkspaceConfig();

    // 按具名工作区生成对应的初始默认布局（未特化的工作区沿用 default 布局模板）
    static WorkspaceConfig CreateDefaultWorkspaceConfigFor(const std::string& name);

    // 将 WorkspaceConfig 序列化为规范 JSON（用于落盘与内存基线差异比对）
    static JsonValue SerializeWorkspace(const WorkspaceConfig& ws);

private:
    std::filesystem::path PreferencesPath() const;
    std::filesystem::path WorkspacesDir() const;
    std::filesystem::path WorkspaceDir(const std::string& name) const;
    std::filesystem::path WorkspacePath(const std::string& name) const;
    std::filesystem::path LegacyWorkspacePath(const std::string& name) const;
    std::filesystem::path WorkspaceParamsPath(const std::string& name) const;

    std::filesystem::path root_dir_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STORAGE_CONFIG_STORE_H_
