#include "app/platform_window.h"

#include <unordered_map>

#include <QGuiApplication>
#include <QIcon>
#include <QStyleHints>
#include <QWindow>

#include "app/app_icon_renderer.h"

namespace robot_replay {

namespace {

QIcon g_current_app_icon;
std::unordered_map<QWindow*, WindowTitlebarMenuConfig> g_linux_titlebar_menus;

}  // namespace

const PlatformCapabilities& GetPlatformCapabilities() {
    static constexpr PlatformCapabilities kCaps{
        /*needs_post_theme_window_repaint=*/false,
        /*supports_native_titlebar_dock_menu=*/false,
        /*supports_dynamic_icon_style=*/true,
        /*supports_native_titlebar_theme=*/false,
    };
    return kCaps;
}

void ConfigurePlatformEnglishLocale() {}

void ConfigureNativeWindow(QWindow* window, bool /*only_close_button*/) {
    if (window != nullptr && !g_current_app_icon.isNull()) {
        window->setIcon(g_current_app_icon);
    }
}

void RegisterWindowTitlebarMenu(QWindow* window, WindowTitlebarMenuConfig config) {
    if (window == nullptr) {
        return;
    }
    // Linux（X11/Wayland）桌面环境由窗口管理器控制标题栏右键菜单，暂仅保存配置供程序化触发
    g_linux_titlebar_menus[window] = std::move(config);
}

void UnregisterWindowTitlebarMenu(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    g_linux_titlebar_menus.erase(window);
}

void ClearWindowTitlebarMenus() {
    g_linux_titlebar_menus.clear();
}

QStringList GetWindowTitlebarMenuItems(QWindow* window) {
    if (window == nullptr) {
        return {};
    }
    const auto it = g_linux_titlebar_menus.find(window);
    if (it == g_linux_titlebar_menus.end()) {
        return {};
    }
    QStringList items;
    if (it->second.has_dock) {
        items.push_back(QStringLiteral("Dock Window"));
        items.push_back(QStringLiteral("---"));
    }
    if (!it->second.status_bar_label.isEmpty()) {
        items.push_back(it->second.status_bar_label);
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
    const auto it = g_linux_titlebar_menus.find(window);
    if (it == g_linux_titlebar_menus.end() || !it->second.is_status_bar_checked) {
        return false;
    }
    return it->second.is_status_bar_checked();
}

bool TriggerWindowTitlebarDockAction(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    const auto it = g_linux_titlebar_menus.find(window);
    if (it == g_linux_titlebar_menus.end() || !it->second.has_dock || !it->second.on_dock_window) {
        return false;
    }
    auto cb = it->second.on_dock_window;
    cb();
    return true;
}

bool TriggerWindowTitlebarStatusBarToggle(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    const auto it = g_linux_titlebar_menus.find(window);
    if (it == g_linux_titlebar_menus.end() || !it->second.on_toggle_status_bar) {
        return false;
    }
    auto cb = it->second.on_toggle_status_bar;
    cb();
    return true;
}

bool TriggerWindowTitlebarCloseAction(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    const auto it = g_linux_titlebar_menus.find(window);
    if (it == g_linux_titlebar_menus.end()) {
        return false;
    }
    if (it->second.on_close_window) {
        auto cb = it->second.on_close_window;
        cb();
        return true;
    }
    window->close();
    return true;
}

void BringAllWindowsToFront(QWindow* main_window) {
    if (main_window != nullptr) {
        if (main_window->windowState() & Qt::WindowMinimized) {
            main_window->showNormal();
        }
        main_window->raise();
        main_window->requestActivate();
    }
    if (qGuiApp != nullptr) {
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win == nullptr || win == main_window || !win->isVisible()) {
                continue;
            }
            if (win->windowState() & Qt::WindowMinimized) {
                win->showNormal();
            }
            win->raise();
            win->requestActivate();
        }
    }
}

void ActivateNativeWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    if (window->windowState() & Qt::WindowMinimized) {
        window->showNormal();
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

bool IsPlatformDarkTheme() {
    if (qGuiApp != nullptr && qGuiApp->styleHints() != nullptr) {
        return qGuiApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    }
    return true;
}

void ApplyPlatformThemeMode(ThemeMode /*mode*/) {}

void* RegisterPlatformThemeObserver(std::function<void()> /*on_changed*/) {
    // Linux 下依赖 Qt QStyleHints::colorSchemeChanged 信号响应系统主题切换
    return nullptr;
}

void UnregisterPlatformThemeObserver(void* /*observer_handle*/) {}

}  // namespace robot_replay
