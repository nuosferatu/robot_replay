#include "app/platform_window.h"

#include <memory>
#include <unordered_map>

#import <AppKit/AppKit.h>

#include <QBuffer>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QStyleHints>
#include <QWindow>

#include "app/app_icon_renderer.h"

@interface RRTitlebarMenuActionTarget : NSObject {
    NSWindow* _window;
    std::function<void()> _onDock;
    std::function<void()> _onToggleStatusBar;
    std::function<void()> _onClose;
}
- (instancetype)initWithWindow:(NSWindow*)window
                        onDock:(std::function<void()>)onDock
             onToggleStatusBar:(std::function<void()>)onToggleStatusBar
                       onClose:(std::function<void()>)onClose;
- (void)handleDockWindow:(id)sender;
- (void)handleToggleStatusBar:(id)sender;
- (void)handleMinimize:(id)sender;
- (void)handleMaximize:(id)sender;
- (void)handleClose:(id)sender;
@end

@implementation RRTitlebarMenuActionTarget
- (instancetype)initWithWindow:(NSWindow*)window
                        onDock:(std::function<void()>)onDock
             onToggleStatusBar:(std::function<void()>)onToggleStatusBar
                       onClose:(std::function<void()>)onClose {
    self = [super init];
    if (self != nil) {
        _window = window;
        _onDock = std::move(onDock);
        _onToggleStatusBar = std::move(onToggleStatusBar);
        _onClose = std::move(onClose);
    }
    return self;
}

- (void)handleDockWindow:(id)sender {
    (void)sender;
    if (_onDock) {
        auto cb = _onDock;
        dispatch_async(dispatch_get_main_queue(), ^{
            cb();
        });
    }
}

- (void)handleToggleStatusBar:(id)sender {
    (void)sender;
    if (_onToggleStatusBar) {
        auto cb = _onToggleStatusBar;
        dispatch_async(dispatch_get_main_queue(), ^{
            cb();
        });
    }
}

- (void)handleMinimize:(id)sender {
    (void)sender;
    if (_window != nil) {
        [_window miniaturize:nil];
    }
}

- (void)handleMaximize:(id)sender {
    (void)sender;
    if (_window != nil) {
        [_window zoom:nil];
    }
}

- (void)handleClose:(id)sender {
    (void)sender;
    if (_onClose) {
        auto cb = _onClose;
        dispatch_async(dispatch_get_main_queue(), ^{
            cb();
        });
    } else if (_window != nil) {
        [_window performClose:nil];
    }
}
@end

namespace robot_replay {

namespace {

constexpr NSInteger CENTERED_TITLE_TAG = 0x5252544C;  // 'RRTL'，避免重复添加居中标题标签

id g_titlebar_right_click_monitor = nil;
std::unordered_map<QWindow*, WindowTitlebarMenuConfig> g_titlebar_menu_entries;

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
    if (window == nullptr) {
        return;
    }

    NSView* view = reinterpret_cast<NSView*>(window->winId());
    if (view == nil) {
        return;
    }

    NSWindow* ns_window = [view window];
    if (ns_window == nil) {
        return;
    }

    // 若为仅关闭按钮对话框（如偏好设置），禁用缩放/最大化与最小化按钮
    if (only_close_button) {
        ns_window.styleMask &= ~(NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable);
        ns_window.collectionBehavior =
            (ns_window.collectionBehavior & ~NSWindowCollectionBehaviorFullScreenPrimary) |
            NSWindowCollectionBehaviorFullScreenNone;

        NSButton* zoom_btn = [ns_window standardWindowButton:NSWindowZoomButton];
        if (zoom_btn != nil) {
            zoom_btn.enabled = NO;
        }
        NSButton* min_btn = [ns_window standardWindowButton:NSWindowMiniaturizeButton];
        if (min_btn != nil) {
            min_btn.enabled = NO;
        }
    }

    // 在原生标题栏容器内放置严格水平居中的标题文本（兼容各版本 macOS 标题对齐行为）
    NSButton* close_btn = [ns_window standardWindowButton:NSWindowCloseButton];
    NSView* titlebar_view = close_btn.superview;
    if (titlebar_view == nil) {
        return;
    }

    ns_window.titleVisibility = NSWindowTitleHidden;

    NSString* title_text = window->title().toNSString();
    NSTextField* title_label = [titlebar_view viewWithTag:CENTERED_TITLE_TAG];
    if (title_label == nil) {
        title_label = [NSTextField labelWithString:title_text];
        title_label.tag = CENTERED_TITLE_TAG;
        title_label.font = [NSFont titleBarFontOfSize:0];
        title_label.textColor = [NSColor labelColor];
        title_label.alignment = NSTextAlignmentCenter;
        title_label.lineBreakMode = NSLineBreakByTruncatingTail;
        title_label.translatesAutoresizingMaskIntoConstraints = NO;

        [titlebar_view addSubview:title_label];
        [NSLayoutConstraint activateConstraints:@[
            [title_label.centerXAnchor constraintEqualToAnchor:titlebar_view.centerXAnchor],
            [title_label.centerYAnchor constraintEqualToAnchor:titlebar_view.centerYAnchor]
        ]];
    } else {
        title_label.stringValue = title_text;
    }
}

namespace {

NSWindow* ResolveNSWindow(QWindow* window) {
    if (window == nullptr) {
        return nil;
    }
    NSView* view = reinterpret_cast<NSView*>(window->winId());
    return (view != nil) ? [view window] : nil;
}

void RemoveTitlebarMonitorIfUnused() {
    if (g_titlebar_menu_entries.empty() && g_titlebar_right_click_monitor != nil) {
        [NSEvent removeMonitor:g_titlebar_right_click_monitor];
#if !__has_feature(objc_arc)
        [g_titlebar_right_click_monitor release];
#endif
        g_titlebar_right_click_monitor = nil;
    }
}

void EnsureTitlebarMonitorInstalled() {
    if (g_titlebar_right_click_monitor != nil) {
        return;
    }
    g_titlebar_right_click_monitor = [NSEvent
        addLocalMonitorForEventsMatchingMask:(NSEventMaskRightMouseDown | NSEventMaskLeftMouseDown)
                                     handler:^NSEvent*(NSEvent* event) {
                                         if (event == nil) {
                                             return event;
                                         }
                                         if (event.type == NSEventTypeLeftMouseDown &&
                                             (event.modifierFlags & NSEventModifierFlagControl) == 0) {
                                             return event;
                                         }
                                         NSWindow* event_win = event.window;
                                         if (event_win == nil || event_win.contentView == nil) {
                                             return event;
                                         }

                                         NSView* content_view = event_win.contentView;
                                         const NSRect content_rect =
                                             [content_view convertRect:content_view.bounds toView:nil];
                                         const NSPoint loc = event.locationInWindow;
                                         const NSSize win_size = event_win.frame.size;
                                         const bool in_titlebar =
                                             (loc.x >= 0.0 && loc.x <= win_size.width &&
                                              loc.y >= NSMaxY(content_rect) && loc.y <= win_size.height);
                                         if (!in_titlebar) {
                                             return event;
                                         }

                                         WindowTitlebarMenuConfig cfg;
                                         bool matched = false;
                                         for (const auto& kv : g_titlebar_menu_entries) {
                                             if (kv.first != nullptr &&
                                                 kv.first->isVisible() &&
                                                 ResolveNSWindow(kv.first) == event_win) {
                                                 cfg = kv.second;
                                                 matched = true;
                                                 break;
                                             }
                                         }
                                         if (!matched) {
                                             return event;
                                         }

                                         const bool status_checked =
                                             cfg.is_status_bar_checked ? cfg.is_status_bar_checked() : false;

#if !__has_feature(objc_arc)
                                         [event retain];
                                         [event_win retain];
                                         [content_view retain];
#endif
                                         dispatch_async(dispatch_get_main_queue(), ^{
                                             if (event_win.isVisible && event_win.contentView != nil) {
                                                 RRTitlebarMenuActionTarget* target =
                                                     [[RRTitlebarMenuActionTarget alloc]
                                                            initWithWindow:event_win
                                                                    onDock:cfg.on_dock_window
                                                         onToggleStatusBar:cfg.on_toggle_status_bar
                                                                   onClose:cfg.on_close_window];
                                                 NSMenu* menu = [[NSMenu alloc] initWithTitle:@""];
                                                 menu.autoenablesItems = NO;

                                                 auto add_item = [&](NSString* title, SEL action, bool checked) {
                                                     NSMenuItem* item =
                                                         [[NSMenuItem alloc] initWithTitle:title
                                                                                    action:action
                                                                             keyEquivalent:@""];
                                                     item.target = target;
                                                     item.enabled = YES;
                                                     if (checked) {
                                                         item.state = NSControlStateValueOn;
                                                     }
                                                     [menu addItem:item];
#if !__has_feature(objc_arc)
                                                     [item release];
#endif
                                                 };

                                                 if (cfg.has_dock) {
                                                     add_item(@"Dock Window", @selector(handleDockWindow:), false);
                                                     [menu addItem:[NSMenuItem separatorItem]];
                                                 }
                                                 if (!cfg.status_bar_label.isEmpty()) {
                                                     add_item(cfg.status_bar_label.toNSString(),
                                                              @selector(handleToggleStatusBar:),
                                                              status_checked);
                                                     [menu addItem:[NSMenuItem separatorItem]];
                                                 }
                                                 add_item(@"Minimize", @selector(handleMinimize:), false);
                                                 add_item(@"Maximize", @selector(handleMaximize:), false);
                                                 add_item(@"Close", @selector(handleClose:), false);

                                                 [NSMenu popUpContextMenu:menu
                                                                withEvent:event
                                                                  forView:content_view];
#if !__has_feature(objc_arc)
                                                 [menu release];
                                                 [target release];
#endif
                                             }
#if !__has_feature(objc_arc)
                                             [content_view release];
                                             [event_win release];
                                             [event release];
#endif
                                         });
                                         return nil;
                                     }];
#if !__has_feature(objc_arc)
    [g_titlebar_right_click_monitor retain];
#endif
}

}  // namespace

void RegisterWindowTitlebarMenu(QWindow* window, WindowTitlebarMenuConfig config) {
    if (window == nullptr) {
        return;
    }
    g_titlebar_menu_entries[window] = std::move(config);
    EnsureTitlebarMonitorInstalled();
}

void UnregisterWindowTitlebarMenu(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    g_titlebar_menu_entries.erase(window);
    RemoveTitlebarMonitorIfUnused();
}

void ClearWindowTitlebarMenus() {
    g_titlebar_menu_entries.clear();
    RemoveTitlebarMonitorIfUnused();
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
    NSWindow* ns_win = ResolveNSWindow(window);
    if (ns_win != nil) {
        [ns_win miniaturize:nil];
    }
}

void ToggleZoomNativeWindow(QWindow* window) {
    NSWindow* ns_win = ResolveNSWindow(window);
    if (ns_win != nil) {
        [ns_win zoom:nil];
    }
}

void ToggleFullScreenNativeWindow(QWindow* window) {
    NSWindow* ns_win = ResolveNSWindow(window);
    if (ns_win != nil) {
        [ns_win toggleFullScreen:nil];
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
