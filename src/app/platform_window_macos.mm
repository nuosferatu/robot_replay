#include "app/platform_window.h"

#include <memory>
#include <unordered_map>

#import <AppKit/AppKit.h>

#include <QBuffer>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QRect>
#include <QScreen>
#include <QStyleHints>
#include <QWindow>

#include "app/app_icon_renderer.h"

namespace robot_replay {

namespace {

std::unordered_map<QWindow*, WindowTitlebarMenuConfig> g_titlebar_menu_entries;
std::unordered_map<QWindow*, QRect> g_maximized_normal_geometries;

NSWindow* ResolveNSWindow(QWindow* window) {
    if (window == nullptr) {
        return nil;
    }
    NSView* view = reinterpret_cast<NSView*>(window->winId());
    return (view != nil) ? [view window] : nil;
}

}  // namespace

const PlatformCapabilities& GetPlatformCapabilities() {
    static constexpr PlatformCapabilities kCaps{
        /*needs_post_theme_window_repaint=*/true,
        /*supports_native_titlebar_dock_menu=*/true,
        /*supports_dynamic_icon_style=*/true,
        /*supports_native_titlebar_theme=*/true,
    };
    return kCaps;
}

void ConfigurePlatformEnglishLocale() {
    // 仅在进程内存参数域注入英文语言偏好
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    NSMutableDictionary* args = [[defaults volatileDomainForName:NSArgumentDomain] mutableCopy];
    if (args == nil) {
        args = [NSMutableDictionary dictionary];
    }
    args[@"AppleLanguages"] = @[@"en"];
    [defaults setVolatileDomain:args forName:NSArgumentDomain];
#if !__has_feature(objc_arc)
    [args release];
#endif
}

void ConfigureNativeWindow(QWindow* window, bool only_close_button) {
    NSWindow* ns_window = ResolveNSWindow(window);
    if (ns_window == nil) {
        return;
    }

    // 全平台已切为无边框自绘 QML 标题栏：保持清晰窗口阴影、禁止整窗背景误拖，并允许非模态/可最小化无边框窗正常收入 Dock
    [ns_window setHasShadow:YES];
    [ns_window setMovableByWindowBackground:NO];
    if (!only_close_button) {
        ns_window.styleMask |= NSWindowStyleMaskMiniaturizable;
    }
}

void RegisterWindowTitlebarMenu(QWindow* window, WindowTitlebarMenuConfig config) {
    if (window == nullptr) {
        return;
    }
    g_titlebar_menu_entries[window] = std::move(config);
}

void UnregisterWindowTitlebarMenu(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    g_titlebar_menu_entries.erase(window);
}

void ClearWindowTitlebarMenus() {
    g_titlebar_menu_entries.clear();
}

QStringList GetWindowTitlebarMenuItems(QWindow* window) {
    if (window == nullptr) {
        return {};
    }
    const auto it = g_titlebar_menu_entries.find(window);
    if (it == g_titlebar_menu_entries.end()) {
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
    const auto it = g_titlebar_menu_entries.find(window);
    if (it == g_titlebar_menu_entries.end() || !it->second.is_status_bar_checked) {
        return false;
    }
    return it->second.is_status_bar_checked();
}

bool TriggerWindowTitlebarDockAction(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    const auto it = g_titlebar_menu_entries.find(window);
    if (it == g_titlebar_menu_entries.end() || !it->second.has_dock || !it->second.on_dock_window) {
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
    const auto it = g_titlebar_menu_entries.find(window);
    if (it == g_titlebar_menu_entries.end() || !it->second.on_toggle_status_bar) {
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
    const auto it = g_titlebar_menu_entries.find(window);
    if (it == g_titlebar_menu_entries.end()) {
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
    if (NSApp != nil) {
        [NSApp activateIgnoringOtherApps:YES];
    }

    // 1. 先将主窗口置前，保证主窗口位于本应用所有窗口的最底层
    NSWindow* main_ns = ResolveNSWindow(main_window);
    if (main_ns != nil) {
        if (main_ns.isMiniaturized) {
            [main_ns deminiaturize:nil];
        }
        [main_ns makeKeyAndOrderFront:nil];
    }

    // 2. 依次将其他已打开的独立窗口置前，确保所有小窗口均叠放在主窗口之上
    NSWindow* top_child = nil;
    if (qGuiApp != nullptr) {
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win == nullptr || win == main_window || !win->isVisible()) {
                continue;
            }
            NSWindow* ns_win = ResolveNSWindow(win);
            if (ns_win == nil) {
                continue;
            }
            if (ns_win.isMiniaturized) {
                [ns_win deminiaturize:nil];
            }
            [ns_win orderFront:nil];
            top_child = ns_win;
        }
    }
    if (top_child != nil) {
        [top_child makeKeyAndOrderFront:nil];
    }
}

void ActivateNativeWindow(QWindow* window) {
    if (NSApp != nil) {
        [NSApp activateIgnoringOtherApps:YES];
    }
    NSWindow* ns_win = ResolveNSWindow(window);
    if (ns_win == nil) {
        return;
    }
    if (ns_win.isMiniaturized) {
        [ns_win deminiaturize:nil];
    }
    [ns_win makeKeyAndOrderFront:nil];
}

void MinimizeNativeWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    NSWindow* ns_win = ResolveNSWindow(window);
    if (ns_win != nil) {
        if ((ns_win.styleMask & NSWindowStyleMaskMiniaturizable) == 0) {
            ns_win.styleMask |= NSWindowStyleMaskMiniaturizable;
        }
        [ns_win miniaturize:nil];
        return;
    }
    window->showMinimized();
}

bool IsNativeWindowMaximized(QWindow* window) {
    if (window == nullptr) {
        return false;
    }
    return g_maximized_normal_geometries.find(window) != g_maximized_normal_geometries.end() ||
           window->visibility() == QWindow::Maximized;
}

void RestoreNativeWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    const auto it = g_maximized_normal_geometries.find(window);
    if (it != g_maximized_normal_geometries.end()) {
        const QRect saved = it->second;
        g_maximized_normal_geometries.erase(it);
        if (window->visibility() == QWindow::Maximized) {
            window->showNormal();
        }
        if (saved.isValid()) {
            window->setGeometry(saved);
        }
        return;
    }
    if (window->visibility() == QWindow::Maximized || window->visibility() == QWindow::Minimized) {
        window->showNormal();
    }
}

void ToggleZoomNativeWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    if (IsNativeWindowMaximized(window)) {
        RestoreNativeWindow(window);
        return;
    }

    // macOS 无边框 NSWindow（NSWindowStyleMaskBorderless）不支持原生 zoom:，
    // 直接保存常规几何尺寸并展开至当前屏幕可用桌面区（自动避开顶部菜单栏与 Dock）
    QScreen* screen = window->screen();
    if (screen == nullptr && qGuiApp != nullptr) {
        screen = qGuiApp->primaryScreen();
    }
    if (screen == nullptr) {
        window->showMaximized();
        return;
    }

    const QRect normal_rect = window->geometry();
    g_maximized_normal_geometries[window] = normal_rect;
    QObject::connect(window, &QObject::destroyed, window, [window]() {
        g_maximized_normal_geometries.erase(window);
    });

    const QRect avail = screen->availableGeometry();
    window->setGeometry(avail);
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

    if (qGuiApp != nullptr) {
        qGuiApp->setWindowIcon(BuildMultiSizeAppIcon(styled));
    }

    // 同步更新 macOS Dock 栏实时应用图标
    QByteArray png_bytes;
    QBuffer buffer(&png_bytes);
    buffer.open(QIODevice::WriteOnly);
    styled.save(&buffer, "PNG");

    NSData* ns_data = [NSData dataWithBytes:png_bytes.constData() length:png_bytes.size()];
    NSImage* ns_image = [[NSImage alloc] initWithData:ns_data];
    if (ns_image != nil) {
        [NSApplication sharedApplication].applicationIconImage = ns_image;
    }
}

bool IsPlatformDarkTheme() {
    // 1. 优先读取 macOS 全局外观偏好（准确反映系统设置的 Dark / Light / Auto 实时状态，且不受进程强制外观覆盖）
    NSString* style = [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleInterfaceStyle"];
    if (style != nil) {
        return [style caseInsensitiveCompare:@"Dark"] == NSOrderedSame;
    }

    // 2. 若未设置该键且应用处于跟随系统态，再回退检查 NSApp 当前有效外观
    if (NSApp != nil && NSApp.appearance == nil) {
        NSAppearanceName matched = [NSApp.effectiveAppearance
            bestMatchFromAppearancesWithNames:@[NSAppearanceNameDarkAqua, NSAppearanceNameAqua]];
        if (matched != nil) {
            return [matched isEqualToString:NSAppearanceNameDarkAqua];
        }
    }

    // 3. 最后回退至 Qt 平台色系提示
    if (qGuiApp != nullptr && qGuiApp->styleHints() != nullptr) {
        return qGuiApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    }
    return false;
}

void ApplyPlatformThemeMode(ThemeMode mode) {
    if (NSApp == nil) {
        return;
    }

    // System 模式将 NSApp.appearance 置空，让 macOS 原生标题栏与菜单跟随系统自动切换
    if (mode == ThemeMode::System) {
        NSApp.appearance = nil;
    } else if (mode == ThemeMode::Dark) {
        NSApp.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    } else {
        NSApp.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    }

    // 立即同步冲刷所有原生窗口外观过渡，避免 AppKit 在 Qt 绘制完成后才异步清空 OpenGL 图层导致黑/白屏
    for (NSWindow* win in [NSApp windows]) {
        if (win != nil && win.isVisible) {
            [win.contentView setNeedsDisplay:YES];
            [win displayIfNeeded];
        }
    }
}

void* RegisterPlatformThemeObserver(std::function<void()> on_changed) {
    if (!on_changed) {
        return nullptr;
    }

    // 监听 macOS 分布式通知中心的系统深浅色切换事件，确保系统切换外观时即时刷新
    id observer = [[NSDistributedNotificationCenter defaultCenter]
        addObserverForName:@"AppleInterfaceThemeChangedNotification"
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification* /*note*/) {
                    on_changed();
                }];
#if __has_feature(objc_arc)
    return (__bridge_retained void*)observer;
#else
    return static_cast<void*>([observer retain]);
#endif
}

void UnregisterPlatformThemeObserver(void* observer_handle) {
    if (observer_handle == nullptr) {
        return;
    }

#if __has_feature(objc_arc)
    id observer = (__bridge_transfer id)observer_handle;
    [[NSDistributedNotificationCenter defaultCenter] removeObserver:observer];
#else
    id observer = static_cast<id>(observer_handle);
    [[NSDistributedNotificationCenter defaultCenter] removeObserver:observer];
    [observer release];
#endif
}

}  // namespace robot_replay
