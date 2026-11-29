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
std::unordered_map<QWindow*, std::function<void()>> g_linux_floating_titlebar_callbacks;

}  // namespace

const PlatformCapabilities& GetPlatformCapabilities() {
    static constexpr PlatformCapabilities kCaps{
        /*needs_post_theme_window_repaint=*/false,
        /*needs_native_menu_state_sync=*/false,
        /*uses_global_menu_bar=*/false,
        /*supports_native_titlebar_dock_menu=*/false,
        /*supports_dynamic_icon_style=*/true,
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

void ConfigureNativeWindow(QWindow* window, bool /*only_close_button*/) {
    if (window != nullptr && !g_current_app_icon.isNull()) {
        window->setIcon(g_current_app_icon);
    }
}

void RegisterFloatingWindowTitlebarMenu(QWindow* window, std::function<void()> on_dock_window) {
    if (window == nullptr) {
        return;
    }
    // Linux（X11/Wayland）桌面环境由窗口管理器控制标题栏右键菜单，暂仅保存回调供程序化触发
    g_linux_floating_titlebar_callbacks[window] = std::move(on_dock_window);
}

void UnregisterFloatingWindowTitlebarMenu(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    g_linux_floating_titlebar_callbacks.erase(window);
}

QStringList GetFloatingWindowTitlebarMenuItems(QWindow* window) {
    if (window == nullptr ||
        g_linux_floating_titlebar_callbacks.find(window) ==
            g_linux_floating_titlebar_callbacks.end()) {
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
    const auto it = g_linux_floating_titlebar_callbacks.find(window);
    if (it == g_linux_floating_titlebar_callbacks.end() || !it->second) {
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
