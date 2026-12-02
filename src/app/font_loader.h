#ifndef ROBOT_REPLAY_APP_FONT_LOADER_H_
#define ROBOT_REPLAY_APP_FONT_LOADER_H_

#include <QMap>
#include <QString>

namespace robot_replay {

// 绑定字体加载结果（供 Theme 单例与偏好设置字体切换统一引用）
struct LoadedFontFamilies {
    QString ui_family;
    QString mono_family;
    QMap<QString, QString> ui_families;
    QMap<QString, QString> mono_families;

    QString ResolveUiFamily(const QString& font_id) const;
    QString ResolveMonoFamily(const QString& font_id) const;
};

// 从应用资源目录加载随软件绑定的全部开源非等宽 UI 字体与等宽字体
LoadedFontFamilies LoadBundledFonts();

// 同步更新 Qt 应用级默认字体（用于运行期热切换非等宽 UI 字体与字号）
void ApplyDefaultApplicationFont(const QString& family, int pixel_size = 12);

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_FONT_LOADER_H_
