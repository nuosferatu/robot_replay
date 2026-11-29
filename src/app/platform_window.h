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
    // 动态子菜单勾选状态是否需要手动回写原生菜单对象（绕过 macOS Qt 6 QCocoaMenu 缺陷）
    bool needs_native_menu_state_sync = false;
    // 是否使用屏幕顶部全局应用菜单栏（macOS 为 true，Windows/Linux 为 false）
    bool uses_global_menu_bar = false;
    // 是否支持原生标题栏右键“Dock Window”菜单项
    bool supports_native_titlebar_dock_menu = false;
    // 是否支持动态切换应用图标风格（Rounded / Borderless）
    bool supports_dynamic_icon_style = false;
    // 是否支持将应用深浅色模式同步到原生窗口标题栏
    bool supports_native_titlebar_theme = false;
};

// 获取当前运行平台的特性能力表
const PlatformCapabilities& GetPlatformCapabilities();

// 强制当前应用进程使用英文区域与系统菜单语言（例如 macOS 上显示 Preferences... 而非中文“首选项”），
// 并关闭 macOS 窗口恢复/“退出并保留窗口”持久化机制
void ConfigurePlatformEnglishLocale();

// 清理并持续监控 macOS 应用菜单，移除按住 Option 键出现的“Quit and Keep Windows”备用退出项
void InstallPlatformMenuSanitizer();
void UninstallPlatformMenuSanitizer();

// 绑定主窗口原生关闭通知（macOS 上关闭唯一主窗口即立即退出整个进程，不残留 0 窗口驻留状态）
void BindMainWindowCloseToQuit(QWindow* main_window, std::function<void()> on_main_window_closed);
void UnbindMainWindowCloseToQuit();

// 主动唤醒平台主事件循环，防止 macOS 上调用 QCoreApplication::quit() 后等待下一条 NSEvent 导致进程滞留
void WakePlatformEventLoop();

// 动态 View -> "Logs - <名称>" 子菜单的原生勾选状态快照（绕过 Qt 6 QCocoaMenu 动态插入子菜单不同步 state 的缺陷）
struct ViewLogSubmenuCheckState {
    QString submenu_title;
    bool hide_checked = false;
    bool dock_checked = false;
    bool float_checked = false;
    bool status_bar_checked = true;
};

// 将动态 Logs 子菜单与 Window 活动窗口列表的勾选状态直接同步到原生系统菜单项
void SyncNativeViewLogSubmenus(const std::vector<ViewLogSubmenuCheckState>& states);
void SyncNativeWindowMenuActiveTitle(const QString& active_title);

// 配置原生窗口标题居中与标题栏按钮策略：
// only_close_button 为 true 时禁用最大化与最小化按钮，仅保留关闭按钮（用于模态设置窗）
void ConfigureNativeWindow(QWindow* window, bool only_close_button);

// 为浮动独立窗口注册/注销系统原生标题栏右键菜单（Minimize / Maximize / Close / Dock Window）
void RegisterFloatingWindowTitlebarMenu(QWindow* window, std::function<void()> on_dock_window);
void UnregisterFloatingWindowTitlebarMenu(QWindow* window);
QStringList GetFloatingWindowTitlebarMenuItems(QWindow* window);
bool TriggerFloatingWindowTitlebarDockAction(QWindow* window);

// 将本应用所有窗口置于其他软件之上：先将主窗口置前，再依次将其他独立窗口置前（确保主窗口在最下层、小窗口均在上层可见）
void BringAllWindowsToFront(QWindow* main_window);

// 将指定窗口激活并拉到最前面（若已最小化则自动恢复）
void ActivateNativeWindow(QWindow* window);

// 对指定窗口执行系统原生最小化、缩放（最大化）与全屏切换
void MinimizeNativeWindow(QWindow* window);
void ToggleZoomNativeWindow(QWindow* window);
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
