#ifndef ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_
#define ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_

#include <functional>
#include <vector>

#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include "core/state/app_state.h"

class QWindow;

namespace robot_replay {

// 平台特性与兼容性能力声明（由各平台实现文件在编译期静态提供，避免业务层散落 OS 判断）
struct PlatformCapabilities {
    // 切换主题或关闭模态窗后是否需要跨原生外观事务周期多次强刷窗口（macOS Cocoa + OpenGL 专属）
    bool needs_post_theme_window_repaint = false;
    // 是否支持动态切换应用图标风格（Rounded / Borderless）
    bool supports_dynamic_icon_style = false;
    // 是否支持将应用深浅色模式同步到原生窗口标题栏
    bool supports_native_titlebar_theme = false;
};

// 获取当前运行平台的特性能力表
const PlatformCapabilities& GetPlatformCapabilities();

// 强制当前应用进程使用英文区域设置
void ConfigurePlatformEnglishLocale();

// 将本应用所有窗口置于其他软件之上：先将主窗口置前，再依次将其他独立窗口置前（确保主窗口在最下层、小窗口均在上层可见）
void BringAllWindowsToFront(QWindow* main_window);

// 将指定窗口激活并拉到最前面（若已最小化则自动恢复）
void ActivateNativeWindow(QWindow* window);

// 动态切换应用图标的显示风格（rounded_rect=true 为圆角矩形底板，false 为无边界悬浮）
void ApplyApplicationIconStyle(const QString& icon_resource_path, bool rounded_rect);

// 将应用主题模式同步到平台原生窗口外观（仅 Dark / Light 手动切换）
void ApplyPlatformThemeMode(ThemeMode mode);

// 原生全局菜单栏同步与触发（macOS 优先以 NSApp.mainMenu 呈现，其他平台与测试桩保存结构化模型供查询/触发）：
// menus 结构为 [{ id, title, items: [{ type?, id, label, enabled?, checkable?, checked?, submenu? }] }]
void SyncNativeMenuBar(const QVariantList& menus,
                       std::function<void(const QString&)> on_item_triggered,
                       std::function<void()> on_about_to_open);
void ClearNativeMenuBar();
QVariantList GetNativeMenuBarModel();
bool TriggerNativeMenuItem(const QString& item_id);

// 原生主窗口宿主挂载与解绑（Linux X11 下用于 GTK3 GNOME HeaderBar + 可折叠菜单托管，其他平台空实现）
void AttachNativeMainWindow(QWindow* main_window);
void DetachNativeMainWindow();
QPointF GetNativeWindowGlobalOrigin(QWindow* window);

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_PLATFORM_WINDOW_H_
