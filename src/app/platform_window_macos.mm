#include "app/platform_window.h"

#include <memory>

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

// 清理应用主菜单中的备用退出项，保证无论是否按住 Option 键都仅有唯一的完整退出功能
void SanitizeApplicationMenu(NSMenu* target_menu) {
    NSMenu* app_submenu = target_menu;
    if (app_submenu == nil && NSApp != nil && NSApp.mainMenu != nil &&
        NSApp.mainMenu.numberOfItems > 0) {
        app_submenu = [NSApp.mainMenu itemAtIndex:0].submenu;
    }
    if (app_submenu == nil) {
        return;
    }

    NSArray<NSMenuItem*>* items = [app_submenu.itemArray copy];
    for (NSInteger idx = static_cast<NSInteger>(items.count) - 1; idx >= 0; --idx) {
        NSMenuItem* item = items[static_cast<NSUInteger>(idx)];
        if (IsAlternateQuitMenuItem(item)) {
            [app_submenu removeItem:item];
        }
    }
#if !__has_feature(objc_arc)
    [items release];
#endif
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

    // 立即及下一次主事件循环派发时清理一次，确保捕获 Qt 初始化菜单后由 AppKit 插入的备用退出项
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
