#include "app/font_loader.h"

#include <algorithm>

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

QString LoadedFontFamilies::ResolveUiFamily(const QString& font_id) const {
    const auto it = ui_families.constFind(font_id);
    if (it != ui_families.constEnd() && !it.value().isEmpty()) {
        return it.value();
    }
    if (font_id == QStringLiteral("sarasa_ui_sc")) {
        return QStringLiteral("Sarasa UI SC");
    }
    if (font_id == QStringLiteral("ibm_plex_sans_sc")) {
        return QStringLiteral("IBM Plex Sans SC");
    }
    if (font_id == QStringLiteral("glow_sans_sc")) {
        return QStringLiteral("Glow Sans SC");
    }
    if (font_id == QStringLiteral("noto_sans_sc")) {
        return QStringLiteral("Noto Sans SC");
    }
    return ui_family.isEmpty() ? QStringLiteral("Sarasa UI SC") : ui_family;
}

QString LoadedFontFamilies::ResolveMonoFamily(const QString& font_id) const {
    const auto it = mono_families.constFind(font_id);
    if (it != mono_families.constEnd() && !it.value().isEmpty()) {
        return it.value();
    }
    if (font_id == QStringLiteral("sarasa_mono_sc")) {
        return QStringLiteral("Sarasa Mono SC");
    }
    if (font_id == QStringLiteral("maple_mono_cn")) {
        return QStringLiteral("Maple Mono CN");
    }
    return mono_family.isEmpty() ? QStringLiteral("Maple Mono CN") : mono_family;
}

void ApplyDefaultApplicationFont(const QString& family, int pixel_size) {
    if (qGuiApp == nullptr || family.isEmpty()) {
        return;
    }
    QFont default_font(family);
    default_font.setPixelSize(std::clamp(pixel_size, 8, 24));
    qGuiApp->setFont(default_font);
}

LoadedFontFamilies LoadBundledFonts() {
    LoadedFontFamilies result;
    result.ui_families.insert(QStringLiteral("sarasa_ui_sc"), QStringLiteral("Sarasa UI SC"));
    result.ui_families.insert(QStringLiteral("ibm_plex_sans_sc"),
                              QStringLiteral("IBM Plex Sans SC"));
    result.ui_families.insert(QStringLiteral("glow_sans_sc"), QStringLiteral("Glow Sans SC"));
    result.ui_families.insert(QStringLiteral("noto_sans_sc"), QStringLiteral("Noto Sans SC"));
    result.mono_families.insert(QStringLiteral("maple_mono_cn"), QStringLiteral("Maple Mono CN"));
    result.mono_families.insert(QStringLiteral("sarasa_mono_sc"), QStringLiteral("Sarasa Mono SC"));
    result.ui_family = result.ResolveUiFamily(QStringLiteral("sarasa_ui_sc"));
    result.mono_family = result.ResolveMonoFamily(QStringLiteral("maple_mono_cn"));

    const QString fonts_dir = ResolveFontsDirectory();
    if (!fonts_dir.isEmpty()) {
        auto register_family = [&](QMap<QString, QString>& target_map, const QString& id,
                                   const QStringList& files) {
            const QString loaded = LoadFontFiles(fonts_dir, files);
            if (!loaded.isEmpty()) {
                target_map.insert(id, loaded);
            }
        };

        // 1. 加载非等宽中文字体（UI 界面）
        register_family(result.ui_families, QStringLiteral("sarasa_ui_sc"),
                        {QStringLiteral("SarasaUiSC-Regular.ttf"),
                         QStringLiteral("SarasaUiSC-SemiBold.ttf"),
                         QStringLiteral("SarasaUiSC-Bold.ttf")});
        register_family(result.ui_families, QStringLiteral("ibm_plex_sans_sc"),
                        {QStringLiteral("IBMPlexSansSC-Regular.ttf"),
                         QStringLiteral("IBMPlexSansSC-Medium.ttf"),
                         QStringLiteral("IBMPlexSansSC-SemiBold.ttf"),
                         QStringLiteral("IBMPlexSansSC-Bold.ttf")});
        register_family(result.ui_families, QStringLiteral("glow_sans_sc"),
                        {QStringLiteral("GlowSansSC-Normal-Regular.otf"),
                         QStringLiteral("GlowSansSC-Normal-Medium.otf"),
                         QStringLiteral("GlowSansSC-Normal-Bold.otf")});
        register_family(result.ui_families, QStringLiteral("noto_sans_sc"),
                        {QStringLiteral("NotoSansSC-Regular.otf"),
                         QStringLiteral("NotoSansSC-Bold.otf")});

        // 2. 加载支持中文的开源等宽字体（数据数值、日志与代码探针）
        register_family(result.mono_families, QStringLiteral("maple_mono_cn"),
                        {QStringLiteral("MapleMono-CN-Regular.ttf"),
                         QStringLiteral("MapleMono-CN-Bold.ttf")});
        register_family(result.mono_families, QStringLiteral("sarasa_mono_sc"),
                        {QStringLiteral("SarasaMonoSC-Regular.ttf"),
                         QStringLiteral("SarasaMonoSC-SemiBold.ttf"),
                         QStringLiteral("SarasaMonoSC-Bold.ttf")});

        result.ui_family = result.ResolveUiFamily(QStringLiteral("sarasa_ui_sc"));
        result.mono_family = result.ResolveMonoFamily(QStringLiteral("maple_mono_cn"));
    }

    ApplyDefaultApplicationFont(result.ui_family);
    return result;
}

}  // namespace robot_replay
