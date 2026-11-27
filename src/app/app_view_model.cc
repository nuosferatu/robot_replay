#include "app/app_view_model.h"

#include <cmath>

#include <QUrl>
#include <QVariantMap>

#include "app/platform_window.h"

namespace robot_replay {

namespace {

constexpr int PLAYBACK_TICK_INTERVAL_MS = 20;
constexpr size_t MAX_VISIBLE_LOGS_IN_PANEL = 160;

QStringList MergeUnique(QStringList base, const QString& must_include) {
    if (!must_include.isEmpty() && !base.contains(must_include)) {
        base.prepend(must_include);
    }
    return base;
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
      applied_icon_style_(controller.GetState().icon_style) {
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

        ++scene_revision_;
        SyncPlaybackTimer();
        emit stateChanged();
    });
}

AppViewModel::~AppViewModel() {
    playback_timer_.stop();
    controller_.RemoveStateListener(listener_id_);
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
        if (r.kind == RendererKind::LogView && r.enabled) {
            return true;
        }
    }
    return false;
}

bool AppViewModel::SettingsWindowOpen() const {
    return controller_.GetState().settings_window_open;
}

QString AppViewModel::ActiveWorkspace() const {
    return QString::fromStdString(controller_.GetState().active_workspace);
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
    if (!pb.has_data) {
        return QString();
    }

    const QString load_tag = pb.loading_finished ? QStringLiteral("Loaded") : QStringLiteral("Loading");
    const qint64 span_ms = pb.loaded_end_ts_ms - pb.start_ts_ms;
    return QStringLiteral("%1 (%2 ms)").arg(load_tag).arg(span_ms);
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
        QVariantMap item;
        item.insert(QStringLiteral("id"), QString::fromStdString(r.id));
        item.insert(QStringLiteral("kind"), QString::fromStdString(RendererKindToString(r.kind)));
        item.insert(QStringLiteral("name"), QString::fromStdString(r.name));
        item.insert(QStringLiteral("enabled"), r.enabled);
        item.insert(QStringLiteral("expanded"), r.expanded);
        item.insert(QStringLiteral("canMoveUp"), idx > 0);
        item.insert(QStringLiteral("canMoveDown"), idx + 1 < renderers.size());
        item.insert(
            QStringLiteral("topic"),
            r.topic.empty() ? QStringLiteral("None") : QString::fromStdString(r.topic)
        );
        item.insert(
            QStringLiteral("syncPoseType"),
            r.sync_pose_type.empty() ? QStringLiteral("None")
                                     : QString::fromStdString(r.sync_pose_type)
        );
        item.insert(
            QStringLiteral("syncPoseTopic"),
            r.sync_pose_topic.empty() ? QStringLiteral("None")
                                      : QString::fromStdString(r.sync_pose_topic)
        );
        item.insert(QStringLiteral("colorName"), QString::fromStdString(r.color_name));
        item.insert(QStringLiteral("pointSize"), static_cast<double>(r.point_size));
        item.insert(QStringLiteral("gridResolution"), r.grid_resolution);
        item.insert(QStringLiteral("gridSubdivisions"), r.grid_subdivisions);
        item.insert(QStringLiteral("gridMajorCells"), r.grid_major_cells);
        item.insert(QStringLiteral("axesStyle"), QString::fromStdString(r.axes_style));
        item.insert(QStringLiteral("axisXColor"), QString::fromStdString(r.axis_x_color));
        item.insert(QStringLiteral("axisYColor"), QString::fromStdString(r.axis_y_color));
        item.insert(QStringLiteral("axisZColor"), QString::fromStdString(r.axis_z_color));

        // 收集当前动态已出现且匹配该渲染器类型的 Topic 列表（始终以 None 开头）
        QStringList avail_topics;
        if (r.kind == RendererKind::PointCloud || r.kind == RendererKind::Pose ||
            r.kind == RendererKind::LogView) {
            avail_topics.append(QStringLiteral("None"));
            if (r.kind == RendererKind::Pose) {
                for (const auto& t : store.ListTopicsByType(DataType::Pose2D)) {
                    avail_topics.append(QString::fromStdString(t));
                }
                for (const auto& t : store.ListTopicsByType(DataType::Pose3D)) {
                    avail_topics.append(QString::fromStdString(t));
                }
            } else {
                const DataType expected = ExpectedDataTypeForRenderer(r.kind);
                for (const auto& t : store.ListTopicsByType(expected)) {
                    avail_topics.append(QString::fromStdString(t));
                }
            }
            if (!r.topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(r.topic));
            }
        }
        item.insert(QStringLiteral("availableTopics"), avail_topics);

        // 仅点云渲染器暴露两级同步配置：
        // 1) supportedSyncPoseTypes：严格来自点云预定义支持的 Pose 类型表；
        // 2) availableSyncPoseTopics：仅动态列出严格匹配当前选定唯一 sync_pose_type 的 Topic。
        QStringList supported_pose_types;
        QStringList sync_topics;
        if (r.kind == RendererKind::PointCloud) {
            supported_pose_types.append(QStringLiteral("None"));
            for (DataType dt : ListSupportedSyncPoseTypes(DataType::PointCloud3D)) {
                supported_pose_types.append(QString::fromStdString(DataTypeToString(dt)));
            }

            sync_topics.append(QStringLiteral("None"));
            DataType selected_pose_type = DataType::Unknown;
            if (!r.sync_pose_type.empty() &&
                TryParseDataType(r.sync_pose_type, selected_pose_type)) {
                for (const auto& t : store.ListTopicsByType(selected_pose_type)) {
                    sync_topics.append(QString::fromStdString(t));
                }
            }
            if (!r.sync_pose_topic.empty()) {
                sync_topics = MergeUnique(sync_topics, QString::fromStdString(r.sync_pose_topic));
            }
        }
        item.insert(QStringLiteral("supportedSyncPoseTypes"), supported_pose_types);
        item.insert(QStringLiteral("availableSyncPoseTopics"), sync_topics);

        list.append(item);
    }

    return list;
}

QVariantList AppViewModel::VisibleLogsModel() const {
    QVariantList list;
    const auto& pb = controller_.Playback().GetState();
    if (!pb.has_data) {
        return list;
    }

    // 找到首个启用的 LogView 渲染器所绑定的 Topic
    std::string active_log_topic;
    for (const auto& r : controller_.GetState().renderers) {
        if (r.kind == RendererKind::LogView && r.enabled && !r.topic.empty()) {
            active_log_topic = r.topic;
            break;
        }
    }
    if (active_log_topic.empty()) {
        return list;
    }

    const auto logs = controller_.Playback().Store().QueryLogsUpTo(
        active_log_topic, pb.current_ts_ms, MAX_VISIBLE_LOGS_IN_PANEL);

    for (const auto& rec : logs) {
        const auto* payload = dynamic_cast<const TextLogPayload*>(rec.payload.get());
        if (payload == nullptr) {
            continue;
        }

        QVariantMap row;
        row.insert(QStringLiteral("tsMs"), static_cast<double>(rec.data_ts_ms));
        row.insert(QStringLiteral("relMs"), static_cast<double>(rec.data_ts_ms - pb.start_ts_ms));
        row.insert(QStringLiteral("level"), QString::fromStdString(payload->level));
        row.insert(QStringLiteral("source"), QString::fromStdString(payload->source));
        row.insert(QStringLiteral("message"), QString::fromStdString(payload->message));
        list.append(row);
    }

    return list;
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

void AppViewModel::resetCamera() {
    controller_.ExecuteCommand("viewport.reset_camera");
}

void AppViewModel::saveDefaultCamera() {
    controller_.ExecuteCommand("viewport.save_default_camera");
}

void AppViewModel::clearTrace() {
    controller_.ExecuteCommand("system.clear_trace");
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

void AppViewModel::configureWindow(QWindow* window, bool only_close_button) const {
    ConfigureNativeWindow(window, only_close_button);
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

void AppViewModel::closeLogPanel() {
    for (const auto& r : controller_.GetState().renderers) {
        if (r.kind == RendererKind::LogView && r.enabled) {
            setRendererEnabled(QString::fromStdString(r.id), false);
        }
    }
}

}  // namespace robot_replay
