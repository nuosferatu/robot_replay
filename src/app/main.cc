#include <filesystem>

#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QSurfaceFormat>
#include <QtQml>

#include "app/app_view_model.h"
#include "app/font_loader.h"
#include "app/platform_window.h"
#include "core/parsers/builtin_parsers.h"
#include "core/state/app_controller.h"
#include "render/gl_viewport_item.h"

Q_IMPORT_QML_PLUGIN(RobotReplayPlugin)

namespace {

constexpr int OPENGL_MAJOR_VERSION = 3;
constexpr int OPENGL_MINOR_VERSION = 3;
constexpr int DEPTH_BUFFER_BITS = 24;
constexpr int STENCIL_BUFFER_BITS = 8;
constexpr int MSAA_SAMPLE_COUNT = 4;

// 配置跨平台 OpenGL 3.3 Core Profile 图形后端
void ConfigureOpenGlGraphicsApi() {
    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(OPENGL_MAJOR_VERSION, OPENGL_MINOR_VERSION);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(DEPTH_BUFFER_BITS);
    format.setStencilBufferSize(STENCIL_BUFFER_BITS);
    format.setSamples(MSAA_SAMPLE_COUNT);
    QSurfaceFormat::setDefaultFormat(format);

    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
}

// 若工作目录尚无默认样例数据，则生成一套标准模拟数据集（仅落盘，不自动预加载）
void EnsureSampleDataExists() {
    const std::filesystem::path sample_dir =
        std::filesystem::path(QDir::currentPath().toStdString()) / "sample_data" / "demo_run";
    if (!std::filesystem::exists(sample_dir / "pointcloud.bin")) {
        robot_replay::GenerateSampleLogDirectory(sample_dir, 120, 1700000000000LL);
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    // 强制应用与系统菜单栏采用英文语言
    robot_replay::ConfigurePlatformEnglishLocale();
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));

    ConfigureOpenGlGraphicsApi();

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Robot Replay"));
    app.setApplicationDisplayName(QStringLiteral("Robot Replay"));
    app.setOrganizationName(QStringLiteral("RobotReplay"));

    EnsureSampleDataExists();

    // 加载随软件绑定的 UI 非等宽字体与 Maple Mono CN 等宽字体
    const robot_replay::LoadedFontFamilies fonts = robot_replay::LoadBundledFonts();

    // 使用平台标准应用配置目录持久化 preferences.json 与 workspaces/*.json
    const QString config_root = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    robot_replay::AppController controller(
        robot_replay::DualBufferConfig{},
        std::filesystem::path(config_root.toStdString())
    );

    // 注入纯 C++ 场景提供器给 OpenGL 视口（零 QML 大数据序列化）
    robot_replay::GlViewportItem::SetGlobalSceneProvider([&controller]() {
        robot_replay::ViewportSceneData scene;
        scene.snapshot = controller.Playback().GetCurrentSnapshot();
        scene.renderers = controller.GetState().renderers;
        scene.coord_frame = controller.GetState().viewport.coord_frame;
        return scene;
    });

    // 按初始图标风格渲染并应用窗口与 Dock 图标
    robot_replay::ApplyApplicationIconStyle(
        QStringLiteral(":/icons/robot-replay.png"),
        controller.GetState().icon_style == robot_replay::IconStyle::Rounded
    );

    robot_replay::AppViewModel view_model(
        controller,
        fonts.ui_family,
        fonts.mono_family
    );

    qmlRegisterType<robot_replay::GlViewportItem>(
        "RobotReplay.Render", 1, 0, "GlViewport");
    qmlRegisterSingletonInstance(
        "RobotReplay.App", 1, 0, "AppViewModel", &view_model);

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection
    );

    engine.loadFromModule(QStringLiteral("RobotReplay"), QStringLiteral("Main"));

    if (engine.rootObjects().isEmpty()) {
        return -1;
    }

    // 对主窗口应用平台原生标题居中配置
    if (auto* main_window = qobject_cast<QWindow*>(engine.rootObjects().first())) {
        robot_replay::ConfigureNativeWindow(main_window, false);
    }

    return app.exec();
}
