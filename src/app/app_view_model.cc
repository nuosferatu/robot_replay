#include "app/app_view_model.h"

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
#include <algorithm>
#include <cmath>
#include <set>
#include <string_view>
#include <unordered_set>

#include "app/log_list_model.h"
#include "app/platform_window.h"
#include "core/storage/path_utf8.h"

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
            base.insert(it.key(),
                        MergeVariantMaps(base.value(it.key()).toMap(), it.value().toMap()));
        } else {
            base.insert(it.key(), it.value());
        }
    }
    return base;
}

// 从内置资源配置文件 :/ui_config/tooltips.json 加载全量提示，按语言叠加载中文提示词典，
// 并支持配置目录下同名文件覆盖
QVariantMap LoadTooltipsCatalog(const std::filesystem::path& config_dir_path, UiLanguage language) {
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

    if (language == UiLanguage::ZhCn) {
        QVariantMap zh_overlay;
        if (load_json_map(QStringLiteral(":/ui_config/tooltips_zh_CN.json"), zh_overlay)) {
            catalog = MergeVariantMaps(std::move(catalog), zh_overlay);
        }
    }

    const QString primary_config_dir =
        config_dir_path.empty()
            ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
            : QString::fromStdString(PathToUtf8(config_dir_path));
    if (!primary_config_dir.isEmpty()) {
        QVariantMap user_override;
        if (load_json_map(QDir(primary_config_dir).filePath(QStringLiteral("tooltips.json")),
                          user_override)) {
            catalog = MergeVariantMaps(std::move(catalog), user_override);
        }
        if (language == UiLanguage::ZhCn) {
            QVariantMap user_zh_override;
            if (load_json_map(
                    QDir(primary_config_dir).filePath(QStringLiteral("tooltips_zh_CN.json")),
                    user_zh_override)) {
                catalog = MergeVariantMaps(std::move(catalog), user_zh_override);
            }
        }
    }
    return catalog;
}

QString LocalizeStatusMessage(const std::string& raw, UiLanguage language) {
    if (language != UiLanguage::ZhCn || raw.empty()) {
        return QString::fromStdString(raw);
    }
    if (raw == "Directory selected") {
        return QStringLiteral("已选择目录");
    }
    if (raw == "Layout saved") {
        return QStringLiteral("布局已保存");
    }
    if (raw == "Layout reverted") {
        return QStringLiteral("布局已撤销");
    }
    if (raw == "Playing") {
        return QStringLiteral("播放中");
    }
    if (raw == "Paused") {
        return QStringLiteral("已暂停");
    }
    if (raw == "Stopped") {
        return QStringLiteral("已停止");
    }
    if (raw == "Selection empty") {
        return QStringLiteral("选区为空");
    }
    constexpr std::string_view WS_PREFIX = "Workspace: ";
    if (raw.rfind(WS_PREFIX, 0) == 0) {
        return QStringLiteral("工作区: ") + QString::fromStdString(raw.substr(WS_PREFIX.size()));
    }
    constexpr std::string_view SEL_PREFIX = "Selected ";
    constexpr std::string_view OBJ_SUFFIX = " object(s)";
    constexpr std::string_view ELEM_SUFFIX = " element(s)";
    if (raw.rfind(SEL_PREFIX, 0) == 0) {
        if (raw.size() > SEL_PREFIX.size() + OBJ_SUFFIX.size() &&
            raw.compare(raw.size() - OBJ_SUFFIX.size(), OBJ_SUFFIX.size(), OBJ_SUFFIX) == 0) {
            const std::string count_str =
                raw.substr(SEL_PREFIX.size(), raw.size() - SEL_PREFIX.size() - OBJ_SUFFIX.size());
            return QStringLiteral("已选中 %1 个对象").arg(QString::fromStdString(count_str));
        }
        if (raw.size() > SEL_PREFIX.size() + ELEM_SUFFIX.size() &&
            raw.compare(raw.size() - ELEM_SUFFIX.size(), ELEM_SUFFIX.size(), ELEM_SUFFIX) == 0) {
            const std::string count_str =
                raw.substr(SEL_PREFIX.size(), raw.size() - SEL_PREFIX.size() - ELEM_SUFFIX.size());
            return QStringLiteral("已选中 %1 个元素").arg(QString::fromStdString(count_str));
        }
    }
    return QString::fromStdString(raw);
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
    if (const auto* occ = dynamic_cast<const OccupancyMap3DRendererConfig*>(&r)) {
        return occ->topic;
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

AppViewModel::AppViewModel(AppController& controller, QString ui_font_family,
                           QString mono_font_family, QObject* parent)
    : AppViewModel(controller,
                   LoadedFontFamilies{
                       ui_font_family.isEmpty() ? QStringLiteral("Sarasa UI SC")
                                                : std::move(ui_font_family),
                       mono_font_family.isEmpty() ? QStringLiteral("Maple Mono CN")
                                                  : std::move(mono_font_family),
                       {},
                       {}},
                   parent) {}

AppViewModel::AppViewModel(AppController& controller, LoadedFontFamilies loaded_fonts,
                           QObject* parent)
    : QObject(parent),
      controller_(controller),
      loaded_fonts_(std::move(loaded_fonts)),
      ui_font_family_(loaded_fonts_.ResolveUiFamily(
          QString::fromStdString(controller.GetState().ui_font))),
      mono_font_family_(loaded_fonts_.ResolveMonoFamily(
          QString::fromStdString(controller.GetState().mono_font))),
      tooltips_catalog_(LoadTooltipsCatalog(controller.ConfigDir(), controller.GetState().language)),
      applied_icon_style_(controller.GetState().icon_style),
      applied_theme_mode_(controller.GetState().theme),
      applied_language_(controller.GetState().language),
      applied_ui_font_(controller.GetState().ui_font),
      applied_mono_font_(controller.GetState().mono_font),
      applied_ui_font_size_(controller.GetState().ui_font_size),
      applied_mono_font_size_(controller.GetState().mono_font_size) {
    ApplyDefaultApplicationFont(ui_font_family_, applied_ui_font_size_);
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
            ApplyApplicationIconStyle(QStringLiteral(":/icons/robot-replay.png"),
                                      applied_icon_style_ == IconStyle::Rounded);
        }

        bool need_window_repaint = false;
        if (state.theme != applied_theme_mode_) {
            applied_theme_mode_ = state.theme;
            ApplyPlatformThemeMode(applied_theme_mode_);
            need_window_repaint = true;
        }
        if (state.language != applied_language_) {
            applied_language_ = state.language;
            tooltips_catalog_ = LoadTooltipsCatalog(controller_.ConfigDir(), applied_language_);
        }
        if (state.ui_font != applied_ui_font_ ||
            state.ui_font_size != applied_ui_font_size_) {
            applied_ui_font_ = state.ui_font;
            applied_ui_font_size_ = state.ui_font_size;
            ui_font_family_ = loaded_fonts_.ResolveUiFamily(
                QString::fromStdString(applied_ui_font_));
            ApplyDefaultApplicationFont(ui_font_family_, applied_ui_font_size_);
            need_window_repaint = true;
        }
        if (state.mono_font != applied_mono_font_) {
            applied_mono_font_ = state.mono_font;
            mono_font_family_ = loaded_fonts_.ResolveMonoFamily(
                QString::fromStdString(applied_mono_font_));
            need_window_repaint = true;
        }
        if (state.mono_font_size != applied_mono_font_size_) {
            applied_mono_font_size_ = state.mono_font_size;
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
        const bool selection_items_dirty =
            (state.selection.revision != applied_selection_revision_);
        if (selection_items_dirty) {
            applied_selection_revision_ = state.selection.revision;
        }
        emit stateChanged();
        if (selection_items_dirty) {
            emit selectionItemsChanged();
        }

        // 切换主题或关闭模态设置窗后，跨 Cocoa 外观事务周期强制重绘所有可见
        // QQuickWindow，防止黑/白屏滞后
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

QString AppViewModel::CanvasScaleString() const {
    return QString::fromStdString(CanvasScaleToString(controller_.GetState().canvas_scale));
}

double AppViewModel::CanvasScaleFactor() const {
    return CanvasScaleToFactor(controller_.GetState().canvas_scale);
}

QString AppViewModel::LanguageString() const {
    return QString::fromStdString(UiLanguageToString(controller_.GetState().language));
}

QString AppViewModel::AsyncLoadModeString() const {
    return QString::fromStdString(AsyncLoadModeToString(controller_.GetState().async_load_mode));
}

QString AppViewModel::UiFontId() const {
    return QString::fromStdString(controller_.GetState().ui_font);
}

QString AppViewModel::MonoFontId() const {
    return QString::fromStdString(controller_.GetState().mono_font);
}

int AppViewModel::UiFontSize() const {
    return controller_.GetState().ui_font_size;
}

int AppViewModel::MonoFontSize() const {
    return controller_.GetState().mono_font_size;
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

int AppViewModel::LayoutRevision() const {
    return static_cast<int>(controller_.GetState().layout_revision);
}

QStringList AppViewModel::LeftSidebarPanels() const {
    QStringList list;
    for (const auto& slot : controller_.GetState().left_sidebar.panels) {
        if (!slot.id.empty()) {
            list.append(QString::fromStdString(slot.id));
        }
    }
    return list;
}

QVariantMap AppViewModel::LeftSidebarWeights() const {
    QVariantMap map;
    for (const auto& slot : controller_.GetState().left_sidebar.panels) {
        if (!slot.id.empty()) {
            map.insert(QString::fromStdString(slot.id), slot.weight);
        }
    }
    return map;
}

QStringList AppViewModel::RightSidebarPanels() const {
    QStringList list;
    for (const auto& slot : controller_.GetState().right_sidebar.panels) {
        if (!slot.id.empty()) {
            list.append(QString::fromStdString(slot.id));
        }
    }
    return list;
}

QVariantMap AppViewModel::RightSidebarWeights() const {
    QVariantMap map;
    for (const auto& slot : controller_.GetState().right_sidebar.panels) {
        if (!slot.id.empty()) {
            map.insert(QString::fromStdString(slot.id), slot.weight);
        }
    }
    return map;
}

QString AppViewModel::TracksGroupBy() const {
    return QString::fromStdString(controller_.GetState().tracks_group_by);
}

bool AppViewModel::CameraExpanded() const {
    return controller_.GetState().camera_expanded;
}

bool AppViewModel::DebugPanelVisible() const {
    return controller_.GetState().debug_panel_visible;
}

bool AppViewModel::SelectionPanelVisible() const {
    return controller_.GetState().selection_panel_visible;
}

bool AppViewModel::LogPanelVisible() const {
    return controller_.GetState().logs_panel_visible;
}

bool AppViewModel::DetailsPanelVisible() const {
    return controller_.GetState().details_panel_visible;
}

bool AppViewModel::ImagesPanelVisible() const {
    return controller_.GetState().images_panel_visible;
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
    static constexpr RendererKind RENDERER_GROUP_ORDER[] = {
        RendererKind::PointCloud,    RendererKind::MultiTofPoints, RendererKind::MultiLaser,
        RendererKind::Pose2D,        RendererKind::Pose3D,         RendererKind::Path,
        RendererKind::MarkerArray,   RendererKind::OccupancyMap3D, RendererKind::LogView,
        RendererKind::Details,       RendererKind::Images,
    };

    static constexpr DataType DATA_TYPE_GROUP_ORDER[] = {
        DataType::PointCloud3D,   DataType::MultiTofPoints, DataType::StereoPoints,
        DataType::MultiLaser,     DataType::Pose2D,         DataType::Pose3D,
        DataType::GyroOdo,        DataType::Path,           DataType::MarkerArray,
        DataType::OccupancyMap3D, DataType::TextLog,        DataType::Details,
        DataType::Images,
    };

    auto data_type_display_label = [](DataType dt) -> std::string {
        switch (dt) {
            case DataType::PointCloud3D:
                return "PointCloud3D";
            case DataType::MultiTofPoints:
                return "MultiTofPoints";
            case DataType::StereoPoints:
                return "StereoPoints";
            case DataType::MultiLaser:
                return "MultiLaser";
            case DataType::Pose2D:
                return "Pose2D";
            case DataType::Pose3D:
                return "Pose3D";
            case DataType::GyroOdo:
                return "GyroOdo";
            case DataType::Path:
                return "Path";
            case DataType::MarkerArray:
                return "MarkerArray";
            case DataType::OccupancyMap3D:
                return "OccupancyMap3D";
            case DataType::TextLog:
                return "TextLog";
            case DataType::Details:
                return "Details";
            case DataType::Images:
                return "Images";
            case DataType::Unknown:
                return "Unknown";
        }
        return "Unknown";
    };

    const auto& state = controller_.GetState();
    const auto& store = controller_.Playback().Store();
    const auto& staging = controller_.Playback().StagingQueue();
    const WorldSnapshot& snap = controller_.Playback().GetCurrentSnapshot();

    auto has_topic_in_storage = [&](DataType dt, const std::string& topic) -> bool {
        const auto stored = store.ListTopicsByType(dt);
        if (std::find(stored.begin(), stored.end(), topic) != stored.end()) {
            return true;
        }
        return !staging.ListUniqueTimestamps(dt, topic).empty();
    };

    auto resolve_track_data_type = [&](RendererKind kind, const std::string& topic) -> DataType {
        const DataType primary = ExpectedDataTypeForRenderer(kind);
        if (kind == RendererKind::PointCloud) {
            const bool in_pc = has_topic_in_storage(DataType::PointCloud3D, topic);
            const bool in_stereo = has_topic_in_storage(DataType::StereoPoints, topic);
            if (!in_pc && in_stereo) {
                return DataType::StereoPoints;
            }
        } else if (kind == RendererKind::Pose2D) {
            const bool in_p2 = has_topic_in_storage(DataType::Pose2D, topic);
            const bool in_gyro = has_topic_in_storage(DataType::GyroOdo, topic);
            if (!in_p2 && in_gyro) {
                return DataType::GyroOdo;
            }
        }
        return primary;
    };

    auto make_topic_row = [&](RendererKind kind, DataType topic_dt, const std::string& group_key,
                              const std::string& topic) {
        TrackRowDescriptor topic_row;
        topic_row.is_group = false;
        topic_row.renderer_kind = kind;
        topic_row.data_type = topic_dt;
        topic_row.group_key = group_key;
        topic_row.label = topic;
        topic_row.topic = topic;
        if (snap.valid) {
            const TopicSlice* slice = snap.FindTopic(topic_dt, topic);
            if (slice != nullptr && !slice->expired_by_decay && !slice->records_at_ts.empty()) {
                topic_row.has_matched_slice = true;
                topic_row.matched_ts_ms = slice->matched_ts_ms;
            }
        }
        return topic_row;
    };

    std::vector<TrackRowDescriptor> rows;

    // 1) 按渲染器分组（默认）
    const std::string& tracks_group_by = state.tracks_group_by;
    if (tracks_group_by == "renderer") {
        for (RendererKind kind : RENDERER_GROUP_ORDER) {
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

            const std::string group_key = RendererKindToString(kind);
            const DataType expected_dt = ExpectedDataTypeForRenderer(kind);

            TrackRowDescriptor group_row;
            group_row.is_group = true;
            group_row.renderer_kind = kind;
            group_row.data_type = expected_dt;
            group_row.group_key = group_key;
            group_row.label = DefaultDisplayNameForRenderer(kind);
            group_row.topic_count = static_cast<int>(topics.size());
            rows.push_back(std::move(group_row));

            for (const auto& topic : topics) {
                const DataType topic_dt = resolve_track_data_type(kind, topic);
                rows.push_back(make_topic_row(kind, topic_dt, group_key, topic));
            }
        }
        return rows;
    }

    // 收集所有已启用渲染器对应的 (DataType, topic, RendererKind) 去重列表
    struct EnabledTrackEntry {
        RendererKind kind = RendererKind::PointCloud;
        DataType data_type = DataType::Unknown;
        std::string topic;
    };
    std::vector<EnabledTrackEntry> entries;
    std::set<std::pair<DataType, std::string>> seen_typed_topics;
    for (RendererKind kind : RENDERER_GROUP_ORDER) {
        for (const auto& r : state.renderers) {
            if (!r || !r->enabled || r->Kind() != kind) {
                continue;
            }
            const std::string topic = ExtractRendererTopic(*r);
            if (topic.empty()) {
                continue;
            }
            const DataType dt = resolve_track_data_type(kind, topic);
            if (seen_typed_topics.insert({dt, topic}).second) {
                entries.push_back(EnabledTrackEntry{kind, dt, topic});
            }
        }
    }

    // 2) 不分组：直接平铺列出所有已启用 Topic 轨道
    if (tracks_group_by == "none") {
        rows.reserve(entries.size());
        for (const auto& entry : entries) {
            rows.push_back(make_topic_row(entry.kind, entry.data_type, std::string(), entry.topic));
        }
        return rows;
    }

    // 3) 按数据类型分组
    for (DataType dt : DATA_TYPE_GROUP_ORDER) {
        std::vector<const EnabledTrackEntry*> group_entries;
        for (const auto& entry : entries) {
            if (entry.data_type == dt) {
                group_entries.push_back(&entry);
            }
        }
        if (group_entries.empty()) {
            continue;
        }

        const std::string group_key = DataTypeToString(dt);
        TrackRowDescriptor group_row;
        group_row.is_group = true;
        group_row.renderer_kind = group_entries.front()->kind;
        group_row.data_type = dt;
        group_row.group_key = group_key;
        group_row.label = data_type_display_label(dt);
        group_row.topic_count = static_cast<int>(group_entries.size());
        rows.push_back(std::move(group_row));

        for (const EnabledTrackEntry* entry : group_entries) {
            rows.push_back(make_topic_row(entry->kind, entry->data_type, group_key, entry->topic));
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
        item.insert(QStringLiteral("dataType"),
                    QString::fromStdString(DataTypeToString(r.data_type)));
        item.insert(QStringLiteral("groupKey"), QString::fromStdString(r.group_key));
        item.insert(QStringLiteral("label"), QString::fromStdString(r.label));
        item.insert(QStringLiteral("topic"), QString::fromStdString(r.topic));
        item.insert(QStringLiteral("topicCount"), r.topic_count);
        item.insert(QStringLiteral("hasMatchedSlice"), r.has_matched_slice);
        item.insert(QStringLiteral("matchedTsMs"), static_cast<double>(r.matched_ts_ms));
        list.append(item);
    }
    return list;
}

void AppViewModel::setTracksGroupBy(const QString& mode) {
    const QString lowered = mode.trimmed().toLower();
    std::string normalized = "renderer";
    if (lowered == QStringLiteral("data_type") || lowered == QStringLiteral("data type")) {
        normalized = "data_type";
    } else if (lowered == QStringLiteral("none")) {
        normalized = "none";
    }
    if (controller_.GetState().tracks_group_by == normalized) {
        return;
    }
    JsonValue args = JsonValue::MakeObject();
    args.SetField("group_by", normalized);
    controller_.ExecuteCommand("ui.set_tracks_group_by", args);
}

void AppViewModel::MarkTrackOccupiedPixels(DataType data_type, const std::string& topic,
                                           int64_t start_ts_ms, int64_t end_ts_ms, int pixel_bins,
                                           std::vector<uint8_t>& occupied) const {
    if (pixel_bins <= 0 || topic.empty()) {
        return;
    }
    controller_.Playback().Store().MarkOccupiedPixels(data_type, topic, start_ts_ms, end_ts_ms,
                                                      pixel_bins, occupied);
    controller_.Playback().StagingQueue().MarkOccupiedPixels(data_type, topic, start_ts_ms,
                                                             end_ts_ms, pixel_bins, occupied);
}

void AppViewModel::MarkTrackOccupiedPixelsByStage(DataType data_type, const std::string& topic,
                                                  int64_t start_ts_ms, int64_t end_ts_ms,
                                                  int pixel_bins,
                                                  std::vector<uint8_t>& store_occupied,
                                                  std::vector<uint8_t>& staging_occupied) const {
    if (pixel_bins <= 0 || topic.empty()) {
        return;
    }
    controller_.Playback().Store().MarkOccupiedPixels(data_type, topic, start_ts_ms, end_ts_ms,
                                                      pixel_bins, store_occupied);
    controller_.Playback().StagingQueue().MarkOccupiedPixels(
        data_type, topic, start_ts_ms, end_ts_ms, pixel_bins, staging_occupied);
}

std::optional<int64_t> AppViewModel::FindNearestTrackTimestamp(DataType data_type,
                                                               const std::string& topic,
                                                               int64_t target_ts_ms,
                                                               int64_t min_ts_ms,
                                                               int64_t max_ts_ms) const {
    if (topic.empty() || max_ts_ms < min_ts_ms) {
        return std::nullopt;
    }

    const auto store_hit = controller_.Playback().Store().FindNearestTimestamp(
        data_type, topic, target_ts_ms, min_ts_ms, max_ts_ms);
    const auto staging_hit = controller_.Playback().StagingQueue().FindNearestTimestamp(
        data_type, topic, target_ts_ms, min_ts_ms, max_ts_ms);

    if (store_hit.has_value() && staging_hit.has_value()) {
        const int64_t store_dist = std::llabs(*store_hit - target_ts_ms);
        const int64_t staging_dist = std::llabs(*staging_hit - target_ts_ms);
        return (staging_dist < store_dist) ? staging_hit : store_hit;
    }
    return store_hit.has_value() ? store_hit : staging_hit;
}

QVariantMap AppViewModel::queryTrackItemDetail(const QString& data_type_str, const QString& topic_q,
                                               double ts_ms) const {
    QVariantMap result;
    result.insert(QStringLiteral("valid"), false);

    DataType data_type = DataType::Unknown;
    const std::string topic = topic_q.toStdString();
    if (!TryParseDataType(data_type_str.toStdString(), data_type) || topic.empty()) {
        return result;
    }

    const int64_t query_ts = static_cast<int64_t>(std::llround(ts_ms));
    std::vector<DataRecord> records =
        controller_.Playback().Store().QueryRecordsAtTimestamp(data_type, topic, query_ts);
    auto staged =
        controller_.Playback().StagingQueue().QueryRecordsAtTimestamp(data_type, topic, query_ts);
    records.insert(records.end(), std::make_move_iterator(staged.begin()),
                   std::make_move_iterator(staged.end()));

    if (records.empty()) {
        return result;
    }

    auto make_field = [](const QString& key, const QString& value) {
        QVariantMap kv;
        kv.insert(QStringLiteral("key"), key);
        kv.insert(QStringLiteral("value"), value);
        return kv;
    };
    auto fmt_num = [](double v, int prec = 4) { return QString::number(v, 'f', prec); };
    auto fmt_deg = [](double rad) {
        constexpr double RAD_TO_DEG = 57.295779513082320876;
        return QStringLiteral("%1 rad (%2 deg)")
            .arg(QString::number(rad, 'f', 4))
            .arg(QString::number(rad * RAD_TO_DEG, 'f', 2));
    };

    uint64_t total_mem_bytes = 0;
    QVariantList record_views;
    record_views.reserve(static_cast<qsizetype>(records.size()));
    JsonValue json_records = JsonValue::MakeArray();

    for (size_t idx = 0; idx < records.size(); ++idx) {
        const DataRecord& rec = records[idx];
        const uint64_t payload_bytes =
            rec.payload ? static_cast<uint64_t>(rec.payload->EstimateMemoryBytes()) : 0ULL;
        total_mem_bytes += payload_bytes;
        json_records.PushBack(rec.MetaToJson());

        QVariantMap rec_map;
        rec_map.insert(QStringLiteral("index"), static_cast<int>(idx + 1));
        rec_map.insert(QStringLiteral("dataTsMs"), static_cast<double>(rec.data_ts_ms));
        rec_map.insert(QStringLiteral("arrivalTsMs"), static_cast<double>(rec.arrival_ts_ms));
        rec_map.insert(QStringLiteral("memoryText"), FormatByteSize(payload_bytes));

        QVariantList fields;
        QVariantList image_items;
        QStringList sample_lines;
        QString text_content;
        QString text_tag;

        if (rec.payload) {
            switch (rec.payload->Type()) {
                case DataType::Pose2D: {
                    const auto* p = static_cast<const Pose2DPayload*>(rec.payload.get());
                    fields.append(make_field(QStringLiteral("x"), fmt_num(p->x)));
                    fields.append(make_field(QStringLiteral("y"), fmt_num(p->y)));
                    fields.append(make_field(QStringLiteral("yaw"), fmt_deg(p->yaw_rad)));
                    break;
                }
                case DataType::Pose3D: {
                    const auto* p = static_cast<const Pose3DPayload*>(rec.payload.get());
                    fields.append(
                        make_field(QStringLiteral("position"),
                                   QStringLiteral("(%1, %2, %3)")
                                       .arg(fmt_num(p->x), fmt_num(p->y), fmt_num(p->z))));
                    fields.append(make_field(
                        QStringLiteral("quaternion"),
                        QStringLiteral("(%1, %2, %3, %4)")
                            .arg(fmt_num(p->qx), fmt_num(p->qy), fmt_num(p->qz), fmt_num(p->qw))));
                    break;
                }
                case DataType::GyroOdo: {
                    const auto* p = static_cast<const GyroOdoPayload*>(rec.payload.get());
                    fields.append(make_field(QStringLiteral("pose (x, y, yaw)"),
                                             QStringLiteral("(%1, %2, %3)")
                                                 .arg(fmt_num(p->pose.x), fmt_num(p->pose.y),
                                                      fmt_deg(p->pose.yaw_rad))));
                    fields.append(make_field(
                        QStringLiteral("odo_gyro_pose"),
                        QStringLiteral("(%1, %2, %3)")
                            .arg(fmt_num(p->odo_gyro_pose.x), fmt_num(p->odo_gyro_pose.y),
                                 fmt_deg(p->odo_gyro_pose.yaw_rad))));
                    fields.append(
                        make_field(QStringLiteral("revised_pose"),
                                   QStringLiteral("(%1, %2, %3)")
                                       .arg(fmt_num(p->revised_pose.x), fmt_num(p->revised_pose.y),
                                            fmt_deg(p->revised_pose.yaw_rad))));
                    fields.append(make_field(QStringLiteral("actual (v, w)"),
                                             QStringLiteral("(%1, %2)")
                                                 .arg(fmt_num(p->actual_v), fmt_num(p->actual_w))));
                    fields.append(
                        make_field(QStringLiteral("desired (v, w)"),
                                   QStringLiteral("(%1, %2)")
                                       .arg(fmt_num(p->desired_v), fmt_num(p->desired_w))));
                    fields.append(make_field(
                        QStringLiteral("wheels (L, R)"),
                        QStringLiteral("(%1, %2)").arg(p->wheel_left).arg(p->wheel_right)));
                    fields.append(make_field(
                        QStringLiteral("current (L, R)"),
                        QStringLiteral("(%1, %2)")
                            .arg(fmt_num(p->current_left, 3), fmt_num(p->current_right, 3))));
                    fields.append(make_field(
                        QStringLiteral("euler (r, p, y)"),
                        QStringLiteral("(%1, %2, %3)")
                            .arg(fmt_num(p->euler.x), fmt_num(p->euler.y), fmt_num(p->euler.z))));
                    fields.append(
                        make_field(QStringLiteral("accel (x, y, z)"),
                                   QStringLiteral("(%1, %2, %3)")
                                       .arg(fmt_num(p->acceleration.x), fmt_num(p->acceleration.y),
                                            fmt_num(p->acceleration.z))));
                    fields.append(
                        make_field(QStringLiteral("angular_vel"),
                                   QStringLiteral("(%1, %2, %3)")
                                       .arg(fmt_num(p->angular_vel.x), fmt_num(p->angular_vel.y),
                                            fmt_num(p->angular_vel.z))));
                    fields.append(
                        make_field(QStringLiteral("mcu_timestamp"),
                                   QString::number(static_cast<qulonglong>(p->mcu_timestamp))));
                    break;
                }
                case DataType::TextLog: {
                    const auto* p = static_cast<const TextLogPayload*>(rec.payload.get());
                    text_tag = QString::fromStdString(p->tag);
                    text_content = QString::fromStdString(p->content);
                    if (!p->tag.empty()) {
                        fields.append(make_field(QStringLiteral("tag"), text_tag));
                    }
                    for (const auto& [k, v] : p->fields) {
                        fields.append(
                            make_field(QString::fromStdString(k), QString::fromStdString(v)));
                    }
                    break;
                }
                case DataType::Details: {
                    const auto* p = static_cast<const DetailsPayload*>(rec.payload.get());
                    fields.append(
                        make_field(QStringLiteral("entry_count"),
                                   QString::number(static_cast<qulonglong>(p->entries.size()))));
                    for (const auto& [k, v] : p->entries) {
                        fields.append(
                            make_field(QString::fromStdString(k), QString::fromStdString(v)));
                    }
                    break;
                }
                case DataType::Images: {
                    const auto* p = static_cast<const ImagesPayload*>(rec.payload.get());
                    fields.append(
                        make_field(QStringLiteral("image_count"),
                                   QString::number(static_cast<qulonglong>(p->items.size()))));
                    for (const auto& [k, path] : p->items) {
                        const QString qkey = QString::fromStdString(k);
                        const QString qpath = QString::fromStdString(path);
                        QVariantMap img_entry;
                        img_entry.insert(QStringLiteral("key"), qkey);
                        img_entry.insert(QStringLiteral("path"), qpath);
                        img_entry.insert(QStringLiteral("imageUrl"),
                                         QUrl::fromLocalFile(qpath).toString());
                        image_items.append(img_entry);
                    }
                    break;
                }
                case DataType::PointCloud3D: {
                    const auto* p = static_cast<const PointCloudPayload*>(rec.payload.get());
                    fields.append(
                        make_field(QStringLiteral("point_count"),
                                   QString::number(static_cast<qulonglong>(p->points.size()))));
                    if (!p->points.empty()) {
                        float min_x = p->points[0].x, max_x = p->points[0].x;
                        float min_y = p->points[0].y, max_y = p->points[0].y;
                        float min_z = p->points[0].z, max_z = p->points[0].z;
                        for (const auto& pt : p->points) {
                            min_x = std::min(min_x, pt.x);
                            max_x = std::max(max_x, pt.x);
                            min_y = std::min(min_y, pt.y);
                            max_y = std::max(max_y, pt.y);
                            min_z = std::min(min_z, pt.z);
                            max_z = std::max(max_z, pt.z);
                        }
                        fields.append(make_field(
                            QStringLiteral("x_range"),
                            QStringLiteral("[%1, %2]").arg(fmt_num(min_x, 3), fmt_num(max_x, 3))));
                        fields.append(make_field(
                            QStringLiteral("y_range"),
                            QStringLiteral("[%1, %2]").arg(fmt_num(min_y, 3), fmt_num(max_y, 3))));
                        fields.append(make_field(
                            QStringLiteral("z_range"),
                            QStringLiteral("[%1, %2]").arg(fmt_num(min_z, 3), fmt_num(max_z, 3))));
                        const size_t sample_n = std::min<size_t>(6, p->points.size());
                        for (size_t i = 0; i < sample_n; ++i) {
                            const auto& pt = p->points[i];
                            sample_lines.append(QStringLiteral("[%1] x=%2  y=%3  z=%4  i=%5")
                                                    .arg(i)
                                                    .arg(fmt_num(pt.x, 3), fmt_num(pt.y, 3),
                                                         fmt_num(pt.z, 3),
                                                         fmt_num(pt.intensity, 2)));
                        }
                    }
                    break;
                }
                case DataType::MultiTofPoints: {
                    const auto* p = static_cast<const MultiTofPointsPayload*>(rec.payload.get());
                    fields.append(
                        make_field(QStringLiteral("total_points"),
                                   QString::number(static_cast<qulonglong>(p->TotalPointCount()))));
                    for (size_t s = 0; s < MULTI_TOF_SENSOR_COUNT; ++s) {
                        const QString sensor_name = QString::fromStdString(
                            TofSensorIdToString(static_cast<TofSensorId>(s)));
                        if (p->sub_clouds[s].has_value()) {
                            const auto& sc = *p->sub_clouds[s];
                            fields.append(
                                make_field(sensor_name, QStringLiteral("%1 pts (exp=%2, ts=%3)")
                                                            .arg(sc.points.size())
                                                            .arg(sc.expose_time)
                                                            .arg(sc.frame_timestamp_ms)));
                            if (sample_lines.size() < 6 && !sc.points.empty()) {
                                const size_t take = std::min<size_t>(2, sc.points.size());
                                for (size_t i = 0; i < take; ++i) {
                                    const auto& pt = sc.points[i];
                                    sample_lines.append(
                                        QStringLiteral("%1[%2] (%3, %4, %5) amp=%6 conf=%7")
                                            .arg(sensor_name)
                                            .arg(i)
                                            .arg(fmt_num(pt.x, 3), fmt_num(pt.y, 3),
                                                 fmt_num(pt.z, 3))
                                            .arg(pt.amplitude)
                                            .arg(fmt_num(pt.confidence, 2)));
                                }
                            }
                        } else {
                            fields.append(make_field(sensor_name, QStringLiteral("0 pts")));
                        }
                    }
                    break;
                }
                case DataType::StereoPoints: {
                    const auto* p = static_cast<const StereoPointsPayload*>(rec.payload.get());
                    fields.append(
                        make_field(QStringLiteral("point_count"),
                                   QString::number(static_cast<qulonglong>(p->points.size()))));
                    fields.append(
                        make_field(QStringLiteral("slam_pose"),
                                   QStringLiteral("(%1, %2, %3)")
                                       .arg(fmt_num(p->slam_pose_x, 3), fmt_num(p->slam_pose_y, 3),
                                            fmt_deg(p->slam_pose_yaw_rad))));
                    fields.append(
                        make_field(QStringLiteral("odom_pose"),
                                   QStringLiteral("(%1, %2, %3)")
                                       .arg(fmt_num(p->odom_pose_x, 3), fmt_num(p->odom_pose_y, 3),
                                            fmt_deg(p->odom_pose_yaw_rad))));
                    fields.append(make_field(
                        QStringLiteral("sub_ver / pt_size"),
                        QStringLiteral("%1 / %2").arg(p->sub_version).arg(p->point_size)));
                    fields.append(
                        make_field(QStringLiteral("yaw_speed"), fmt_num(p->yaw_speed, 4)));
                    if (p->cluster_info.has_value()) {
                        fields.append(
                            make_field(QStringLiteral("clusters"),
                                       QStringLiteral("%1 (led=%2)")
                                           .arg(p->cluster_info->clusters.size())
                                           .arg(p->cluster_info->led_on ? QStringLiteral("on")
                                                                        : QStringLiteral("off"))));
                    }
                    if (p->disparity_info.has_value()) {
                        fields.append(make_field(QStringLiteral("disparity"),
                                                 QStringLiteral("%1x%2")
                                                     .arg(p->disparity_info->width)
                                                     .arg(p->disparity_info->height)));
                    }
                    const size_t sample_n = std::min<size_t>(6, p->points.size());
                    for (size_t i = 0; i < sample_n; ++i) {
                        const auto& pt = p->points[i];
                        sample_lines.append(QStringLiteral("[%1] (%2, %3, %4) cz=%5 cls=%6")
                                                .arg(i)
                                                .arg(fmt_num(pt.x, 3), fmt_num(pt.y, 3),
                                                     fmt_num(pt.z, 3), fmt_num(pt.correct_z, 3))
                                                .arg(pt.classify));
                    }
                    break;
                }
                case DataType::MultiLaser: {
                    const auto* p = static_cast<const MultiLaserPayload*>(rec.payload.get());
                    fields.append(make_field(QStringLiteral("scan_id"), QString::number(p->id)));
                    fields.append(
                        make_field(QStringLiteral("max_range"), fmt_num(p->max_range, 3)));
                    fields.append(
                        make_field(QStringLiteral("layers"),
                                   QString::number(static_cast<qulonglong>(p->scans.size()))));
                    fields.append(
                        make_field(QStringLiteral("total_beams"),
                                   QString::number(static_cast<qulonglong>(p->TotalBeamCount()))));
                    for (size_t l = 0; l < p->scans.size(); ++l) {
                        fields.append(
                            make_field(QStringLiteral("layer_%1").arg(l),
                                       QStringLiteral("%1 beams").arg(p->scans[l].size())));
                    }
                    if (!p->scans.empty() && !p->scans[0].empty()) {
                        const size_t sample_n = std::min<size_t>(6, p->scans[0].size());
                        for (size_t i = 0; i < sample_n; ++i) {
                            const auto& b = p->scans[0][i];
                            sample_lines.append(QStringLiteral("L0[%1] rho=%2 theta=%3 int=%4")
                                                    .arg(i)
                                                    .arg(fmt_num(b.rho, 3), fmt_num(b.theta, 4))
                                                    .arg(b.intensity));
                        }
                    }
                    break;
                }
                case DataType::Path: {
                    const auto* p = static_cast<const PathPayload*>(rec.payload.get());
                    int64_t total_pts = 0;
                    for (const auto& sp : p->paths) {
                        total_pts += static_cast<int64_t>(sp.points.size());
                    }
                    fields.append(
                        make_field(QStringLiteral("path_count"),
                                   QString::number(static_cast<qulonglong>(p->paths.size()))));
                    fields.append(make_field(QStringLiteral("total_points"),
                                             QString::number(static_cast<qlonglong>(total_pts))));
                    for (size_t pi = 0; pi < std::min<size_t>(4, p->paths.size()); ++pi) {
                        const auto& pts = p->paths[pi].points;
                        if (!pts.empty()) {
                            const auto& first = pts.front();
                            const auto& last = pts.back();
                            sample_lines.append(
                                QStringLiteral("path[%1] %2 pts: (%3,%4) -> (%5,%6)")
                                    .arg(pi)
                                    .arg(pts.size())
                                    .arg(fmt_num(first.x, 2), fmt_num(first.y, 2),
                                         fmt_num(last.x, 2), fmt_num(last.y, 2)));
                        }
                    }
                    break;
                }
                case DataType::MarkerArray: {
                    const auto* p = static_cast<const MarkerArrayPayload*>(rec.payload.get());
                    fields.append(
                        make_field(QStringLiteral("marker_count"),
                                   QString::number(static_cast<qulonglong>(p->markers.size()))));
                    std::map<std::string, int64_t> counts;
                    for (const auto& m : p->markers) {
                        ++counts[MarkerPrimitiveTypeName(m)];
                    }
                    for (const auto& [name, cnt] : counts) {
                        fields.append(make_field(QString::fromStdString(name),
                                                 QString::number(static_cast<qlonglong>(cnt))));
                    }
                    const size_t sample_n = std::min<size_t>(6, p->markers.size());
                    for (size_t i = 0; i < sample_n; ++i) {
                        const QString kind =
                            QString::fromStdString(MarkerPrimitiveTypeName(p->markers[i]));
                        QString desc = kind;
                        std::visit(
                            [&](const auto& m) {
                                using T = std::decay_t<decltype(m)>;
                                if constexpr (std::is_same_v<T, MarkerText2D>) {
                                    desc = QStringLiteral("%1 (%2, %3) \"%4\"")
                                               .arg(kind, fmt_num(m.x, 2), fmt_num(m.y, 2),
                                                    QString::fromStdString(m.text));
                                } else if constexpr (std::is_same_v<T, MarkerText3D>) {
                                    desc =
                                        QStringLiteral("%1 (%2, %3, %4) \"%5\"")
                                            .arg(kind, fmt_num(m.x, 2), fmt_num(m.y, 2),
                                                 fmt_num(m.z, 2), QString::fromStdString(m.text));
                                } else if constexpr (std::is_same_v<T, MarkerCircle2D>) {
                                    desc = QStringLiteral("%1 (%2, %3) r=%4")
                                               .arg(kind, fmt_num(m.x, 2), fmt_num(m.y, 2),
                                                    fmt_num(m.radius, 2));
                                } else if constexpr (std::is_same_v<T, MarkerRect2D>) {
                                    desc = QStringLiteral("%1 (%2, %3) %4x%5")
                                               .arg(kind, fmt_num(m.x, 2), fmt_num(m.y, 2),
                                                    fmt_num(m.width, 2), fmt_num(m.height, 2));
                                } else if constexpr (std::is_same_v<T, MarkerSphere3D>) {
                                    desc = QStringLiteral("%1 (%2, %3, %4) r=%5")
                                               .arg(kind, fmt_num(m.x, 2), fmt_num(m.y, 2),
                                                    fmt_num(m.z, 2), fmt_num(m.radius, 2));
                                } else if constexpr (std::is_same_v<T, MarkerCube3D>) {
                                    desc = QStringLiteral("%1 (%2, %3, %4) %5x%6x%7")
                                               .arg(kind, fmt_num(m.x, 2), fmt_num(m.y, 2),
                                                    fmt_num(m.z, 2), fmt_num(m.size_x, 2),
                                                    fmt_num(m.size_y, 2), fmt_num(m.size_z, 2));
                                }
                            },
                            p->markers[i]);
                        sample_lines.append(QStringLiteral("[%1] %2").arg(i).arg(desc));
                    }
                    break;
                }
                case DataType::OccupancyMap3D: {
                    const auto* p = static_cast<const OccupancyMap3DPayload*>(rec.payload.get());
                    fields.append(
                        make_field(QStringLiteral("voxel_count"),
                                   QString::number(static_cast<qulonglong>(p->voxels.size()))));
                    fields.append(make_field(
                        QStringLiteral("voxel_size"),
                        QStringLiteral("%1 x %2 x %3 m")
                            .arg(fmt_num(p->voxel_size_x, 3),
                                 fmt_num(p->voxel_size_y, 3),
                                 fmt_num(p->voxel_size_z, 3))));
                    const size_t sample_n = std::min<size_t>(6, p->voxels.size());
                    for (size_t i = 0; i < sample_n; ++i) {
                        const auto& v = p->voxels[i];
                        sample_lines.append(
                            QStringLiteral("[%1] (%2, %3, %4) val=%5")
                                .arg(i)
                                .arg(fmt_num(v.x, 3), fmt_num(v.y, 3), fmt_num(v.z, 3),
                                     fmt_num(v.value, 2)));
                    }
                    break;
                }
                case DataType::Unknown:
                    break;
            }
        }

        rec_map.insert(QStringLiteral("fields"), fields);
        rec_map.insert(QStringLiteral("textTag"), text_tag);
        rec_map.insert(QStringLiteral("textContent"), text_content);
        rec_map.insert(QStringLiteral("imageItems"), image_items);
        rec_map.insert(QStringLiteral("sampleLines"), sample_lines);
        record_views.append(rec_map);
    }

    JsonValue json_root = JsonValue::MakeObject();
    json_root.SetField("topic", topic);
    json_root.SetField("data_type", DataTypeToString(data_type));
    json_root.SetField("timestamp_ms", query_ts);
    json_root.SetField("record_count", static_cast<int64_t>(records.size()));
    json_root.SetField("records", std::move(json_records));

    result.insert(QStringLiteral("valid"), true);
    result.insert(QStringLiteral("topic"), topic_q);
    result.insert(QStringLiteral("dataType"), QString::fromStdString(DataTypeToString(data_type)));
    result.insert(QStringLiteral("timestampMs"), static_cast<double>(query_ts));
    result.insert(QStringLiteral("recordCount"), static_cast<int>(records.size()));
    result.insert(QStringLiteral("memoryBytes"), static_cast<double>(total_mem_bytes));
    result.insert(QStringLiteral("memoryText"), FormatByteSize(total_mem_bytes));
    result.insert(QStringLiteral("records"), record_views);
    result.insert(QStringLiteral("jsonText"),
                  QString::fromStdString(json_root.ToJsonString(true, 2)));
    return result;
}

QVariantList AppViewModel::WorkspaceConfigGroups() const {
    QVariantList groups;
    const WorkspaceConfigSchema schema = controller_.ActiveWorkspaceSchema();
    const JsonValue& cfg = controller_.GetState().workspace_config;
    const auto* cfg_obj = cfg.AsObject();
    if (cfg_obj == nullptr) {
        return groups;
    }

    // 严格以当前工作区 config.json 中实际存在的分组与参数项为准驱动界面展示：
    // - 取消勾选 checkbox 只会将其值改为 false，绝不隐藏或删除条目，可随时再次勾选；
    // - 增删参数项通过直接编辑对应工作区的 config.json 完成；
    // - 若参数命中 C++ Schema
    // 则复用其标题/控件类型/候选列表/条件显隐，自定义参数则按值类型自动渲染。
    auto build_group_map = [&](const std::string& group_name, const JsonValue& group_val,
                               const ConfigGroupSpec* group_spec) {
        const auto* group_fields = group_val.AsObject();
        if (group_fields == nullptr || group_fields->empty()) {
            return;
        }

        QVariantList items;
        std::unordered_set<std::string> emitted_keys;

        // 1) 先按 Schema 顺序输出 config.json 中实际存在的已知字段
        if (group_spec != nullptr) {
            for (const auto& field_spec : group_spec->fields) {
                const JsonValue* cur_val = group_val.FindField(field_spec.key);
                if (cur_val == nullptr || cur_val->IsNull()) {
                    continue;
                }
                emitted_keys.insert(field_spec.key);

                bool is_visible = true;
                if (!field_spec.visible_when_key.empty()) {
                    std::string dep_val;
                    if (const auto* dep = group_val.FindField(field_spec.visible_when_key);
                        dep != nullptr && dep->AsString().has_value()) {
                        dep_val = *dep->AsString();
                    }
                    if (dep_val.empty()) {
                        if (const auto* dep_spec = schema.FindField(group_spec->group_name,
                                                                    field_spec.visible_when_key);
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
                entry.insert(QStringLiteral("label"),
                             QString::fromStdString(field_spec.DisplayLabel()));
                entry.insert(QStringLiteral("tooltip"), QString::fromStdString(field_spec.tooltip));
                entry.insert(QStringLiteral("widget"),
                             QString::fromStdString(ConfigFieldWidgetToString(field_spec.widget)));
                entry.insert(
                    QStringLiteral("type"),
                    field_spec.widget == ConfigFieldWidget::Checkbox
                        ? QStringLiteral("bool")
                        : QString::fromStdString(ConfigFieldWidgetToString(field_spec.widget)));
                entry.insert(QStringLiteral("value"), JsonValueToQVariant(*cur_val));
                entry.insert(QStringLiteral("options"), options_list);
                entry.insert(QStringLiteral("visible"), is_visible);
                items.append(entry);
            }
        }

        // 2) 再输出用户在 config.json 中自行新增的自定义字段（bool -> checkbox，其余基础类型 ->
        // text_input）
        auto append_custom_field = [&](const std::string& key, const JsonValue& val) {
            if (emitted_keys.count(key) > 0 || val.IsNull() || val.IsObject() || val.IsArray()) {
                return;
            }
            emitted_keys.insert(key);
            const bool is_bool = val.IsBool();
            QString widget_str =
                is_bool ? QStringLiteral("checkbox") : QStringLiteral("text_input");
            QString type_str = is_bool ? QStringLiteral("bool") : QStringLiteral("text_input");
            QString label_str = QString::fromStdString(key);
            QStringList options_list;
            bool is_visible = true;

            // 若当前构建未启用 gRPC 工作区注册（group_spec == nullptr），仍为 algorithm 分组提供结构化控件与条件显隐
            if (group_spec == nullptr && group_name == "algorithm") {
                if (key == "mode") {
                    widget_str = QStringLiteral("radio");
                    type_str = QStringLiteral("radio");
                    label_str = QStringLiteral("Process Mode");
                    options_list = {QStringLiteral("Managed"), QStringLiteral("Attach")};
                } else if (key == "server_binary") {
                    label_str = QStringLiteral("Server Binary");
                    if (const auto* mode_val = group_val.FindField("mode");
                        mode_val != nullptr && mode_val->AsString().has_value()) {
                        is_visible = (*mode_val->AsString() == "Managed");
                    }
                } else if (key == "endpoint") {
                    label_str = QStringLiteral("Endpoint");
                    if (const auto* mode_val = group_val.FindField("mode");
                        mode_val != nullptr && mode_val->AsString().has_value()) {
                        is_visible = (*mode_val->AsString() == "Attach");
                    }
                } else if (key == "output_prefix") {
                    label_str = QStringLiteral("Output Topic Prefix");
                }
            }

            QVariantMap entry;
            entry.insert(QStringLiteral("key"), QString::fromStdString(key));
            entry.insert(QStringLiteral("label"), label_str);
            entry.insert(QStringLiteral("tooltip"), QString());
            entry.insert(QStringLiteral("widget"), widget_str);
            entry.insert(QStringLiteral("type"), type_str);
            entry.insert(QStringLiteral("value"), JsonValueToQVariant(val));
            entry.insert(QStringLiteral("options"), options_list);
            entry.insert(QStringLiteral("visible"), is_visible);
            items.append(entry);
        };

        if (group_spec == nullptr && group_name == "algorithm") {
            static const char* const kAlgoFallbackOrder[] = {
                "mode", "server_binary", "endpoint", "output_prefix"};
            for (const char* ordered_key : kAlgoFallbackOrder) {
                if (const auto* found = group_val.FindField(ordered_key); found != nullptr) {
                    append_custom_field(ordered_key, *found);
                }
            }
        }
        for (const auto& [key, val] : *group_fields) {
            append_custom_field(key, val);
        }

        if (!items.isEmpty()) {
            QVariantMap group_map;
            group_map.insert(QStringLiteral("groupName"), QString::fromStdString(group_name));
            QString title_str =
                QString::fromStdString(group_spec ? group_spec->DisplayTitle() : group_name);
            if (group_spec == nullptr && group_name == "algorithm") {
                title_str = QStringLiteral("Algorithm (gRPC)");
            }
            group_map.insert(QStringLiteral("title"), title_str);
            group_map.insert(QStringLiteral("items"), items);
            groups.append(group_map);
        }
    };

    std::unordered_set<std::string> emitted_groups;
    for (const auto& group_spec : schema.groups) {
        if (const JsonValue* group_obj = cfg.FindField(group_spec.group_name);
            group_obj != nullptr && group_obj->IsObject()) {
            emitted_groups.insert(group_spec.group_name);
            build_group_map(group_spec.group_name, *group_obj, &group_spec);
        }
    }
    for (const auto& [group_name, group_val] : *cfg_obj) {
        if (emitted_groups.count(group_name) > 0 || !group_val.IsObject()) {
            continue;
        }
        build_group_map(group_name, group_val, nullptr);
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
    const auto& st = controller_.GetState();
    return LocalizeStatusMessage(st.status_message, st.language);
}

QString AppViewModel::StatusLevel() const {
    return QString::fromStdString(controller_.GetState().status_level);
}

QString AppViewModel::StatusRightInfo() const {
    const bool is_zh = (controller_.GetState().language == UiLanguage::ZhCn);
    const auto& pb = controller_.Playback().GetState();
    const QString mem_text = (is_zh ? QStringLiteral("内存: %1") : QStringLiteral("Mem: %1"))
                                 .arg(FormatByteSize(pb.approx_memory_bytes));
    if (!pb.has_data) {
        return mem_text;
    }

    const QString load_tag =
        pb.loading_finished
            ? (is_zh ? QStringLiteral("已加载") : QStringLiteral("Loaded"))
            : (pb.loading_paused ? (is_zh ? QStringLiteral("已缓冲") : QStringLiteral("Buffered"))
                                 : (is_zh ? QStringLiteral("加载中") : QStringLiteral("Loading")));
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
    return QString::fromStdString(PlaybackStatusToString(controller_.Playback().GetState().status));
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

namespace {

QString DataTypeDisplayBadge(DataType dt) {
    switch (dt) {
        case DataType::PointCloud3D:
            return QStringLiteral("PointCloud");
        case DataType::MultiTofPoints:
            return QStringLiteral("MultiToF");
        case DataType::StereoPoints:
            return QStringLiteral("Stereo");
        case DataType::MultiLaser:
            return QStringLiteral("MultiLaser");
        case DataType::Pose2D:
            return QStringLiteral("Pose2D");
        case DataType::Pose3D:
            return QStringLiteral("Pose3D");
        case DataType::GyroOdo:
            return QStringLiteral("GyroOdo");
        case DataType::TextLog:
            return QStringLiteral("Log");
        case DataType::Details:
            return QStringLiteral("Details");
        case DataType::Images:
            return QStringLiteral("Images");
        case DataType::Path:
            return QStringLiteral("Path");
        case DataType::MarkerArray:
            return QStringLiteral("MarkerArray");
        case DataType::OccupancyMap3D:
            return QStringLiteral("OccupancyMap3D");
        default:
            return QString::fromStdString(DataTypeToString(dt));
    }
}

}  // namespace

QString AppViewModel::StepFilter() const {
    return QString::fromStdString(controller_.Playback().GetState().step_filter);
}

QString AppViewModel::StepFilterDisplay() const {
    const std::string& filter = controller_.Playback().GetState().step_filter;
    if (filter.empty() || filter == "any" || filter == "Any") {
        return controller_.GetState().language == UiLanguage::ZhCn ? QStringLiteral("任意")
                                                                   : QStringLiteral("Any");
    }
    const size_t colon = filter.find(':');
    if (colon != std::string::npos) {
        DataType dt = DataType::Unknown;
        if (TryParseDataType(filter.substr(0, colon), dt)) {
            return QString::fromStdString(filter.substr(colon + 1));
        }
    }
    return QString::fromStdString(filter);
}

QString AppViewModel::StepFilterBadge() const {
    const std::string& filter = controller_.Playback().GetState().step_filter;
    if (filter.empty() || filter == "any" || filter == "Any") {
        return QString();
    }
    const size_t colon = filter.find(':');
    if (colon != std::string::npos) {
        DataType dt = DataType::Unknown;
        if (TryParseDataType(filter.substr(0, colon), dt)) {
            return DataTypeDisplayBadge(dt);
        }
    }
    DataType direct_dt = DataType::Unknown;
    if (TryParseDataType(filter, direct_dt)) {
        return DataTypeDisplayBadge(direct_dt);
    }
    for (const auto& desc : controller_.Playback().Store().ListTopics()) {
        if (desc.topic == filter) {
            return DataTypeDisplayBadge(desc.data_type);
        }
    }
    return QString();
}

QStringList AppViewModel::StepOptions() const {
    QStringList list;
    for (const auto& opt : controller_.Playback().ListStepOptions()) {
        list.append(QString::fromStdString(opt));
    }
    return list;
}

QVariantList AppViewModel::StepOptionItems() const {
    QVariantList items;
    const bool is_zh = (controller_.GetState().language == UiLanguage::ZhCn);
    QVariantMap any_item;
    any_item.insert(QStringLiteral("id"), QStringLiteral("any"));
    any_item.insert(QStringLiteral("label"), is_zh ? QStringLiteral("任意") : QStringLiteral("Any"));
    any_item.insert(QStringLiteral("badge"), QString());
    items.append(any_item);

    const auto descriptors = controller_.Playback().Store().ListTopics();
    std::map<std::string, int> name_counts;
    for (const auto& desc : descriptors) {
        ++name_counts[desc.topic];
    }

    for (const auto& desc : descriptors) {
        const std::string id_str = (name_counts[desc.topic] > 1)
                                       ? (DataTypeToString(desc.data_type) + ":" + desc.topic)
                                       : desc.topic;
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), QString::fromStdString(id_str));
        entry.insert(QStringLiteral("label"), QString::fromStdString(desc.topic));
        entry.insert(QStringLiteral("badge"), DataTypeDisplayBadge(desc.data_type));
        items.append(entry);
    }
    return items;
}

QVariantList AppViewModel::RenderersModel() const {
    QVariantList list;
    const auto& store = controller_.Playback().Store();

    auto sync_pose_badge = [](DataType dt) -> QString {
        switch (dt) {
            case DataType::Pose2D:
                return QStringLiteral("Pose2D");
            case DataType::Pose3D:
                return QStringLiteral("Pose3D");
            case DataType::GyroOdo:
                return QStringLiteral("GyroOdo");
            default:
                return QString::fromStdString(DataTypeToString(dt));
        }
    };
    auto sync_pose_badge_from_str = [&](const std::string& type_str) -> QString {
        DataType dt = DataType::Unknown;
        if (!type_str.empty() && TryParseDataType(type_str, dt)) {
            return sync_pose_badge(dt);
        }
        return QString();
    };
    auto build_unified_sync_pose_options = [&](DataType source_type, const std::string& cur_type,
                                               const std::string& cur_topic) -> QVariantList {
        QVariantList opts;
        QVariantMap none_entry;
        none_entry.insert(QStringLiteral("id"), QStringLiteral("none|"));
        none_entry.insert(QStringLiteral("type"), QString());
        none_entry.insert(QStringLiteral("topic"), QStringLiteral("None"));
        none_entry.insert(QStringLiteral("label"), QStringLiteral("None"));
        none_entry.insert(QStringLiteral("badge"), QString());
        opts.append(none_entry);

        bool cur_found = cur_type.empty() || cur_topic.empty();
        for (DataType dt : ListSupportedSyncPoseTypes(source_type)) {
            const std::string dt_str = DataTypeToString(dt);
            const QString q_type = QString::fromStdString(dt_str);
            const QString q_badge = sync_pose_badge(dt);
            for (const auto& t : store.ListTopicsByType(dt)) {
                const QString q_topic = QString::fromStdString(t);
                QVariantMap entry;
                entry.insert(QStringLiteral("id"), q_type + QStringLiteral("|") + q_topic);
                entry.insert(QStringLiteral("type"), q_type);
                entry.insert(QStringLiteral("topic"), q_topic);
                entry.insert(QStringLiteral("label"), q_topic);
                entry.insert(QStringLiteral("badge"), q_badge);
                opts.append(entry);
                if (dt_str == cur_type && t == cur_topic) {
                    cur_found = true;
                }
            }
        }
        if (!cur_found) {
            const QString q_type = QString::fromStdString(cur_type);
            const QString q_topic = QString::fromStdString(cur_topic);
            QVariantMap entry;
            entry.insert(QStringLiteral("id"), q_type + QStringLiteral("|") + q_topic);
            entry.insert(QStringLiteral("type"), q_type);
            entry.insert(QStringLiteral("topic"), q_topic);
            entry.insert(QStringLiteral("label"), q_topic);
            entry.insert(QStringLiteral("badge"), sync_pose_badge_from_str(cur_type));
            opts.append(entry);
        }
        return opts;
    };

    const auto& renderers = controller_.GetState().renderers;
    for (size_t idx = 0; idx < renderers.size(); ++idx) {
        const auto& r = renderers[idx];
        if (!r) {
            continue;
        }

        // 公共基类字段 + 为 QML 卡片模板准备安全默认值，随后按具体派生配置类填充专属属性
        QVariantMap item;
        item.insert(QStringLiteral("id"), QString::fromStdString(r->id));
        item.insert(QStringLiteral("kind"),
                    QString::fromStdString(RendererKindToString(r->Kind())));
        item.insert(QStringLiteral("typeName"),
                    QString::fromStdString(DefaultDisplayNameForRenderer(r->Kind())));
        item.insert(QStringLiteral("name"), QString::fromStdString(r->name));
        item.insert(QStringLiteral("enabled"), r->enabled);
        item.insert(QStringLiteral("expanded"), r->expanded);
        item.insert(QStringLiteral("canMoveUp"), idx > 0);
        item.insert(QStringLiteral("canMoveDown"), idx + 1 < renderers.size());

        item.insert(QStringLiteral("topic"), QStringLiteral("None"));
        item.insert(QStringLiteral("decayMs"),
                    static_cast<qlonglong>(RendererConfig::DEFAULT_DECAY_MS));
        item.insert(QStringLiteral("syncPoseType"), QStringLiteral("None"));
        item.insert(QStringLiteral("syncPoseTopic"), QStringLiteral("None"));
        item.insert(QStringLiteral("syncPoseBadge"), QString());
        QVariantList unified_sync_pose_options;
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
        item.insert(QStringLiteral("availableTags"),
                    QStringList{QStringLiteral("All"), QStringLiteral("Tagged")});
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
            item.insert(QStringLiteral("topic"), pc->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(pc->topic));
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(pc->decay_ms));
            item.insert(QStringLiteral("syncPoseType"),
                        pc->sync_pose_type.empty() ? QStringLiteral("None")
                                                   : QString::fromStdString(pc->sync_pose_type));
            item.insert(QStringLiteral("syncPoseTopic"),
                        pc->sync_pose_topic.empty() ? QStringLiteral("None")
                                                    : QString::fromStdString(pc->sync_pose_topic));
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

            // StereoPoints 双目点云仅允许与 Pose3D 位姿同步；普通 PointCloud3D 支持
            // Pose2D/Pose3D/GyroOdo
            const bool is_stereo_topic =
                !pc->topic.empty() &&
                std::find(pc_topics.begin(), pc_topics.end(), pc->topic) == pc_topics.end() &&
                std::find(stereo_topics.begin(), stereo_topics.end(), pc->topic) !=
                    stereo_topics.end();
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
            item.insert(QStringLiteral("syncPoseBadge"),
                        sync_pose_badge_from_str(pc->sync_pose_type));
            unified_sync_pose_options = build_unified_sync_pose_options(
                effective_pc_type, pc->sync_pose_type, pc->sync_pose_topic);
        } else if (const auto* mt = dynamic_cast<const MultiTofPointsRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("topic"), mt->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(mt->topic));
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(mt->decay_ms));
            item.insert(QStringLiteral("syncPoseType"),
                        mt->sync_pose_type.empty() ? QStringLiteral("None")
                                                   : QString::fromStdString(mt->sync_pose_type));
            item.insert(QStringLiteral("syncPoseTopic"),
                        mt->sync_pose_topic.empty() ? QStringLiteral("None")
                                                    : QString::fromStdString(mt->sync_pose_topic));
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
            item.insert(QStringLiteral("syncPoseBadge"),
                        sync_pose_badge_from_str(mt->sync_pose_type));
            unified_sync_pose_options = build_unified_sync_pose_options(
                DataType::MultiTofPoints, mt->sync_pose_type, mt->sync_pose_topic);
        } else if (const auto* ml = dynamic_cast<const MultiLaserRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("topic"), ml->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(ml->topic));
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(ml->decay_ms));
            item.insert(QStringLiteral("syncPoseType"),
                        ml->sync_pose_type.empty() ? QStringLiteral("None")
                                                   : QString::fromStdString(ml->sync_pose_type));
            item.insert(QStringLiteral("syncPoseTopic"),
                        ml->sync_pose_topic.empty() ? QStringLiteral("None")
                                                    : QString::fromStdString(ml->sync_pose_topic));
            item.insert(QStringLiteral("colorMode"), QString::fromStdString(ml->color_mode));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(ml->color_name));
            item.insert(QStringLiteral("layerHeightStep"),
                        static_cast<double>(ml->layer_height_step));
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
            item.insert(QStringLiteral("syncPoseBadge"),
                        sync_pose_badge_from_str(ml->sync_pose_type));
            unified_sync_pose_options = build_unified_sync_pose_options(
                DataType::MultiLaser, ml->sync_pose_type, ml->sync_pose_topic);
        } else if (const auto* pose2d = dynamic_cast<const Pose2DRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("topic"), pose2d->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(pose2d->topic));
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
            item.insert(QStringLiteral("topic"), pose3d->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(pose3d->topic));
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
            item.insert(QStringLiteral("topic"), path_cfg->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(path_cfg->topic));
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(path_cfg->decay_ms));
            item.insert(QStringLiteral("syncPoseType"),
                        path_cfg->sync_pose_type.empty()
                            ? QStringLiteral("None")
                            : QString::fromStdString(path_cfg->sync_pose_type));
            item.insert(QStringLiteral("syncPoseTopic"),
                        path_cfg->sync_pose_topic.empty()
                            ? QStringLiteral("None")
                            : QString::fromStdString(path_cfg->sync_pose_topic));
            item.insert(QStringLiteral("colorMode"), QString::fromStdString(path_cfg->color_mode));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(path_cfg->color_name));
            item.insert(QStringLiteral("lineWidth"), static_cast<double>(path_cfg->line_width));
            item.insert(QStringLiteral("showOrientation"), path_cfg->show_orientation);
            item.insert(QStringLiteral("arrowLength"), static_cast<double>(path_cfg->arrow_length));
            item.insert(QStringLiteral("arrowLineRadius"),
                        static_cast<double>(path_cfg->arrow_line_radius));
            item.insert(QStringLiteral("arrowHeadRatio"),
                        static_cast<double>(path_cfg->arrow_head_ratio));
            item.insert(QStringLiteral("arrowHeadRadius"),
                        static_cast<double>(path_cfg->arrow_head_radius));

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
                sync_topics =
                    MergeUnique(sync_topics, QString::fromStdString(path_cfg->sync_pose_topic));
            }
            item.insert(QStringLiteral("syncPoseBadge"),
                        sync_pose_badge_from_str(path_cfg->sync_pose_type));
            unified_sync_pose_options = build_unified_sync_pose_options(
                DataType::Path, path_cfg->sync_pose_type, path_cfg->sync_pose_topic);
        } else if (const auto* marker_cfg =
                       dynamic_cast<const MarkerArrayRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("topic"), marker_cfg->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(marker_cfg->topic));
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(marker_cfg->decay_ms));
            item.insert(QStringLiteral("syncPoseType"),
                        marker_cfg->sync_pose_type.empty()
                            ? QStringLiteral("None")
                            : QString::fromStdString(marker_cfg->sync_pose_type));
            item.insert(QStringLiteral("syncPoseTopic"),
                        marker_cfg->sync_pose_topic.empty()
                            ? QStringLiteral("None")
                            : QString::fromStdString(marker_cfg->sync_pose_topic));
            item.insert(QStringLiteral("colorMode"),
                        QString::fromStdString(marker_cfg->color_mode));
            item.insert(QStringLiteral("colorName"),
                        QString::fromStdString(marker_cfg->color_name));
            item.insert(QStringLiteral("alpha"), static_cast<double>(marker_cfg->alpha));
            item.insert(QStringLiteral("renderMode"),
                        QString::fromStdString(marker_cfg->render_mode));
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
            item.insert(QStringLiteral("syncPoseBadge"),
                        sync_pose_badge_from_str(marker_cfg->sync_pose_type));
            unified_sync_pose_options = build_unified_sync_pose_options(
                DataType::MarkerArray, marker_cfg->sync_pose_type, marker_cfg->sync_pose_topic);
        } else if (const auto* occ_cfg =
                       dynamic_cast<const OccupancyMap3DRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("topic"), occ_cfg->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(occ_cfg->topic));
            item.insert(QStringLiteral("decayMs"), static_cast<qlonglong>(occ_cfg->decay_ms));
            item.insert(QStringLiteral("syncPoseType"),
                        occ_cfg->sync_pose_type.empty()
                            ? QStringLiteral("None")
                            : QString::fromStdString(occ_cfg->sync_pose_type));
            item.insert(QStringLiteral("syncPoseTopic"),
                        occ_cfg->sync_pose_topic.empty()
                            ? QStringLiteral("None")
                            : QString::fromStdString(occ_cfg->sync_pose_topic));
            item.insert(QStringLiteral("colorMode"), QString::fromStdString(occ_cfg->color_mode));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(occ_cfg->color_name));
            item.insert(QStringLiteral("colormap"), QString::fromStdString(occ_cfg->colormap));
            item.insert(QStringLiteral("minValue"), static_cast<double>(occ_cfg->min_value));
            item.insert(QStringLiteral("maxValue"), static_cast<double>(occ_cfg->max_value));
            item.insert(QStringLiteral("alpha"), static_cast<double>(occ_cfg->alpha));
            item.insert(QStringLiteral("renderMode"), QString::fromStdString(occ_cfg->render_mode));
            item.insert(QStringLiteral("voxelScale"), static_cast<double>(occ_cfg->voxel_scale));

            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::OccupancyMap3D)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!occ_cfg->topic.empty()) {
                avail_topics = MergeUnique(avail_topics, QString::fromStdString(occ_cfg->topic));
            }

            supported_pose_types.append(QStringLiteral("None"));
            for (DataType dt : ListSupportedSyncPoseTypes(DataType::OccupancyMap3D)) {
                supported_pose_types.append(QString::fromStdString(DataTypeToString(dt)));
            }

            sync_topics.append(QStringLiteral("None"));
            DataType selected_pose_type = DataType::Unknown;
            if (!occ_cfg->sync_pose_type.empty() &&
                TryParseDataType(occ_cfg->sync_pose_type, selected_pose_type)) {
                for (const auto& t : store.ListTopicsByType(selected_pose_type)) {
                    sync_topics.append(QString::fromStdString(t));
                }
            }
            if (!occ_cfg->sync_pose_topic.empty()) {
                sync_topics =
                    MergeUnique(sync_topics, QString::fromStdString(occ_cfg->sync_pose_topic));
            }
            item.insert(QStringLiteral("syncPoseBadge"),
                        sync_pose_badge_from_str(occ_cfg->sync_pose_type));
            unified_sync_pose_options = build_unified_sync_pose_options(
                DataType::OccupancyMap3D, occ_cfg->sync_pose_type, occ_cfg->sync_pose_topic);
        } else if (const auto* stl_cfg = dynamic_cast<const StaticStlRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("modelPath"), QString::fromStdString(stl_cfg->model_path));
            item.insert(QStringLiteral("colorName"), QString::fromStdString(stl_cfg->color_name));
            item.insert(QStringLiteral("alpha"), static_cast<double>(stl_cfg->alpha));
            item.insert(QStringLiteral("renderMode"), QString::fromStdString(stl_cfg->render_mode));
            item.insert(QStringLiteral("scale"), static_cast<double>(stl_cfg->scale));
            item.insert(QStringLiteral("offsetX"), static_cast<double>(stl_cfg->offset_x));
            item.insert(QStringLiteral("offsetY"), static_cast<double>(stl_cfg->offset_y));
            item.insert(QStringLiteral("offsetZ"), static_cast<double>(stl_cfg->offset_z));
            item.insert(QStringLiteral("yawDeg"), static_cast<double>(stl_cfg->yaw_deg));
        } else if (const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("topic"), log_cfg->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(log_cfg->topic));
            const QString cur_tag_filter = log_cfg->tag_filter.empty()
                                               ? QStringLiteral("All")
                                               : QString::fromStdString(log_cfg->tag_filter);
            item.insert(QStringLiteral("tagFilter"), cur_tag_filter);
            item.insert(QStringLiteral("rainbowColors"), log_cfg->rainbow_colors);
            item.insert(QStringLiteral("showTag"), log_cfg->show_tag);
            item.insert(QStringLiteral("follow"), log_cfg->follow);

            // 仅枚举截至回放最远访问水位（max_viewed_ts_ms）已经见过的原始 tag，前两项固定为 All 与
            // Tagged
            QStringList avail_tags;
            avail_tags.append(QStringLiteral("All"));
            avail_tags.append(QStringLiteral("Tagged"));
            const auto& pb_state = controller_.Playback().GetState();
            if (pb_state.has_data && !log_cfg->topic.empty() &&
                (pb_state.max_viewed_ts_ms > 0 || pb_state.current_ts_ms > 0)) {
                const int64_t upper_ts =
                    std::max(pb_state.current_ts_ms, pb_state.max_viewed_ts_ms);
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
            item.insert(QStringLiteral("topic"), details_cfg->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(details_cfg->topic));
            avail_topics.append(QStringLiteral("None"));
            for (const auto& t : store.ListTopicsByType(DataType::Details)) {
                avail_topics.append(QString::fromStdString(t));
            }
            if (!details_cfg->topic.empty()) {
                avail_topics =
                    MergeUnique(avail_topics, QString::fromStdString(details_cfg->topic));
            }
        } else if (const auto* images_cfg = dynamic_cast<const ImagesRendererConfig*>(r.get())) {
            item.insert(QStringLiteral("topic"), images_cfg->topic.empty()
                                                     ? QStringLiteral("None")
                                                     : QString::fromStdString(images_cfg->topic));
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
        item.insert(QStringLiteral("availableSyncPoseOptions"), unified_sync_pose_options);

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
        for (const auto& t :
             controller_.Playback().Store().ListLogTagsUpTo(log_cfg.topic, upper_ts)) {
            avail_tags.append(QString::fromStdString(t));
        }
    }
    const QString cur_tag = log_cfg.tag_filter.empty() ? QStringLiteral("All")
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
    auto logs =
        controller_.Playback().Store().QueryLogsUpTo(log_cfg.topic, upper_ts, 0, tag_filter);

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
        const QString cur_tag = log_cfg->tag_filter.empty()
                                    ? QStringLiteral("All")
                                    : QString::fromStdString(log_cfg->tag_filter);
        const QString title_prefix =
            controller_.GetState().language == UiLanguage::ZhCn ? QStringLiteral("日志面板 - ")
                                                                : QStringLiteral("Logs Panel - ");
        QVariantMap entry;
        entry.insert(QStringLiteral("rendererId"), QString::fromStdString(log_cfg->id));
        entry.insert(QStringLiteral("name"), name);
        entry.insert(QStringLiteral("windowTitle"), title_prefix + name);
        entry.insert(QStringLiteral("panelTitle"), title_prefix + name);
        entry.insert(QStringLiteral("enabled"), log_cfg->enabled);
        entry.insert(QStringLiteral("topic"), log_cfg->topic.empty()
                                                  ? QStringLiteral("None")
                                                  : QString::fromStdString(log_cfg->topic));
        entry.insert(QStringLiteral("tagFilter"), cur_tag);
        entry.insert(QStringLiteral("availableTags"), BuildAvailableTagsForConfig(*log_cfg));
        entry.insert(QStringLiteral("rainbowColors"), log_cfg->rainbow_colors);
        entry.insert(QStringLiteral("showTag"), log_cfg->show_tag);
        entry.insert(QStringLiteral("follow"), log_cfg->follow);
        entry.insert(QStringLiteral("panelMode"), QString::fromStdString(log_cfg->panel_mode));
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

const LogViewRendererConfig* AppViewModel::ResolveActiveLogViewConfig() const {
    const auto& renderers = controller_.GetState().renderers;
    if (!selected_log_view_id_.empty()) {
        for (const auto& r : renderers) {
            const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
            if (log_cfg != nullptr && log_cfg->enabled && log_cfg->id == selected_log_view_id_) {
                return log_cfg;
            }
        }
    }
    for (const auto& r : renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr && log_cfg->enabled) {
            return log_cfg;
        }
    }
    return nullptr;
}

void AppViewModel::SyncLogModels() {
    std::unordered_set<std::string> existing_ids;
    const auto& state = controller_.GetState();
    const auto& pb = controller_.Playback().GetState();
    const WorldSnapshot& snap = controller_.Playback().GetCurrentSnapshot();

    for (const auto& r : state.renderers) {
        const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
        if (log_cfg != nullptr) {
            existing_ids.insert(log_cfg->id);
        }
    }

    const LogViewRendererConfig* active_cfg = ResolveActiveLogViewConfig();
    selected_log_view_id_ = active_cfg != nullptr ? active_cfg->id : std::string();

    // 仅在 Logs 面板打开且存在当前选中的 LogView 时同步其展示模型；
    // 未打开或未切到的 LogView 仍在后台 TimelineStore 正常刷新数据，但不触发 UI 模型同步与渲染。
    if (state.logs_panel_visible && active_cfg != nullptr) {
        LogListModel* model = EnsureLogModel(active_cfg->id);
        model->Sync(pb, snap, *active_cfg);
    }

    for (auto it = log_models_.begin(); it != log_models_.end();) {
        if (existing_ids.find(it->first) == existing_ids.end()) {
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
    LogListModel* model = EnsureLogModel(target_id);
    if (controller_.GetState().logs_panel_visible) {
        for (const auto& r : controller_.GetState().renderers) {
            const auto* log_cfg = dynamic_cast<const LogViewRendererConfig*>(r.get());
            if (log_cfg != nullptr && log_cfg->id == target_id && log_cfg->enabled) {
                model->Sync(controller_.Playback().GetState(),
                            controller_.Playback().GetCurrentSnapshot(), *log_cfg);
                break;
            }
        }
    }
    return model;
}

QVariantList AppViewModel::VisibleLogsModel() const {
    const auto* log_cfg = ResolveActiveLogViewConfig();
    if (log_cfg != nullptr && !log_cfg->topic.empty()) {
        return BuildVisibleLogsForConfig(*log_cfg);
    }
    return {};
}

QString AppViewModel::ActiveLogViewId() const {
    const auto* log_cfg = ResolveActiveLogViewConfig();
    return log_cfg != nullptr ? QString::fromStdString(log_cfg->id) : QString();
}

QStringList AppViewModel::LogViewAvailableTags() const {
    const auto* log_cfg = ResolveActiveLogViewConfig();
    if (log_cfg == nullptr) {
        return QStringList{QStringLiteral("All"), QStringLiteral("Tagged")};
    }
    return BuildAvailableTagsForConfig(*log_cfg);
}

QString AppViewModel::LogViewTagFilter() const {
    const auto* log_cfg = ResolveActiveLogViewConfig();
    if (log_cfg != nullptr) {
        return log_cfg->tag_filter.empty() ? QStringLiteral("All")
                                           : QString::fromStdString(log_cfg->tag_filter);
    }
    return QStringLiteral("All");
}

bool AppViewModel::LogViewRainbowColors() const {
    const auto* log_cfg = ResolveActiveLogViewConfig();
    return log_cfg != nullptr ? log_cfg->rainbow_colors : true;
}

bool AppViewModel::LogViewShowTag() const {
    const auto* log_cfg = ResolveActiveLogViewConfig();
    return log_cfg != nullptr ? log_cfg->show_tag : true;
}

bool AppViewModel::LogViewFollow() const {
    const auto* log_cfg = ResolveActiveLogViewConfig();
    return log_cfg != nullptr ? log_cfg->follow : true;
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
    if (!state.details_panel_visible) {
        return groups;
    }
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
    if (!state.images_panel_visible) {
        return groups;
    }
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
            row.insert(QStringLiteral("dataType"),
                       QString::fromStdString(DataTypeToString(t.data_type)));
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
    root.insert(QStringLiteral("dedupPayloadText"),
                FormatByteSize(stats.deduplicated_payload_bytes));
    root.insert(QStringLiteral("overheadText"), FormatByteSize(stats.total_record_overhead_bytes));
    root.insert(QStringLiteral("uniquePayloads"),
                static_cast<qlonglong>(stats.unique_payload_count));
    root.insert(QStringLiteral("totalRefs"), static_cast<qlonglong>(stats.total_payload_refs));
    root.insert(QStringLiteral("sharedRefs"),
                static_cast<qlonglong>(
                    std::max<int64_t>(0, stats.total_payload_refs - stats.unique_payload_count)));

    root.insert(QStringLiteral("stagingTotalRecords"),
                static_cast<qlonglong>(stats.staging_queue.total_records));
    root.insert(QStringLiteral("stagingBytesText"),
                FormatByteSize(stats.staging_queue.payload_bytes));
    root.insert(QStringLiteral("stagingTracks"), build_track_list(stats.staging_queue.tracks));

    root.insert(QStringLiteral("snapshotTotalRecords"),
                static_cast<qlonglong>(stats.snapshot_store.total_records));
    root.insert(QStringLiteral("snapshotBytesText"),
                FormatByteSize(stats.snapshot_store.payload_bytes));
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

void AppViewModel::setCanvasScale(const QString& scale) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("scale", scale.toStdString());
    controller_.ExecuteCommand("ui.set_canvas_scale", args);
}

void AppViewModel::setLanguage(const QString& language) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("language", language.toStdString());
    controller_.ExecuteCommand("ui.set_language", args);
}

void AppViewModel::setAsyncLoadMode(const QString& mode) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("mode", mode.toStdString());
    controller_.ExecuteCommand("ui.set_async_load_mode", args);
}

void AppViewModel::setUiFont(const QString& font_id) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("font", font_id.toStdString());
    controller_.ExecuteCommand("ui.set_ui_font", args);
}

void AppViewModel::setMonoFont(const QString& font_id) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("font", font_id.toStdString());
    controller_.ExecuteCommand("ui.set_mono_font", args);
}

void AppViewModel::setUiFontSize(int size) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("size", size);
    controller_.ExecuteCommand("ui.set_ui_font_size", args);
}

void AppViewModel::setMonoFontSize(int size) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("size", size);
    controller_.ExecuteCommand("ui.set_mono_font_size", args);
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

void AppViewModel::setWorkspaceConfigBool(const QString& group, const QString& key, bool value) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("group", group.toStdString());
    args.SetField("key", key.toStdString());
    args.SetField("value", value);
    controller_.ExecuteCommand("workspace.set_config_bool", args);
}

void AppViewModel::setWorkspaceConfigValue(const QString& group, const QString& key,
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

void AppViewModel::setCamera(double yaw_deg, double pitch_deg, double distance, double target_x,
                             double target_y, double target_z) {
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

void AppViewModel::syncNativeMenuBar(const QVariantList& menus) {
    QPointer<AppViewModel> self(this);
    SyncNativeMenuBar(
        menus,
        [self](const QString& item_id) {
            if (!self.isNull()) {
                emit self->nativeMenuItemTriggered(item_id);
            }
        },
        [self]() {
            if (!self.isNull()) {
                emit self->nativeMenuAboutToOpen();
            }
        });
}

void AppViewModel::clearNativeMenuBar() {
    ClearNativeMenuBar();
}

QVariantList AppViewModel::nativeMenuBarModel() const {
    return GetNativeMenuBarModel();
}

bool AppViewModel::triggerNativeMenuItem(const QString& item_id) {
    return TriggerNativeMenuItem(item_id);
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

QPointF AppViewModel::windowGlobalOrigin(QWindow* window) const {
    return GetNativeWindowGlobalOrigin(window);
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

QString AppViewModel::panelDockMode(const QString& panel_key) const {
    const std::string key = panel_key.toStdString();
    const auto& st = controller_.GetState();
    if (key == "displays") {
        return QString::fromStdString(PanelDockModeToString(st.displays_panel.mode));
    }
    if (key == "selection") {
        return QString::fromStdString(PanelDockModeToString(st.selection_panel.mode));
    }
    if (key == "details") {
        return QString::fromStdString(PanelDockModeToString(st.details_panel.mode));
    }
    if (key == "images") {
        return QString::fromStdString(PanelDockModeToString(st.images_panel.mode));
    }
    if (key == "logs" || key.rfind("log:", 0) == 0) {
        return QString::fromStdString(PanelDockModeToString(st.logs_panel.mode));
    }
    if (key == "debug") {
        return QString::fromStdString(PanelDockModeToString(st.debug_panel.mode));
    }
    return QStringLiteral("dock");
}

void AppViewModel::setPanelDockMode(const QString& panel_key, const QString& mode) {
    const QString normalized =
        (mode == QStringLiteral("float")) ? QStringLiteral("float") : QStringLiteral("dock");
    if (panelDockMode(panel_key) == normalized) {
        return;
    }
    JsonValue args = JsonValue::MakeObject();
    args.SetField("panel", panel_key.toStdString());
    args.SetField("mode", normalized.toStdString());
    controller_.ExecuteCommand("ui.set_panel_dock_mode", args);
}

void AppViewModel::setSidebarLayout(const QString& side, const QStringList& panels,
                                    const QVariantMap& weights) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("side", side.toStdString());
    if (!panels.isEmpty()) {
        JsonValue arr = JsonValue::MakeArray();
        for (const QString& p : panels) {
            arr.PushBack(p.toStdString());
        }
        args.SetField("panels", std::move(arr));
    }
    if (!weights.isEmpty()) {
        JsonValue w_obj = JsonValue::MakeObject();
        for (auto it = weights.constBegin(); it != weights.constEnd(); ++it) {
            bool ok = false;
            const double val = it.value().toDouble(&ok);
            if (ok && std::isfinite(val) && val > 0.0) {
                w_obj.SetField(it.key().toStdString(), val);
            }
        }
        args.SetField("weights", std::move(w_obj));
    }
    controller_.ExecuteCommand("ui.set_sidebar_layout", args);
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

void AppViewModel::setRendererSyncPose(const QString& id, const QString& pose_type,
                                       const QString& pose_topic) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    if (pose_type.isEmpty() || pose_type == QStringLiteral("None") || pose_topic.isEmpty() ||
        pose_topic == QStringLiteral("None")) {
        args.SetField("sync_pose_type", "None");
        args.SetField("sync_pose_topic", "None");
    } else {
        args.SetField("sync_pose_type", pose_type.toStdString());
        args.SetField("sync_pose_topic", pose_topic.toStdString());
    }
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

void AppViewModel::setRendererAxisColor(const QString& id, const QString& axis,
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

void AppViewModel::setRendererTofColor(const QString& id, const QString& sensor,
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

void AppViewModel::setRendererModelPath(const QString& id, const QString& model_path) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("model_path", model_path.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererScale(const QString& id, double scale) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("scale", scale);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererYawDeg(const QString& id, double yaw_deg) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("yaw_deg", yaw_deg);
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererRenderMode(const QString& id, const QString& render_mode) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("render_mode", render_mode.toStdString());
    controller_.ExecuteCommand("renderer.update", args);
}

void AppViewModel::setRendererVoxelScale(const QString& id, double voxel_scale) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("id", id.toStdString());
    args.SetField("voxel_scale", voxel_scale);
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
    JsonValue args = JsonValue::MakeObject();
    args.SetField("visible", visible);
    controller_.ExecuteCommand("ui.set_log_panel_visible", args);
}

void AppViewModel::closeLogPanel() {
    setLogPanelVisible(false);
}

void AppViewModel::setActiveLogViewId(const QString& renderer_id) {
    const std::string target_id = renderer_id.toStdString();
    if (selected_log_view_id_ == target_id) {
        return;
    }
    selected_log_view_id_ = target_id;
    SyncLogModels();
    emit stateChanged();
}

void AppViewModel::setDetailsPanelVisible(bool visible) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("visible", visible);
    controller_.ExecuteCommand("ui.set_details_panel_visible", args);
}

void AppViewModel::closeDetailsPanel() {
    setDetailsPanelVisible(false);
}

void AppViewModel::setImagesPanelVisible(bool visible) {
    JsonValue args = JsonValue::MakeObject();
    args.SetField("visible", visible);
    controller_.ExecuteCommand("ui.set_images_panel_visible", args);
}

void AppViewModel::closeImagesPanel() {
    setImagesPanelVisible(false);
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

void AppViewModel::performBoxSelect(double x0, double y0, double x1, double y1,
                                    double viewport_width, double viewport_height) {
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

    auto find_share_dir = [](const QString& start_dir) -> QString {
        if (start_dir.isEmpty()) {
            return QString();
        }
        QDir cursor(start_dir);
        for (int depth = 0; depth < 6; ++depth) {
            const QString candidate = cursor.filePath(QStringLiteral("SHARE_DIR"));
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

    const QString from_cwd = find_share_dir(QDir::currentPath());
    if (!from_cwd.isEmpty()) {
        return from_cwd;
    }

    const QString from_app = find_share_dir(QCoreApplication::applicationDirPath());
    if (!from_app.isEmpty()) {
        return from_app;
    }

    if (!env_path.isEmpty()) {
        return QDir::cleanPath(env_path);
    }
    return QDir::cleanPath(QDir::currentPath() + QStringLiteral("/SHARE_DIR"));
}

QVariantMap AppViewModel::browseDirectory(const QString& path, bool show_files, bool show_hidden,
                                          const QString& sort_field, bool sort_ascending) const {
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

    const bool is_zh = (controller_.GetState().language == UiLanguage::ZhCn);
    QVariantMap result;
    const QFileInfo dir_info(resolved);
    if (!dir_info.exists() || !dir_info.isDir()) {
        result.insert(QStringLiteral("ok"), false);
        result.insert(QStringLiteral("error"),
                      (is_zh ? QStringLiteral("找不到目录: ") : QStringLiteral("Directory not found: ")) +
                          resolved);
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
            row.type_label = is_zh ? QStringLiteral("文件夹") : QStringLiteral("Folder");
        } else {
            const QString suffix = info.suffix().trimmed();
            if (is_zh) {
                row.type_label =
                    suffix.isEmpty() ? QStringLiteral("文件") : (suffix.toUpper() + QStringLiteral(" 文件"));
            } else {
                row.type_label = suffix.isEmpty() ? QStringLiteral("File")
                                                  : (suffix.toUpper() + QStringLiteral(" File"));
            }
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
