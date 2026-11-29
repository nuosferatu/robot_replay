#include "app/app_view_model.h"

#include <cmath>

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJSEngine>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPointer>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QStyleHints>
#include <QUrl>
#include <QVariantMap>

#include <unordered_set>

#include "app/log_list_model.h"
#include "app/platform_window.h"

namespace robot_replay {

namespace {

constexpr int PLAYBACK_TICK_INTERVAL_MS = 100;

QStringList MergeUnique(QStringList base, const QString& must_include) {
    if (!must_include.isEmpty() && !base.contains(must_include)) {
        base.prepend(must_include);
    }
    return base;
}

// 友好格式化字节数为 B / KB / MB / GB 字符串，供状态栏与 Debug Memory 面板统一展示
QString FormatByteSize(uint64_t bytes) {
    if (bytes < 1024ULL) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    const double kb = static_cast<double>(bytes) / 1024.0;
    if (kb < 1024.0) {
        return QStringLiteral("%1 KB").arg(kb, 0, 'f', 1);
    }
    const double mb = kb / 1024.0;
    if (mb < 1024.0) {
        return QStringLiteral("%1 MB").arg(mb, 0, 'f', 2);
    }
    const double gb = mb / 1024.0;
    return QStringLiteral("%1 GB").arg(gb, 0, 'f', 2);
}

// 递归合并外部 JSON 提示词典，使磁盘自定义覆盖文件可局部覆盖内置 tooltips.json
QVariantMap MergeVariantMaps(QVariantMap base, const QVariantMap& overlay) {
    for (auto it = overlay.constBegin(); it != overlay.constEnd(); ++it) {
        if (it.value().typeId() == QMetaType::QVariantMap &&
            base.value(it.key()).typeId() == QMetaType::QVariantMap) {
            base.insert(it.key(), MergeVariantMaps(base.value(it.key()).toMap(), it.value().toMap()));
        } else {
            base.insert(it.key(), it.value());
        }
    }
    return base;
}

// 从内置资源配置文件 :/ui_config/tooltips.json 加载全量提示，并支持应用配置目录下 tooltips.json 覆盖
QVariantMap LoadTooltipsCatalog() {
    QVariantMap catalog;
    auto load_json_map = [](const QString& path, QVariantMap& out_map) -> bool {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return false;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        if (!doc.isObject()) {
            return false;
        }
        out_map = doc.object().toVariantMap();
        return true;
    };

    load_json_map(QStringLiteral(":/ui_config/tooltips.json"), catalog);

    const QString config_dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (!config_dir.isEmpty()) {
        QVariantMap user_override;
        if (load_json_map(QDir(config_dir).filePath(QStringLiteral("tooltips.json")), user_override)) {
            catalog = MergeVariantMaps(std::move(catalog), user_override);
        }
    }
    return catalog;
}

QVariant JsonValueToQVariant(const JsonValue& val) {
    if (val.IsBool() && val.AsBool().has_value()) {
        return *val.AsBool();
    }
    if (val.IsInt() && val.AsInt().has_value()) {
        return static_cast<qlonglong>(*val.AsInt());
    }
    if (val.IsDouble() && val.AsDouble().has_value()) {
        return *val.AsDouble();
    }
    if (val.IsString() && val.AsString().has_value()) {
        return QString::fromStdString(*val.AsString());
    }
    return QVariant();
}

}  // namespace

AppViewModel::AppViewModel(AppController& controller,
                           QString ui_font_family,
                           QString mono_font_family,
                           QObject* parent)
    : QObject(parent),
      controller_(controller),
      ui_font_family_(std::move(ui_font_family)),
      mono_font_family_(std::move(mono_font_family)),
      tooltips_catalog_(LoadTooltipsCatalog()),
      applied_icon_style_(controller.GetState().icon_style),
      applied_theme_mode_(controller.GetState().theme) {
    // 启动时先同步原生窗口外观，再读取系统当前深浅色
    ApplyPlatformThemeMode(applied_theme_mode_);
    system_is_dark_ = IsPlatformDarkTheme();

    if (qGuiApp != nullptr) {
        if (qGuiApp->styleHints() != nullptr) {
            connect(qGuiApp->styleHints(), &QStyleHints::colorSchemeChanged, this, [this]() {
                RefreshSystemTheme();
            });
        }
        connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow* win) {
            if (win != nullptr && win->isVisible()) {
                last_active_window_ = win;
                emit activeAppWindowChanged();
            }
        });
    }

    QPointer<AppViewModel> weak_self(this);
    platform_theme_observer_ = RegisterPlatformThemeObserver([weak_self]() {
        if (!weak_self) {
            return;
        }
        QMetaObject::invokeMethod(
            weak_self,
            [weak_self]() {
                if (weak_self) {
                    weak_self->RefreshSystemTheme();
                }
            },
            Qt::QueuedConnection
        );
    });

    playback_timer_.setInterval(PLAYBACK_TICK_INTERVAL_MS);
    connect(&playback_timer_, &QTimer::timeout, this, [this]() {
        const qint64 elapsed = wall_clock_.restart();
        controller_.TickPlayback(elapsed > 0 ? elapsed : PLAYBACK_TICK_INTERVAL_MS);
    });

    listener_id_ = controller_.AddStateListener([this](const AppState& state) {
        if (state.icon_style != applied_icon_style_) {
            applied_icon_style_ = state.icon_style;
            ApplyApplicationIconStyle(
                QStringLiteral(":/icons/robot-replay.png"),
                applied_icon_style_ == IconStyle::Rounded
            );
        }

        bool need_window_repaint = false;
        if (state.theme != applied_theme_mode_) {
            applied_theme_mode_ = state.theme;
            ApplyPlatformThemeMode(applied_theme_mode_);
            if (applied_theme_mode_ == ThemeMode::System) {
                system_is_dark_ = IsPlatformDarkTheme();
            }
            need_window_repaint = true;
        }
        if (state.settings_window_open != applied_settings_open_) {
            const bool closing = applied_settings_open_ && !state.settings_window_open;
            applied_settings_open_ = state.settings_window_open;
            if (closing) {
                need_window_repaint = true;
            }
        }
        if (state.config_window_open != applied_config_open_) {
            const bool closing = applied_config_open_ && !state.config_window_open;
            applied_config_open_ = state.config_window_open;
            if (closing) {
                need_window_repaint = true;
            }
        }

        ++scene_revision_;
        SyncLogModels();
        SyncPlaybackTimer();
        emit stateChanged();

        // 切换主题或关闭模态设置窗后，跨 Cocoa 外观事务周期强制重绘所有可见 QQuickWindow，防止黑/白屏滞后
        if (need_window_repaint) {
            ScheduleRepaintAllWindows();
        }
    });

    SyncLogModels();
}

AppViewModel::~AppViewModel() {
    playback_timer_.stop();
    UnregisterPlatformThemeObserver(platform_theme_observer_);
    platform_theme_observer_ = nullptr;
    controller_.RemoveStateListener(listener_id_);
}

void AppViewModel::ScheduleRepaintAllWindows() {
    if (!GetPlatformCapabilities().needs_post_theme_window_repaint) {
        return;
    }
    auto repaint_now = []() {
        if (qGuiApp == nullptr) {
            return;
        }
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win == nullptr || !win->isVisible()) {
                continue;
            }
            if (auto* quick_win = qobject_cast<QQuickWindow*>(win)) {
                quick_win->update();
            }
            win->requestUpdate();
        }
    };

    repaint_now();
    QPointer<AppViewModel> weak_self(this);
    for (const int delay_ms : {0, 50, 150}) {
        QTimer::singleShot(delay_ms, this, [weak_self, repaint_now]() {
            if (weak_self) {
                repaint_now();
            }
        });
    }
}

void AppViewModel::RefreshSystemTheme() {
    const bool next_dark = IsPlatformDarkTheme();
    if (next_dark == system_is_dark_) {
        return;
    }

    system_is_dark_ = next_dark;
    if (controller_.GetState().theme == ThemeMode::System) {
        ApplyPlatformThemeMode(ThemeMode::System);
        ++scene_revision_;
        emit stateChanged();
        ScheduleRepaintAllWindows();
    }
}

void AppViewModel::SyncPlaybackTimer() {
    const auto status = controller_.Playback().GetState().status;
    const bool need_timer = (status != PlaybackStatus::Stopped);

    if (need_timer && !playback_timer_.isActive()) {
        wall_clock_.restart();
        playback_timer_.start();
    } else if (!need_timer && playback_timer_.isActive()) {
        playback_timer_.stop();
    }
}

QString AppViewModel::ThemeModeString() const {
    return QString::fromStdString(ThemeModeToString(controller_.GetState().theme));
}

bool AppViewModel::IsLightTheme() const {
    const ThemeMode mode = controller_.GetState().theme;
    if (mode == ThemeMode::System) {
        return !system_is_dark_;
    }
    return mode == ThemeMode::Light;
}

QString AppViewModel::IconStyleString() const {
    return QString::fromStdString(IconStyleToString(controller_.GetState().icon_style));
}

bool AppViewModel::ShowGrid() const {
    return controller_.GetState().viewport.show_grid;
}

bool AppViewModel::ShowAxes() const {
    return controller_.GetState().viewport.show_axes;
}

QString AppViewModel::CoordFrame() const {
    return QString::fromStdString(CoordFrameToString(controller_.GetState().viewport.coord_frame));
}

bool AppViewModel::LeftPanelVisible() const {
    return controller_.GetState().left_panel_visible;
}

int AppViewModel::LeftPanelWidth() const {
    return controller_.GetState().left_panel_width;
}

int AppViewModel::RightPanelWidth() const {
    return controller_.GetState().right_panel_width;
}

bool AppViewModel::CameraExpanded() const {
    return controller_.GetState().camera_expanded;
}

bool AppViewModel::StatusBarVisible() const {
    return controller_.GetState().status_bar_visible;
}

bool AppViewModel::DebugPanelVisible() const {
    return controller_.GetState().debug_panel_visible;
}

bool AppViewModel::LogPanelVisible() const {
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::LogView && r->enabled) {
            return true;
        }
    }
    return false;
}

bool AppViewModel::SettingsWindowOpen() const {
    return controller_.GetState().settings_window_open;
}

bool AppViewModel::ConfigWindowOpen() const {
    return controller_.GetState().config_window_open;
}

QVariantList AppViewModel::WorkspaceConfigGroups() const {
    QVariantList groups;
    const WorkspaceConfigSchema schema = controller_.ActiveWorkspaceSchema();
    const JsonValue& cfg = controller_.GetState().workspace_config;

    // 严格按当前工作区的 C++ Schema 驱动界面分组、控件类型与条件显隐，数据值从 config.json 读取
    for (const auto& group_spec : schema.groups) {
        const JsonValue* group_obj = cfg.FindField(group_spec.group_name);
        QVariantList items;

        for (const auto& field_spec : group_spec.fields) {
            const JsonValue* cur_val =
                (group_obj != nullptr && group_obj->IsObject())
                    ? group_obj->FindField(field_spec.key)
                    : nullptr;
            const JsonValue& effective_val =
                (cur_val != nullptr && !cur_val->IsNull()) ? *cur_val : field_spec.default_value;

            bool is_visible = true;
            if (!field_spec.visible_when_key.empty()) {
                std::string dep_val;
                if (group_obj != nullptr && group_obj->IsObject()) {
                    if (const auto* dep = group_obj->FindField(field_spec.visible_when_key);
                        dep != nullptr && dep->AsString().has_value()) {
                        dep_val = *dep->AsString();
                    }
                }
                if (dep_val.empty()) {
                    if (const auto* dep_spec = schema.FindField(
                            group_spec.group_name, field_spec.visible_when_key);
                        dep_spec != nullptr && dep_spec->default_value.AsString().has_value()) {
                        dep_val = *dep_spec->default_value.AsString();
                    }
                }
                is_visible = (dep_val == field_spec.visible_when_value);
            }

            QStringList options_list;
            for (const auto& opt : field_spec.options) {
                options_list.append(QString::fromStdString(opt));
            }

            QVariantMap entry;
            entry.insert(QStringLiteral("key"), QString::fromStdString(field_spec.key));
            entry.insert(QStringLiteral("label"), QString::fromStdString(field_spec.DisplayLabel()));
            entry.insert(QStringLiteral("tooltip"), QString::fromStdString(field_spec.tooltip));
            entry.insert(
                QStringLiteral("widget"),
                QString::fromStdString(ConfigFieldWidgetToString(field_spec.widget))
            );
            // 保留兼容旧测试与简化判断的 type 字段
            entry.insert(
                QStringLiteral("type"),
                field_spec.widget == ConfigFieldWidget::Checkbox
                    ? QStringLiteral("bool")
                    : QString::fromStdString(ConfigFieldWidgetToString(field_spec.widget))
            );
            entry.insert(QStringLiteral("value"), JsonValueToQVariant(effective_val));
            entry.insert(QStringLiteral("options"), options_list);
            entry.insert(QStringLiteral("visible"), is_visible);
            items.append(entry);
        }

        if (!items.isEmpty()) {
            QVariantMap group_map;
            group_map.insert(QStringLiteral("groupName"), QString::fromStdString(group_spec.group_name));
            group_map.insert(QStringLiteral("title"), QString::fromStdString(group_spec.DisplayTitle()));
            group_map.insert(QStringLiteral("items"), items);
            groups.append(group_map);
        }
    }

    return groups;
}

QString AppViewModel::ActiveWorkspace() const {
    return QString::fromStdString(controller_.GetState().active_workspace);
}

bool AppViewModel::WorkspaceModified() const {
    return controller_.GetState().workspace_modified;
}

bool AppViewModel::ConfirmUnsavedWorkspace() const {
    return controller_.GetState().confirm_unsaved_workspace;
}

QStringList AppViewModel::AvailableWorkspaces() const {
    QStringList list;
    for (const auto& ws : controller_.GetState().available_workspaces) {
        list.append(QString::fromStdString(ws));
    }
    return list;
}

QStringList AppViewModel::RecentLogDirectories() const {
    QStringList list;
    for (const auto& dir : controller_.GetState().recent_log_directories) {
        list.append(QString::fromStdString(dir));
    }
    return list;
}

QString AppViewModel::StatusMessage() const {
    return QString::fromStdString(controller_.GetState().status_message);
}

QString AppViewModel::StatusLevel() const {
    return QString::fromStdString(controller_.GetState().status_level);
}

QString AppViewModel::StatusRightInfo() const {
    const auto& pb = controller_.Playback().GetState();
    const QString mem_text = QStringLiteral("Mem: %1").arg(FormatByteSize(pb.approx_memory_bytes));
    if (!pb.has_data) {
        return mem_text;
    }

    const QString load_tag = pb.loading_finished ? QStringLiteral("Loaded") : QStringLiteral("Loading");
    const qint64 span_ms = pb.loaded_end_ts_ms - pb.start_ts_ms;
    return QStringLiteral("%1 (%2 ms)  |  %3").arg(load_tag).arg(span_ms).arg(mem_text);
}

QString AppViewModel::CurrentTimestampHudText() const {
    const auto& pb = controller_.Playback().GetState();
    if (!pb.has_data) {
        return QString();
    }
    return QStringLiteral("%1 ms").arg(pb.current_ts_ms);
}

double AppViewModel::CameraYawDeg() const {
    return controller_.GetState().camera.yaw_deg;
}

double AppViewModel::CameraPitchDeg() const {
    return controller_.GetState().camera.pitch_deg;
}

double AppViewModel::CameraDistance() const {
    return controller_.GetState().camera.distance;
}

double AppViewModel::CameraTargetX() const {
    return controller_.GetState().camera.target_x;
}

double AppViewModel::CameraTargetY() const {
    return controller_.GetState().camera.target_y;
}

double AppViewModel::CameraTargetZ() const {
    return controller_.GetState().camera.target_z;
}

QString AppViewModel::CameraViewMode() const {
    return QString::fromStdString(CameraViewModeToString(controller_.GetState().camera.view_mode));
}

bool AppViewModel::IsCameraModified() const {
    return controller_.GetState().IsCameraModified();
}

QString AppViewModel::LogDirectory() const {
    return QString::fromStdString(controller_.Playback().GetState().log_directory);
}

QString AppViewModel::PlaybackStatusString() const {
    return QString::fromStdString(
        PlaybackStatusToString(controller_.Playback().GetState().status));
}

bool AppViewModel::IsPlaying() const {
    return controller_.Playback().GetState().status == PlaybackStatus::Playing;
}

bool AppViewModel::HasPlaybackData() const {
    return controller_.Playback().GetState().has_data;
}

bool AppViewModel::LoadingData() const {
    return controller_.Playback().GetState().loading;
}

bool AppViewModel::LoadingFinished() const {
    return controller_.Playback().GetState().loading_finished;
}

double AppViewModel::StartTsMs() const {
    return static_cast<double>(controller_.Playback().GetState().start_ts_ms);
}

double AppViewModel::CurrentTsMs() const {
    return static_cast<double>(controller_.Playback().GetState().current_ts_ms);
}

double AppViewModel::MaxPlayedTsMs() const {
    return static_cast<double>(controller_.Playback().GetState().max_played_ts_ms);
}

double AppViewModel::LoadedEndTsMs() const {
    return static_cast<double>(controller_.Playback().GetState().loaded_end_ts_ms);
}

QString AppViewModel::TargetSpeed() const {
    return QString::fromStdString(controller_.Playback().GetState().target_speed);
}

QString AppViewModel::LastNormalSpeed() const {
    return QString::fromStdString(controller_.Playback().GetState().last_normal_speed);
}

QString AppViewModel::ActualSpeedText() const {
    return QString::fromStdString(controller_.Playback().GetState().actual_speed_text);
}

QString AppViewModel::ActualSimSpeedText() const {
    return QString::fromStdString(controller_.Playback().GetState().actual_sim_speed_text);
}

QString AppViewModel::StepFilter() const {
    return QString::fromStdString(controller_.Playback().GetState().step_filter);
}

QStringList AppViewModel::StepOptions() const {
    QStringList list;
    for (const auto& opt : controller_.Playback().ListStepOptions()) {
        list.append(QString::fromStdString(opt));
    }
    return list;
}

QVariantList AppViewModel::RenderersModel() const {
    QVariantList list;
    const auto& store = controller_.Playback().Store();

    const auto& renderers = controller_.GetState().renderers;
    for (size_t idx = 0; idx < renderers.size(); ++idx) {
        const auto& r = renderers[idx];
        if (!r) {
            continue;
        }

        // 公共基类字段 + 为 QML 卡片模板准备安全默认值，随后按具体派生配置类填充专属属性
        QVariantMap item;
        item.insert(QStringLiteral("id"), QString::fromStdString(r->id));
        item.insert(QStringLiteral("kind"), QString::fromStdString(RendererKindToString(r->Kind())));
        item.insert(
            QStringLiteral("typeName"),
            QString::fromStdString(DefaultDisplayNameForRenderer(r->Kind()))
        );
        item.insert(QStringLiteral("name"), QString::fromStdString(r->name));
        item.insert(QStringLiteral("enabled"), r->enabled);
        item.insert(QStringLiteral("expanded"), r->expanded);
        item.insert(QStringLiteral("canMoveUp"), idx > 0);
        item.insert(QStringLiteral("canMoveDown"), idx + 1 < renderers.size());

        item.insert(QStringLiteral("topic"), QStringLiteral("None"));
        item.insert(QStringLiteral("syncPoseType"), QStringLiteral("None"));
        item.insert(QStringLiteral("syncPoseTopic"), QStringLiteral("None"));
        item.insert(QStringLiteral("colorMode"), QStringLiteral("solid"));
        item.insert(QStringLiteral("colorName"), QStringLiteral("cyan"));
        item.insert(QStringLiteral("colorChannel"), QStringLiteral("intensity"));
        item.insert(QStringLiteral("colormap"), QStringLiteral("jet"));
        item.insert(QStringLiteral("minValue"), 0.0);
        item.insert(QStringLiteral("maxValue"), 1.0);
        item.insert(QStringLiteral("pointSize"), 1.0);
        item.insert(QStringLiteral("gridResolution"), 1.0);
        item.insert(QStringLiteral("gridSubdivisions"), 5);
        item.insert(QStringLiteral("gridMajorCells"), 8);
        item.insert(QStringLiteral("shapeStyle"), QStringLiteral("flat"));
        item.insert(QStringLiteral("axesStyle"), QStringLiteral("rgb"));
        item.insert(QStringLiteral("axisXColor"), QStringLiteral("red"));
        item.insert(QStringLiteral("axisYColor"), QStringLiteral("green"));
        item.insert(QStringLiteral("axisZColor"), QStringLiteral("blue"));
        item.insert(QStringLiteral("poseStyle"), QStringLiteral("arrow"));
        item.insert(QStringLiteral("length"), 1.2);
        item.insert(QStringLiteral("lineRadius"), 0.03);
        item.insert(QStringLiteral("headRatio"), 0.2);
        item.insert(QStringLiteral("headRadius"), 0.08);
        item.insert(QStringLiteral("originRadius"), 0.12);
        item.insert(QStringLiteral("tagFilter"), QStringLiteral("All"));
        item.insert(QStringLiteral("availableTags"), QStringList{QStringLiteral("All"), QStringLiteral("Tagged")});
        item.insert(QStringLiteral("rainbowColors"), true);
        item.insert(QStringLiteral("showTag"), true);
        item.insert(QStringLiteral("follow"), true);

        QStringList avail_topics;
        QStringList supported_pose_types;
        QStringList sync_topics;

        if (const auto* grid = dynamic_cast<const GridRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("colorName"), QString::fromStdString(grid->color_name));
            item.insert(QStringLiteral("gridResolution"), grid->grid_resolution);
            item.insert(QStringLiteral("gridSubdivisions"), grid->grid_subdivisions);
            item.insert(QStringLiteral("gridMajorCells"), grid->grid_major_cells);
        } else if (const auto* axes = dynamic_cast<const AxesRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("shapeStyle"), QString::fromStdString(axes->shape_style));
            item.insert(QStringLiteral("axesStyle"), QString::fromStdString(axes->axes_style));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(axes->color_name));
            item.insert(QStringLiteral("axisXColor"), QString::fromStdString(axes->axis_x_color));
            item.insert(QStringLiteral("axisYColor"), QString::fromStdString(axes->axis_y_color));
            item.insert(QStringLiteral("axisZColor"), QString::fromStdString(axes->axis_z_color));
            item.insert(QStringLiteral("length"), static_cast<double>(axes->axis_length));
            item.insert(QStringLiteral("pointSize"), static_cast<double>(axes->axis_length));
            item.insert(QStringLiteral("lineRadius"), static_cast<double>(axes->line_radius));
            item.insert(QStringLiteral("headRatio"), static_cast<double>(axes->head_ratio));
            item.insert(QStringLiteral("headRadius"), static_cast<double>(axes->head_radius));
        } else if (const auto* pc = dynamic_cast<const PointCloudRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                pc->topic.empty() ? QStringLiteral("None") : QString::fromStdString(pc->topic)
            );
            item.insert(
                QStringLiteral("syncPoseType"),
                pc->sync_pose_type.empty() ? QStringLiteral("None")
                                           : QString::fromStdString(pc->sync_pose_type)
            );
            item.insert(
                QStringLiteral("syncPoseTopic"),
                pc->sync_pose_topic.empty() ? QStringLiteral("None")
                                            : QString::fromStdString(pc->sync_pose_topic)
            );
            item.insert(QStringLiteral("colorMode"), QString::fromStdString(pc->color_mode));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(pc->color_name));
            item.insert(QStringLiteral("colorChannel"), QString::fromStdString(pc->color_channel));
            item.insert(QStringLiteral("colormap"), QString::fromStdString(pc->colormap));
            item.insert(QStringLiteral("minValue"), static_cast<double>(pc->min_value));
            item.insert(QStringLiteral("maxValue"), static_cast<double>(pc->max_value));
            item.insert(QStringLiteral("pointSize"), static_cast<double>(pc->point_size));

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::PointCloud3D)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!pc->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(pc->topic));
            }

            supported_pose_types.append(QStringLiteral("None"));
            for (DataType dt : ListSupportedSyncPoseTypes(DataType::PointCloud3D)) {
                supported_pose_types.append(QString::fromStdString(DataTypeToString(dt)));
            }

            sync_topics.append(QStringLiteral("None"));
            DataType selected_pose_type = DataType::Unknown;
            if (!pc->sync_pose_type.empty() &&
                TryParseDataType(pc->sync_pose_type, selected_pose_type)) {
                for (const auto& t : store.ListTopicsByType(selected_pose_type)) {
                    sync_topics.append(QString::fromStdString(t));
                }
            }
            if (!pc->sync_pose_topic.empty()) {
                sync_topics = MergeUnique(sync_topics, QString::fromStdString(pc->sync_pose_topic));
            }
        } else if (const auto* pose2d = dynamic_cast<const Pose2DRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                pose2d->topic.empty() ? QStringLiteral("None") : QString::fromStdString(pose2d->topic)
            );
            item.insert(QStringLiteral("poseStyle"), QString::fromStdString(pose2d->pose_style));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(pose2d->color_name));
            item.insert(QStringLiteral("length"), static_cast<double>(pose2d->length));
            item.insert(QStringLiteral("pointSize"), static_cast<double>(pose2d->length));
            item.insert(QStringLiteral("lineRadius"), static_cast<double>(pose2d->line_radius));
            item.insert(QStringLiteral("headRatio"), static_cast<double>(pose2d->head_ratio));
            item.insert(QStringLiteral("headRadius"), static_cast<double>(pose2d->head_radius));
            item.insert(QStringLiteral("originRadius"), static_cast<double>(pose2d->origin_radius));

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::Pose2D)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!pose2d->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(pose2d->topic));
            }
        } else if (const auto* pose3d = dynamic_cast<const Pose3DRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                pose3d->topic.empty() ? QStringLiteral("None") : QString::fromStdString(pose3d->topic)
            );
            item.insert(QStringLiteral("poseStyle"), QString::fromStdString(pose3d->pose_style));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(pose3d->color_name));
            item.insert(QStringLiteral("length"), static_cast<double>(pose3d->length));
            item.insert(QStringLiteral("pointSize"), static_cast<double>(pose3d->length));
            item.insert(QStringLiteral("lineRadius"), static_cast<double>(pose3d->line_radius));
            item.insert(QStringLiteral("headRatio"), static_cast<double>(pose3d->head_ratio));
            item.insert(QStringLiteral("headRadius"), static_cast<double>(pose3d->head_radius));
            item.insert(QStringLiteral("originRadius"), static_cast<double>(pose3d->origin_radius));

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::Pose3D)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!pose3d->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(pose3d->topic));
            }
        } else if (const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                log_cfg->topic.empty() ? QStringLiteral("None")
                                       : QString::fromStdString(log_cfg->topic)
            );
            const QString cur_tag_filter =
                log_cfg->tag_filter.empty() ? QStringLiteral("All")
                                            : QString::fromStdString(log_cfg->tag_filter);
            item.insert(QStringLiteral("tagFilter"), cur_tag_filter);
            item.insert(QStringLiteral("rainbowColors"), log_cfg->rainbow_colors);
            item.insert(QStringLiteral("showTag"), log_cfg->show_tag);
            item.insert(QStringLiteral("follow"), log_cfg->follow);

            // 仅枚举截至回放最远访问水位（max_viewed_ts_ms）已经见过的原始 tag，前两项固定为 All 与 Tagged
            QStringList avail_tags;
            avail_tags.append(QStringLiteral("All"));
            avail_tags.append(QStringLiteral("Tagged"));
            const auto& pb_state = controller_.Playback().GetState();
            if (pb_state.has_data && !log_cfg->topic.empty() &&
                (pb_state.max_viewed_ts_ms > 0 || pb_state.current_ts_ms > 0)) {
                const int64_t upper_ts = std::max(pb_state.current_ts_ms, pb_state.max_viewed_ts_ms);
                for (const auto& t : store.ListLogTagsUpTo(log_cfg->topic, upper_ts)) {
                    avail_tags.append(QString::fromStdString(t));
                }
            }
            if (cur_tag_filter != QStringLiteral("All") &&
                cur_tag_filter != QStringLiteral("Tagged") &&
                !avail_tags.contains(cur_tag_filter)) {
                avail_tags.append(cur_tag_filter);
            }
            item.insert(QStringLiteral("availableTags"), avail_tags);

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::TextLog)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!log_cfg->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(log_cfg->topic));
            }
        }

        item.insert(QStringLiteral("availableTopics"), avail_topics);
        item.insert(QStringLiteral("supportedSyncPoseTypes"), supported_pose_types);
        item.insert(QStringLiteral("availableSyncPoseTopics"), sync_topics);

        list.append(item);
    }

    return list;
}

QStringList AppViewModel::BuildAvailableTagsForConfig(const LogViewRendererConfig& log_cfg) const {
    QStringList avail_tags{QStringLiteral("All"), QStringLiteral("Tagged")};
    const auto& pb_state = controller_.Playback().GetState();
    if (pb_state.has_data && !log_cfg.topic.empty() &&
        (pb_state.max_viewed_ts_ms > 0 || pb_state.current_ts_ms > 0)) {
        const int64_t upper_ts = std::max(pb_state.current_ts_ms, pb_state.max_viewed_ts_ms);
        for (const auto& t : controller_.Playback().Store().ListLogTagsUpTo(log_cfg.topic, upper_ts)) {
            avail_tags.append(QString::fromStdString(t));
        }
    }
    const QString cur_tag =
        log_cfg.tag_filter.empty() ? QStringLiteral("All")
                                   : QString::fromStdString(log_cfg.tag_filter);
    if (cur_tag != QStringLiteral("All") && cur_tag != QStringLiteral("Tagged") &&
        !avail_tags.contains(cur_tag)) {
        avail_tags.append(cur_tag);
    }
    return avail_tags;
}

QVariantList AppViewModel::BuildVisibleLogsForConfig(const LogViewRendererConfig& log_cfg) const {
    QVariantList list;
    const auto& pb = controller_.Playback().GetState();
    if (!pb.has_data || !log_cfg.enabled || log_cfg.topic.empty()) {
        return list;
    }

    if (pb.max_viewed_ts_ms <= 0 && pb.current_ts_ms <= 0) {
        return list;
    }
    const std::string tag_filter = log_cfg.tag_filter.empty() ? "All" : log_cfg.tag_filter;
    const int64_t upper_ts = std::max(pb.current_ts_ms, pb.max_viewed_ts_ms);
    auto logs = controller_.Playback().Store().QueryLogsUpTo(
        log_cfg.topic, upper_ts, 0, tag_filter);

    bool has_matched_slice = false;
    int64_t matched_slice_ts = 0;
    const WorldSnapshot& snap = controller_.Playback().GetCurrentSnapshot();
    if (snap.valid) {
        const TopicSlice* slice = snap.FindTopic(DataType::TextLog, log_cfg.topic);
        if (slice != nullptr && !slice->expired_by_decay && !slice->records_at_ts.empty()) {
            has_matched_slice = true;
            matched_slice_ts = slice->matched_ts_ms;
        }
    }

    for (const auto& rec : logs) {
        const auto* payload = dynamic_cast<const TextLogPayload*>(rec.payload.get());
        if (payload == nullptr) {
            continue;
        }

        const bool is_current = has_matched_slice && (rec.data_ts_ms == matched_slice_ts);

        QVariantMap row;
        row.insert(QStringLiteral("tsMs"), static_cast<double>(rec.data_ts_ms));
        row.insert(QStringLiteral("relMs"), static_cast<double>(rec.data_ts_ms - pb.start_ts_ms));
        row.insert(QStringLiteral("tag"), QString::fromStdString(payload->tag));
        row.insert(QStringLiteral("content"), QString::fromStdString(payload->content));
        row.insert(QStringLiteral("isCurrent"), is_current);
        QVariantMap extra_fields;
        for (const auto& [k, v] : payload->fields) {
            extra_fields.insert(QString::fromStdString(k), QString::fromStdString(v));
        }
        row.insert(QStringLiteral("fields"), extra_fields);
        list.append(row);
    }

    return list;
}

QVariantList AppViewModel::LogViewsModel() const {
    QVariantList list;
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg == nullptr) {
            continue;
        }
        const QString name = QString::fromStdString(log_cfg->name);
        const QString cur_tag =
            log_cfg->tag_filter.empty() ? QStringLiteral("All")
                                        : QString::fromStdString(log_cfg->tag_filter);
        QVariantMap entry;
        entry.insert(QStringLiteral("rendererId"), QString::fromStdString(log_cfg->id));
        entry.insert(QStringLiteral("name"), name);
        entry.insert(QStringLiteral("windowTitle"), QStringLiteral("Logs Panel - ") + name);
        entry.insert(QStringLiteral("panelTitle"), QStringLiteral("Logs Panel - ") + name);
        entry.insert(QStringLiteral("enabled"), log_cfg->enabled);
        entry.insert(
            QStringLiteral("topic"),
            log_cfg->topic.empty() ? QStringLiteral("None") : QString::fromStdString(log_cfg->topic)
        );
        entry.insert(QStringLiteral("tagFilter"), cur_tag);
        entry.insert(QStringLiteral("availableTags"), BuildAvailableTagsForConfig(*log_cfg));
        entry.insert(QStringLiteral("rainbowColors"), log_cfg->rainbow_colors);
        entry.insert(QStringLiteral("showTag"), log_cfg->show_tag);
        entry.insert(QStringLiteral("follow"), log_cfg->follow);
        list.append(entry);
    }
    return list;
}

QVariantList AppViewModel::visibleLogsFor(const QString& renderer_id) const {
    const std::string target_id = renderer_id.toStdString();
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr && log_cfg->id == target_id) {
            return BuildVisibleLogsForConfig(*log_cfg);
        }
    }
    return {};
}

LogListModel* AppViewModel::EnsureLogModel(const std::string& renderer_id) {
    const auto it = log_models_.find(renderer_id);
    if (it != log_models_.end()) {
        return it->second;
    }
    auto* model = new LogListModel(controller_.Playback().Store(), this);
    QJSEngine::setObjectOwnership(model, QJSEngine::CppOwnership);
    log_models_.emplace(renderer_id, model);
    return model;
}

void AppViewModel::SyncLogModels() {
    std::unordered_set<std::string> active_ids;
    const auto& pb = controller_.Playback().GetState();
    const WorldSnapshot& snap = controller_.Playback().GetCurrentSnapshot();

    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg == nullptr) {
            continue;
        }
        active_ids.insert(log_cfg->id);
        LogListModel* model = EnsureLogModel(log_cfg->id);
        model->Sync(pb, snap, *log_cfg);
    }

    for (auto it = log_models_.begin(); it != log_models_.end();) {
        if (active_ids.find(it->first) == active_ids.end()) {
            if (it->second != nullptr) {
                it->second->ResetEmpty();
                it->second->deleteLater();
            }
            it = log_models_.erase(it);
        } else {
            ++it;
        }
    }
}

QObject* AppViewModel::logModelFor(const QString& renderer_id) {
    const std::string target_id = renderer_id.toStdString();
    if (target_id.empty()) {
        return nullptr;
    }
    const auto existing = log_models_.find(target_id);
    if (existing != log_models_.end()) {
        return existing->second;
    }
    LogListModel* model = EnsureLogModel(target_id);
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr && log_cfg->id == target_id) {
            model->Sync(
                controller_.Playback().GetState(),
                controller_.Playback().GetCurrentSnapshot(),
                *log_cfg
            );
            break;
        }
    }
    return model;
}

QVariantList AppViewModel::VisibleLogsModel() const {
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr && log_cfg->enabled && !log_cfg->topic.empty()) {
            return BuildVisibleLogsForConfig(*log_cfg);
        }
    }
    return {};
}

QString AppViewModel::ActiveLogViewId() const {
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr && log_cfg->enabled) {
            return QString::fromStdString(log_cfg->id);
        }
    }
    return QString();
}

QStringList AppViewModel::LogViewAvailableTags() const {
    QStringList avail_tags{QStringLiteral("All"), QStringLiteral("Tagged")};
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg == nullptr || !log_cfg->enabled) {
            continue;
        }
        const auto& pb_state = controller_.Playback().GetState();
        if (pb_state.has_data && !log_cfg->topic.empty() &&
            (pb_state.max_viewed_ts_ms > 0 || pb_state.current_ts_ms > 0)) {
            const int64_t upper_ts = std::max(pb_state.current_ts_ms, pb_state.max_viewed_ts_ms);
            for (const auto& t : controller_.Playback().Store().ListLogTagsUpTo(log_cfg->topic, upper_ts)) {
                avail_tags.append(QString::fromStdString(t));
            }
        }
        const QString cur_tag =
            log_cfg->tag_filter.empty() ? QStringLiteral("All")
                                        : QString::fromStdString(log_cfg->tag_filter);
        if (cur_tag != QStringLiteral("All") && cur_tag != QStringLiteral("Tagged") &&
            !avail_tags.contains(cur_tag)) {
            avail_tags.append(cur_tag);
        }
        break;
    }
    return avail_tags;
}

QString AppViewModel::LogViewTagFilter() const {
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr && log_cfg->enabled) {
            return log_cfg->tag_filter.empty() ? QStringLiteral("All")
                                               : QString::fromStdString(log_cfg->tag_filter);
        }
    }
    return QStringLiteral("All");
}

bool AppViewModel::LogViewRainbowColors() const {
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr && log_cfg->enabled) {
            return log_cfg->rainbow_colors;
        }
    }
    return true;
}

bool AppViewModel::LogViewShowTag() const {
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr && log_cfg->enabled) {
            return log_cfg->show_tag;
        }
    }
    return true;
}

bool AppViewModel::LogViewFollow() const {
    for (const auto& r : controller_.GetState().renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr && log_cfg->enabled) {
            return log_cfg->follow;
        }
    }
    return true;
}

QString AppViewModel::ProbeStateJson() const {
    return queryProbeJson(QStringLiteral("app.state"));
}

QString AppViewModel::SnapshotProbeJson() const {
    return queryProbeJson(QStringLiteral("timeline.snapshot"));
}

QString AppViewModel::BufferStatsJson() const {
    return queryProbeJson(QStringLiteral("storage.buffer_stats"));
}

QVariantMap AppViewModel::MemoryStatsModel() const {
    const CombinedMemoryStats stats = controller_.Playback().GetMemoryStats();
    const auto& pb = controller_.Playback().GetState();

    auto build_track_list = [](const std::vector<TrackMemoryStat>& tracks) {
        QVariantList list;
        for (const auto& t : tracks) {
            QVariantMap row;
            row.insert(QStringLiteral("dataType"), QString::fromStdString(DataTypeToString(t.data_type)));
            row.insert(QStringLiteral("topic"), QString::fromStdString(t.topic));
            row.insert(QStringLiteral("recordCount"), static_cast<qlonglong>(t.record_count));
            row.insert(QStringLiteral("bytesText"), FormatByteSize(t.payload_bytes));
            list.append(row);
        }
        return list;
    };

    QVariantMap root;
    root.insert(QStringLiteral("feedMode"), QString::fromStdString(pb.feed_mode));
    root.insert(QStringLiteral("simSpeed"), QString::fromStdString(pb.sim_speed));
    root.insert(QStringLiteral("totalEstimatedText"), FormatByteSize(stats.total_estimated_bytes));
    root.insert(QStringLiteral("dedupPayloadText"), FormatByteSize(stats.deduplicated_payload_bytes));
    root.insert(QStringLiteral("overheadText"), FormatByteSize(stats.total_record_overhead_bytes));
    root.insert(QStringLiteral("uniquePayloads"), static_cast<qlonglong>(stats.unique_payload_count));
    root.insert(QStringLiteral("totalRefs"), static_cast<qlonglong>(stats.total_payload_refs));
    root.insert(
        QStringLiteral("sharedRefs"),
        static_cast<qlonglong>(std::max<int64_t>(0, stats.total_payload_refs - stats.unique_payload_count))
    );

    root.insert(QStringLiteral("stagingTotalRecords"), static_cast<qlonglong>(stats.staging_queue.total_records));
    root.insert(QStringLiteral("stagingBytesText"), FormatByteSize(stats.staging_queue.payload_bytes));
    root.insert(QStringLiteral("stagingTracks"), build_track_list(stats.staging_queue.tracks));

    root.insert(QStringLiteral("snapshotTotalRecords"), static_cast<qlonglong>(stats.snapshot_store.total_records));
    root.insert(QStringLiteral("snapshotBytesText"), FormatByteSize(stats.snapshot_store.payload_bytes));
    root.insert(QStringLiteral("snapshotTracks"), build_track_list(stats.snapshot_store.tracks));
    return root;
}

QString AppViewModel::MemoryStatsJson() const {
    return queryProbeJson(QStringLiteral("storage.memory_stats"));
}

QString AppViewModel::TraceEventsJson() const {
    JsonValue query = JsonValue::MakeObject();
    query.SetField("limit", 40);
    const ProbeResult result = controller_.QueryProbe("system.trace_events", query);
    return QString::fromStdString(result.ToJson().ToJsonString(true, 2));
}

QString AppViewModel::CapabilitiesJson() const {
    JsonValue root = JsonValue::MakeObject();
    root.SetField("commands", controller_.Commands().DescribeAllAsJson());
    root.SetField("probes", controller_.Probes().DescribeAllAsJson());
    return QString::fromStdString(root.ToJsonString(true, 2));
}

void AppViewModel::setTheme(const QString& theme) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("theme", theme.toStdString());
    controller_.ExecuteCommand("ui.set_theme", args);
}

void AppViewModel::setIconStyle(const QString& style) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("style", style.toStdString());
    controller_.ExecuteCommand("ui.set_icon_style", args);
}

void AppViewModel::setGridVisible(bool visible) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("visible", visible);
    controller_.ExecuteCommand("viewport.set_grid_visible", args);
}

void AppViewModel::setAxesVisible(bool visible) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("visible", visible);
    controller_.ExecuteCommand("viewport.set_axes_visible", args);
}

void AppViewModel::setCoordFrame(const QString& frame) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("frame", frame.toStdString());
    controller_.ExecuteCommand("viewport.set_coord_frame", args);
}

void AppViewModel::setLeftPanelVisible(bool visible) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("visible", visible);
    controller_.ExecuteCommand("ui.set_left_panel_visible", args);
}

void AppViewModel::setStatusBarVisible(bool visible) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("visible", visible);
    controller_.ExecuteCommand("ui.set_status_bar_visible", args);
}

void AppViewModel::setDebugPanelVisible(bool visible) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("visible", visible);
    controller_.ExecuteCommand("ui.set_debug_panel_visible", args);
}

void AppViewModel::setSettingsWindowOpen(bool open) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("open", open);
    controller_.ExecuteCommand("ui.set_settings_window_open", args);
}

void AppViewModel::setConfigWindowOpen(bool open) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("open", open);
    controller_.ExecuteCommand("ui.set_config_window_open", args);
}

void AppViewModel::setWorkspaceConfigBool(const QString& group,
                                          const QString& key,
                                          bool value) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("group", group.toStdString());
    args.SetField("key", key.toStdString());
    args.SetField("value", value);
    controller_.ExecuteCommand("workspace.set_config_bool", args);
}

void AppViewModel::setWorkspaceConfigValue(const QString& group,
                                           const QString& key,
                                           const QVariant& value) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("group", group.toStdString());
    args.SetField("key", key.toStdString());
    if (value.typeId() == QMetaType::Bool) {
        args.SetField("value", value.toBool());
    } else if (value.typeId() == QMetaType::Int || value.typeId() == QMetaType::LongLong) {
        args.SetField("value", static_cast<int64_t>(value.toLongLong()));
    } else if (value.typeId() == QMetaType::Double) {
        args.SetField("value", value.toDouble());
    } else {
        args.SetField("value", value.toString().toStdString());
    }
    controller_.ExecuteCommand("workspace.set_config_value", args);
}

void AppViewModel::resetCamera() {
    controller_.ExecuteCommand("viewport.reset_camera");
}

void AppViewModel::clearTrace() {
    controller_.ExecuteCommand("system.clear_trace");
}

void AppViewModel::setCameraViewMode(const QString& mode) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("view_mode", mode.toStdString());
    controller_.ExecuteCommand("viewport.set_view_mode", args);
}

void AppViewModel::setCamera(double yaw_deg,
                             double pitch_deg,
                             double distance,
                             double target_x,
                             double target_y,
                             double target_z) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("yaw_deg", yaw_deg);
    args.SetField("pitch_deg", pitch_deg);
    args.SetField("distance", distance);
    args.SetField("target_x", target_x);
    args.SetField("target_y", target_y);
    args.SetField("target_z", target_z);
    controller_.ExecuteCommand("viewport.set_camera", args);
}

QString AppViewModel::queryProbeJson(const QString& probe_name) const {
    const ProbeResult result = controller_.QueryProbe(probe_name.toStdString());
    return QString::fromStdString(result.ToJson().ToJsonString(true, 2));
}

QWindow* AppViewModel::ActiveAppWindow() const {
    if (qGuiApp != nullptr && qGuiApp->focusWindow() != nullptr &&
        qGuiApp->focusWindow()->isVisible()) {
        return qGuiApp->focusWindow();
    }
    if (last_active_window_ != nullptr && last_active_window_->isVisible()) {
        return last_active_window_;
    }
    return nullptr;
}

QWindow* AppViewModel::ResolveTargetWindow(QWindow* fallback_window) const {
    if (QWindow* active = ActiveAppWindow()) {
        return active;
    }
    return fallback_window;
}

void AppViewModel::configureWindow(QWindow* window, bool only_close_button) const {
    ConfigureNativeWindow(window, only_close_button);
}

void AppViewModel::OnTitlebarMenuWindowDestroyed(QObject* obj) {
    UnregisterWindowTitlebarMenu(static_cast<QWindow*>(obj));
}

void AppViewModel::registerMainWindowTitlebarMenu(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    QPointer<AppViewModel> self_guard(this);
    QObject::connect(
        window,
        &QObject::destroyed,
        this,
        &AppViewModel::OnTitlebarMenuWindowDestroyed,
        Qt::UniqueConnection);

    WindowTitlebarMenuConfig cfg;
    cfg.has_dock = false;
    cfg.status_bar_label = QStringLiteral("Main Status Bar");
    cfg.is_status_bar_checked = [self_guard]() {
        return !self_guard.isNull() && self_guard->StatusBarVisible();
    };
    cfg.on_toggle_status_bar = [self_guard]() {
        if (!self_guard.isNull()) {
            self_guard->setStatusBarVisible(!self_guard->StatusBarVisible());
        }
    };
    RegisterWindowTitlebarMenu(window, std::move(cfg));
}

void AppViewModel::registerFloatingWindowTitlebarMenu(QWindow* window, QObject* panel_target) {
    if (window == nullptr || panel_target == nullptr) {
        return;
    }
    QPointer<QObject> target_guard(panel_target);
    QObject::connect(
        window,
        &QObject::destroyed,
        this,
        &AppViewModel::OnTitlebarMenuWindowDestroyed,
        Qt::UniqueConnection);

    WindowTitlebarMenuConfig cfg;
    cfg.has_dock = true;
    cfg.status_bar_label = QStringLiteral("Status Bar");
    cfg.is_status_bar_checked = [target_guard]() {
        return !target_guard.isNull() && target_guard->property("statusBarVisible").toBool();
    };
    cfg.on_toggle_status_bar = [target_guard]() {
        if (!target_guard.isNull()) {
            const bool cur = target_guard->property("statusBarVisible").toBool();
            target_guard->setProperty("statusBarVisible", !cur);
        }
    };
    cfg.on_dock_window = [target_guard]() {
        if (!target_guard.isNull()) {
            QMetaObject::invokeMethod(target_guard.data(), "dockToSidebar", Qt::QueuedConnection);
        }
    };
    cfg.on_close_window = [target_guard]() {
        if (!target_guard.isNull()) {
            QMetaObject::invokeMethod(target_guard.data(), "hidePanel", Qt::QueuedConnection);
        }
    };
    RegisterWindowTitlebarMenu(window, std::move(cfg));
}

void AppViewModel::unregisterWindowTitlebarMenu(QWindow* window) {
    UnregisterWindowTitlebarMenu(window);
}

QStringList AppViewModel::windowTitlebarMenuItems(QWindow* window) const {
    return GetWindowTitlebarMenuItems(window);
}

bool AppViewModel::windowTitlebarStatusBarChecked(QWindow* window) const {
    return IsWindowTitlebarStatusBarChecked(window);
}

bool AppViewModel::triggerWindowTitlebarDock(QWindow* window) {
    return TriggerWindowTitlebarDockAction(window);
}

bool AppViewModel::triggerWindowTitlebarToggleStatusBar(QWindow* window) {
    return TriggerWindowTitlebarStatusBarToggle(window);
}

bool AppViewModel::triggerWindowTitlebarClose(QWindow* window) {
    return TriggerWindowTitlebarCloseAction(window);
}

void AppViewModel::bringAllWindowsToFront(QWindow* main_window) {
    BringAllWindowsToFront(main_window);
    if (qGuiApp != nullptr) {
        QWindow* top_win = main_window;
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win != nullptr && win != main_window && win->isVisible()) {
                top_win = win;
            }
        }
        if (top_win != nullptr) {
            last_active_window_ = top_win;
            emit activeAppWindowChanged();
        }
    }
}

void AppViewModel::activateWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    ActivateNativeWindow(window);
    last_active_window_ = window;
    emit activeAppWindowChanged();
}

void AppViewModel::minimizeActiveWindow(QWindow* fallback_window) {
    if (QWindow* target = ResolveTargetWindow(fallback_window)) {
        MinimizeNativeWindow(target);
    }
}

void AppViewModel::toggleZoomActiveWindow(QWindow* fallback_window) {
    if (QWindow* target = ResolveTargetWindow(fallback_window)) {
        ToggleZoomNativeWindow(target);
    }
}

void AppViewModel::toggleFullScreenActiveWindow(QWindow* fallback_window) {
    if (QWindow* target = ResolveTargetWindow(fallback_window)) {
        ToggleFullScreenNativeWindow(target);
    }
}

void AppViewModel::scheduleRepaintAllWindows() {
    ScheduleRepaintAllWindows();
}

void AppViewModel::copyToClipboard(const QString& text) {
    if (qGuiApp == nullptr || qGuiApp->clipboard() == nullptr) {
        return;
    }
    qGuiApp->clipboard()->setText(text);
}

void AppViewModel::setLogDirectory(const QString& dir_or_url) {
    QString local_path = dir_or_url;
    if (local_path.startsWith(QStringLiteral("file://"))) {
        local_path = QUrl(local_path).toLocalFile();
    }

    JsonValue args = JsonValue::MakeObject();
    args.SetField("path", local_path.toStdString());
    controller_.ExecuteCommand("data.set_directory", args);
}

void AppViewModel::removeRecentLogDirectory(const QString& dir_path) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("path", dir_path.toStdString());
    controller_.ExecuteCommand("data.remove_recent_directory", args);
}

void AppViewModel::selectWorkspace(const QString& name) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("name", name.toStdString());
    controller_.ExecuteCommand("workspace.select", args);
}

void AppViewModel::saveWorkspaceLayout() {
    controller_.ExecuteCommand("workspace.save_layout");
}

void AppViewModel::revertWorkspaceLayout() {
    controller_.ExecuteCommand("workspace.revert_layout");
}

void AppViewModel::setConfirmUnsavedWorkspace(bool enabled) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("enabled", enabled);
    controller_.ExecuteCommand("ui.set_confirm_unsaved_workspace", args);
}

void AppViewModel::setPanelWidths(int left_width, int right_width) {
    JsonValue args = JsonValue::MakeObject();
    if (left_width > 0) {
        args.SetField("left_width", left_width);
    }
    if (right_width > 0) {
        args.SetField("right_width", right_width);
    }
    controller_.ExecuteCommand("ui.set_panel_widths", args);
}

void AppViewModel::setCameraExpanded(bool expanded) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("expanded", expanded);
    controller_.ExecuteCommand("ui.set_camera_expanded", args);
}

void AppViewModel::togglePlayPause() {
    if (IsPlaying()) {
        controller_.ExecuteCommand("playback.pause");
    } else {
        controller_.ExecuteCommand("playback.play");
    }
}

void AppViewModel::stopPlayback() {
    controller_.ExecuteCommand("playback.stop");
}

void AppViewModel::seekTo(double timestamp_ms) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("timestamp_ms", static_cast<int64_t>(std::llround(timestamp_ms)));
    controller_.ExecuteCommand("playback.seek", args);
}

void AppViewModel::stepNext() {
    controller_.ExecuteCommand("playback.step_next");
}

void AppViewModel::stepPrev() {
    controller_.ExecuteCommand("playback.step_prev");
}

void AppViewModel::setTargetSpeed(const QString& speed_label) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("speed", speed_label.toStdString());
    controller_.ExecuteCommand("playback.set_speed", args);
}

void AppViewModel::setStepFilter(const QString& filter) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("filter", filter.toStdString());
    controller_.ExecuteCommand("playback.set_step_filter", args);
}

void AppViewModel::addRenderer(const QString& kind) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("kind", kind.toStdString());
    controller_.ExecuteCommand("renderer.add", args);
}

void AppViewModel::duplicateRenderer(const QString& id) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    controller_.ExecuteCommand("renderer.duplicate", args);
}

void AppViewModel::moveRenderer(const QString& id, const QString& direction) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("direction", direction.toStdString());
    controller_.ExecuteCommand("renderer.move", args);
}

void AppViewModel::removeRenderer(const QString& id) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    controller_.ExecuteCommand("renderer.remove", args);
}

void AppViewModel::setRendererEnabled(const QString& id, bool enabled) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("enabled", enabled);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererExpanded(const QString& id, bool expanded) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("expanded", expanded);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererName(const QString& id, const QString& name) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("name", name.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererTopic(const QString& id, const QString& topic) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("topic", topic.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererSyncPoseType(const QString& id, const QString& pose_type) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("sync_pose_type", pose_type.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererSyncPoseTopic(const QString& id, const QString& pose_topic) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("sync_pose_topic", pose_topic.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererColor(const QString& id, const QString& color_name) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("color_name", color_name.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererPointSize(const QString& id, double size) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("point_size", size);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererGridResolution(const QString& id, double resolution) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("grid_resolution", resolution);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererGridSubdivisions(const QString& id, int subdivisions) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("grid_subdivisions", subdivisions);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererGridMajorCells(const QString& id, int major_cells) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("grid_major_cells", major_cells);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererAxesShapeStyle(const QString& id, const QString& shape_style) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("shape_style", shape_style.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererAxesStyle(const QString& id, const QString& style) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("axes_style", style.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererAxisColor(const QString& id,
                                        const QString& axis,
                                        const QString& color_name) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    if (axis == QStringLiteral("x")) {
        args.SetField("axis_x_color", color_name.toStdString());
    } else if (axis == QStringLiteral("y")) {
        args.SetField("axis_y_color", color_name.toStdString());
    } else if (axis == QStringLiteral("z")) {
        args.SetField("axis_z_color", color_name.toStdString());
    }
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererAxisLength(const QString& id, double length) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("axis_length", length);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererLineRadius(const QString& id, double radius) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("line_radius", radius);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererHeadRatio(const QString& id, double ratio) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("head_ratio", ratio);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererHeadRadius(const QString& id, double radius) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("head_radius", radius);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererOriginRadius(const QString& id, double radius) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("origin_radius", radius);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererColorMode(const QString& id, const QString& mode) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("color_mode", mode.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererColorChannel(const QString& id, const QString& channel) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("color_channel", channel.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererColormap(const QString& id, const QString& colormap) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("colormap", colormap.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererColorRange(const QString& id, double min_val, double max_val) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("min_value", min_val);
    args.SetField("max_value", max_val);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererPoseStyle(const QString& id, const QString& style) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("pose_style", style.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererLength(const QString& id, double length) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("length", length);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererTagFilter(const QString& id, const QString& tag_filter) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("tag_filter", tag_filter.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererRainbowColors(const QString& id, bool rainbow_colors) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("rainbow_colors", rainbow_colors);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererShowTag(const QString& id, bool show_tag) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("show_tag", show_tag);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererFollow(const QString& id, bool follow) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("follow", follow);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setLogPanelVisible(bool visible) {
    if (!visible) {
        closeLogPanel();
        return;
    }
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::LogView) {
            if (!r->enabled) {
                setRendererEnabled(QString::fromStdString(r->id), true);
            }
            return;
        }
    }
    addRenderer(QStringLiteral("log_view"));
}

void AppViewModel::closeLogPanel() {
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::LogView && r->enabled) {
            setRendererEnabled(QString::fromStdString(r->id), false);
        }
    }
}

}  // namespace robot_replay
