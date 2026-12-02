#include "app/platform_window.h"

#include <memory>
#include <unordered_map>

#import <AppKit/AppKit.h>

#include <QBuffer>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QVariantMap>
#include <QWindow>

#include "app/app_icon_renderer.h"

namespace robot_replay {

namespace {

QVariantList g_native_menu_model;
std::function<void(const QString&)> g_on_menu_item_triggered;
std::function<void()> g_on_menu_about_to_open;
NSMenu* g_main_menu = nil;
bool g_menu_observers_registered = false;

NSString* ToNSString(const QString& text) {
    const QByteArray utf8 = text.toUtf8();
    NSString* str = [NSString stringWithUTF8String:utf8.constData()];
    return (str != nil) ? str : @"";
}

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
        const QVariantMap menu = mv.toMap();
        if (FindEnabledMenuItemInList(menu.value(QStringLiteral("items")).toList(), item_id)) {
            return true;
        }
    }
    return false;
}

}  // namespace

}  // namespace robot_replay

@interface RobotReplayMenuBridge : NSObject <NSMenuDelegate>
- (void)handleMenuItemAction:(NSMenuItem*)sender;
- (void)ensureMainMenuAttached:(NSNotification*)notification;
@end

@implementation RobotReplayMenuBridge

- (void)handleMenuItemAction:(NSMenuItem*)sender {
    if (sender == nil) {
        return;
    }
    id represented = [sender representedObject];
    if (![represented isKindOfClass:[NSString class]]) {
        return;
    }
    const QString item_id = QString::fromUtf8([(NSString*)represented UTF8String]);
    if (!item_id.isEmpty() && robot_replay::g_on_menu_item_triggered) {
        auto cb = robot_replay::g_on_menu_item_triggered;
        cb(item_id);
    }
}

- (void)menuWillOpen:(NSMenu*)menu {
    (void)menu;
    if (robot_replay::g_on_menu_about_to_open) {
        auto cb = robot_replay::g_on_menu_about_to_open;
        cb();
    }
}

- (void)ensureMainMenuAttached:(NSNotification*)notification {
    (void)notification;
    if (NSApp != nil && robot_replay::g_main_menu != nil && NSApp.mainMenu != robot_replay::g_main_menu) {
        [NSApp setMainMenu:robot_replay::g_main_menu];
    }
}

@end

namespace robot_replay {

namespace {

RobotReplayMenuBridge* g_menu_bridge = nil;

NSMenu* BuildNativeNSMenu(const QString& title,
                          const QVariantList& items,
                          RobotReplayMenuBridge* bridge) {
    NSMenu* menu = [[NSMenu alloc] initWithTitle:ToNSString(title)];
    [menu setAutoenablesItems:NO];
    [menu setDelegate:bridge];

    for (const QVariant& iv : items) {
        const QVariantMap entry = iv.toMap();
        const QString type = entry.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("separator")) {
            [menu addItem:[NSMenuItem separatorItem]];
            continue;
        }

        const QString label = entry.value(QStringLiteral("label")).toString();
        if (type == QStringLiteral("section")) {
            NSMenuItem* section_item = nil;
#if defined(__MAC_14_0) && __MAC_OS_X_VERSION_MAX_ALLOWED >= __MAC_14_0
            if (@available(macOS 14.0, *)) {
                section_item = [NSMenuItem sectionHeaderWithTitle:ToNSString(label)];
            }
#endif
            if (section_item != nil) {
                [menu addItem:section_item];
            } else {
                NSMenuItem* fallback = [[NSMenuItem alloc] initWithTitle:ToNSString(label)
                                                                  action:nil
                                                           keyEquivalent:@""];
                [fallback setEnabled:NO];
                [menu addItem:fallback];
#if !__has_feature(objc_arc)
                [fallback release];
#endif
            }
            continue;
        }

        const QString item_id = entry.value(QStringLiteral("id")).toString();
        const bool enabled = !entry.contains(QStringLiteral("enabled")) ||
                             entry.value(QStringLiteral("enabled")).toBool();
        const bool checked = entry.value(QStringLiteral("checked")).toBool();
        const QVariantList sub_items = entry.value(QStringLiteral("submenu")).toList();

        NSString* key_eq = @"";
        NSEventModifierFlags mod_mask = 0;
        if (item_id == QStringLiteral("app_preferences")) {
            key_eq = @",";
            mod_mask = NSEventModifierFlagCommand;
        } else if (item_id == QStringLiteral("app_quit")) {
            key_eq = @"q";
            mod_mask = NSEventModifierFlagCommand;
        } else if (item_id == QStringLiteral("file_open_log_dir")) {
            key_eq = @"o";
            mod_mask = NSEventModifierFlagCommand;
        } else if (item_id == QStringLiteral("file_save_layout")) {
            key_eq = @"s";
            mod_mask = NSEventModifierFlagCommand;
        }

        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:ToNSString(label)
                                                      action:@selector(handleMenuItemAction:)
                                               keyEquivalent:key_eq];
        if (mod_mask != 0) {
            [item setKeyEquivalentModifierMask:mod_mask];
        }
        [item setTarget:bridge];
        [item setRepresentedObject:ToNSString(item_id)];
        [item setEnabled:enabled ? YES : NO];
        [item setState:checked ? NSControlStateValueOn : NSControlStateValueOff];

        if (!sub_items.isEmpty()) {
            [item setAction:nil];
            [item setTarget:nil];
            NSMenu* sub_menu = BuildNativeNSMenu(label, sub_items, bridge);
            [item setSubmenu:sub_menu];
#if !__has_feature(objc_arc)
            [sub_menu release];
#endif
        }

        [menu addItem:item];
#if !__has_feature(objc_arc)
        [item release];
#endif
    }

    return menu;
}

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

void ApplyPlatformThemeMode(ThemeMode mode) {
    if (NSApp == nil) {
        return;
    }

    if (mode == ThemeMode::Dark) {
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

void SyncNativeMenuBar(const QVariantList& menus,
                       std::function<void(const QString&)> on_item_triggered,
                       std::function<void()> on_about_to_open) {
    g_on_menu_item_triggered = std::move(on_item_triggered);
    g_on_menu_about_to_open = std::move(on_about_to_open);

    if (g_native_menu_model == menus && g_main_menu != nil) {
        if (NSApp != nil && NSApp.mainMenu != g_main_menu) {
            [NSApp setMainMenu:g_main_menu];
        }
        return;
    }
    g_native_menu_model = menus;

    if (g_menu_bridge == nil) {
        g_menu_bridge = [[RobotReplayMenuBridge alloc] init];
    }

    if (!g_menu_observers_registered) {
        g_menu_observers_registered = true;
        NSWindow.allowsAutomaticWindowTabbing = NO;
        NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
        [center addObserver:g_menu_bridge
                   selector:@selector(ensureMainMenuAttached:)
                       name:NSApplicationDidFinishLaunchingNotification
                     object:nil];
        [center addObserver:g_menu_bridge
                   selector:@selector(ensureMainMenuAttached:)
                       name:NSApplicationDidBecomeActiveNotification
                     object:nil];
        [center addObserver:g_menu_bridge
                   selector:@selector(ensureMainMenuAttached:)
                       name:NSWindowDidBecomeKeyNotification
                     object:nil];
    }

    NSMenu* new_main_menu = [[NSMenu alloc] initWithTitle:@"MainMenu"];
    [new_main_menu setAutoenablesItems:NO];

    for (const QVariant& mv : menus) {
        const QVariantMap menu_map = mv.toMap();
        const QString menu_id = menu_map.value(QStringLiteral("id")).toString();
        QString title = menu_map.value(QStringLiteral("title")).toString();
        if (title.isEmpty() && menu_id == QStringLiteral("app")) {
            title = QStringLiteral("Robot Replay");
        }
        const QVariantList items = menu_map.value(QStringLiteral("items")).toList();

        NSMenuItem* top_item = [[NSMenuItem alloc] initWithTitle:ToNSString(title)
                                                          action:nil
                                                   keyEquivalent:@""];
        NSMenu* sub_menu = BuildNativeNSMenu(title, items, g_menu_bridge);
        [top_item setSubmenu:sub_menu];
        [new_main_menu addItem:top_item];
#if !__has_feature(objc_arc)
        [sub_menu release];
        [top_item release];
#endif
    }

    NSMenu* old_menu = g_main_menu;
    g_main_menu = new_main_menu;
    if (NSApp != nil) {
        [NSApp setMainMenu:g_main_menu];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (NSApp != nil && g_main_menu != nil && NSApp.mainMenu != g_main_menu) {
                [NSApp setMainMenu:g_main_menu];
            }
        });
    }
#if !__has_feature(objc_arc)
    if (old_menu != nil) {
        [old_menu release];
    }
#else
    (void)old_menu;
#endif
}

void ClearNativeMenuBar() {
    g_native_menu_model.clear();
    g_on_menu_item_triggered = nullptr;
    g_on_menu_about_to_open = nullptr;

    if (g_menu_observers_registered && g_menu_bridge != nil) {
        [[NSNotificationCenter defaultCenter] removeObserver:g_menu_bridge];
        g_menu_observers_registered = false;
    }
#if !__has_feature(objc_arc)
    if (g_main_menu != nil) {
        [g_main_menu release];
    }
    if (g_menu_bridge != nil) {
        [g_menu_bridge release];
    }
#endif
    g_main_menu = nil;
    g_menu_bridge = nil;
}

QVariantList GetNativeMenuBarModel() {
    return g_native_menu_model;
}

bool TriggerNativeMenuItem(const QString& item_id) {
    if (item_id.isEmpty() || !g_on_menu_item_triggered) {
        return false;
    }
    if (!IsNativeMenuItemEnabled(g_native_menu_model, item_id)) {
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
