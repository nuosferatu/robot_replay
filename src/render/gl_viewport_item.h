#ifndef ROBOT_REPLAY_RENDER_GL_VIEWPORT_ITEM_H_
#define ROBOT_REPLAY_RENDER_GL_VIEWPORT_ITEM_H_

#include <functional>
#include <string>
#include <vector>

#include <QPointF>
#include <QQuickFramebufferObject>
#include <QRectF>

#include "core/model/snapshot.h"
#include "core/selection/selection_types.h"
#include "core/state/app_state.h"

namespace robot_replay {

// 工作区静态 STL 模型渲染规格（由 Workspace 参数配置窗口勾选或指定路径加载）
struct StaticModelRenderSpec {
    std::string model_path;
    std::string color_name = "cyan";
    float alpha = 0.75f;
    std::string render_mode = "fill";
    float scale = 1.0f;
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    float offset_z = 0.0f;
    float yaw_deg = 0.0f;
};

// 供渲染线程只读消费的场景数据快照（在 synchronize 同步点一次性采集）
struct ViewportSceneData {
    WorldSnapshot snapshot;
    std::vector<RendererConfigPtr> renderers;
    CoordFrame coord_frame = CoordFrame::Map;
    SelectionHighlightSnapshot selection_highlight;
    std::vector<StaticModelRenderSpec> workspace_static_models;
};

// 嵌入在 QML 中的独立 OpenGL 3.3 Core 渲染视口。
// 通过清晰的属性只读获取相机与图层配置，通过纯 C++ SceneProvider 零拷贝读取当前帧快照，
// 并将鼠标交互产生的视角变化经信号上报，确保 UI 与 AI 命令管线始终维持单一事实来源。
class GlViewportItem : public QQuickFramebufferObject {
    Q_OBJECT
    Q_PROPERTY(bool showGrid READ ShowGrid WRITE SetShowGrid NOTIFY renderConfigChanged)
    Q_PROPERTY(bool showAxes READ ShowAxes WRITE SetShowAxes NOTIFY renderConfigChanged)
    Q_PROPERTY(bool lightTheme READ LightTheme WRITE SetLightTheme NOTIFY renderConfigChanged)
    Q_PROPERTY(int sceneRevision READ SceneRevision WRITE SetSceneRevision NOTIFY sceneRevisionChanged)
    Q_PROPERTY(double yawDeg READ YawDeg WRITE SetYawDeg NOTIFY cameraViewChanged)
    Q_PROPERTY(double pitchDeg READ PitchDeg WRITE SetPitchDeg NOTIFY cameraViewChanged)
    Q_PROPERTY(double distance READ Distance WRITE SetDistance NOTIFY cameraViewChanged)
    Q_PROPERTY(double targetX READ TargetX WRITE SetTargetX NOTIFY cameraViewChanged)
    Q_PROPERTY(double targetY READ TargetY WRITE SetTargetY NOTIFY cameraViewChanged)
    Q_PROPERTY(double targetZ READ TargetZ WRITE SetTargetZ NOTIFY cameraViewChanged)
    Q_PROPERTY(QString viewMode READ ViewMode WRITE SetViewMode NOTIFY cameraViewChanged)
    Q_PROPERTY(bool selectToolActive READ SelectToolActive WRITE SetSelectToolActive NOTIFY selectionToolChanged)
    Q_PROPERTY(bool hasSelection READ HasSelection WRITE SetHasSelection NOTIFY selectionToolChanged)
    Q_PROPERTY(bool selectionDragging READ SelectionDragging NOTIFY selectionOverlayChanged)
    Q_PROPERTY(QRectF selectionRect READ SelectionRect NOTIFY selectionOverlayChanged)

public:
    using SceneProvider = std::function<ViewportSceneData()>;

    explicit GlViewportItem(QQuickItem* parent = nullptr);

    // 注册全局场景提供器（由应用入口注入，避免 QML 传递大块点云数据）
    static void SetGlobalSceneProvider(SceneProvider provider);

    Renderer* createRenderer() const override;

    bool ShowGrid() const { return viewport_config_.show_grid; }
    void SetShowGrid(bool visible);

    bool ShowAxes() const { return viewport_config_.show_axes; }
    void SetShowAxes(bool visible);

    bool LightTheme() const { return viewport_config_.theme == ThemeMode::Light; }
    void SetLightTheme(bool is_light);

    int SceneRevision() const { return scene_revision_; }
    void SetSceneRevision(int revision);

    double YawDeg() const { return camera_.yaw_deg; }
    void SetYawDeg(double value);

    double PitchDeg() const { return camera_.pitch_deg; }
    void SetPitchDeg(double value);

    double Distance() const { return camera_.distance; }
    void SetDistance(double value);

    double TargetX() const { return camera_.target_x; }
    void SetTargetX(double value);

    double TargetY() const { return camera_.target_y; }
    void SetTargetY(double value);

    double TargetZ() const { return camera_.target_z; }
    void SetTargetZ(double value);

    QString ViewMode() const { return QString::fromStdString(CameraViewModeToString(camera_.view_mode)); }
    void SetViewMode(const QString& mode);

    bool SelectToolActive() const { return select_tool_active_; }
    void SetSelectToolActive(bool active);

    bool HasSelection() const { return has_selection_; }
    void SetHasSelection(bool has_selection);

    bool SelectionDragging() const { return selection_dragging_; }
    QRectF SelectionRect() const { return selection_rect_; }

    CameraState GetCameraSnapshot() const { return camera_; }
    ViewportConfig GetViewportConfigSnapshot() const { return viewport_config_; }
    ViewportSceneData FetchSceneData() const;

signals:
    void renderConfigChanged();
    void sceneRevisionChanged();
    void cameraViewChanged();
    void selectionToolChanged();
    void selectionOverlayChanged();
    void cameraInteractionRequested(double yaw_deg,
                                    double pitch_deg,
                                    double distance,
                                    double target_x,
                                    double target_y,
                                    double target_z);
    void boxSelectionCommitted(double x0,
                               double y0,
                               double x1,
                               double y1,
                               double viewport_width,
                               double viewport_height);
    void clearSelectionRequested();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    enum class DragMode {
        None,
        Orbit,
        Pan,
        BoxSelect
    };

    CameraState camera_;
    ViewportConfig viewport_config_;
    int scene_revision_ = 0;
    bool select_tool_active_ = false;
    bool has_selection_ = false;
    bool selection_dragging_ = false;
    bool drag_moved_ = false;
    DragMode drag_mode_ = DragMode::None;
    QPointF press_mouse_pos_;
    QPointF last_mouse_pos_;
    QRectF selection_rect_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_RENDER_GL_VIEWPORT_ITEM_H_
