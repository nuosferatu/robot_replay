#ifndef ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_
#define ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_

#include <functional>

#include <QString>

#include "core/state/app_state.h"

class QWindow;

namespace robot_replay {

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

// 配置原生窗口标题居中与标题栏按钮策略：
// only_close_button 为 true 时禁用最大化与最小化按钮，仅保留关闭按钮（用于模态设置窗）
void ConfigureNativeWindow(QWindow* window, bool only_close_button);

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
