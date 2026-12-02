#include "app/platform_window.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

#include <unordered_map>

#include <QGuiApplication>
#include <QIcon>
#include <QVariantMap>
#include <QWindow>

#include "app/app_icon_renderer.h"

namespace robot_replay {

namespace {

// Windows 10 20H1+ 与 Windows 11 的 DWM 沉浸式深色属性 ID
constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
constexpr DWORD kDwmwaUseImmersiveDarkModeBefore20H1 = 19;

ThemeMode g_theme_mode = ThemeMode::Dark;
QIcon g_current_app_icon;
QVariantList g_native_menu_model;
std::function<void(const QString&)> g_on_menu_item_triggered;
std::function<void()> g_on_menu_about_to_open;

bool FindEnabledMenuItemInList(const QVariantList& items, const QString& item_id) {
    for (const QVariant& iv : items) {
        const QVariantMap item = iv.toMap();
        const QString type = item.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("separator") || type == QStringLiteral("section")) {
            continue;
        }
        const bool enabled = !item.contains(QStringLiteral("enabled")) ||
                             item.value(QStringLiteral("enabled")).toBool();
        if (item.value(QStringLiteral("id")).toString() == item_id) {
            return enabled;
        }
        const QVariantList sub = item.value(QStringLiteral("submenu")).toList();
        if (!sub.isEmpty() && enabled && FindEnabledMenuItemInList(sub, item_id)) {
            return true;
        }
    }
    return false;
}

bool IsNativeMenuItemEnabled(const QVariantList& menus, const QString& item_id) {
    for (const QVariant& mv : menus) {
        if (FindEnabledMenuItemInList(mv.toMap().value(QStringLiteral("items")).toList(), item_id)) {
            return true;
        }
    }
    return false;
}

HWND ResolveHwnd(QWindow* window) {
    if (window == nullptr) {
        return nullptr;
    }
    const WId wid = window->winId();
    if (wid == 0) {
        return nullptr;
    }
    HWND hwnd = reinterpret_cast<HWND>(wid);
    return IsWindow(hwnd) ? hwnd : nullptr;
}

bool ComputeEffectiveDarkMode() {
    return g_theme_mode == ThemeMode::Dark;
}

void ApplyDwmDarkModeToHwnd(HWND hwnd, bool use_dark) {
    if (hwnd == nullptr || !IsWindow(hwnd)) {
        return;
    }
    const BOOL dark_value = use_dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(
            hwnd, kDwmwaUseImmersiveDarkMode, &dark_value, sizeof(dark_value)))) {
        DwmSetWindowAttribute(
            hwnd, kDwmwaUseImmersiveDarkModeBefore20H1, &dark_value, sizeof(dark_value));
    }
}

void ApplyDwmDarkModeToAllWindows() {
    if (qGuiApp == nullptr) {
        return;
    }
    const bool use_dark = ComputeEffectiveDarkMode();
    for (QWindow* win : qGuiApp->topLevelWindows()) {
        if (win == nullptr || !win->isVisible()) {
            continue;
        }
        ApplyDwmDarkModeToHwnd(ResolveHwnd(win), use_dark);
    }
}

}  // namespace

const PlatformCapabilities& GetPlatformCapabilities() {
    static constexpr PlatformCapabilities kCaps{
        /*needs_post_theme_window_repaint=*/false,
        /*supports_dynamic_icon_style=*/true,
        /*supports_native_titlebar_theme=*/true,
    };
    return kCaps;
}

void ConfigurePlatformEnglishLocale() {
    // Windows 下由 main.cc 的 QLocale::setDefault 统一设定英文区域，无需额外系统持久化配置
}

void BringAllWindowsToFront(QWindow* main_window) {
    auto bring_one = [](QWindow* win) {
        if (win == nullptr) {
            return;
        }
        if (win->windowState() & Qt::WindowMinimized) {
            win->showNormal();
        }
        if (HWND hwnd = ResolveHwnd(win)) {
            if (IsIconic(hwnd)) {
                ShowWindow(hwnd, SW_RESTORE);
            }
            BringWindowToTop(hwnd);
        }
        win->raise();
    };

    // 1. 先将主窗口置前，保证主窗口位于最下层
    bring_one(main_window);

    // 2. 依次将所有独立浮动窗叠放在主窗口之上，并激活最顶层窗口
    QWindow* top_window = main_window;
    if (qGuiApp != nullptr) {
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win == nullptr || win == main_window || !win->isVisible()) {
                continue;
            }
            bring_one(win);
            top_window = win;
        }
    }

    if (top_window != nullptr) {
        if (HWND top_hwnd = ResolveHwnd(top_window)) {
            SetForegroundWindow(top_hwnd);
        }
        top_window->requestActivate();
    }
}

void ActivateNativeWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    if (window->windowState() & Qt::WindowMinimized) {
        window->showNormal();
    }
    if (HWND hwnd = ResolveHwnd(window)) {
        if (IsIconic(hwnd)) {
            ShowWindow(hwnd, SW_RESTORE);
        }
        SetForegroundWindow(hwnd);
    }
    window->raise();
    window->requestActivate();
}

void ApplyApplicationIconStyle(const QString& icon_resource_path, bool rounded_rect) {
    const QImage styled = RenderStyledIconImage(icon_resource_path, rounded_rect);
    if (styled.isNull()) {
        return;
    }

    const QIcon icon = BuildMultiSizeAppIcon(styled);
    if (icon.isNull()) {
        return;
    }

    g_current_app_icon = icon;
    if (qGuiApp != nullptr) {
        qGuiApp->setWindowIcon(icon);
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win != nullptr) {
                win->setIcon(icon);
            }
        }
    }
}

void ApplyPlatformThemeMode(ThemeMode mode) {
    g_theme_mode = mode;
    ApplyDwmDarkModeToAllWindows();
}

void SyncNativeMenuBar(const QVariantList& menus,
                       std::function<void(const QString&)> on_item_triggered,
                       std::function<void()> on_about_to_open) {
    g_native_menu_model = menus;
    g_on_menu_item_triggered = std::move(on_item_triggered);
    g_on_menu_about_to_open = std::move(on_about_to_open);
}

void ClearNativeMenuBar() {
    g_native_menu_model.clear();
    g_on_menu_item_triggered = nullptr;
    g_on_menu_about_to_open = nullptr;
}

QVariantList GetNativeMenuBarModel() {
    return g_native_menu_model;
}

bool TriggerNativeMenuItem(const QString& item_id) {
    if (item_id.isEmpty() || !g_on_menu_item_triggered ||
        !IsNativeMenuItemEnabled(g_native_menu_model, item_id)) {
        return false;
    }
    auto cb = g_on_menu_item_triggered;
    cb(item_id);
    return true;
}

void AttachNativeMainWindow(QWindow* /*main_window*/) {}

void DetachNativeMainWindow() {}

QPointF GetNativeWindowGlobalOrigin(QWindow* window) {
    if (window == nullptr) {
        return QPointF();
    }
    return QPointF(window->x(), window->y());
}

}  // namespace robot_replay
