#include "app/font_loader.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QStringList>

namespace robot_replay {

namespace {

// 按打包路径与开发路径优先级查找绑定字体目录
QString ResolveFontsDirectory() {
    const QString app_dir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(app_dir).filePath(QStringLiteral("../Resources/fonts")),
        QDir(app_dir).filePath(QStringLiteral("assets/fonts")),
        QDir::current().filePath(QStringLiteral("assets/fonts"))
    };

    for (const QString& path : candidates) {
        if (QFileInfo::exists(path) && QFileInfo(path).isDir()) {
            return QDir(path).canonicalPath();
        }
    }

    return QString();
}

// 加载指定字体文件列表并返回首个成功注册的字体族名
QString LoadFontFiles(const QString& fonts_dir, const QStringList& file_names) {
    QString primary_family;

    for (const QString& file_name : file_names) {
        const QString full_path = QDir(fonts_dir).filePath(file_name);
        if (!QFileInfo::exists(full_path)) {
            continue;
        }

        const int font_id = QFontDatabase::addApplicationFont(full_path);
        if (font_id < 0) {
            continue;
        }

        const QStringList families = QFontDatabase::applicationFontFamilies(font_id);
        if (primary_family.isEmpty() && !families.isEmpty()) {
            primary_family = families.first();
        }
    }

    return primary_family;
}

}  // namespace

LoadedFontFamilies LoadBundledFonts() {
    LoadedFontFamilies result;
    const QString fonts_dir = ResolveFontsDirectory();
    if (fonts_dir.isEmpty()) {
        return result;
    }

    // 加载非等宽中文字体（UI 界面）
    result.ui_family = LoadFontFiles(
        fonts_dir,
        {
            QStringLiteral("NotoSansSC-Regular.otf"),
            QStringLiteral("NotoSansSC-Bold.otf")
        }
    );

    // 加载支持中文的 Maple Mono 等宽字体（数据数值、日志与代码探针）
    result.mono_family = LoadFontFiles(
        fonts_dir,
        {
            QStringLiteral("MapleMono-CN-Regular.ttf"),
            QStringLiteral("MapleMono-CN-Bold.ttf")
        }
    );

    if (!result.ui_family.isEmpty() && qGuiApp != nullptr) {
        QFont default_font(result.ui_family);
        default_font.setPixelSize(12);
        qGuiApp->setFont(default_font);
    }

    return result;
}

}  // namespace robot_replay
