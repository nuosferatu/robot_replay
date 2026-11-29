#include "app/app_icon_renderer.h"

#include <QColor>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>

namespace robot_replay {

namespace {

constexpr int ICON_CANVAS_SIZE = 256;
constexpr int ROUNDED_ICON_MARGIN = 22;
constexpr double ROUNDED_ICON_RADIUS = 48.0;
constexpr int ROUNDED_INNER_PADDING = 26;

}  // namespace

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
        // 绘制工业灰圆角矩形底板，并将图标主体居中绘制其内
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

        // 绘制 2px 克制内描边以增强浅色/深色背景下的边界辨识度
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

QIcon BuildMultiSizeAppIcon(const QImage& styled_image) {
    QIcon icon;
    if (styled_image.isNull()) {
        return icon;
    }

    for (const int sz : {16, 24, 32, 48, 64, 128, 256}) {
        const QImage resized = (styled_image.width() == sz && styled_image.height() == sz)
                                   ? styled_image
                                   : styled_image.scaled(
                                         sz,
                                         sz,
                                         Qt::KeepAspectRatio,
                                         Qt::SmoothTransformation
                                     );
        icon.addPixmap(QPixmap::fromImage(resized));
    }
    return icon;
}

}  // namespace robot_replay
