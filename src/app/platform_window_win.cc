#include "app/platform_window.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

#include <cwchar>
#include <memory>
#include <unordered_map>

#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QGuiApplication>
#include <QIcon>
#include <QMetaObject>
#include <QStyleHints>
#include <QWindow>

#include "app/app_icon_renderer.h"

namespace robot_replay {

namespace {

// Windows 10 20H1+ 与 Windows 11 的 DWM 沉浸式深色标题栏属性 ID（19 兼容早期 Win10 1903/1909）
constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
constexpr DWORD kDwmwaUseImmersiveDarkModeBefore20H1 = 19;

// 自定义 Win32 系统菜单命令 ID（必须小于 0xF000 且低 4 位为 0）
constexpr UINT kSysCmdDockWindow = 0x1010;
constexpr UINT kSysCmdToggleStatusBar = 0x1020;

struct WindowTitlebarEntry {
    HWND hwnd = nullptr;
    WindowTitlebarMenuConfig config;
};

struct ThemeObserverHandle {
    std::function<void()> callback;
};

ThemeMode g_theme_mode = ThemeMode::Dark;
QIcon g_current_app_icon;
std::unordered_map<QWindow*, WindowTitlebarEntry> g_titlebar_entries;
ThemeObserverHandle* g_active_theme_observer = nullptr;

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
    if (g_theme_mode == ThemeMode::Dark) {
        return true;
    }
    if (g_theme_mode == ThemeMode::Light) {
        return false;
    }
    return IsPlatformDarkTheme();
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

class WindowsNativeEventFilter final : public QAbstractNativeEventFilter {
public:
    bool nativeEventFilter(const QByteArray& event_type,
                           void* message,
                           qintptr* result) override {
        if (message == nullptr ||
            (event_type != "windows_generic_MSG" && event_type != "windows_dispatcher_MSG")) {
            return false;
        }

        const auto* msg = static_cast<const MSG*>(message);

        // 1. 弹出系统菜单前实时同步 Status Bar / Main Status Bar 勾选态
        if (msg->message == WM_INITMENUPOPUP) {
            for (const auto& kv : g_titlebar_entries) {
                if (kv.second.hwnd == msg->hwnd &&
                    !kv.second.config.status_bar_label.isEmpty() &&
                    kv.second.config.is_status_bar_checked) {
                    HMENU sys_menu = GetSystemMenu(msg->hwnd, FALSE);
                    if (sys_menu != nullptr) {
                        const bool checked = kv.second.config.is_status_bar_checked();
                        CheckMenuItem(
                            sys_menu,
                            kSysCmdToggleStatusBar,
                            MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED)
                        );
                    }
                    break;
                }
            }
        }

        // 2. 拦截原生标题栏右键系统菜单中的 Dock Window 与 Status Bar 切换命令
        if (msg->message == WM_SYSCOMMAND) {
            const UINT cmd = static_cast<UINT>(msg->wParam) & 0xFFF0u;
            if (cmd == kSysCmdDockWindow || cmd == kSysCmdToggleStatusBar) {
                for (const auto& kv : g_titlebar_entries) {
                    if (kv.second.hwnd != msg->hwnd) {
                        continue;
                    }
                    std::function<void()> cb;
                    if (cmd == kSysCmdDockWindow && kv.second.config.has_dock) {
                        cb = kv.second.config.on_dock_window;
                    } else if (cmd == kSysCmdToggleStatusBar) {
                        cb = kv.second.config.on_toggle_status_bar;
                    }
                    if (cb) {
                        if (qGuiApp != nullptr) {
                            QMetaObject::invokeMethod(
                                qGuiApp,
                                [cb = std::move(cb)]() { cb(); },
                                Qt::QueuedConnection
                            );
                        }
                        if (result != nullptr) {
                            *result = 0;
                        }
                        return true;
                    }
                }
            }
        }

        // 2. 监听 Windows 系统浅色/深色主题切换广播
        if (msg->message == WM_SETTINGCHANGE && msg->lParam != 0) {
            const auto* setting_name = reinterpret_cast<const wchar_t*>(msg->lParam);
            if (_wcsicmp(setting_name, L"ImmersiveColorSet") == 0) {
                if (g_theme_mode == ThemeMode::System) {
                    ApplyDwmDarkModeToAllWindows();
                }
                if (g_active_theme_observer != nullptr && g_active_theme_observer->callback) {
                    g_active_theme_observer->callback();
                }
            }
        }

        return false;
    }
};

std::unique_ptr<WindowsNativeEventFilter> g_native_event_filter;

void EnsureNativeEventFilterInstalled() {
    if (qGuiApp == nullptr || g_native_event_filter != nullptr) {
        return;
    }
    g_native_event_filter = std::make_unique<WindowsNativeEventFilter>();
    qGuiApp->installNativeEventFilter(g_native_event_filter.get());
}

void RemoveNativeEventFilterIfUnused() {
    if (g_native_event_filter == nullptr) {
        return;
    }
    if (!g_titlebar_entries.empty() || g_active_theme_observer != nullptr) {
        return;
    }
    if (qGuiApp != nullptr) {
        qGuiApp->removeNativeEventFilter(g_native_event_filter.get());
    }
    g_native_event_filter.reset();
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

void ConfigureNativeWindow(QWindow* window, bool only_close_button) {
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

    // 同步当前应用深浅色模式到 Windows 原生 DWM 标题栏
    ApplyDwmDarkModeToHwnd(hwnd, ComputeEffectiveDarkMode());

    // 模态弹窗严格移除最小化与最大化按钮，仅保留关闭按钮
    if (only_close_button) {
        const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        const LONG_PTR next_style = style & ~(WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
        if (next_style != style) {
            SetWindowLongPtrW(hwnd, GWL_STYLE, next_style);
            SetWindowPos(
                hwnd,
                nullptr,
                0,
                0,
                0,
                0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED
            );
        }
    }
}

void RegisterWindowTitlebarMenu(QWindow* window, WindowTitlebarMenuConfig config) {
    if (window == nullptr) {
        return;
    }

    HWND hwnd = ResolveHwnd(window);
    g_titlebar_entries[window] = WindowTitlebarEntry{hwnd, std::move(config)};
    const auto& cfg = g_titlebar_entries[window].config;

    if (hwnd != nullptr) {
        // 先恢复系统默认菜单再按统一顺序在顶部插入 Dock Window / Status Bar
        GetSystemMenu(hwnd, TRUE);
        HMENU sys_menu = GetSystemMenu(hwnd, FALSE);
        if (sys_menu != nullptr) {
            UINT insert_pos = 0;
            if (cfg.has_dock) {
                InsertMenuW(sys_menu, insert_pos++, MF_BYPOSITION | MF_STRING, kSysCmdDockWindow, L"Dock Window");
                InsertMenuW(sys_menu, insert_pos++, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
            }
            if (!cfg.status_bar_label.isEmpty()) {
                const std::wstring wide_sb = cfg.status_bar_label.toStdWString();
                const bool checked = cfg.is_status_bar_checked ? cfg.is_status_bar_checked() : false;
                InsertMenuW(
                    sys_menu,
                    insert_pos++,
                    MF_BYPOSITION | MF_STRING | (checked ? MF_CHECKED : MF_UNCHECKED),
                    kSysCmdToggleStatusBar,
                    wide_sb.c_str()
                );
                InsertMenuW(sys_menu, insert_pos++, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
            }
        }
    }

    EnsureNativeEventFilterInstalled();
}

void UnregisterWindowTitlebarMenu(QWindow* window) {
    if (window == nullptr) {
        return;
    }

    const auto it = g_titlebar_entries.find(window);
    if (it != g_titlebar_entries.end()) {
        if (it->second.hwnd != nullptr && IsWindow(it->second.hwnd)) {
            GetSystemMenu(it->second.hwnd, TRUE);
        }
        g_titlebar_entries.erase(it);
    }

    RemoveNativeEventFilterIfUnused();
}

void ClearWindowTitlebarMenus() {
    for (const auto& kv : g_titlebar_entries) {
        if (kv.second.hwnd != nullptr && IsWindow(kv.second.hwnd)) {
            GetSystemMenu(kv.second.hwnd, TRUE);
        }
    }
    g_titlebar_entries.clear();
    RemoveNativeEventFilterIfUnused();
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
    // 1. 优先读取 Windows 10/11 注册表 AppsUseLightTheme（0 = Dark，1 = Light）
    DWORD apps_use_light_theme = 1;
    DWORD data_size = sizeof(apps_use_light_theme);
    const LONG status = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &apps_use_light_theme,
        &data_size
    );
    if (status == ERROR_SUCCESS) {
        return apps_use_light_theme == 0;
    }

    // 2. 回退至 Qt 平台色系提示
    if (qGuiApp != nullptr && qGuiApp->styleHints() != nullptr) {
        return qGuiApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    }
    return true;
}

void ApplyPlatformThemeMode(ThemeMode mode) {
    g_theme_mode = mode;
    ApplyDwmDarkModeToAllWindows();
}

void* RegisterPlatformThemeObserver(std::function<void()> on_changed) {
    if (!on_changed) {
        return nullptr;
    }

    auto* handle = new ThemeObserverHandle{std::move(on_changed)};
    g_active_theme_observer = handle;
    EnsureNativeEventFilterInstalled();
    return static_cast<void*>(handle);
}

void UnregisterPlatformThemeObserver(void* observer_handle) {
    if (observer_handle == nullptr) {
        return;
    }

    auto* handle = static_cast<ThemeObserverHandle*>(observer_handle);
    if (g_active_theme_observer == handle) {
        g_active_theme_observer = nullptr;
    }
    delete handle;
    RemoveNativeEventFilterIfUnused();
}

}  // namespace robot_replay
