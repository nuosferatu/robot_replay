#include <filesystem>

#include <QDir>
#include <QFileInfo>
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
#include "app/track_timeline_item.h"
#include "core/state/app_controller.h"
#include "core/storage/path_utf8.h"
#include "render/gl_viewport_item.h"
#ifdef ROBOT_REPLAY_ENABLE_GRPC
#include "rpc/grpc_echo_workspace.h"
#include "rpc/tof_dynamic_obstacle_sim_workspace.h"
#endif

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

// 解析随代码仓库同步持久化的 config/ 目录（优先仓库内 config/，脱离仓库独立安装时兜底平台配置目录）
std::filesystem::path ResolveRepositoryConfigDir() {
    const QString env_dir = qEnvironmentVariable("ROBOT_REPLAY_CONFIG_DIR").trimmed();
    if (!env_dir.isEmpty()) {
        return robot_replay::PathFromUtf8(QDir::cleanPath(env_dir).toStdString());
    }

    auto find_repo_config = [](const QString& start_dir, int max_depth) -> QString {
        if (start_dir.isEmpty()) {
            return QString();
        }
        QDir cursor(start_dir);
        for (int depth = 0; depth < max_depth; ++depth) {
            const bool has_config_dir = QFileInfo(cursor.filePath(QStringLiteral("config"))).isDir();
            const bool has_cmake =
                QFileInfo(cursor.filePath(QStringLiteral("CMakeLists.txt"))).isFile();
            const bool has_src = QFileInfo(cursor.filePath(QStringLiteral("src"))).isDir();
            if ((has_cmake && has_src) || (has_config_dir && (has_cmake || has_src))) {
                return QDir::cleanPath(cursor.filePath(QStringLiteral("config")));
            }
            if (!cursor.cdUp()) {
                break;
            }
        }
        return QString();
    };

    const QString from_cwd = find_repo_config(QDir::currentPath(), 6);
    if (!from_cwd.isEmpty()) {
        return robot_replay::PathFromUtf8(from_cwd.toStdString());
    }

    const QString from_app = find_repo_config(QCoreApplication::applicationDirPath(), 8);
    if (!from_app.isEmpty()) {
        return robot_replay::PathFromUtf8(from_app.toStdString());
    }

#ifdef ROBOT_REPLAY_SOURCE_DIR
    const QString source_root = QString::fromUtf8(ROBOT_REPLAY_SOURCE_DIR);
    if (!source_root.isEmpty() && QFileInfo(source_root).isDir()) {
        return robot_replay::PathFromUtf8(
            QDir::cleanPath(QDir(source_root).filePath(QStringLiteral("config"))).toStdString());
    }
#endif

    const QString fallback = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    return robot_replay::PathFromUtf8(fallback.toStdString());
}

}  // namespace

int main(int argc, char* argv[]) {
    // 强制应用与系统菜单栏采用英文语言
    robot_replay::ConfigurePlatformEnglishLocale();
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));

    ConfigureOpenGlGraphicsApi();

#if defined(Q_OS_LINUX) && defined(ROBOT_REPLAY_HAS_GTK3)
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") &&
        !qEnvironmentVariableIsEmpty("DISPLAY") &&
        qEnvironmentVariable("XDG_SESSION_TYPE").compare(QStringLiteral("wayland"), Qt::CaseInsensitive) == 0) {
        qputenv("QT_QPA_PLATFORM", "xcb");
    }
#endif

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Robot Replay"));
    app.setApplicationDisplayName(QStringLiteral("Robot Replay"));
    app.setOrganizationName(QStringLiteral("RobotReplay"));

    // 加载随软件绑定的 UI 非等宽字体与 Maple Mono CN 等宽字体
    const robot_replay::LoadedFontFamilies fonts = robot_replay::LoadBundledFonts();

    // 使用仓库内 config/ 目录持久化全局记忆（preferences.json）与各工作区布局/参数（workspaces/<name>/），
    // 便于随代码仓库同步至其他设备完整复原状态
    const std::filesystem::path config_root = ResolveRepositoryConfigDir();
    robot_replay::AppController controller(
        robot_replay::DualBufferConfig{},
        config_root
    );
#ifdef ROBOT_REPLAY_ENABLE_GRPC
    controller.RegisterWorkspace(
        robot_replay::rpc::GrpcEchoWorkspace::WORKSPACE_NAME,
        []() { return std::make_unique<robot_replay::rpc::GrpcEchoWorkspace>(); }
    );
    controller.RegisterWorkspace(
        robot_replay::rpc::TofDynamicObstacleSimWorkspace::WORKSPACE_NAME,
        []() { return std::make_unique<robot_replay::rpc::TofDynamicObstacleSimWorkspace>(); }
    );
#endif

    // 注入纯 C++ 场景提供器给 OpenGL 视口（零 QML 大数据序列化）
    robot_replay::GlViewportItem::SetGlobalSceneProvider([&controller]() {
        robot_replay::ViewportSceneData scene;
        scene.snapshot = controller.Playback().GetCurrentSnapshot();
        scene.renderers = robot_replay::CloneRendererList(controller.GetState().renderers);
        scene.coord_frame = controller.GetState().viewport.coord_frame;
        scene.selection_highlight = controller.GetState().selection.highlight_snapshot;

        // 从当前 Workspace 参数配置窗口的 static_models 分组采集启用的静态 STL 模型
        if (const auto* static_models =
                controller.GetState().workspace_config.FindField("static_models")) {
            float alpha = 0.75f;
            if (const auto* a = static_models->FindField("model_alpha"); a && a->AsString()) {
                try {
                    alpha = std::clamp(std::stof(*a->AsString()), 0.05f, 1.0f);
                } catch (...) {
                    alpha = 0.75f;
                }
            } else if (a && a->AsDouble()) {
                alpha = std::clamp(static_cast<float>(*a->AsDouble()), 0.05f, 1.0f);
            }
            struct BuiltinStlDef {
                const char* key;
                const char* path;
                const char* color;
            };
            static constexpr BuiltinStlDef kBuiltinStls[] = {
                {"world_stairs", "assets/models/world_stairs.stl", "cyan"},
                {"staircase", "assets/models/staircase.stl", "amber"},
                {"walls", "assets/models/walls.stl", "gray"},
                {"plane", "assets/models/plane.stl", "blue"},
            };
            for (const auto& def : kBuiltinStls) {
                if (const auto* v = static_models->FindField(def.key);
                    v && v->AsBool() && *v->AsBool()) {
                    robot_replay::StaticModelRenderSpec spec;
                    spec.model_path = def.path;
                    spec.color_name = def.color;
                    spec.alpha = alpha;
                    scene.workspace_static_models.push_back(std::move(spec));
                }
            }
            if (const auto* custom = static_models->FindField("custom_stl_path");
                custom && custom->AsString() && !custom->AsString()->empty()) {
                robot_replay::StaticModelRenderSpec spec;
                spec.model_path = *custom->AsString();
                spec.color_name = "green";
                spec.alpha = alpha;
                scene.workspace_static_models.push_back(std::move(spec));
            }
        }
        return scene;
    });

    // 按初始图标风格渲染并应用窗口与 Dock 图标
    robot_replay::ApplyApplicationIconStyle(
        QStringLiteral(":/icons/robot-replay.png"),
        controller.GetState().icon_style == robot_replay::IconStyle::Rounded
    );

    robot_replay::AppViewModel view_model(
        controller,
        fonts
    );

    qmlRegisterType<robot_replay::GlViewportItem>(
        "RobotReplay.Render", 1, 0, "GlViewport");
    qmlRegisterType<robot_replay::TrackTimelineItem>(
        "RobotReplay.App", 1, 0, "TrackTimelineView");
    qmlRegisterType<robot_replay::TrackMinimapItem>(
        "RobotReplay.App", 1, 0, "TrackMinimapView");
    qmlRegisterType<robot_replay::TrackRulerItem>(
        "RobotReplay.App", 1, 0, "TrackRulerView");
    qmlRegisterSingletonInstance(
        "RobotReplay.App", 1, 0, "AppViewModel", &view_model);

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine,
        &QQmlEngine::quit,
        &app,
        &QCoreApplication::quit,
        Qt::QueuedConnection
    );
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

    robot_replay::AttachNativeMainWindow(qobject_cast<QWindow*>(engine.rootObjects().first()));

    // 应用退出前停止后台加载线程与模拟会话，并清理原生宿主窗口与菜单栏
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [&controller]() {
        controller.Playback().Stop();
        robot_replay::DetachNativeMainWindow();
        robot_replay::ClearNativeMenuBar();
    });

    return app.exec();
}
