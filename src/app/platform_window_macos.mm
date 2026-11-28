#include "app/platform_window.h"

#include <memory>
#include <unordered_map>

#import <AppKit/AppKit.h>

#include <QBuffer>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QStyleHints>
#include <QWindow>

@interface RRTitlebarMenuActionTarget : NSObject {
    NSWindow* _window;
    std::function<void()> _onDock;
}
- (instancetype)initWithWindow:(NSWindow*)window onDock:(std::function<void()>)onDock;
- (void)handleMinimize:(id)sender;
- (void)handleMaximize:(id)sender;
- (void)handleClose:(id)sender;
- (void)handleDockWindow:(id)sender;
@end

@implementation RRTitlebarMenuActionTarget
- (instancetype)initWithWindow:(NSWindow*)window onDock:(std::function<void()>)onDock {
    self = [super init];
    if (self != nil) {
        _window = window;
        _onDock = std::move(onDock);
    }
    return self;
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
    if (_window != nil) {
        [_window performClose:nil];
    }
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
@end

namespace robot_replay {

namespace {

constexpr NSInteger CENTERED_TITLE_TAG = 0x5252544C;  // 'RRTL'，避免重复添加居中标题标签
constexpr int ICON_CANVAS_SIZE = 256;
constexpr int ROUNDED_ICON_MARGIN = 22;
constexpr double ROUNDED_ICON_RADIUS = 48.0;
constexpr int ROUNDED_INNER_PADDING = 26;

id g_menu_begin_tracking_observer = nil;
id g_menu_add_item_observer = nil;
id g_main_window_close_observer = nil;
id g_titlebar_right_click_monitor = nil;
std::unordered_map<QWindow*, std::function<void()>> g_floating_titlebar_callbacks;
std::vector<ViewLogSubmenuCheckState> g_view_log_submenu_states;
QString g_window_menu_active_title;

// 将所有动态插入的 View -> "Logs - <名称>" 子菜单的勾选状态直接写回 macOS 原生 NSMenuItem.state
void ApplyNativeViewLogSubmenuStates() {
    if (NSApp == nil || NSApp.mainMenu == nil) {
        return;
    }
    NSMenu* view_submenu = nil;
    for (NSMenuItem* top_item in NSApp.mainMenu.itemArray) {
        if (top_item.submenu != nil && [top_item.title isEqualToString:@"View"]) {
            view_submenu = top_item.submenu;
            break;
        }
    }
    if (view_submenu == nil) {
        return;
    }

    size_t state_idx = 0;
    for (NSMenuItem* item in view_submenu.itemArray) {
        if (item.submenu == nil) {
            continue;
        }
        if ([item.title isEqualToString:@"Displays"] ||
            [item.title isEqualToString:@"Debug"]) {
            continue;
        }
        if (state_idx >= g_view_log_submenu_states.size()) {
            break;
        }
        const auto& st = g_view_log_submenu_states[state_idx++];
        for (NSMenuItem* sub_item in item.submenu.itemArray) {
            if (sub_item.isSeparatorItem || sub_item.title == nil) {
                continue;
            }
            if ([sub_item.title isEqualToString:@"Hide"]) {
                sub_item.state = st.hide_checked ? NSControlStateValueOn : NSControlStateValueOff;
            } else if ([sub_item.title isEqualToString:@"Dock Window"]) {
                sub_item.state = st.dock_checked ? NSControlStateValueOn : NSControlStateValueOff;
            } else if ([sub_item.title isEqualToString:@"Float Window"]) {
                sub_item.state = st.float_checked ? NSControlStateValueOn : NSControlStateValueOff;
            } else if ([sub_item.title isEqualToString:@"Status Bar"]) {
                sub_item.state = st.status_bar_checked ? NSControlStateValueOn : NSControlStateValueOff;
            }
        }
        [item.submenu update];
    }
}

// 同步顶部 Window 菜单底部已打开窗口列表的对勾状态
void ApplyNativeWindowMenuActiveCheck() {
    if (NSApp == nil || NSApp.mainMenu == nil || g_window_menu_active_title.isEmpty()) {
        return;
    }
    NSMenu* win_submenu = nil;
    for (NSMenuItem* top_item in NSApp.mainMenu.itemArray) {
        if (top_item.submenu != nil && [top_item.title isEqualToString:@"Window"]) {
            win_submenu = top_item.submenu;
            break;
        }
    }
    if (win_submenu == nil) {
        return;
    }
    NSString* target_title = g_window_menu_active_title.toNSString();
    bool past_bring_all_sep = false;
    bool seen_bring_all = false;
    for (NSMenuItem* item in win_submenu.itemArray) {
        if (!seen_bring_all) {
            if (!item.isSeparatorItem && item.title != nil &&
                [item.title isEqualToString:@"Bring All to Front"]) {
                seen_bring_all = true;
            }
            continue;
        }
        if (!past_bring_all_sep) {
            if (item.isSeparatorItem) {
                past_bring_all_sep = true;
            }
            continue;
        }
        if (!item.isSeparatorItem && item.title != nil) {
            item.state = [item.title isEqualToString:target_title]
                             ? NSControlStateValueOn
                             : NSControlStateValueOff;
        }
    }
    [win_submenu update];
}

// 判断菜单项是否为 macOS 自动附加的“退出并保留窗口”等 Option 备用退出项
bool IsAlternateQuitMenuItem(NSMenuItem* item) {
    if (item == nil || !item.isAlternate) {
        return false;
    }
    if (item.action == @selector(terminate:)) {
        return true;
    }
    if (item.action != nil) {
        NSString* sel_name = NSStringFromSelector(item.action);
        if (sel_name != nil && [sel_name localizedCaseInsensitiveContainsString:@"terminate"]) {
            return true;
        }
    }
    if (item.keyEquivalent != nil &&
        [[item.keyEquivalent lowercaseString] isEqualToString:@"q"]) {
        return true;
    }
    if (item.title != nil &&
        ([item.title localizedCaseInsensitiveContainsString:@"Quit"] ||
         [item.title localizedCaseInsensitiveContainsString:@"退出"])) {
        return true;
    }
    return false;
}

// 判断菜单项是否为 macOS 自动附加到应用菜单中的冗余项（Services / Hide / Hide Others / Show All / 备用退出项）
bool IsUnwantedAppMenuItem(NSMenuItem* item) {
    if (item == nil) {
        return false;
    }
    if (IsAlternateQuitMenuItem(item)) {
        return true;
    }
    if (NSApp != nil && NSApp.servicesMenu != nil && item.submenu == NSApp.servicesMenu) {
        return true;
    }
    if (item.action == @selector(hide:) ||
        item.action == @selector(hideOtherApplications:) ||
        item.action == @selector(unhideAllApplications:)) {
        return true;
    }
    if (item.action != nil) {
        NSString* sel_name = NSStringFromSelector(item.action);
        if (sel_name != nil &&
            ([sel_name isEqualToString:@"hide:"] ||
             [sel_name isEqualToString:@"hideOtherApplications:"] ||
             [sel_name isEqualToString:@"unhideAllApplications:"])) {
            return true;
        }
    }
    if (item.title != nil) {
        if ([item.title isEqualToString:@"Services"] ||
            [item.title isEqualToString:@"服务"] ||
            [item.title hasPrefix:@"Hide "] ||
            [item.title isEqualToString:@"Hide Others"] ||
            [item.title isEqualToString:@"Show All"]) {
            return true;
        }
    }
    return false;
}

// 判断菜单项是否为 macOS 自动注入到 View 菜单中的系统全屏/标签栏项（已统一归口至 Window 菜单）
bool IsAutoInjectedViewMenuItem(NSMenuItem* item) {
    if (item == nil) {
        return false;
    }
    if (item.action == @selector(toggleFullScreen:) ||
        item.action == @selector(toggleTabBar:) ||
        item.action == @selector(toggleTabOverview:)) {
        return true;
    }
    if (item.title != nil &&
        ([item.title isEqualToString:@"Enter Full Screen"] ||
         [item.title isEqualToString:@"Exit Full Screen"] ||
         [item.title isEqualToString:@"Show Tab Bar"] ||
         [item.title isEqualToString:@"Show All Tabs"])) {
        return true;
    }
    return false;
}

// 清理菜单中的多余首尾分隔线与连续分隔线
void CollapseRedundantSeparators(NSMenu* menu) {
    if (menu == nil) {
        return;
    }
    for (NSInteger idx = menu.numberOfItems - 1; idx >= 0; --idx) {
        NSMenuItem* cur = [menu itemAtIndex:idx];
        if (!cur.isSeparatorItem) {
            continue;
        }
        const bool is_first = (idx == 0);
        const bool is_last = (idx == menu.numberOfItems - 1);
        const bool prev_is_sep = (!is_first && [menu itemAtIndex:idx - 1].isSeparatorItem);
        if (is_first || is_last || prev_is_sep) {
            [menu removeItemAtIndex:idx];
        }
    }
}

// 清理应用主菜单与 View 菜单中的系统自动注入项
void SanitizeApplicationMenu(NSMenu* target_menu) {
    NSMenu* app_submenu = nil;
    NSMenu* view_submenu = nil;
    if (NSApp != nil && NSApp.mainMenu != nil && NSApp.mainMenu.numberOfItems > 0) {
        app_submenu = [NSApp.mainMenu itemAtIndex:0].submenu;
        for (NSMenuItem* top_item in NSApp.mainMenu.itemArray) {
            if (top_item.submenu != nil &&
                [top_item.title isEqualToString:@"View"]) {
                view_submenu = top_item.submenu;
                break;
            }
        }
    }

    auto sanitize_app = [](NSMenu* menu) {
        if (menu == nil) {
            return;
        }
        NSArray<NSMenuItem*>* items = [menu.itemArray copy];
        for (NSInteger idx = static_cast<NSInteger>(items.count) - 1; idx >= 0; --idx) {
            NSMenuItem* item = items[static_cast<NSUInteger>(idx)];
            if (IsUnwantedAppMenuItem(item)) {
                [menu removeItem:item];
            }
        }
#if !__has_feature(objc_arc)
        [items release];
#endif
        CollapseRedundantSeparators(menu);
    };

    auto sanitize_view = [](NSMenu* menu) {
        if (menu == nil) {
            return;
        }
        NSArray<NSMenuItem*>* items = [menu.itemArray copy];
        for (NSInteger idx = static_cast<NSInteger>(items.count) - 1; idx >= 0; --idx) {
            NSMenuItem* item = items[static_cast<NSUInteger>(idx)];
            if (IsAutoInjectedViewMenuItem(item)) {
                [menu removeItem:item];
            }
        }
#if !__has_feature(objc_arc)
        [items release];
#endif
        CollapseRedundantSeparators(menu);
    };

    if (target_menu != nil && target_menu == view_submenu) {
        sanitize_view(target_menu);
    } else if (target_menu != nil && target_menu == app_submenu) {
        sanitize_app(target_menu);
    } else {
        sanitize_app(app_submenu);
        sanitize_view(view_submenu);
    }
}

// 按圆角矩形或无边界模式合成高分辨率应用图标
QImage RenderStyledIconImage(const QString& icon_resource_path, bool rounded_rect) {
    QImage source(icon_resource_path);
    if (source.isNull()) {
        return QImage();
    }

    QImage canvas(ICON_CANVAS_SIZE, ICON_CANVAS_SIZE, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);

    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    if (rounded_rect) {
        // 绘制符合 macOS Dock 视觉比例的圆角矩形工业灰底板，并将图标居中绘制其内
        const QRectF badge_rect(
            ROUNDED_ICON_MARGIN,
            ROUNDED_ICON_MARGIN,
            ICON_CANVAS_SIZE - ROUNDED_ICON_MARGIN * 2,
            ICON_CANVAS_SIZE - ROUNDED_ICON_MARGIN * 2
        );

        QPainterPath clip_path;
        clip_path.addRoundedRect(badge_rect, ROUNDED_ICON_RADIUS, ROUNDED_ICON_RADIUS);

        painter.save();
        painter.setClipPath(clip_path);
        painter.fillRect(badge_rect, QColor(0x23, 0x26, 0x2A));

        const QRectF inner_rect = badge_rect.adjusted(
            ROUNDED_INNER_PADDING,
            ROUNDED_INNER_PADDING,
            -ROUNDED_INNER_PADDING,
            -ROUNDED_INNER_PADDING
        );
        const QImage scaled = source.scaled(
            inner_rect.size().toSize(),
            Qt::KeepAspectRatio,
            Qt::SmoothTransformation
        );
        const QPointF draw_pos(
            inner_rect.center().x() - scaled.width() * 0.5,
            inner_rect.center().y() - scaled.height() * 0.5
        );
        painter.drawImage(draw_pos, scaled);
        painter.restore();

        // 绘制 2px 克制内描边以增强浅色/深色壁纸下的边界辨识度
        painter.setPen(QPen(QColor(0x52, 0x58, 0x64), 2.0));
        painter.drawPath(clip_path);
    } else {
        // 无边界模式：完全透明背景，直接绘制图标主体
        const QImage scaled = source.scaled(
            QSize(ICON_CANVAS_SIZE - 16, ICON_CANVAS_SIZE - 16),
            Qt::KeepAspectRatio,
            Qt::SmoothTransformation
        );
        const QPointF draw_pos(
            (ICON_CANVAS_SIZE - scaled.width()) * 0.5,
            (ICON_CANVAS_SIZE - scaled.height()) * 0.5
        );
        painter.drawImage(draw_pos, scaled);
    }

    painter.end();
    return canvas;
}

}  // namespace

void ConfigurePlatformEnglishLocale() {
    // 仅在进程内存参数域注入英文语言偏好，并关闭 macOS 窗口恢复及“退出并保留窗口”行为
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    NSMutableDictionary* args = [[defaults volatileDomainForName:NSArgumentDomain] mutableCopy];
    if (args == nil) {
        args = [NSMutableDictionary dictionary];
    }
    args[@"AppleLanguages"] = @[@"en"];
    args[@"NSQuitAlwaysKeepsWindows"] = @NO;
    args[@"ApplePersistenceIgnoreState"] = @YES;
    [defaults setVolatileDomain:args forName:NSArgumentDomain];
#if !__has_feature(objc_arc)
    [args release];
#endif
}

void InstallPlatformMenuSanitizer() {
    UninstallPlatformMenuSanitizer();

    // 禁用 macOS 自动窗口标签栏，避免系统向 View 菜单自动注入 Tab 相关项
    if ([NSWindow respondsToSelector:@selector(setAllowsAutomaticWindowTabbing:)]) {
        [NSWindow setAllowsAutomaticWindowTabbing:NO];
    }

    // 立即及下一次主事件循环派发时清理一次，确保捕获 Qt 初始化菜单后由 AppKit 插入的系统项
    SanitizeApplicationMenu(nil);
    dispatch_async(dispatch_get_main_queue(), ^{
        SanitizeApplicationMenu(nil);
    });

    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    g_menu_begin_tracking_observer = [center
        addObserverForName:NSMenuDidBeginTrackingNotification
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification* note) {
                    NSMenu* tracked = [note.object isKindOfClass:[NSMenu class]]
                                          ? static_cast<NSMenu*>(note.object)
                                          : nil;
                    SanitizeApplicationMenu(tracked);
                    SanitizeApplicationMenu(nil);
                    ApplyNativeViewLogSubmenuStates();
                    ApplyNativeWindowMenuActiveCheck();
                }];

    g_menu_add_item_observer = [center
        addObserverForName:NSMenuDidAddItemNotification
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification* note) {
                    NSMenu* modified = [note.object isKindOfClass:[NSMenu class]]
                                           ? static_cast<NSMenu*>(note.object)
                                           : nil;
                    SanitizeApplicationMenu(modified);
                }];
#if !__has_feature(objc_arc)
    [g_menu_begin_tracking_observer retain];
    [g_menu_add_item_observer retain];
#endif
}

void UninstallPlatformMenuSanitizer() {
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    if (g_menu_begin_tracking_observer != nil) {
        [center removeObserver:g_menu_begin_tracking_observer];
#if !__has_feature(objc_arc)
        [g_menu_begin_tracking_observer release];
#endif
        g_menu_begin_tracking_observer = nil;
    }
    if (g_menu_add_item_observer != nil) {
        [center removeObserver:g_menu_add_item_observer];
#if !__has_feature(objc_arc)
        [g_menu_add_item_observer release];
#endif
        g_menu_add_item_observer = nil;
    }
    g_floating_titlebar_callbacks.clear();
    g_view_log_submenu_states.clear();
    g_window_menu_active_title.clear();
    if (g_titlebar_right_click_monitor != nil) {
        [NSEvent removeMonitor:g_titlebar_right_click_monitor];
#if !__has_feature(objc_arc)
        [g_titlebar_right_click_monitor release];
#endif
        g_titlebar_right_click_monitor = nil;
    }
}

void WakePlatformEventLoop() {
    if (NSApp == nil) {
        return;
    }
    [NSApp stop:nil];
    // AppKit 的 [NSApp stop:] 仅在收到下一条 NSEvent 后才会跳出 [NSApp run]，
    // 投递一条自定义空事件以零延迟唤醒并结束事件循环。
    NSEvent* wakeup_event = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                               location:NSZeroPoint
                                          modifierFlags:0
                                              timestamp:0
                                           windowNumber:0
                                                context:nil
                                                subtype:0
                                                  data1:0
                                                  data2:0];
    if (wakeup_event != nil) {
        [NSApp postEvent:wakeup_event atStart:YES];
    }
}

void BindMainWindowCloseToQuit(QWindow* main_window,
                               std::function<void()> on_main_window_closed) {
    UnbindMainWindowCloseToQuit();
    if (main_window == nullptr) {
        return;
    }

    NSView* view = reinterpret_cast<NSView*>(main_window->winId());
    if (view == nil) {
        return;
    }

    NSWindow* ns_window = [view window];
    if (ns_window == nil) {
        return;
    }

    auto callback = std::make_shared<std::function<void()>>(std::move(on_main_window_closed));
    g_main_window_close_observer = [[NSNotificationCenter defaultCenter]
        addObserverForName:NSWindowWillCloseNotification
                    object:ns_window
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification* /*note*/) {
                    if (callback && *callback) {
                        (*callback)();
                    }
                    // 等 windowWillClose 事务完成后在下一轮主队列彻底收尾退出，绝不残留 0 窗口驻留进程
                    dispatch_async(dispatch_get_main_queue(), ^{
                        if (qGuiApp != nullptr) {
                            QCoreApplication::quit();
                        }
                        WakePlatformEventLoop();
                    });
                }];
#if !__has_feature(objc_arc)
    [g_main_window_close_observer retain];
#endif
}

void UnbindMainWindowCloseToQuit() {
    if (g_main_window_close_observer != nil) {
        [[NSNotificationCenter defaultCenter] removeObserver:g_main_window_close_observer];
#if !__has_feature(objc_arc)
        [g_main_window_close_observer release];
#endif
        g_main_window_close_observer = nil;
    }
}

void SyncNativeViewLogSubmenus(const std::vector<ViewLogSubmenuCheckState>& states) {
    g_view_log_submenu_states = states;
    ApplyNativeViewLogSubmenuStates();
    dispatch_async(dispatch_get_main_queue(), ^{
        ApplyNativeViewLogSubmenuStates();
    });
}

void SyncNativeWindowMenuActiveTitle(const QString& active_title) {
    g_window_menu_active_title = active_title;
    ApplyNativeWindowMenuActiveCheck();
    dispatch_async(dispatch_get_main_queue(), ^{
        ApplyNativeWindowMenuActiveCheck();
    });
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

    // 禁用 macOS 窗口自动持久化恢复，配合完整退出策略
    ns_window.restorable = NO;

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
    if (g_floating_titlebar_callbacks.empty() && g_titlebar_right_click_monitor != nil) {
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

                                         std::function<void()> dock_cb;
                                         bool matched = false;
                                         for (const auto& kv : g_floating_titlebar_callbacks) {
                                             if (kv.first != nullptr &&
                                                 kv.first->isVisible() &&
                                                 ResolveNSWindow(kv.first) == event_win) {
                                                 dock_cb = kv.second;
                                                 matched = true;
                                                 break;
                                             }
                                         }
                                         if (!matched) {
                                             return event;
                                         }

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
                                                                 onDock:dock_cb];
                                                 NSMenu* menu = [[NSMenu alloc] initWithTitle:@""];
                                                 menu.autoenablesItems = NO;

                                                 auto add_item = [&](NSString* title, SEL action) {
                                                     NSMenuItem* item =
                                                         [[NSMenuItem alloc] initWithTitle:title
                                                                                    action:action
                                                                             keyEquivalent:@""];
                                                     item.target = target;
                                                     item.enabled = YES;
                                                     [menu addItem:item];
#if !__has_feature(objc_arc)
                                                     [item release];
#endif
                                                 };

                                                 add_item(@"Minimize", @selector(handleMinimize:));
                                                 add_item(@"Maximize", @selector(handleMaximize:));
                                                 add_item(@"Close", @selector(handleClose:));
                                                 [menu addItem:[NSMenuItem separatorItem]];
                                                 add_item(@"Dock Window", @selector(handleDockWindow:));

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

void RegisterFloatingWindowTitlebarMenu(QWindow* window, std::function<void()> on_dock_window) {
    if (window == nullptr) {
        return;
    }
    g_floating_titlebar_callbacks[window] = std::move(on_dock_window);
    EnsureTitlebarMonitorInstalled();
}

void UnregisterFloatingWindowTitlebarMenu(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    g_floating_titlebar_callbacks.erase(window);
    RemoveTitlebarMonitorIfUnused();
}

QStringList GetFloatingWindowTitlebarMenuItems(QWindow* window) {
    if (window == nullptr ||
        g_floating_titlebar_callbacks.find(window) == g_floating_titlebar_callbacks.end()) {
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
    const auto it = g_floating_titlebar_callbacks.find(window);
    if (it == g_floating_titlebar_callbacks.end() || !it->second) {
        return false;
    }
    auto cb = it->second;
    cb();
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
        qGuiApp->setWindowIcon(QIcon(QPixmap::fromImage(styled)));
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
