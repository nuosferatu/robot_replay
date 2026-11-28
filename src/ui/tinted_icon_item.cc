#include "tinted_icon_item.h"

#include <cmath>
#include <mutex>

#include <QHash>
#include <QImage>
#include <QPainter>
#include <QQuickWindow>

// Q_INIT_RESOURCE 必须在全局命名空间中展开，确保链接到 rcc 生成的全局符号 qInitResources_ui_icons
static void InitUiIconsResourceGlobal() {
    Q_INIT_RESOURCE(ui_icons);
}

namespace {

// 确保静态库内嵌的 ui_icons 资源在任意可执行目标中均被链接并初始化
void EnsureUiIconsResourceInitialized() {
    static std::once_flag init_flag;
    std::call_once(init_flag, []() {
        InitUiIconsResourceGlobal();
    });
}

// 进程级单色原图缓存，避免重复从资源解码 512x512 PNG
QImage LoadCachedSourceImage(const QString& path) {
    static QHash<QString, QImage> cache;
    static std::mutex cache_mutex;

    std::lock_guard<std::mutex> lock(cache_mutex);
    auto it = cache.find(path);
    if (it != cache.end()) {
        return it.value();
    }

    QImage img(path);
    if (!img.isNull() && img.format() != QImage::Format_ARGB32_Premultiplied) {
        img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    cache.insert(path, img);
    return img;
}

}  // namespace

namespace robot_replay {

TintedIconItem::TintedIconItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    EnsureUiIconsResourceInitialized();
    // 使用 Image 渲染目标（软件光栅化后作为标准纹理上传），严格兼容 OpenGL 3.3 Core Profile
    setRenderTarget(QQuickPaintedItem::Image);
    setAntialiasing(true);
    setMipmap(true);
    setImplicitWidth(14);
    setImplicitHeight(14);
}

void TintedIconItem::SetSource(const QString& source) {
    if (source_ == source) {
        return;
    }
    source_ = source;
    emit sourceChanged();
    update();
}

void TintedIconItem::SetColor(const QColor& color) {
    if (color_ == color) {
        return;
    }
    color_ = color;
    emit colorChanged();
    update();
}

void TintedIconItem::SetOverlayColor(const QColor& overlay_color) {
    if (overlay_color_ == overlay_color) {
        return;
    }
    overlay_color_ = overlay_color;
    emit overlayColorChanged();
    update();
}

void TintedIconItem::paint(QPainter* painter) {
    if (painter == nullptr || source_.isEmpty()) {
        return;
    }

    const QRectF bounds = boundingRect();
    if (bounds.width() <= 0.0 || bounds.height() <= 0.0) {
        return;
    }

    const QImage source_img = LoadCachedSourceImage(source_);
    if (source_img.isNull()) {
        return;
    }

    const qreal dpr = (window() != nullptr) ? window()->effectiveDevicePixelRatio() : 1.0;
    const int px_w = std::max(1, static_cast<int>(std::lround(bounds.width() * dpr)));
    const int px_h = std::max(1, static_cast<int>(std::lround(bounds.height() * dpr)));

    // 在物理像素分辨率下平滑缩放并按目标主题色着色（保留原有抗锯齿透明通道）
    QImage tinted = source_img.scaled(
        px_w, px_h, Qt::KeepAspectRatio, Qt::SmoothTransformation
    );
    tinted.setDevicePixelRatio(dpr);

    const QRectF target_rect(0, 0, tinted.width() / dpr, tinted.height() / dpr);
    QPainter tint_painter(&tinted);
    tint_painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    tint_painter.fillRect(target_rect, color_);
    // 若设置了悬浮/按下灰阶遮罩，按 SourceAtop 严格叠加在图标轮廓内（兼容黑白与彩色图标）
    if (overlay_color_.isValid() && overlay_color_.alpha() > 0) {
        tint_painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        tint_painter.fillRect(target_rect, overlay_color_);
    }
    tint_painter.end();

    const qreal draw_w = tinted.width() / dpr;
    const qreal draw_h = tinted.height() / dpr;
    const QPointF pos(
        bounds.x() + (bounds.width() - draw_w) * 0.5,
        bounds.y() + (bounds.height() - draw_h) * 0.5
    );

    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter->drawImage(pos, tinted);
}

}  // namespace robot_replay
