#include "app/platform_window.h"

#import <AppKit/AppKit.h>

#include <QBuffer>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QWindow>

namespace robot_replay {

namespace {

constexpr NSInteger CENTERED_TITLE_TAG = 0x5252544C;  // 'RRTL'，避免重复添加居中标题标签
constexpr int ICON_CANVAS_SIZE = 256;
constexpr int ROUNDED_ICON_MARGIN = 22;
constexpr double ROUNDED_ICON_RADIUS = 48.0;
constexpr int ROUNDED_INNER_PADDING = 26;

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
    // 仅在进程内存参数域注入英文语言偏好，不修改系统或用户磁盘配置
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    NSMutableDictionary* args = [[defaults volatileDomainForName:NSArgumentDomain] mutableCopy];
    if (args == nil) {
        args = [NSMutableDictionary dictionary];
    }
    args[@"AppleLanguages"] = @[@"en"];
    [defaults setVolatileDomain:args forName:NSArgumentDomain];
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

}  // namespace robot_replay
