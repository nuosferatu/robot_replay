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
#include <QWindow>

#include "app/app_icon_renderer.h"

namespace robot_replay {

namespace {

// Windows 10 20H1+ 与 Windows 11 的 DWM 沉浸式深色属性及圆角偏好属性 ID
constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
constexpr DWORD kDwmwaUseImmersiveDarkModeBefore20H1 = 19;
constexpr DWORD kDwmwaWindowCornerPreference = 33;
constexpr DWORD kDwmwcpDoNotRound = 1;

struct WindowTitlebarEntry {
    HWND hwnd = nullptr;
    WindowTitlebarMenuConfig config;
};

ThemeMode g_theme_mode = ThemeMode::Dark;
QIcon g_current_app_icon;
std::unordered_map<QWindow*, WindowTitlebarEntry> g_titlebar_entries;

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
        /*supports_native_titlebar_dock_menu=*/true,
        /*supports_dynamic_icon_style=*/true,
        /*supports_native_titlebar_theme=*/true,
    };
    return kCaps;
}

void ConfigurePlatformEnglishLocale() {
    // Windows 下由 main.cc 的 QLocale::setDefault 统一设定英文区域，无需额外系统持久化配置
}

void ConfigureNativeWindow(QWindow* window, bool /*only_close_button*/) {
    if (window == nullptr) {
        return;
    }

    if (!g_current_app_icon.isNull()) {
        window->setIcon(g_current_app_icon);
    }

    HWND hwnd = ResolveHwnd(window);
    if (hwnd == nullptr) {
        return;
    }

    // 同步当前深浅色模式并强制关闭 Windows 11 DWM 自动圆角，确保全平台统一四角直角
    ApplyDwmDarkModeToHwnd(hwnd, ComputeEffectiveDarkMode());
    const DWORD corner_pref = kDwmwcpDoNotRound;
    DwmSetWindowAttribute(
        hwnd, kDwmwaWindowCornerPreference, &corner_pref, sizeof(corner_pref));
}

void RegisterWindowTitlebarMenu(QWindow* window, WindowTitlebarMenuConfig config) {
    if (window == nullptr) {
        return;
    }

    HWND hwnd = ResolveHwnd(window);
    g_titlebar_entries[window] = WindowTitlebarEntry{hwnd, std::move(config)};
}

void UnregisterWindowTitlebarMenu(QWindow* window) {
    if (window == nullptr) {
        return;
    }

    g_titlebar_entries.erase(window);
}

void ClearWindowTitlebarMenus() {
    g_titlebar_entries.clear();
}

QStringList GetWindowTitlebarMenuItems(QWindow* window) {
    if (window == nullptr) {
        return {};
    }
    const auto it = g_titlebar_entries.find(window);
    if (it == g_titlebar_entries.end()) {
        return {};
    }
    QStringList items;
    if (it->second.config.has_dock) {
        items.push_back(QStringLiteral("Dock Window"));
        items.push_back(QStringLiteral("---"));
    }
    if (!it->second.config.status_bar_label.isEmpty()) {
        items.push_back(it->second.config.status_bar_label);
        items.push_back(QStringLiteral("---"));
    }
    items.push_back(QStringLiteral("Minimize"));
    items.push_back(QStringLiteral("Maximize"));
    items.push_back(QStringLiteral("Close"));
    return items;
}

bool IsWindowTitlebarStatusBarChecked(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    const auto it = g_titlebar_entries.find(window);
    if (it == g_titlebar_entries.end() || !it->second.config.is_status_bar_checked) {
        return false;
    }
    return it->second.config.is_status_bar_checked();
}

bool TriggerWindowTitlebarDockAction(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    const auto it = g_titlebar_entries.find(window);
    if (it == g_titlebar_entries.end() || !it->second.config.has_dock || !it->second.config.on_dock_window) {
        return false;
    }
    auto cb = it->second.config.on_dock_window;
    cb();
    return true;
}

bool TriggerWindowTitlebarStatusBarToggle(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    const auto it = g_titlebar_entries.find(window);
    if (it == g_titlebar_entries.end() || !it->second.config.on_toggle_status_bar) {
        return false;
    }
    auto cb = it->second.config.on_toggle_status_bar;
    cb();
    return true;
}

bool TriggerWindowTitlebarCloseAction(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    const auto it = g_titlebar_entries.find(window);
    if (it == g_titlebar_entries.end()) {
        return false;
    }
    if (it->second.config.on_close_window) {
        auto cb = it->second.config.on_close_window;
        cb();
        return true;
    }
    window->close();
    return true;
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

void MinimizeNativeWindow(QWindow* window) {
    if (window != nullptr) {
        window->showMinimized();
    }
}

bool IsNativeWindowMaximized(QWindow* window) {
    return window != nullptr && window->visibility() == QWindow::Maximized;
}

void RestoreNativeWindow(QWindow* window) {
    if (window != nullptr &&
        (window->visibility() == QWindow::Maximized || window->visibility() == QWindow::Minimized)) {
        window->showNormal();
    }
}

void ToggleZoomNativeWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    if (window->visibility() == QWindow::Maximized) {
        window->showNormal();
    } else {
        window->showMaximized();
    }
}

void ToggleFullScreenNativeWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    if (window->visibility() == QWindow::FullScreen) {
        window->showNormal();
    } else {
        window->showFullScreen();
    }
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

}  // namespace robot_replay
