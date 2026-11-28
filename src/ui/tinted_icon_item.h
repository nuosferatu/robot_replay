#ifndef ROBOT_REPLAY_UI_TINTED_ICON_ITEM_H_
#define ROBOT_REPLAY_UI_TINTED_ICON_ITEM_H_

#include <QColor>
#include <QQuickPaintedItem>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace robot_replay {

// 主题着色单色图标组件（QML 类型名 AppIcon）：
// - 从 qrc 加载高分单色 PNG，并按当前深浅主题色实时着色，保留平滑抗锯齿透明通道；
// - 同时兼容 OpenGL 硬件渲染、macOS Retina 高分屏与 offscreen 无头单元测试。
class TintedIconItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(AppIcon)

    Q_PROPERTY(QString source READ Source WRITE SetSource NOTIFY sourceChanged)
    Q_PROPERTY(QColor color READ Color WRITE SetColor NOTIFY colorChanged)
    Q_PROPERTY(QColor overlayColor READ OverlayColor WRITE SetOverlayColor NOTIFY overlayColorChanged)

public:
    explicit TintedIconItem(QQuickItem* parent = nullptr);

    QString Source() const { return source_; }
    void SetSource(const QString& source);

    QColor Color() const { return color_; }
    void SetColor(const QColor& color);

    QColor OverlayColor() const { return overlay_color_; }
    void SetOverlayColor(const QColor& overlay_color);

    void paint(QPainter* painter) override;

signals:
    void sourceChanged();
    void colorChanged();
    void overlayColorChanged();

private:
    QString source_;
    QColor color_ = QColor(Qt::white);
    QColor overlay_color_ = QColor(Qt::transparent);
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_UI_TINTED_ICON_ITEM_H_
