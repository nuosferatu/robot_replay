#ifndef ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_
#define ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_

#include <functional>
#include <vector>

#include <QString>
#include <QStringList>

#include "core/state/app_state.h"

class QWindow;

namespace robot_replay {

// 平台特性与兼容性能力声明（由各平台实现文件在编译期静态提供，避免业务层散落 OS 判断）
struct PlatformCapabilities {
    // 切换主题或关闭模态窗后是否需要跨原生外观事务周期多次强刷窗口（macOS Cocoa + OpenGL 专属）
    bool needs_post_theme_window_repaint = false;
    // 是否支持原生标题栏右键窗口菜单
    bool supports_native_titlebar_dock_menu = false;
    // 是否支持动态切换应用图标风格（Rounded / Borderless）
    bool supports_dynamic_icon_style = false;
    // 是否支持将应用深浅色模式同步到原生窗口标题栏
    bool supports_native_titlebar_theme = false;
};

// 获取当前运行平台的特性能力表
const PlatformCapabilities& GetPlatformCapabilities();

// 强制当前应用进程使用英文区域与系统对话框语言
void ConfigurePlatformEnglishLocale();

// 配置原生窗口标题居中与标题栏按钮策略：
// only_close_button 为 true 时禁用最大化与最小化按钮，仅保留关闭按钮（用于模态设置窗）
void ConfigureNativeWindow(QWindow* window, bool only_close_button);

// 原生窗口标题栏右键菜单配置（主窗口与浮动独立窗口共用）：
// - 浮动窗口：Dock Window / 分隔线 / Status Bar(勾选) / 分隔线 / Minimize / Maximize / Close
// - 主窗口：Main Status Bar(勾选) / 分隔线 / Minimize / Maximize / Close
struct WindowTitlebarMenuConfig {
    bool has_dock = false;
    QString status_bar_label;
    std::function<bool()> is_status_bar_checked;
    std::function<void()> on_toggle_status_bar;
    std::function<void()> on_dock_window;
    std::function<void()> on_close_window;
};

// 为主窗口或浮动独立窗口注册/注销系统原生标题栏右键菜单
void RegisterWindowTitlebarMenu(QWindow* window, WindowTitlebarMenuConfig config);
void UnregisterWindowTitlebarMenu(QWindow* window);
void ClearWindowTitlebarMenus();
QStringList GetWindowTitlebarMenuItems(QWindow* window);
bool IsWindowTitlebarStatusBarChecked(QWindow* window);
bool TriggerWindowTitlebarDockAction(QWindow* window);
bool TriggerWindowTitlebarStatusBarToggle(QWindow* window);
bool TriggerWindowTitlebarCloseAction(QWindow* window);

// 将本应用所有窗口置于其他软件之上：先将主窗口置前，再依次将其他独立窗口置前（确保主窗口在最下层、小窗口均在上层可见）
void BringAllWindowsToFront(QWindow* main_window);

// 将指定窗口激活并拉到最前面（若已最小化则自动恢复）
void ActivateNativeWindow(QWindow* window);

// 对指定窗口执行系统原生最小化、最大化/还原切换、强制还原与全屏切换
void MinimizeNativeWindow(QWindow* window);
void ToggleZoomNativeWindow(QWindow* window);
void RestoreNativeWindow(QWindow* window);
bool IsNativeWindowMaximized(QWindow* window);
void ToggleFullScreenNativeWindow(QWindow* window);

// 动态切换应用图标的显示风格（rounded_rect=true 为圆角矩形底板，false 为无边界悬浮）
void ApplyApplicationIconStyle(const QString& icon_resource_path, bool rounded_rect);

// 检测当前操作系统主题是否为暗色模式（优先适配 macOS 系统外观）
bool IsPlatformDarkTheme();

// 将应用主题模式同步到平台原生窗口外观（System 跟随系统，Dark/Light 强制指定原生标题栏风格）
void ApplyPlatformThemeMode(ThemeMode mode);

// 订阅操作系统外观实时切换通知（如 macOS 系统设置切换深浅色），返回观察者句柄供析构时注销
void* RegisterPlatformThemeObserver(std::function<void()> on_changed);
void UnregisterPlatformThemeObserver(void* observer_handle);

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_
