#include "app/platform_window.h"

#include <unordered_map>

#include <QGuiApplication>
#include <QStyleHints>
#include <QWindow>

namespace robot_replay {

namespace {
std::unordered_map<QWindow*, std::function<void()>> g_stub_floating_titlebar_callbacks;
}  // namespace

// 仅供无头单元测试（offscreen QPA）使用的平台桩实现
const PlatformCapabilities& GetPlatformCapabilities() {
    static constexpr PlatformCapabilities kCaps{
        /*needs_post_theme_window_repaint=*/false,
        /*needs_native_menu_state_sync=*/false,
        /*uses_global_menu_bar=*/false,
        /*supports_native_titlebar_dock_menu=*/true,
        /*supports_dynamic_icon_style=*/false,
        /*supports_native_titlebar_theme=*/false,
    };
    return kCaps;
}

void ConfigurePlatformEnglishLocale() {}

void InstallPlatformMenuSanitizer() {}

void UninstallPlatformMenuSanitizer() {}

void BindMainWindowCloseToQuit(QWindow* /*main_window*/,
                               std::function<void()> /*on_main_window_closed*/) {}

void UnbindMainWindowCloseToQuit() {}

void WakePlatformEventLoop() {}

void SyncNativeViewLogSubmenus(const std::vector<ViewLogSubmenuCheckState>& /*states*/) {}

void SyncNativeWindowMenuActiveTitle(const QString& /*active_title*/) {}

void ConfigureNativeWindow(QWindow* /*window*/, bool /*only_close_button*/) {}

void RegisterFloatingWindowTitlebarMenu(QWindow* window, std::function<void()> on_dock_window) {
    if (window == nullptr) {
        return;
    }
    g_stub_floating_titlebar_callbacks[window] = std::move(on_dock_window);
}

void UnregisterFloatingWindowTitlebarMenu(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    g_stub_floating_titlebar_callbacks.erase(window);
}

QStringList GetFloatingWindowTitlebarMenuItems(QWindow* window) {
    if (window == nullptr ||
        g_stub_floating_titlebar_callbacks.find(window) == g_stub_floating_titlebar_callbacks.end()) {
        return {};
    }
    return {
        QStringLiteral("Minimize"),
        QStringLiteral("Maximize"),
        QStringLiteral("Close"),
        QStringLiteral("Dock Window")
    };
}

bool TriggerFloatingWindowTitlebarDockAction(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    const auto it = g_stub_floating_titlebar_callbacks.find(window);
    if (it == g_stub_floating_titlebar_callbacks.end() || !it->second) {
        return false;
    }
    auto cb = it->second;
    cb();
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

void ApplyApplicationIconStyle(const QString& /*icon_resource_path*/, bool /*rounded_rect*/) {}

bool IsPlatformDarkTheme() {
    if (qGuiApp != nullptr && qGuiApp->styleHints() != nullptr) {
        return qGuiApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    }
    return true;
}

void ApplyPlatformThemeMode(ThemeMode /*mode*/) {}

void* RegisterPlatformThemeObserver(std::function<void()> /*on_changed*/) {
    return nullptr;
}

void UnregisterPlatformThemeObserver(void* /*observer_handle*/) {}

}  // namespace robot_replay
