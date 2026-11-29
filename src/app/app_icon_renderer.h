#ifndef ROBOT_REPLAY_APP_APP_ICON_RENDERER_H_
#define ROBOT_REPLAY_APP_APP_ICON_RENDERER_H_

#include <QIcon>
#include <QImage>
#include <QString>

namespace robot_replay {

// 按圆角矩形底板或无边界模式合成高分辨率应用图标图像（跨平台共用纯 Qt 实现）
QImage RenderStyledIconImage(const QString& icon_resource_path, bool rounded_rect);

// 将合成后的高分辨率图标生成多尺寸 QIcon（适配 Windows 标题栏/任务栏、macOS 与 Linux 多 DPI 显示）
QIcon BuildMultiSizeAppIcon(const QImage& styled_image);

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_APP_ICON_RENDERER_H_
