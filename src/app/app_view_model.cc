#include "app/app_view_model.h"

#include <algorithm>
#include <cmath>

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSEngine>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPointer>
#include <QQuickWindow>
#include <QStandardPaths>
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

std::string ExtractRendererTopic(const RendererConfig& r) {
    if (const auto* pc = dynamic_cast<const PointCloudRendererConfig*>(&r)) {
        return pc->topic;
    }
    if (const auto* tof = dynamic_cast<const MultiTofPointsRendererConfig*>(&r)) {
        return tof->topic;
    }
    if (const auto* ml = dynamic_cast<const MultiLaserRendererConfig*>(&r)) {
        return ml->topic;
    }
    if (const auto* p2 = dynamic_cast<const Pose2DRendererConfig*>(&r)) {
        return p2->topic;
    }
    if (const auto* p3 = dynamic_cast<const Pose3DRendererConfig*>(&r)) {
        return p3->topic;
    }
    if (const auto* path = dynamic_cast<const PathRendererConfig*>(&r)) {
        return path->topic;
    }
    if (const auto* ma = dynamic_cast<const MarkerArrayRendererConfig*>(&r)) {
        return ma->topic;
    }
    if (const auto* log = dynamic_cast<const LogViewRendererConfig*>(&r)) {
        return log->topic;
    }
    if (const auto* det = dynamic_cast<const DetailsRendererConfig*>(&r)) {
        return det->topic;
    }
    if (const auto* img = dynamic_cast<const ImagesRendererConfig*>(&r)) {
        return img->topic;
    }
    return {};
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
    // 启动时同步平台原生窗口外观（仅手动 Dark / Light）
    ApplyPlatformThemeMode(applied_theme_mode_);

    if (qGuiApp != nullptr) {
        connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow* win) {
            if (win != nullptr && win->isVisible()) {
                last_active_window_ = win;
                emit activeAppWindowChanged();
            }
        });
    }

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
        const bool selection_items_dirty = (state.selection.revision != applied_selection_revision_);
        if (selection_items_dirty) {
            applied_selection_revision_ = state.selection.revision;
        }
        emit stateChanged();
        if (selection_items_dirty) {
            emit selectionItemsChanged();
        }

        // 切换主题或关闭模态设置窗后，跨 Cocoa 外观事务周期强制重绘所有可见 QQuickWindow，防止黑/白屏滞后
        if (need_window_repaint) {
            ScheduleRepaintAllWindows();
        }
    });

    SyncLogModels();
}

AppViewModel::~AppViewModel() {
    playback_timer_.stop();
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
    return controller_.GetState().theme == ThemeMode::Light;
}

QString AppViewModel::IconStyleString() const {
    return QString::fromStdString(IconStyleToString(controller_.GetState().icon_style));
}

QString AppViewModel::AsyncLoadModeString() const {
    return QString::fromStdString(AsyncLoadModeToString(controller_.GetState().async_load_mode));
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

bool AppViewModel::SelectionPanelVisible() const {
    return controller_.GetState().selection_panel_visible;
}

bool AppViewModel::LogPanelVisible() const {
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::LogView && r->enabled) {
            return true;
        }
    }
    return false;
}

bool AppViewModel::DetailsPanelVisible() const {
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::Details && r->enabled) {
            return true;
        }
    }
    return false;
}

bool AppViewModel::ImagesPanelVisible() const {
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::Images && r->enabled) {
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

bool AppViewModel::TracksWindowOpen() const {
    return controller_.GetState().tracks_window_open;
}

std::vector<TrackRowDescriptor> AppViewModel::BuildTrackRows() const {
    static constexpr RendererKind GROUP_ORDER[] = {
        RendererKind::PointCloud,
        RendererKind::MultiTofPoints,
        RendererKind::MultiLaser,
        RendererKind::Pose2D,
        RendererKind::Pose3D,
        RendererKind::Path,
        RendererKind::MarkerArray,
        RendererKind::LogView,
        RendererKind::Details,
        RendererKind::Images,
    };

    const auto& state = controller_.GetState();
    const auto& store = controller_.Playback().Store();
    const WorldSnapshot& snap = controller_.Playback().GetCurrentSnapshot();

    auto resolve_track_data_type = [&](RendererKind kind, const std::string& topic) -> DataType {
        const DataType primary = ExpectedDataTypeForRenderer(kind);
        if (kind == RendererKind::PointCloud) {
            const auto pc_topics = store.ListTopicsByType(DataType::PointCloud3D);
            const auto stereo_topics = store.ListTopicsByType(DataType::StereoPoints);
            const bool in_pc = std::find(pc_topics.begin(), pc_topics.end(), topic) != pc_topics.end();
            const bool in_stereo =
                std::find(stereo_topics.begin(), stereo_topics.end(), topic) != stereo_topics.end();
            if (!in_pc && in_stereo) {
                return DataType::StereoPoints;
            }
        } else if (kind == RendererKind::Pose2D) {
            const auto p2_topics = store.ListTopicsByType(DataType::Pose2D);
            const auto gyro_topics = store.ListTopicsByType(DataType::GyroOdo);
            const bool in_p2 = std::find(p2_topics.begin(), p2_topics.end(), topic) != p2_topics.end();
            const bool in_gyro =
                std::find(gyro_topics.begin(), gyro_topics.end(), topic) != gyro_topics.end();
            if (!in_p2 && in_gyro) {
                return DataType::GyroOdo;
            }
        }
        return primary;
    };

    std::vector<TrackRowDescriptor> rows;
    for (RendererKind kind : GROUP_ORDER) {
        std::vector<std::string> topics;
        std::unordered_set<std::string> seen;
        for (const auto& r : state.renderers) {
            if (!r || !r->enabled || r->Kind() != kind) {
                continue;
            }
            const std::string topic = ExtractRendererTopic(*r);
            if (topic.empty() || !seen.insert(topic).second) {
                continue;
            }
            topics.push_back(topic);
        }

        if (topics.empty()) {
            continue;
        }

        const DataType expected_dt = ExpectedDataTypeForRenderer(kind);

        TrackRowDescriptor group_row;
        group_row.is_group = true;
        group_row.renderer_kind = kind;
        group_row.data_type = expected_dt;
        group_row.label = DefaultDisplayNameForRenderer(kind);
        group_row.topic_count = static_cast<int>(topics.size());
        rows.push_back(std::move(group_row));

        for (const auto& topic : topics) {
            const DataType topic_dt = resolve_track_data_type(kind, topic);
            TrackRowDescriptor topic_row;
            topic_row.is_group = false;
            topic_row.renderer_kind = kind;
            topic_row.data_type = topic_dt;
            topic_row.label = topic;
            topic_row.topic = topic;
            if (snap.valid) {
                const TopicSlice* slice = snap.FindTopic(topic_dt, topic);
                if (slice != nullptr && !slice->expired_by_decay && !slice->records_at_ts.empty()) {
                    topic_row.has_matched_slice = true;
                    topic_row.matched_ts_ms = slice->matched_ts_ms;
                }
            }
            rows.push_back(std::move(topic_row));
        }
    }

    return rows;
}

QVariantList AppViewModel::TracksRowsModel() const {
    const auto rows = BuildTrackRows();
    QVariantList list;
    list.reserve(static_cast<qsizetype>(rows.size()));
    for (const auto& r : rows) {
        QVariantMap item;
        item.insert(QStringLiteral("isGroup"), r.is_group);
        item.insert(QStringLiteral("rendererKind"),
                    QString::fromStdString(RendererKindToString(r.renderer_kind)));
        item.insert(QStringLiteral("dataType"), QString::fromStdString(DataTypeToString(r.data_type)));
        item.insert(QStringLiteral("label"), QString::fromStdString(r.label));
        item.insert(QStringLiteral("topic"), QString::fromStdString(r.topic));
        item.insert(QStringLiteral("topicCount"), r.topic_count);
        item.insert(QStringLiteral("hasMatchedSlice"), r.has_matched_slice);
        item.insert(QStringLiteral("matchedTsMs"), static_cast<double>(r.matched_ts_ms));
        list.append(item);
    }
    return list;
}

void AppViewModel::MarkTrackOccupiedPixels(DataType data_type,
                                           const std::string& topic,
                                           int64_t start_ts_ms,
                                           int64_t end_ts_ms,
                                           int pixel_bins,
                                           std::vector<uint8_t>& occupied) const {
    if (pixel_bins <= 0 || topic.empty()) {
        return;
    }
    controller_.Playback().Store().MarkOccupiedPixels(
        data_type, topic, start_ts_ms, end_ts_ms, pixel_bins, occupied);
    controller_.Playback().StagingQueue().MarkOccupiedPixels(
        data_type, topic, start_ts_ms, end_ts_ms, pixel_bins, occupied);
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

    const QString load_tag = pb.loading_finished
                                 ? QStringLiteral("Loaded")
                                 : (pb.loading_paused ? QStringLiteral("Buffered")
                                                      : QStringLiteral("Loading"));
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

bool AppViewModel::LoadingPaused() const {
    return controller_.Playback().GetState().loading_paused;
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
        item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(RendererConfig::DEFAULT_DECAY_MS));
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
        item.insert(QStringLiteral("topColor"), QStringLiteral("cyan"));
        item.insert(QStringLiteral("rearColor"), QStringLiteral("amber"));
        item.insert(QStringLiteral("bottomColor"), QStringLiteral("green"));
        item.insert(QStringLiteral("layerHeightStep"), 0.1);
        item.insert(QStringLiteral("poseStyle"), QStringLiteral("arrow"));
        item.insert(QStringLiteral("length"), 1.2);
        item.insert(QStringLiteral("lineRadius"), 0.03);
        item.insert(QStringLiteral("headRatio"), 0.2);
        item.insert(QStringLiteral("headRadius"), 0.08);
        item.insert(QStringLiteral("originRadius"), 0.12);
        item.insert(QStringLiteral("robotColor"), QStringLiteral("blue"));
        item.insert(QStringLiteral("robotRadius"), 0.35);
        item.insert(QStringLiteral("robotHeight"), 0.5);
        item.insert(QStringLiteral("lineWidth"), 0.04);
        item.insert(QStringLiteral("showOrientation"), false);
        item.insert(QStringLiteral("arrowLength"), 0.45);
        item.insert(QStringLiteral("arrowLineRadius"), 0.015);
        item.insert(QStringLiteral("arrowHeadRatio"), 0.30);
        item.insert(QStringLiteral("arrowHeadRadius"), 0.045);
        item.insert(QStringLiteral("alpha"), 0.85);
        item.insert(QStringLiteral("renderMode"), QStringLiteral("fill"));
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
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(pc->decay_ms));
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
            const auto pc_topics = store.ListTopicsByType(DataType::PointCloud3D);
            const auto stereo_topics = store.ListTopicsByType(DataType::StereoPoints);
            for (const auto& t : pc_topics) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(t));
            }
            for (const auto& t : stereo_topics) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(t));
            }
            if (!pc->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(pc->topic));
            }

            // StereoPoints 双目点云仅允许与 Pose3D 位姿同步；普通 PointCloud3D 支持 Pose2D/Pose3D/GyroOdo
            const bool is_stereo_topic =
                !pc->topic.empty() &&
                std::find(pc_topics.begin(), pc_topics.end(), pc->topic) == pc_topics.end() &&
                std::find(stereo_topics.begin(), stereo_topics.end(), pc->topic) != stereo_topics.end();
            const DataType effective_pc_type =
                is_stereo_topic ? DataType::StereoPoints : DataType::PointCloud3D;

            supported_pose_types.append(QStringLiteral("None"));
            for (DataType dt : ListSupportedSyncPoseTypes(effective_pc_type)) {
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
        } else if (const auto* mt = dynamic_cast<const MultiTofPointsRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                mt->topic.empty() ? QStringLiteral("None") : QString::fromStdString(mt->topic)
            );
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(mt->decay_ms));
            item.insert(
                QStringLiteral("syncPoseType"),
                mt->sync_pose_type.empty() ? QStringLiteral("None")
                                           : QString::fromStdString(mt->sync_pose_type)
            );
            item.insert(
                QStringLiteral("syncPoseTopic"),
                mt->sync_pose_topic.empty() ? QStringLiteral("None")
                                            : QString::fromStdString(mt->sync_pose_topic)
            );
            item.insert(QStringLiteral("topColor"), QString::fromStdString(mt->top_color));
            item.insert(QStringLiteral("rearColor"), QString::fromStdString(mt->rear_color));
            item.insert(QStringLiteral("bottomColor"), QString::fromStdString(mt->bottom_color));
            item.insert(QStringLiteral("pointSize"), static_cast<double>(mt->point_size));

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::MultiTofPoints)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!mt->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(mt->topic));
            }

            supported_pose_types.append(QStringLiteral("None"));
            for (DataType dt : ListSupportedSyncPoseTypes(DataType::MultiTofPoints)) {
                supported_pose_types.append(QString::fromStdString(DataTypeToString(dt)));
            }

            sync_topics.append(QStringLiteral("None"));
            DataType selected_pose_type = DataType::Unknown;
            if (!mt->sync_pose_type.empty() &&
                TryParseDataType(mt->sync_pose_type, selected_pose_type)) {
                for (const auto& t : store.ListTopicsByType(selected_pose_type)) {
                    sync_topics.append(QString::fromStdString(t));
                }
            }
            if (!mt->sync_pose_topic.empty()) {
                sync_topics = MergeUnique(sync_topics, QString::fromStdString(mt->sync_pose_topic));
            }
        } else if (const auto* ml = dynamic_cast<const MultiLaserRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                ml->topic.empty() ? QStringLiteral("None") : QString::fromStdString(ml->topic)
            );
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(ml->decay_ms));
            item.insert(
                QStringLiteral("syncPoseType"),
                ml->sync_pose_type.empty() ? QStringLiteral("None")
                                           : QString::fromStdString(ml->sync_pose_type)
            );
            item.insert(
                QStringLiteral("syncPoseTopic"),
                ml->sync_pose_topic.empty() ? QStringLiteral("None")
                                            : QString::fromStdString(ml->sync_pose_topic)
            );
            item.insert(QStringLiteral("colorMode"), QString::fromStdString(ml->color_mode));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(ml->color_name));
            item.insert(QStringLiteral("layerHeightStep"), static_cast<double>(ml->layer_height_step));
            item.insert(QStringLiteral("pointSize"), static_cast<double>(ml->point_size));

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::MultiLaser)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!ml->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(ml->topic));
            }

            supported_pose_types.append(QStringLiteral("None"));
            for (DataType dt : ListSupportedSyncPoseTypes(DataType::MultiLaser)) {
                supported_pose_types.append(QString::fromStdString(DataTypeToString(dt)));
            }

            sync_topics.append(QStringLiteral("None"));
            DataType selected_pose_type = DataType::Unknown;
            if (!ml->sync_pose_type.empty() &&
                TryParseDataType(ml->sync_pose_type, selected_pose_type)) {
                for (const auto& t : store.ListTopicsByType(selected_pose_type)) {
                    sync_topics.append(QString::fromStdString(t));
                }
            }
            if (!ml->sync_pose_topic.empty()) {
                sync_topics = MergeUnique(sync_topics, QString::fromStdString(ml->sync_pose_topic));
            }
        } else if (const auto* pose2d = dynamic_cast<const Pose2DRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                pose2d->topic.empty() ? QStringLiteral("None") : QString::fromStdString(pose2d->topic)
            );
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(pose2d->decay_ms));
            item.insert(QStringLiteral("poseStyle"), QString::fromStdString(pose2d->pose_style));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(pose2d->color_name));
            item.insert(QStringLiteral("length"), static_cast<double>(pose2d->length));
            item.insert(QStringLiteral("pointSize"), static_cast<double>(pose2d->length));
            item.insert(QStringLiteral("lineRadius"), static_cast<double>(pose2d->line_radius));
            item.insert(QStringLiteral("headRatio"), static_cast<double>(pose2d->head_ratio));
            item.insert(QStringLiteral("headRadius"), static_cast<double>(pose2d->head_radius));
            item.insert(QStringLiteral("originRadius"), static_cast<double>(pose2d->origin_radius));
            item.insert(QStringLiteral("robotColor"), QString::fromStdString(pose2d->robot_color));
            item.insert(QStringLiteral("robotRadius"), static_cast<double>(pose2d->robot_radius));

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::Pose2D)) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(t));
            }
            for (const auto& t : store.ListTopicsByType(DataType::GyroOdo)) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(t));
            }
            if (!pose2d->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(pose2d->topic));
            }
        } else if (const auto* pose3d = dynamic_cast<const Pose3DRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                pose3d->topic.empty() ? QStringLiteral("None") : QString::fromStdString(pose3d->topic)
            );
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(pose3d->decay_ms));
            item.insert(QStringLiteral("poseStyle"), QString::fromStdString(pose3d->pose_style));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(pose3d->color_name));
            item.insert(QStringLiteral("length"), static_cast<double>(pose3d->length));
            item.insert(QStringLiteral("pointSize"), static_cast<double>(pose3d->length));
            item.insert(QStringLiteral("lineRadius"), static_cast<double>(pose3d->line_radius));
            item.insert(QStringLiteral("headRatio"), static_cast<double>(pose3d->head_ratio));
            item.insert(QStringLiteral("headRadius"), static_cast<double>(pose3d->head_radius));
            item.insert(QStringLiteral("originRadius"), static_cast<double>(pose3d->origin_radius));
            item.insert(QStringLiteral("robotColor"), QString::fromStdString(pose3d->robot_color));
            item.insert(QStringLiteral("robotRadius"), static_cast<double>(pose3d->robot_radius));
            item.insert(QStringLiteral("robotHeight"), static_cast<double>(pose3d->robot_height));

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::Pose3D)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!pose3d->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(pose3d->topic));
            }
        } else if (const auto* path_cfg = dynamic_cast<const PathRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                path_cfg->topic.empty() ? QStringLiteral("None")
                                        : QString::fromStdString(path_cfg->topic)
            );
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(path_cfg->decay_ms));
            item.insert(
                QStringLiteral("syncPoseType"),
                path_cfg->sync_pose_type.empty() ? QStringLiteral("None")
                                                 : QString::fromStdString(path_cfg->sync_pose_type)
            );
            item.insert(
                QStringLiteral("syncPoseTopic"),
                path_cfg->sync_pose_topic.empty() ? QStringLiteral("None")
                                                  : QString::fromStdString(path_cfg->sync_pose_topic)
            );
            item.insert(QStringLiteral("colorName"), QString::fromStdString(path_cfg->color_name));
            item.insert(QStringLiteral("lineWidth"), static_cast<double>(path_cfg->line_width));
            item.insert(QStringLiteral("showOrientation"), path_cfg->show_orientation);
            item.insert(QStringLiteral("arrowLength"), static_cast<double>(path_cfg->arrow_length));
            item.insert(
                QStringLiteral("arrowLineRadius"), static_cast<double>(path_cfg->arrow_line_radius)
            );
            item.insert(
                QStringLiteral("arrowHeadRatio"), static_cast<double>(path_cfg->arrow_head_ratio)
            );
            item.insert(
                QStringLiteral("arrowHeadRadius"), static_cast<double>(path_cfg->arrow_head_radius)
            );

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::Path)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!path_cfg->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(path_cfg->topic));
            }

            supported_pose_types.append(QStringLiteral("None"));
            for (DataType dt : ListSupportedSyncPoseTypes(DataType::Path)) {
                supported_pose_types.append(QString::fromStdString(DataTypeToString(dt)));
            }

            sync_topics.append(QStringLiteral("None"));
            DataType selected_pose_type = DataType::Unknown;
            if (!path_cfg->sync_pose_type.empty() &&
                TryParseDataType(path_cfg->sync_pose_type, selected_pose_type)) {
                for (const auto& t : store.ListTopicsByType(selected_pose_type)) {
                    sync_topics.append(QString::fromStdString(t));
                }
            }
            if (!path_cfg->sync_pose_topic.empty()) {
                sync_topics = MergeUnique(sync_topics, QString::fromStdString(path_cfg->sync_pose_topic));
            }
        } else if (const auto* marker_cfg =
                       dynamic_cast<const MarkerArrayRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                marker_cfg->topic.empty() ? QStringLiteral("None")
                                          : QString::fromStdString(marker_cfg->topic)
            );
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(marker_cfg->decay_ms));
            item.insert(
                QStringLiteral("syncPoseType"),
                marker_cfg->sync_pose_type.empty()
                    ? QStringLiteral("None")
                    : QString::fromStdString(marker_cfg->sync_pose_type)
            );
            item.insert(
                QStringLiteral("syncPoseTopic"),
                marker_cfg->sync_pose_topic.empty()
                    ? QStringLiteral("None")
                    : QString::fromStdString(marker_cfg->sync_pose_topic)
            );
            item.insert(QStringLiteral("colorName"), QString::fromStdString(marker_cfg->color_name));
            item.insert(QStringLiteral("alpha"), static_cast<double>(marker_cfg->alpha));
            item.insert(QStringLiteral("renderMode"), QString::fromStdString(marker_cfg->render_mode));
            item.insert(QStringLiteral("lineWidth"), static_cast<double>(marker_cfg->line_width));

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::MarkerArray)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!marker_cfg->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(marker_cfg->topic));
            }

            supported_pose_types.append(QStringLiteral("None"));
            for (DataType dt : ListSupportedSyncPoseTypes(DataType::MarkerArray)) {
                supported_pose_types.append(QString::fromStdString(DataTypeToString(dt)));
            }

            sync_topics.append(QStringLiteral("None"));
            DataType selected_pose_type = DataType::Unknown;
            if (!marker_cfg->sync_pose_type.empty() &&
                TryParseDataType(marker_cfg->sync_pose_type, selected_pose_type)) {
                for (const auto& t : store.ListTopicsByType(selected_pose_type)) {
                    sync_topics.append(QString::fromStdString(t));
                }
            }
            if (!marker_cfg->sync_pose_topic.empty()) {
                sync_topics =
                    MergeUnique(sync_topics, QString::fromStdString(marker_cfg->sync_pose_topic));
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
        } else if (const auto* details_cfg = dynamic_cast<const DetailsRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                details_cfg->topic.empty() ? QStringLiteral("None")
                                           : QString::fromStdString(details_cfg->topic)
            );
            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::Details)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!details_cfg->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(details_cfg->topic));
            }
        } else if (const auto* images_cfg = dynamic_cast<const ImagesRendererConfig*>(r.get())) {
            item.insert(
                QStringLiteral("topic"),
                images_cfg->topic.empty() ? QStringLiteral("None")
                                          : QString::fromStdString(images_cfg->topic)
            );
            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::Images)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!images_cfg->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(images_cfg->topic));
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

double AppViewModel::DetailsDecayMs() const {
    return static_cast<double>(controller_.GetState().details_decay_ms);
}

double AppViewModel::ImagesDecayMs() const {
    return static_cast<double>(controller_.GetState().images_decay_ms);
}

QVariantList AppViewModel::DetailsGroupsModel() const {
    QVariantList groups;
    const auto& state = controller_.GetState();
    const WorldSnapshot snap = controller_.Playback().GetCurrentSnapshot();
    if (!snap.valid) {
        return groups;
    }

    std::unordered_set<std::string> seen_topics;
    for (const auto& r : state.renderers) {
        const auto* cfg = dynamic_cast<const DetailsRendererConfig*>(r.get());
        if (cfg == nullptr || !cfg->enabled || cfg->topic.empty()) {
            continue;
        }
        if (!seen_topics.insert(cfg->topic).second) {
            continue;
        }

        const TopicSlice* slice = snap.FindTopic(DataType::Details, cfg->topic);
        if (slice == nullptr || slice->IsExpiredAt(snap.timestamp_ms, state.details_decay_ms)) {
            continue;
        }
        const DataRecord* latest = slice->LatestRecord();
        if (latest == nullptr || !latest->payload) {
            continue;
        }
        const auto* payload = dynamic_cast<const DetailsPayload*>(latest->payload.get());
        if (payload == nullptr || payload->entries.empty()) {
            continue;
        }

        QVariantList entries_list;
        std::unordered_map<std::string, int> key_counts;
        for (const auto& [k, v] : payload->entries) {
            const int dup_idx = ++key_counts[k];
            const std::string stable_key =
                (dup_idx == 1) ? (cfg->topic + "::" + k)
                               : (cfg->topic + "::" + k + "#" + std::to_string(dup_idx));
            QVariantMap kv;
            kv.insert(QStringLiteral("entryKey"), QString::fromStdString(stable_key));
            kv.insert(QStringLiteral("key"), QString::fromStdString(k));
            kv.insert(QStringLiteral("value"), QString::fromStdString(v));
            entries_list.append(kv);
        }

        QVariantMap group;
        group.insert(QStringLiteral("topic"), QString::fromStdString(cfg->topic));
        group.insert(QStringLiteral("matchedTsMs"), static_cast<double>(slice->matched_ts_ms));
        group.insert(QStringLiteral("entries"), entries_list);
        groups.append(group);
    }

    return groups;
}

QVariantList AppViewModel::ImagesGroupsModel() const {
    QVariantList groups;
    const auto& state = controller_.GetState();
    const WorldSnapshot snap = controller_.Playback().GetCurrentSnapshot();
    if (!snap.valid) {
        return groups;
    }

    std::unordered_set<std::string> seen_topics;
    for (const auto& r : state.renderers) {
        const auto* cfg = dynamic_cast<const ImagesRendererConfig*>(r.get());
        if (cfg == nullptr || !cfg->enabled || cfg->topic.empty()) {
            continue;
        }
        if (!seen_topics.insert(cfg->topic).second) {
            continue;
        }

        const TopicSlice* slice = snap.FindTopic(DataType::Images, cfg->topic);
        if (slice == nullptr || slice->IsExpiredAt(snap.timestamp_ms, state.images_decay_ms)) {
            continue;
        }
        const DataRecord* latest = slice->LatestRecord();
        if (latest == nullptr || !latest->payload) {
            continue;
        }
        const auto* payload = dynamic_cast<const ImagesPayload*>(latest->payload.get());
        if (payload == nullptr || payload->items.empty()) {
            continue;
        }

        QVariantList items_list;
        std::unordered_map<std::string, int> key_counts;
        for (const auto& [k, path] : payload->items) {
            const int dup_idx = ++key_counts[k];
            const std::string stable_key =
                (dup_idx == 1) ? (cfg->topic + "::" + k)
                               : (cfg->topic + "::" + k + "#" + std::to_string(dup_idx));
            const QString qpath = QString::fromStdString(path);
            QVariantMap kv;
            kv.insert(QStringLiteral("itemKey"), QString::fromStdString(stable_key));
            kv.insert(QStringLiteral("key"), QString::fromStdString(k));
            kv.insert(QStringLiteral("path"), qpath);
            kv.insert(QStringLiteral("imageUrl"), QUrl::fromLocalFile(qpath).toString());
            items_list.append(kv);
        }

        QVariantMap group;
        group.insert(QStringLiteral("topic"), QString::fromStdString(cfg->topic));
        group.insert(QStringLiteral("matchedTsMs"), static_cast<double>(slice->matched_ts_ms));
        group.insert(QStringLiteral("items"), items_list);
        groups.append(group);
    }

    return groups;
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

void AppViewModel::setAsyncLoadMode(const QString& mode) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("mode", mode.toStdString());
    controller_.ExecuteCommand("ui.set_async_load_mode", args);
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

void AppViewModel::setTracksWindowOpen(bool open) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("open", open);
    controller_.ExecuteCommand("ui.set_tracks_window_open", args);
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

void AppViewModel::minimizeWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    MinimizeNativeWindow(window);
    ++window_state_revision_;
    emit windowStateRevisionChanged();
}

void AppViewModel::zoomWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    ToggleZoomNativeWindow(window);
    ++window_state_revision_;
    emit windowStateRevisionChanged();
}

void AppViewModel::restoreWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    RestoreNativeWindow(window);
    ++window_state_revision_;
    emit windowStateRevisionChanged();
}

bool AppViewModel::isWindowMaximized(QWindow* window) const {
    return IsNativeWindowMaximized(window);
}

void AppViewModel::minimizeActiveWindow(QWindow* fallback_window) {
    if (QWindow* target = ResolveTargetWindow(fallback_window)) {
        minimizeWindow(target);
    }
}

void AppViewModel::toggleZoomActiveWindow(QWindow* fallback_window) {
    if (QWindow* target = ResolveTargetWindow(fallback_window)) {
        zoomWindow(target);
    }
}

void AppViewModel::toggleFullScreenActiveWindow(QWindow* fallback_window) {
    if (QWindow* target = ResolveTargetWindow(fallback_window)) {
        ToggleFullScreenNativeWindow(target);
        ++window_state_revision_;
        emit windowStateRevisionChanged();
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

void AppViewModel::setRendererDecayMs(const QString& id, double decay_ms) {
    if (!std::isfinite(decay_ms)) {
        return;
    }
    const double bounded = std::max(0.0, std::min(decay_ms, 86400000.0));
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("decay_ms", static_cast<int64_t>(std::llround(bounded)));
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

void AppViewModel::setRendererTofColor(const QString& id,
                                       const QString& sensor,
                                       const QString& color_name) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    if (sensor == QStringLiteral("top")) {
        args.SetField("top_color", color_name.toStdString());
    } else if (sensor == QStringLiteral("rear")) {
        args.SetField("rear_color", color_name.toStdString());
    } else if (sensor == QStringLiteral("bottom")) {
        args.SetField("bottom_color", color_name.toStdString());
    }
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererLayerHeightStep(const QString& id, double step) {
    if (!std::isfinite(step)) {
        return;
    }
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("layer_height_step", step);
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

void AppViewModel::setRendererRobotColor(const QString& id, const QString& color_name) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("robot_color", color_name.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererRobotRadius(const QString& id, double radius) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("robot_radius", radius);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererRobotHeight(const QString& id, double height) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("robot_height", height);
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

void AppViewModel::setRendererLineWidth(const QString& id, double line_width) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("line_width", line_width);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererShowOrientation(const QString& id, bool show_orientation) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("show_orientation", show_orientation);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererArrowLength(const QString& id, double length) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("arrow_length", length);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererArrowLineRadius(const QString& id, double radius) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("arrow_line_radius", radius);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererArrowHeadRatio(const QString& id, double ratio) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("arrow_head_ratio", ratio);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererArrowHeadRadius(const QString& id, double radius) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("arrow_head_radius", radius);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererAlpha(const QString& id, double alpha) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("alpha", alpha);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererRenderMode(const QString& id, const QString& render_mode) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("render_mode", render_mode.toStdString());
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

void AppViewModel::setDetailsPanelVisible(bool visible) {
    if (!visible) {
        closeDetailsPanel();
        return;
    }
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::Details) {
            if (!r->enabled) {
                setRendererEnabled(QString::fromStdString(r->id), true);
            }
            return;
        }
    }
    addRenderer(QStringLiteral("details"));
}

void AppViewModel::closeDetailsPanel() {
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::Details && r->enabled) {
            setRendererEnabled(QString::fromStdString(r->id), false);
        }
    }
}

void AppViewModel::setImagesPanelVisible(bool visible) {
    if (!visible) {
        closeImagesPanel();
        return;
    }
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::Images) {
            if (!r->enabled) {
                setRendererEnabled(QString::fromStdString(r->id), true);
            }
            return;
        }
    }
    addRenderer(QStringLiteral("images"));
}

void AppViewModel::closeImagesPanel() {
    for (const auto& r : controller_.GetState().renderers) {
        if (r && r->Kind() == RendererKind::Images && r->enabled) {
            setRendererEnabled(QString::fromStdString(r->id), false);
        }
    }
}

void AppViewModel::setDetailsDecayMs(double decay_ms) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("decay_ms", static_cast<int64_t>(std::llround(decay_ms)));
    controller_.ExecuteCommand("details.set_decay_ms", args);
}

void AppViewModel::setImagesDecayMs(double decay_ms) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("decay_ms", static_cast<int64_t>(std::llround(decay_ms)));
    controller_.ExecuteCommand("images.set_decay_ms", args);
}

bool AppViewModel::SelectionToolActive() const {
    return controller_.GetState().selection.tool_active;
}

bool AppViewModel::SelectionCanUse() const {
    return true;
}

QString AppViewModel::SelectionGranularityString() const {
    return QString::fromStdString(
        SelectionGranularityToString(controller_.GetState().selection.options.granularity));
}

QString AppViewModel::SelectionContainmentString() const {
    return QString::fromStdString(
        SelectionContainmentToString(controller_.GetState().selection.options.containment));
}

QString AppViewModel::SelectionOcclusionString() const {
    return QString::fromStdString(
        SelectionOcclusionToString(controller_.GetState().selection.options.occlusion));
}

QString AppViewModel::SelectionHighlightStyleString() const {
    return QString::fromStdString(
        SelectionHighlightStyleToString(controller_.GetState().selection.options.highlight_style));
}

bool AppViewModel::HasSelection() const {
    return controller_.GetState().selection.HasSelection();
}

int AppViewModel::SelectionCount() const {
    return static_cast<int>(controller_.GetState().selection.items.size());
}

int AppViewModel::SelectionTotalMatchedCount() const {
    return static_cast<int>(controller_.GetState().selection.total_matched_count);
}

QString AppViewModel::SelectionCapturedTsText() const {
    const auto& sel = controller_.GetState().selection;
    if (!sel.HasSelection() || sel.captured_snapshot_ts_ms <= 0) {
        return QString();
    }
    return QStringLiteral("%1 ms").arg(sel.captured_snapshot_ts_ms);
}

QVariantList AppViewModel::SelectionItemsModel() const {
    QVariantList list;
    const auto& items = controller_.GetState().selection.items;
    list.reserve(static_cast<qsizetype>(items.size()));

    for (const auto& item : items) {
        QVariantMap map;
        map.insert(QStringLiteral("key"), QString::fromStdString(item.id.key));
        map.insert(QStringLiteral("pickId"), static_cast<qlonglong>(item.id.pick_id));
        map.insert(QStringLiteral("displayTitle"), QString::fromStdString(item.display_title));
        map.insert(QStringLiteral("badgeText"), QString::fromStdString(item.badge_text));
        map.insert(QStringLiteral("entityKind"),
                   QString::fromStdString(PickableEntityKindToString(item.id.entity_kind)));
        map.insert(QStringLiteral("rendererId"), QString::fromStdString(item.id.renderer_id));
        map.insert(QStringLiteral("rendererName"), QString::fromStdString(item.id.renderer_name));
        map.insert(QStringLiteral("topic"), QString::fromStdString(item.id.topic));
        map.insert(QStringLiteral("expanded"), item.expanded);

        QVariantList prop_list;
        prop_list.reserve(static_cast<qsizetype>(item.properties.size()));
        for (const auto& prop : item.properties) {
            QVariantMap pm;
            pm.insert(QStringLiteral("label"), QString::fromStdString(prop.label));
            pm.insert(QStringLiteral("value"), QString::fromStdString(prop.value));
            prop_list.append(pm);
        }
        map.insert(QStringLiteral("properties"), prop_list);
        list.append(map);
    }

    return list;
}

void AppViewModel::setSelectionPanelVisible(bool visible) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("visible", visible);
    controller_.ExecuteCommand("ui.set_selection_panel_visible", args);
}

void AppViewModel::setSelectionToolActive(bool active) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("active", active);
    controller_.ExecuteCommand("selection.set_tool_active", args);
}

void AppViewModel::setSelectionGranularity(const QString& granularity) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("granularity", granularity.toStdString());
    controller_.ExecuteCommand("selection.set_options", args);
}

void AppViewModel::setSelectionContainment(const QString& containment) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("containment", containment.toStdString());
    controller_.ExecuteCommand("selection.set_options", args);
}

void AppViewModel::setSelectionOcclusion(const QString& occlusion) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("occlusion", occlusion.toStdString());
    controller_.ExecuteCommand("selection.set_options", args);
}

void AppViewModel::setSelectionHighlightStyle(const QString& style) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("highlight_style", style.toStdString());
    controller_.ExecuteCommand("selection.set_options", args);
}

void AppViewModel::performBoxSelect(double x0,
                                    double y0,
                                    double x1,
                                    double y1,
                                    double viewport_width,
                                    double viewport_height) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("x0", x0);
    args.SetField("y0", y0);
    args.SetField("x1", x1);
    args.SetField("y1", y1);
    args.SetField("viewport_width", viewport_width);
    args.SetField("viewport_height", viewport_height);
    controller_.ExecuteCommand("selection.box_select", args);
}

void AppViewModel::clearSelection() {
    controller_.ExecuteCommand("selection.clear");
}

void AppViewModel::setSelectionItemExpanded(const QString& key, bool expanded) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("key", key.toStdString());
    args.SetField("expanded", expanded);
    controller_.ExecuteCommand("selection.set_item_expanded", args);
}

QString AppViewModel::workingDirectoryPath() const {
    return QDir::cleanPath(QDir::currentPath());
}

QString AppViewModel::sharedLogDirectoryPath() const {
    const QString env_path = qEnvironmentVariable("ROBOT_REPLAY_SHARED_LOG_DIR").trimmed();
    if (!env_path.isEmpty()) {
        const QFileInfo env_info(env_path);
        if (env_info.exists() && env_info.isDir()) {
            return QDir::cleanPath(env_info.absoluteFilePath());
        }
    }

    auto find_copy_log_here = [](const QString& start_dir) -> QString {
        if (start_dir.isEmpty()) {
            return QString();
        }
        QDir cursor(start_dir);
        for (int depth = 0; depth < 6; ++depth) {
            const QString candidate = cursor.filePath(QStringLiteral("COPY_LOG_HERE"));
            const QFileInfo info(candidate);
            if (info.exists() && info.isDir()) {
                return QDir::cleanPath(info.absoluteFilePath());
            }
            if (!cursor.cdUp()) {
                break;
            }
        }
        return QString();
    };

    const QString from_cwd = find_copy_log_here(QDir::currentPath());
    if (!from_cwd.isEmpty()) {
        return from_cwd;
    }

    const QString from_app = find_copy_log_here(QCoreApplication::applicationDirPath());
    if (!from_app.isEmpty()) {
        return from_app;
    }

    if (!env_path.isEmpty()) {
        return QDir::cleanPath(env_path);
    }
    return QDir::cleanPath(QDir::currentPath() + QStringLiteral("/COPY_LOG_HERE"));
}

QVariantMap AppViewModel::browseDirectory(const QString& path,
                                          bool show_files,
                                          bool show_hidden,
                                          const QString& sort_field,
                                          bool sort_ascending) const {
    QString resolved = path.trimmed();
    if (resolved.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive)) {
        const QString local = QUrl(resolved).toLocalFile();
        if (!local.isEmpty()) {
            resolved = local;
        }
    }
    if (resolved == QStringLiteral("~")) {
        resolved = QDir::homePath();
    } else if (resolved.startsWith(QStringLiteral("~/")) ||
               resolved.startsWith(QStringLiteral("~\\"))) {
        resolved = QDir::homePath() + resolved.mid(1);
    }
    if (resolved.isEmpty()) {
        resolved = workingDirectoryPath();
    }

    QVariantMap result;
    const QFileInfo dir_info(resolved);
    if (!dir_info.exists() || !dir_info.isDir()) {
        result.insert(QStringLiteral("ok"), false);
        result.insert(QStringLiteral("error"),
                      QStringLiteral("Directory not found: ") + resolved);
        result.insert(QStringLiteral("currentPath"), resolved);
        result.insert(QStringLiteral("parentPath"), QString());
        result.insert(QStringLiteral("canGoUp"), false);
        result.insert(QStringLiteral("entries"), QVariantList{});
        result.insert(QStringLiteral("dirCount"), 0);
        result.insert(QStringLiteral("fileCount"), 0);
        result.insert(QStringLiteral("totalFileCount"), 0);
        return result;
    }

    const QDir dir(dir_info.absoluteFilePath());
    const QString current_path = QDir::cleanPath(dir.absolutePath());

    QString parent_path;
    bool can_go_up = false;
    QDir parent_dir(current_path);
    if (parent_dir.cdUp()) {
        const QString candidate = QDir::cleanPath(parent_dir.absolutePath());
        if (candidate != current_path) {
            parent_path = candidate;
            can_go_up = true;
        }
    }

    // 统一扫描目录与文件，确保跨平台隐藏文件规则一致（含 Unix dotfile）
    QDir::Filters all_filters = QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot;
    if (show_hidden) {
        all_filters |= QDir::Hidden;
    }
    const QFileInfoList raw_entries = dir.entryInfoList(all_filters, QDir::NoSort);

    struct DirEntryRow {
        QString name;
        QString path;
        QString type_label;
        QString modified_text;
        qint64 modified_ms = 0;
        bool is_dir = false;
        bool is_hidden = false;
    };

    std::vector<DirEntryRow> rows;
    rows.reserve(static_cast<size_t>(raw_entries.size()));
    int dir_count = 0;
    int file_count = 0;
    int total_file_count = 0;

    for (const QFileInfo& info : raw_entries) {
        const QString name = info.fileName();
        const bool is_hidden = info.isHidden() || name.startsWith(QLatin1Char('.'));
        if (!show_hidden && is_hidden) {
            continue;
        }
        const bool is_dir = info.isDir();
        if (!is_dir) {
            ++total_file_count;
            if (!show_files) {
                continue;
            }
            ++file_count;
        } else {
            ++dir_count;
        }

        DirEntryRow row;
        row.name = name;
        row.path = QDir::cleanPath(info.absoluteFilePath());
        row.is_dir = is_dir;
        row.is_hidden = is_hidden;
        if (is_dir) {
            row.type_label = QStringLiteral("Folder");
        } else {
            const QString suffix = info.suffix().trimmed();
            row.type_label = suffix.isEmpty()
                                 ? QStringLiteral("File")
                                 : (suffix.toUpper() + QStringLiteral(" File"));
        }
        const QDateTime modified = info.lastModified();
        row.modified_ms = modified.isValid() ? modified.toMSecsSinceEpoch() : 0;
        row.modified_text = modified.isValid()
                                ? modified.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                                : QStringLiteral("--");
        rows.push_back(std::move(row));
    }

    const QString field = sort_field.trimmed().toLower();
    std::stable_sort(rows.begin(), rows.end(), [&](const DirEntryRow& a, const DirEntryRow& b) {
        int primary = 0;
        if (field == QStringLiteral("type")) {
            primary = QString::compare(a.type_label, b.type_label, Qt::CaseInsensitive);
        } else if (field == QStringLiteral("modified")) {
            if (a.modified_ms < b.modified_ms) {
                primary = -1;
            } else if (a.modified_ms > b.modified_ms) {
                primary = 1;
            }
        } else {
            primary = QString::compare(a.name, b.name, Qt::CaseInsensitive);
            if (primary == 0) {
                primary = QString::compare(a.name, b.name, Qt::CaseSensitive);
            }
        }

        if (primary != 0) {
            return sort_ascending ? (primary < 0) : (primary > 0);
        }
        const int tie = QString::compare(a.name, b.name, Qt::CaseInsensitive);
        if (tie != 0) {
            return tie < 0;
        }
        return QString::compare(a.name, b.name, Qt::CaseSensitive) < 0;
    });

    QVariantList entries;
    entries.reserve(static_cast<qsizetype>(rows.size()));
    for (const DirEntryRow& row : rows) {
        QVariantMap item;
        item.insert(QStringLiteral("name"), row.name);
        item.insert(QStringLiteral("path"), row.path);
        item.insert(QStringLiteral("typeLabel"), row.type_label);
        item.insert(QStringLiteral("modifiedMs"), row.modified_ms);
        item.insert(QStringLiteral("modifiedText"), row.modified_text);
        item.insert(QStringLiteral("isDir"), row.is_dir);
        item.insert(QStringLiteral("isHidden"), row.is_hidden);
        entries.push_back(std::move(item));
    }

    result.insert(QStringLiteral("ok"), true);
    result.insert(QStringLiteral("error"), QString());
    result.insert(QStringLiteral("currentPath"), current_path);
    result.insert(QStringLiteral("parentPath"), parent_path);
    result.insert(QStringLiteral("canGoUp"), can_go_up);
    result.insert(QStringLiteral("entries"), entries);
    result.insert(QStringLiteral("dirCount"), dir_count);
    result.insert(QStringLiteral("fileCount"), file_count);
    result.insert(QStringLiteral("totalFileCount"), total_file_count);
    return result;
}

}  // namespace robot_replay
