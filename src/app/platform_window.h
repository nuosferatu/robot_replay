#ifndef ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_
#define ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_

#include <QString>

class QWindow;

namespace robot_replay {

// 强制当前应用进程使用英文区域与系统菜单语言（例如 macOS 上显示 Preferences... 而非中文“首选项”）
void ConfigurePlatformEnglishLocale();

// 配置原生窗口标题居中与标题栏按钮策略：
// only_close_button 为 true 时禁用最大化与最小化按钮，仅保留关闭按钮（用于模态设置窗）
void ConfigureNativeWindow(QWindow* window, bool only_close_button);

// 动态切换应用图标的显示风格（rounded_rect=true 为圆角矩形底板，false 为无边界悬浮）
void ApplyApplicationIconStyle(const QString& icon_resource_path, bool rounded_rect);

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_
