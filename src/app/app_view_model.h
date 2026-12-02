#ifndef ROBOT_REPLAY_APP_APP_VIEW_MODEL_H_
#define ROBOT_REPLAY_APP_APP_VIEW_MODEL_H_

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QWindow>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/font_loader.h"
#include "core/state/app_controller.h"

namespace robot_replay {

class LogListModel;

// Tracks 非模态窗口扁平化行描述（组名行或已开启渲染器对应的 Topic 轨道行）
struct TrackRowDescriptor {
    bool is_group = false;
    RendererKind renderer_kind = RendererKind::PointCloud;
    DataType data_type = DataType::Unknown;
    std::string group_key;
    std::string label;
    std::string topic;
    int topic_count = 0;
    bool has_matched_slice = false;
    int64_t matched_ts_ms = 0;
};

// 极薄的 QML 桥接层：只读暴露核心状态与回放遥测，所有 UI 操作统一转发给 AI-Native 命令中心
class AppViewModel : public QObject {
    Q_OBJECT

    Q_PROPERTY(QString themeMode READ ThemeModeString NOTIFY stateChanged)
    Q_PROPERTY(bool isLightTheme READ IsLightTheme NOTIFY stateChanged)
    Q_PROPERTY(QString iconStyle READ IconStyleString NOTIFY stateChanged)
    Q_PROPERTY(QString layoutDensity READ LayoutDensityString NOTIFY stateChanged)
    Q_PROPERTY(QString uiScale READ UiScaleString NOTIFY stateChanged)
    Q_PROPERTY(double uiScaleFactor READ UiScaleFactor NOTIFY stateChanged)
    Q_PROPERTY(QString language READ LanguageString NOTIFY stateChanged)
    Q_PROPERTY(QString asyncLoadMode READ AsyncLoadModeString NOTIFY stateChanged)
    Q_PROPERTY(QString uiFont READ UiFontId NOTIFY stateChanged)
    Q_PROPERTY(QString monoFont READ MonoFontId NOTIFY stateChanged)
    Q_PROPERTY(int uiFontSize READ UiFontSize NOTIFY stateChanged)
    Q_PROPERTY(int monoFontSize READ MonoFontSize NOTIFY stateChanged)
    Q_PROPERTY(QString uiFontFamily READ UiFontFamily NOTIFY stateChanged)
    Q_PROPERTY(QString monoFontFamily READ MonoFontFamily NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap tooltipsCatalog READ TooltipsCatalog NOTIFY stateChanged)

    Q_PROPERTY(bool showGrid READ ShowGrid NOTIFY stateChanged)
    Q_PROPERTY(bool showAxes READ ShowAxes NOTIFY stateChanged)
    Q_PROPERTY(QString coordFrame READ CoordFrame NOTIFY stateChanged)
    Q_PROPERTY(int sceneRevision READ SceneRevision NOTIFY stateChanged)

    Q_PROPERTY(bool leftPanelVisible READ LeftPanelVisible NOTIFY stateChanged)
    Q_PROPERTY(int leftPanelWidth READ LeftPanelWidth NOTIFY stateChanged)
    Q_PROPERTY(int rightPanelWidth READ RightPanelWidth NOTIFY stateChanged)
    Q_PROPERTY(int layoutRevision READ LayoutRevision NOTIFY stateChanged)
    Q_PROPERTY(QStringList leftSidebarPanels READ LeftSidebarPanels NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap leftSidebarWeights READ LeftSidebarWeights NOTIFY stateChanged)
    Q_PROPERTY(QStringList rightSidebarPanels READ RightSidebarPanels NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap rightSidebarWeights READ RightSidebarWeights NOTIFY stateChanged)
    Q_PROPERTY(bool cameraExpanded READ CameraExpanded NOTIFY stateChanged)
    Q_PROPERTY(bool debugPanelVisible READ DebugPanelVisible NOTIFY stateChanged)
    Q_PROPERTY(bool selectionPanelVisible READ SelectionPanelVisible NOTIFY stateChanged)
    Q_PROPERTY(bool logPanelVisible READ LogPanelVisible NOTIFY stateChanged)
    Q_PROPERTY(bool detailsPanelVisible READ DetailsPanelVisible NOTIFY stateChanged)
    Q_PROPERTY(bool imagesPanelVisible READ ImagesPanelVisible NOTIFY stateChanged)
    Q_PROPERTY(bool settingsWindowOpen READ SettingsWindowOpen NOTIFY stateChanged)
    Q_PROPERTY(bool configWindowOpen READ ConfigWindowOpen NOTIFY stateChanged)
    Q_PROPERTY(bool tracksWindowOpen READ TracksWindowOpen NOTIFY stateChanged)
    Q_PROPERTY(QString tracksGroupBy READ TracksGroupBy NOTIFY stateChanged)
    Q_PROPERTY(QVariantList tracksRowsModel READ TracksRowsModel NOTIFY stateChanged)
    Q_PROPERTY(QVariantList workspaceConfigGroups READ WorkspaceConfigGroups NOTIFY stateChanged)

    Q_PROPERTY(QString activeWorkspace READ ActiveWorkspace NOTIFY stateChanged)
    Q_PROPERTY(bool workspaceModified READ WorkspaceModified NOTIFY stateChanged)
    Q_PROPERTY(bool confirmUnsavedWorkspace READ ConfirmUnsavedWorkspace NOTIFY stateChanged)
    Q_PROPERTY(QStringList availableWorkspaces READ AvailableWorkspaces NOTIFY stateChanged)
    Q_PROPERTY(QStringList recentLogDirectories READ RecentLogDirectories NOTIFY stateChanged)

    Q_PROPERTY(QString statusMessage READ StatusMessage NOTIFY stateChanged)
    Q_PROPERTY(QString statusLevel READ StatusLevel NOTIFY stateChanged)
    Q_PROPERTY(QString statusRightInfo READ StatusRightInfo NOTIFY stateChanged)
    Q_PROPERTY(QString currentTimestampHudText READ CurrentTimestampHudText NOTIFY stateChanged)

    Q_PROPERTY(double cameraYawDeg READ CameraYawDeg NOTIFY stateChanged)
    Q_PROPERTY(double cameraPitchDeg READ CameraPitchDeg NOTIFY stateChanged)
    Q_PROPERTY(double cameraDistance READ CameraDistance NOTIFY stateChanged)
    Q_PROPERTY(double cameraTargetX READ CameraTargetX NOTIFY stateChanged)
    Q_PROPERTY(double cameraTargetY READ CameraTargetY NOTIFY stateChanged)
    Q_PROPERTY(double cameraTargetZ READ CameraTargetZ NOTIFY stateChanged)
    Q_PROPERTY(QString cameraViewMode READ CameraViewMode NOTIFY stateChanged)
    Q_PROPERTY(bool isCameraModified READ IsCameraModified NOTIFY stateChanged)

    // M1 回放与时间轴只读绑定属性
    Q_PROPERTY(QString logDirectory READ LogDirectory NOTIFY stateChanged)
    Q_PROPERTY(QString playbackStatus READ PlaybackStatusString NOTIFY stateChanged)
    Q_PROPERTY(bool isPlaying READ IsPlaying NOTIFY stateChanged)
    Q_PROPERTY(bool hasPlaybackData READ HasPlaybackData NOTIFY stateChanged)
    Q_PROPERTY(bool loadingData READ LoadingData NOTIFY stateChanged)
    Q_PROPERTY(bool loadingPaused READ LoadingPaused NOTIFY stateChanged)
    Q_PROPERTY(bool loadingFinished READ LoadingFinished NOTIFY stateChanged)
    Q_PROPERTY(double startTsMs READ StartTsMs NOTIFY stateChanged)
    Q_PROPERTY(double currentTsMs READ CurrentTsMs NOTIFY stateChanged)
    Q_PROPERTY(double maxPlayedTsMs READ MaxPlayedTsMs NOTIFY stateChanged)
    Q_PROPERTY(double loadedEndTsMs READ LoadedEndTsMs NOTIFY stateChanged)
    Q_PROPERTY(QString targetSpeed READ TargetSpeed NOTIFY stateChanged)
    Q_PROPERTY(QString lastNormalSpeed READ LastNormalSpeed NOTIFY stateChanged)
    Q_PROPERTY(QString actualSpeedText READ ActualSpeedText NOTIFY stateChanged)
    Q_PROPERTY(QString actualSimSpeedText READ ActualSimSpeedText NOTIFY stateChanged)
    Q_PROPERTY(QString stepFilter READ StepFilter NOTIFY stateChanged)
    Q_PROPERTY(QString stepFilterDisplay READ StepFilterDisplay NOTIFY stateChanged)
    Q_PROPERTY(QString stepFilterBadge READ StepFilterBadge NOTIFY stateChanged)
    Q_PROPERTY(QStringList stepOptions READ StepOptions NOTIFY stateChanged)
    Q_PROPERTY(QVariantList stepOptionItems READ StepOptionItems NOTIFY stateChanged)

    // 侧边栏可折叠渲染器配置模型与多 LogView 面板数据
    Q_PROPERTY(QVariantList renderersModel READ RenderersModel NOTIFY stateChanged)
    Q_PROPERTY(QVariantList logViewsModel READ LogViewsModel NOTIFY stateChanged)
    Q_PROPERTY(QVariantList visibleLogsModel READ VisibleLogsModel NOTIFY stateChanged)
    Q_PROPERTY(QString activeLogViewId READ ActiveLogViewId NOTIFY stateChanged)
    Q_PROPERTY(QStringList logViewAvailableTags READ LogViewAvailableTags NOTIFY stateChanged)
    Q_PROPERTY(QString logViewTagFilter READ LogViewTagFilter NOTIFY stateChanged)
    Q_PROPERTY(bool logViewRainbowColors READ LogViewRainbowColors NOTIFY stateChanged)
    Q_PROPERTY(bool logViewShowTag READ LogViewShowTag NOTIFY stateChanged)
    Q_PROPERTY(bool logViewFollow READ LogViewFollow NOTIFY stateChanged)

    // Details 与 Images 面板数据及统一运行期 Decay（默认 100ms，不计入工作区布局）
    Q_PROPERTY(double detailsDecayMs READ DetailsDecayMs NOTIFY stateChanged)
    Q_PROPERTY(double imagesDecayMs READ ImagesDecayMs NOTIFY stateChanged)
    Q_PROPERTY(QVariantList detailsGroupsModel READ DetailsGroupsModel NOTIFY stateChanged)
    Q_PROPERTY(QVariantList imagesGroupsModel READ ImagesGroupsModel NOTIFY stateChanged)

    // 3D 视口框选与 Selection 面板只读属性
    Q_PROPERTY(bool selectionToolActive READ SelectionToolActive NOTIFY stateChanged)
    Q_PROPERTY(bool selectionCanUse READ SelectionCanUse NOTIFY stateChanged)
    Q_PROPERTY(QString selectionGranularity READ SelectionGranularityString NOTIFY stateChanged)
    Q_PROPERTY(QString selectionContainment READ SelectionContainmentString NOTIFY stateChanged)
    Q_PROPERTY(QString selectionOcclusion READ SelectionOcclusionString NOTIFY stateChanged)
    Q_PROPERTY(QString selectionHighlightStyle READ SelectionHighlightStyleString NOTIFY stateChanged)
    Q_PROPERTY(bool hasSelection READ HasSelection NOTIFY stateChanged)
    Q_PROPERTY(int selectionCount READ SelectionCount NOTIFY stateChanged)
    Q_PROPERTY(int selectionTotalMatchedCount READ SelectionTotalMatchedCount NOTIFY stateChanged)
    Q_PROPERTY(QString selectionCapturedTsText READ SelectionCapturedTsText NOTIFY stateChanged)
    Q_PROPERTY(QVariantList selectionItemsModel READ SelectionItemsModel NOTIFY selectionItemsChanged)

    // 当前活动顶层窗口（用于 Window 菜单选中对勾与最小化/最大化/全屏操作）
    Q_PROPERTY(QWindow* activeAppWindow READ ActiveAppWindow NOTIFY activeAppWindowChanged)

    // Debug & Probe 结构化探针视图
    Q_PROPERTY(QString probeStateJson READ ProbeStateJson NOTIFY stateChanged)
    Q_PROPERTY(QString snapshotProbeJson READ SnapshotProbeJson NOTIFY stateChanged)
    Q_PROPERTY(QString bufferStatsJson READ BufferStatsJson NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap memoryStatsModel READ MemoryStatsModel NOTIFY stateChanged)
    Q_PROPERTY(QString memoryStatsJson READ MemoryStatsJson NOTIFY stateChanged)
    Q_PROPERTY(QString traceEventsJson READ TraceEventsJson NOTIFY stateChanged)
    Q_PROPERTY(QString capabilitiesJson READ CapabilitiesJson NOTIFY stateChanged)

public:
    explicit AppViewModel(AppController& controller,
                          QString ui_font_family = QStringLiteral("Sarasa UI SC"),
                          QString mono_font_family = QStringLiteral("Maple Mono CN"),
                          QObject* parent = nullptr);
    explicit AppViewModel(AppController& controller,
                          LoadedFontFamilies loaded_fonts,
                          QObject* parent = nullptr);
    ~AppViewModel() override;

    QString ThemeModeString() const;
    bool IsLightTheme() const;
    QString IconStyleString() const;
    QString LayoutDensityString() const;
    QString UiScaleString() const;
    double UiScaleFactor() const;
    QString LanguageString() const;
    QString AsyncLoadModeString() const;
    QString UiFontId() const;
    QString MonoFontId() const;
    int UiFontSize() const;
    int MonoFontSize() const;
    QString UiFontFamily() const { return ui_font_family_; }
    QString MonoFontFamily() const { return mono_font_family_; }
    QVariantMap TooltipsCatalog() const { return tooltips_catalog_; }

    bool ShowGrid() const;
    bool ShowAxes() const;
    QString CoordFrame() const;
    int SceneRevision() const { return scene_revision_; }

    bool LeftPanelVisible() const;
    int LeftPanelWidth() const;
    int RightPanelWidth() const;
    int LayoutRevision() const;
    QStringList LeftSidebarPanels() const;
    QVariantMap LeftSidebarWeights() const;
    QStringList RightSidebarPanels() const;
    QVariantMap RightSidebarWeights() const;
    bool CameraExpanded() const;
    bool DebugPanelVisible() const;
    bool SelectionPanelVisible() const;
    bool LogPanelVisible() const;
    bool DetailsPanelVisible() const;
    bool ImagesPanelVisible() const;
    bool SettingsWindowOpen() const;
    bool ConfigWindowOpen() const;
    bool TracksWindowOpen() const;
    QString TracksGroupBy() const;
    QVariantList TracksRowsModel() const;
    QVariantList WorkspaceConfigGroups() const;

    // 供 C++ 轨道画布（TrackTimelineItem）与测试直接读取的零拷贝/轻量化 Tracks 查询接口
    std::vector<TrackRowDescriptor> BuildTrackRows() const;
    const PlaybackState& PlaybackStateRef() const { return controller_.Playback().GetState(); }
    void MarkTrackOccupiedPixels(DataType data_type,
                                 const std::string& topic,
                                 int64_t start_ts_ms,
                                 int64_t end_ts_ms,
                                 int pixel_bins,
                                 std::vector<uint8_t>& occupied) const;
    // 区分数据阶段投影：store_occupied 表示已入快照仓库（TimelineStore），staging_occupied 表示尚在待分发队列（OrderedStagingQueue）
    void MarkTrackOccupiedPixelsByStage(DataType data_type,
                                        const std::string& topic,
                                        int64_t start_ts_ms,
                                        int64_t end_ts_ms,
                                        int pixel_bins,
                                        std::vector<uint8_t>& store_occupied,
                                        std::vector<uint8_t>& staging_occupied) const;
    std::optional<int64_t> FindNearestTrackTimestamp(DataType data_type,
                                                     const std::string& topic,
                                                     int64_t target_ts_ms,
                                                     int64_t min_ts_ms,
                                                     int64_t max_ts_ms) const;

    QString ActiveWorkspace() const;
    bool WorkspaceModified() const;
    bool ConfirmUnsavedWorkspace() const;
    QStringList AvailableWorkspaces() const;
    QStringList RecentLogDirectories() const;

    QString StatusMessage() const;
    QString StatusLevel() const;
    QString StatusRightInfo() const;
    QString CurrentTimestampHudText() const;

    double CameraYawDeg() const;
    double CameraPitchDeg() const;
    double CameraDistance() const;
    double CameraTargetX() const;
    double CameraTargetY() const;
    double CameraTargetZ() const;
    QString CameraViewMode() const;
    bool IsCameraModified() const;

    QString LogDirectory() const;
    QString PlaybackStatusString() const;
    bool IsPlaying() const;
    bool HasPlaybackData() const;
    bool LoadingData() const;
    bool LoadingPaused() const;
    bool LoadingFinished() const;
    double StartTsMs() const;
    double CurrentTsMs() const;
    double MaxPlayedTsMs() const;
    double LoadedEndTsMs() const;
    QString TargetSpeed() const;
    QString LastNormalSpeed() const;
    QString ActualSpeedText() const;
    QString ActualSimSpeedText() const;
    QString StepFilter() const;
    QString StepFilterDisplay() const;
    QString StepFilterBadge() const;
    QStringList StepOptions() const;
    QVariantList StepOptionItems() const;

    QVariantList RenderersModel() const;
    QVariantList LogViewsModel() const;
    QVariantList VisibleLogsModel() const;
    QString ActiveLogViewId() const;
    QStringList LogViewAvailableTags() const;
    QString LogViewTagFilter() const;
    bool LogViewRainbowColors() const;
    bool LogViewShowTag() const;
    bool LogViewFollow() const;
    double DetailsDecayMs() const;
    double ImagesDecayMs() const;
    QVariantList DetailsGroupsModel() const;
    QVariantList ImagesGroupsModel() const;
    bool SelectionToolActive() const;
    bool SelectionCanUse() const;
    QString SelectionGranularityString() const;
    QString SelectionContainmentString() const;
    QString SelectionOcclusionString() const;
    QString SelectionHighlightStyleString() const;
    bool HasSelection() const;
    int SelectionCount() const;
    int SelectionTotalMatchedCount() const;
    QString SelectionCapturedTsText() const;
    QVariantList SelectionItemsModel() const;
    QWindow* ActiveAppWindow() const;

    QString ProbeStateJson() const;
    QString SnapshotProbeJson() const;
    QString BufferStatsJson() const;
    QVariantMap MemoryStatsModel() const;
    QString MemoryStatsJson() const;
    QString TraceEventsJson() const;
    QString CapabilitiesJson() const;

    // 原有基础 UI 与视口命令入口
    Q_INVOKABLE void setTheme(const QString& theme);
    Q_INVOKABLE void setIconStyle(const QString& style);
    Q_INVOKABLE void setLayoutDensity(const QString& density);
    Q_INVOKABLE void setUiScale(const QString& scale);
    Q_INVOKABLE void setLanguage(const QString& language);
    Q_INVOKABLE void setAsyncLoadMode(const QString& mode);
    Q_INVOKABLE void setUiFont(const QString& font_id);
    Q_INVOKABLE void setMonoFont(const QString& font_id);
    Q_INVOKABLE void setUiFontSize(int size);
    Q_INVOKABLE void setMonoFontSize(int size);
    Q_INVOKABLE void setGridVisible(bool visible);
    Q_INVOKABLE void setAxesVisible(bool visible);
    Q_INVOKABLE void setCoordFrame(const QString& frame);
    Q_INVOKABLE void setLeftPanelVisible(bool visible);
    Q_INVOKABLE void setDebugPanelVisible(bool visible);
    Q_INVOKABLE void setSelectionPanelVisible(bool visible);
    Q_INVOKABLE void setSelectionToolActive(bool active);
    Q_INVOKABLE void setSelectionGranularity(const QString& granularity);
    Q_INVOKABLE void setSelectionContainment(const QString& containment);
    Q_INVOKABLE void setSelectionOcclusion(const QString& occlusion);
    Q_INVOKABLE void setSelectionHighlightStyle(const QString& style);
    Q_INVOKABLE void performBoxSelect(double x0,
                                      double y0,
                                      double x1,
                                      double y1,
                                      double viewport_width,
                                      double viewport_height);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void setSelectionItemExpanded(const QString& key, bool expanded);
    Q_INVOKABLE void setSettingsWindowOpen(bool open);
    Q_INVOKABLE void setConfigWindowOpen(bool open);
    Q_INVOKABLE void setTracksWindowOpen(bool open);
    Q_INVOKABLE void setTracksGroupBy(const QString& mode);
    Q_INVOKABLE QVariantMap queryTrackItemDetail(const QString& data_type,
                                                 const QString& topic,
                                                 double ts_ms) const;
    Q_INVOKABLE void setWorkspaceConfigBool(const QString& group,
                                            const QString& key,
                                            bool value);
    Q_INVOKABLE void setWorkspaceConfigValue(const QString& group,
                                             const QString& key,
                                             const QVariant& value);
    Q_INVOKABLE void resetCamera();
    Q_INVOKABLE void clearTrace();
    Q_INVOKABLE void setCameraViewMode(const QString& mode);
    Q_INVOKABLE void setCamera(double yaw_deg,
                               double pitch_deg,
                               double distance,
                               double target_x,
                               double target_y,
                               double target_z);
    Q_INVOKABLE QVariantList visibleLogsFor(const QString& renderer_id) const;
    Q_INVOKABLE QObject* logModelFor(const QString& renderer_id);
    Q_INVOKABLE QString queryProbeJson(const QString& probe_name) const;
    Q_INVOKABLE void syncNativeMenuBar(const QVariantList& menus);
    Q_INVOKABLE void clearNativeMenuBar();
    Q_INVOKABLE QVariantList nativeMenuBarModel() const;
    Q_INVOKABLE bool triggerNativeMenuItem(const QString& item_id);
    Q_INVOKABLE void bringAllWindowsToFront(QWindow* main_window);
    Q_INVOKABLE void activateWindow(QWindow* window);
    Q_INVOKABLE QPointF windowGlobalOrigin(QWindow* window) const;
    Q_INVOKABLE void scheduleRepaintAllWindows();
    Q_INVOKABLE void copyToClipboard(const QString& text);

    // M1 数据目录、回放控制与渲染器管理命令入口
    Q_INVOKABLE void setLogDirectory(const QString& dir_or_url);
    Q_INVOKABLE void removeRecentLogDirectory(const QString& dir_path);
    Q_INVOKABLE void selectWorkspace(const QString& name);
    Q_INVOKABLE void saveWorkspaceLayout();
    Q_INVOKABLE void revertWorkspaceLayout();
    Q_INVOKABLE void setConfirmUnsavedWorkspace(bool enabled);
    Q_INVOKABLE void setPanelWidths(int left_width, int right_width);
    Q_INVOKABLE QString panelDockMode(const QString& panel_key) const;
    Q_INVOKABLE void setPanelDockMode(const QString& panel_key, const QString& mode);
    Q_INVOKABLE void setSidebarLayout(const QString& side,
                                      const QStringList& panels,
                                      const QVariantMap& weights);
    Q_INVOKABLE void setCameraExpanded(bool expanded);
    Q_INVOKABLE void togglePlayPause();
    Q_INVOKABLE void stopPlayback();
    Q_INVOKABLE void seekTo(double timestamp_ms);
    Q_INVOKABLE void stepNext();
    Q_INVOKABLE void stepPrev();
    Q_INVOKABLE void setTargetSpeed(const QString& speed_label);
    Q_INVOKABLE void setStepFilter(const QString& filter);

    Q_INVOKABLE void addRenderer(const QString& kind);
    Q_INVOKABLE void duplicateRenderer(const QString& id);
    Q_INVOKABLE void moveRenderer(const QString& id, const QString& direction);
    Q_INVOKABLE void removeRenderer(const QString& id);
    Q_INVOKABLE void setRendererEnabled(const QString& id, bool enabled);
    Q_INVOKABLE void setRendererExpanded(const QString& id, bool expanded);
    Q_INVOKABLE void setRendererName(const QString& id, const QString& name);
    Q_INVOKABLE void setRendererTopic(const QString& id, const QString& topic);
    Q_INVOKABLE void setRendererDecayMs(const QString& id, double decay_ms);
    Q_INVOKABLE void setRendererSyncPoseType(const QString& id, const QString& pose_type);
    Q_INVOKABLE void setRendererSyncPoseTopic(const QString& id, const QString& pose_topic);
    Q_INVOKABLE void setRendererSyncPose(const QString& id,
                                         const QString& pose_type,
                                         const QString& pose_topic);
    Q_INVOKABLE void setRendererColor(const QString& id, const QString& color_name);
    Q_INVOKABLE void setRendererPointSize(const QString& id, double size);
    Q_INVOKABLE void setRendererGridResolution(const QString& id, double resolution);
    Q_INVOKABLE void setRendererGridSubdivisions(const QString& id, int subdivisions);
    Q_INVOKABLE void setRendererGridMajorCells(const QString& id, int major_cells);
    Q_INVOKABLE void setRendererAxesShapeStyle(const QString& id, const QString& shape_style);
    Q_INVOKABLE void setRendererAxesStyle(const QString& id, const QString& style);
    Q_INVOKABLE void setRendererAxisColor(const QString& id,
                                          const QString& axis,
                                          const QString& color_name);
    Q_INVOKABLE void setRendererTofColor(const QString& id,
                                         const QString& sensor,
                                         const QString& color_name);
    Q_INVOKABLE void setRendererLayerHeightStep(const QString& id, double step);
    Q_INVOKABLE void setRendererAxisLength(const QString& id, double length);
    Q_INVOKABLE void setRendererLineRadius(const QString& id, double radius);
    Q_INVOKABLE void setRendererHeadRatio(const QString& id, double ratio);
    Q_INVOKABLE void setRendererHeadRadius(const QString& id, double radius);
    Q_INVOKABLE void setRendererOriginRadius(const QString& id, double radius);
    Q_INVOKABLE void setRendererRobotColor(const QString& id, const QString& color_name);
    Q_INVOKABLE void setRendererRobotRadius(const QString& id, double radius);
    Q_INVOKABLE void setRendererRobotHeight(const QString& id, double height);
    Q_INVOKABLE void setRendererColorMode(const QString& id, const QString& mode);
    Q_INVOKABLE void setRendererColorChannel(const QString& id, const QString& channel);
    Q_INVOKABLE void setRendererColormap(const QString& id, const QString& colormap);
    Q_INVOKABLE void setRendererColorRange(const QString& id, double min_val, double max_val);
    Q_INVOKABLE void setRendererPoseStyle(const QString& id, const QString& style);
    Q_INVOKABLE void setRendererLength(const QString& id, double length);
    Q_INVOKABLE void setRendererLineWidth(const QString& id, double line_width);
    Q_INVOKABLE void setRendererShowOrientation(const QString& id, bool show_orientation);
    Q_INVOKABLE void setRendererArrowLength(const QString& id, double length);
    Q_INVOKABLE void setRendererArrowLineRadius(const QString& id, double radius);
    Q_INVOKABLE void setRendererArrowHeadRatio(const QString& id, double ratio);
    Q_INVOKABLE void setRendererArrowHeadRadius(const QString& id, double radius);
    Q_INVOKABLE void setRendererAlpha(const QString& id, double alpha);
    Q_INVOKABLE void setRendererRenderMode(const QString& id, const QString& render_mode);
    Q_INVOKABLE void setRendererVoxelScale(const QString& id, double voxel_scale);
    Q_INVOKABLE void setRendererModelPath(const QString& id, const QString& model_path);
    Q_INVOKABLE void setRendererScale(const QString& id, double scale);
    Q_INVOKABLE void setRendererYawDeg(const QString& id, double yaw_deg);
    Q_INVOKABLE void setRendererTagFilter(const QString& id, const QString& tag_filter);
    Q_INVOKABLE void setRendererRainbowColors(const QString& id, bool rainbow_colors);
    Q_INVOKABLE void setRendererShowTag(const QString& id, bool show_tag);
    Q_INVOKABLE void setRendererFollow(const QString& id, bool follow);
    Q_INVOKABLE void setLogPanelVisible(bool visible);
    Q_INVOKABLE void closeLogPanel();
    Q_INVOKABLE void setActiveLogViewId(const QString& renderer_id);
    Q_INVOKABLE void setDetailsPanelVisible(bool visible);
    Q_INVOKABLE void closeDetailsPanel();
    Q_INVOKABLE void setImagesPanelVisible(bool visible);
    Q_INVOKABLE void closeImagesPanel();
    Q_INVOKABLE void setDetailsDecayMs(double decay_ms);
    Q_INVOKABLE void setImagesDecayMs(double decay_ms);

    // 跨平台 QML 模态目录选择器专用文件系统浏览接口
    Q_INVOKABLE QString workingDirectoryPath() const;
    Q_INVOKABLE QString sharedLogDirectoryPath() const;
    Q_INVOKABLE QVariantMap browseDirectory(const QString& path,
                                            bool show_files,
                                            bool show_hidden,
                                            const QString& sort_field,
                                            bool sort_ascending) const;

signals:
    void stateChanged();
    void selectionItemsChanged();
    void activeAppWindowChanged();
    void nativeMenuAboutToOpen();
    void nativeMenuItemTriggered(const QString& item_id);

private:
    const LogViewRendererConfig* ResolveActiveLogViewConfig() const;
    QVariantList BuildVisibleLogsForConfig(const LogViewRendererConfig& log_cfg) const;
    QStringList BuildAvailableTagsForConfig(const LogViewRendererConfig& log_cfg) const;
    void SyncLogModels();
    LogListModel* EnsureLogModel(const std::string& renderer_id);
    void SyncPlaybackTimer();
    void ScheduleRepaintAllWindows();

    AppController& controller_;
    uint64_t listener_id_ = 0;
    std::unordered_map<std::string, LogListModel*> log_models_;
    std::string selected_log_view_id_;
    LoadedFontFamilies loaded_fonts_;
    QString ui_font_family_;
    QString mono_font_family_;
    QVariantMap tooltips_catalog_;
    IconStyle applied_icon_style_ = IconStyle::Rounded;
    ThemeMode applied_theme_mode_ = ThemeMode::Dark;
    UiLanguage applied_language_ = UiLanguage::En;
    std::string applied_ui_font_ = "sarasa_ui_sc";
    std::string applied_mono_font_ = "maple_mono_cn";
    int applied_ui_font_size_ = DEFAULT_UI_FONT_SIZE;
    int applied_mono_font_size_ = DEFAULT_MONO_FONT_SIZE;
    bool applied_settings_open_ = false;
    bool applied_config_open_ = false;
    int scene_revision_ = 0;
    uint64_t applied_selection_revision_ = 0;
    QPointer<QWindow> last_active_window_;

    QTimer playback_timer_;
    QElapsedTimer wall_clock_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_APP_APP_VIEW_MODEL_H_
