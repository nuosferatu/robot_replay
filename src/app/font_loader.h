#ifndef ROBOT_REPLAY_APP_FONT_LOADER_H_
#define ROBOT_REPLAY_APP_FONT_LOADER_H_

#include <QString>

namespace robot_replay {

// 绑定字体加载结果（供 Theme 单例统一引用）
struct LoadedFontFamilies {
    QString ui_family;
    QString mono_family;
};

// 从应用资源目录加载随软件绑定的非等宽 UI 字体与 Maple Mono CN 等宽字体
LoadedFontFamilies LoadBundledFonts();

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_FONT_LOADER_H_
