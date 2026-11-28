#include "render/gl_viewport_item.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <vector>

#include <QMouseEvent>
#include <QOpenGLBuffer>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFramebufferObjectFormat>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QQuickOpenGLUtils>
#include <QWheelEvent>

#include "render/camera_math.h"

namespace robot_replay {

namespace {

constexpr double ORBIT_SENSITIVITY_DEG_PER_PX = 0.35;
constexpr double PAN_SENSITIVITY_FACTOR = 0.0018;
constexpr double ZOOM_WHEEL_FACTOR = 0.0012;

std::mutex g_scene_provider_mutex;
GlViewportItem::SceneProvider g_scene_provider;

struct ColoredVertex {
    float x;
    float y;
    float z;
    float r;
    float g;
    float b;
};

struct ColorRgb {
    float r = 0.25f;
    float g = 0.85f;
    float b = 0.95f;
};

struct PointCloudDrawBatch {
    float point_size = 3.0f;
    std::vector<ColoredVertex> vertices;
};

ColorRgb ResolvePresetColor(const std::string& color_name, bool light_theme) {
    if (color_name == "gray") {
        return light_theme ? ColorRgb{0.58f, 0.61f, 0.66f} : ColorRgb{0.34f, 0.37f, 0.42f};
    }
    if (color_name == "green") {
        return light_theme ? ColorRgb{0.10f, 0.58f, 0.28f} : ColorRgb{0.28f, 0.86f, 0.48f};
    }
    if (color_name == "amber") {
        return light_theme ? ColorRgb{0.82f, 0.48f, 0.05f} : ColorRgb{0.96f, 0.72f, 0.22f};
    }
    if (color_name == "red") {
        return light_theme ? ColorRgb{0.82f, 0.18f, 0.18f} : ColorRgb{0.94f, 0.36f, 0.34f};
    }
    if (color_name == "blue") {
        return light_theme ? ColorRgb{0.12f, 0.42f, 0.85f} : ColorRgb{0.28f, 0.64f, 0.96f};
    }
    if (color_name == "white") {
        return light_theme ? ColorRgb{0.18f, 0.22f, 0.28f} : ColorRgb{0.92f, 0.94f, 0.97f};
    }
    // 默认 cyan
    return light_theme ? ColorRgb{0.06f, 0.46f, 0.76f} : ColorRgb{0.26f, 0.82f, 0.96f};
}

// 将网格副线颜色向背景色柔和混合，突出主网格与子网格的层次感
ColorRgb BlendMinorGridColor(const ColorRgb& major, bool light_theme) {
    const ColorRgb bg = light_theme ? ColorRgb{0.935f, 0.945f, 0.960f}
                                    : ColorRgb{0.085f, 0.095f, 0.115f};
    constexpr float FACTOR = 0.48f;
    return ColorRgb{
        bg.r + (major.r - bg.r) * FACTOR,
        bg.g + (major.g - bg.g) * FACTOR,
        bg.b + (major.b - bg.b) * FACTOR
    };
}

const char* VERTEX_SHADER_SOURCE = R"(#version 330 core
layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_color;

uniform mat4 u_mvp;
uniform float u_point_size;

out vec3 frag_color;

void main() {
    gl_Position = u_mvp * vec4(in_position, 1.0);
    gl_PointSize = u_point_size;
    frag_color = in_color;
}
)";

const char* FRAGMENT_SHADER_SOURCE = R"(#version 330 core
in vec3 frag_color;
out vec4 out_color;

void main() {
    out_color = vec4(frag_color, 1.0);
}
)";

// 根据 Grid 渲染器的分辨率、大格细分数、大格总数与配色生成网格线
void AppendGridRenderer(std::vector<ColoredVertex>& out_lines,
                        const GridRendererConfig& renderer,
                        bool light_theme) {
    const float resolution = static_cast<float>(std::max(0.05, renderer.grid_resolution));
    const int subdivisions = std::max(1, renderer.grid_subdivisions);
    const int major_cells = std::max(1, renderer.grid_major_cells);

    const int total_minor_cells = major_cells * subdivisions;
    const float half_extent = 0.5f * static_cast<float>(total_minor_cells) * resolution;

    const ColorRgb major_color = ResolvePresetColor(renderer.color_name, light_theme);
    const ColorRgb minor_color = BlendMinorGridColor(major_color, light_theme);

    for (int i = 0; i <= total_minor_cells; ++i) {
        const float coord = -half_extent + static_cast<float>(i) * resolution;
        const bool is_major = (i % subdivisions == 0);
        const ColorRgb& c = is_major ? major_color : minor_color;

        // 平行于 Y 轴的网格线
        out_lines.push_back({coord, -half_extent, 0.0f, c.r, c.g, c.b});
        out_lines.push_back({coord, half_extent, 0.0f, c.r, c.g, c.b});

        // 平行于 X 轴的网格线
        out_lines.push_back({-half_extent, coord, 0.0f, c.r, c.g, c.b});
        out_lines.push_back({half_extent, coord, 0.0f, c.r, c.g, c.b});
    }
}

// 根据 Axes 渲染器的风格（rgb / solid / custom）与三轴独立颜色绘制坐标轴
void AppendAxesRenderer(std::vector<ColoredVertex>& out_lines,
                        const AxesRendererConfig& renderer,
                        bool light_theme) {
    const float len = std::max(0.2f, renderer.axis_length);

    ColorRgb cx = ResolvePresetColor("red", light_theme);
    ColorRgb cy = ResolvePresetColor("green", light_theme);
    ColorRgb cz = ResolvePresetColor("blue", light_theme);

    if (renderer.axes_style == "solid") {
        const ColorRgb solid = ResolvePresetColor(renderer.color_name, light_theme);
        cx = solid;
        cy = solid;
        cz = solid;
    } else if (renderer.axes_style == "custom") {
        cx = ResolvePresetColor(renderer.axis_x_color, light_theme);
        cy = ResolvePresetColor(renderer.axis_y_color, light_theme);
        cz = ResolvePresetColor(renderer.axis_z_color, light_theme);
    }

    // X 轴
    out_lines.push_back({0.0f, 0.0f, 0.002f, cx.r, cx.g, cx.b});
    out_lines.push_back({len, 0.0f, 0.002f, cx.r, cx.g, cx.b});
    // Y 轴
    out_lines.push_back({0.0f, 0.0f, 0.002f, cy.r, cy.g, cy.b});
    out_lines.push_back({0.0f, len, 0.002f, cy.r, cy.g, cy.b});
    // Z 轴
    out_lines.push_back({0.0f, 0.0f, 0.002f, cz.r, cz.g, cz.b});
    out_lines.push_back({0.0f, 0.0f, len, cz.r, cz.g, cz.b});
}

// 在给定位置与偏航角处追加一个清晰锐利的 3D 位姿箭头线段集合
void AppendPoseArrow(std::vector<ColoredVertex>& out_lines,
                     float px,
                     float py,
                     float pz,
                     float yaw_rad,
                     float scale,
                     const ColorRgb& color) {
    const float cos_y = std::cos(yaw_rad);
    const float sin_y = std::sin(yaw_rad);

    auto to_world = [&](float lx, float ly, float lz) -> ColoredVertex {
        return ColoredVertex{
            px + lx * cos_y - ly * sin_y,
            py + lx * sin_y + ly * cos_y,
            pz + lz,
            color.r,
            color.g,
            color.b
        };
    };

    const float len = 1.0f * scale;
    const float head_back = 0.70f * scale;
    const float wing_half = 0.24f * scale;
    const float tail_half = 0.12f * scale;
    const float z_lift = 0.06f;

    const ColoredVertex tail = to_world(0.0f, 0.0f, z_lift);
    const ColoredVertex tip = to_world(len, 0.0f, z_lift);
    const ColoredVertex wing_left = to_world(head_back, wing_half, z_lift);
    const ColoredVertex wing_right = to_world(head_back, -wing_half, z_lift);
    const ColoredVertex base_left = to_world(0.0f, tail_half, z_lift);
    const ColoredVertex base_right = to_world(0.0f, -tail_half, z_lift);

    out_lines.push_back(tail);
    out_lines.push_back(tip);
    out_lines.push_back(tip);
    out_lines.push_back(wing_left);
    out_lines.push_back(tip);
    out_lines.push_back(wing_right);
    out_lines.push_back(base_left);
    out_lines.push_back(base_right);
}

// 统一遍历所有启用的渲染器（Grid / Axes / PointCloud / Pose）组装本帧 OpenGL 绘制批次
void BuildUnifiedSceneGeometry(const ViewportSceneData& scene,
                               bool light_theme,
                               std::vector<PointCloudDrawBatch>& out_clouds,
                               std::vector<ColoredVertex>& out_lines) {
    out_clouds.clear();
    out_lines.clear();

    for (const auto& renderer_ptr : scene.renderers) {
        if (!renderer_ptr || !renderer_ptr->enabled) {
            continue;
        }

        // 1. 网格渲染器（不依赖快照，支持任意多份不同分辨率/配色）
        if (const auto* grid = dynamic_cast<const GridRendererConfig*>(renderer_ptr.get())) {
            AppendGridRenderer(out_lines, *grid, light_theme);
            continue;
        }

        // 2. 坐标轴渲染器（不依赖快照，支持任意多份不同风格/长度）
        if (const auto* axes = dynamic_cast<const AxesRendererConfig*>(renderer_ptr.get())) {
            AppendAxesRenderer(out_lines, *axes, light_theme);
            continue;
        }

        if (!scene.snapshot.valid) {
            continue;
        }

        // 3. 点云渲染器（在 map 模式下严格按 (sync_pose_type, sync_pose_topic) 唯一轨道做同步）
        if (const auto* cloud_cfg =
                dynamic_cast<const PointCloudRendererConfig*>(renderer_ptr.get())) {
            if (cloud_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::PointCloud3D, cloud_cfg->topic);
            if (slice == nullptr || slice->expired_by_decay) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload ||
                latest->data_type != DataType::PointCloud3D) {
                continue;
            }
            const auto* cloud_payload =
                dynamic_cast<const PointCloudPayload*>(latest->payload.get());
            if (cloud_payload == nullptr || cloud_payload->points.empty()) {
                continue;
            }

            const ColorRgb color = ResolvePresetColor(cloud_cfg->color_name, light_theme);
            const Pose2DPayload* sync_pose_2d = nullptr;
            const Pose3DPayload* sync_pose_3d = nullptr;
            float cos_y = 1.0f;
            float sin_y = 0.0f;

            if (scene.coord_frame == CoordFrame::Map &&
                !cloud_cfg->sync_pose_type.empty() &&
                !cloud_cfg->sync_pose_topic.empty()) {
                DataType expected_pose_type = DataType::Unknown;
                if (TryParseDataType(cloud_cfg->sync_pose_type, expected_pose_type) &&
                    IsSyncCompatible(DataType::PointCloud3D, expected_pose_type)) {
                    const TopicSlice* pose_slice =
                        scene.snapshot.FindTopic(expected_pose_type, cloud_cfg->sync_pose_topic);
                    if (pose_slice != nullptr && !pose_slice->expired_by_decay) {
                        const DataRecord* pose_rec = pose_slice->LatestRecord();
                        if (pose_rec != nullptr && pose_rec->payload) {
                            if (expected_pose_type == DataType::Pose2D) {
                                sync_pose_2d =
                                    dynamic_cast<const Pose2DPayload*>(pose_rec->payload.get());
                                if (sync_pose_2d != nullptr) {
                                    cos_y = static_cast<float>(std::cos(sync_pose_2d->yaw_rad));
                                    sin_y = static_cast<float>(std::sin(sync_pose_2d->yaw_rad));
                                }
                            } else if (expected_pose_type == DataType::Pose3D) {
                                sync_pose_3d =
                                    dynamic_cast<const Pose3DPayload*>(pose_rec->payload.get());
                            }
                        }
                    }
                }
            }

            PointCloudDrawBatch batch;
            batch.point_size = cloud_cfg->point_size;
            batch.vertices.reserve(cloud_payload->points.size());

            for (const auto& pt : cloud_payload->points) {
                float wx = pt.x;
                float wy = pt.y;
                float wz = pt.z;
                if (sync_pose_2d != nullptr) {
                    wx = pt.x * cos_y - pt.y * sin_y + static_cast<float>(sync_pose_2d->x);
                    wy = pt.x * sin_y + pt.y * cos_y + static_cast<float>(sync_pose_2d->y);
                } else if (sync_pose_3d != nullptr) {
                    double rx = 0.0;
                    double ry = 0.0;
                    double rz = 0.0;
                    sync_pose_3d->RotateVector(pt.x, pt.y, pt.z, rx, ry, rz);
                    wx = static_cast<float>(rx + sync_pose_3d->x);
                    wy = static_cast<float>(ry + sync_pose_3d->y);
                    wz = static_cast<float>(rz + sync_pose_3d->z);
                }

                const float shade = 0.72f + 0.28f * std::clamp(pt.intensity, 0.0f, 1.0f);
                batch.vertices.push_back({
                    wx, wy, wz,
                    color.r * shade,
                    color.g * shade,
                    color.b * shade
                });
            }

            out_clouds.push_back(std::move(batch));
            continue;
        }

        // 4. 2D 平面位姿渲染器（仅订阅 DataType::Pose2D 轨道）
        if (const auto* pose2d_cfg =
                dynamic_cast<const Pose2DRendererConfig*>(renderer_ptr.get())) {
            if (pose2d_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::Pose2D, pose2d_cfg->topic);
            if (slice == nullptr || slice->expired_by_decay) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload || latest->data_type != DataType::Pose2D) {
                continue;
            }
            const auto* pose_2d = dynamic_cast<const Pose2DPayload*>(latest->payload.get());
            if (pose_2d == nullptr) {
                continue;
            }

            const ColorRgb color = ResolvePresetColor(pose2d_cfg->color_name, light_theme);
            if (scene.coord_frame == CoordFrame::Map) {
                AppendPoseArrow(
                    out_lines,
                    static_cast<float>(pose_2d->x),
                    static_cast<float>(pose_2d->y),
                    0.0f,
                    static_cast<float>(pose_2d->yaw_rad),
                    pose2d_cfg->arrow_scale,
                    color
                );
            } else {
                AppendPoseArrow(
                    out_lines, 0.0f, 0.0f, 0.0f, 0.0f, pose2d_cfg->arrow_scale, color);
            }
            continue;
        }

        // 5. 3D 空间位姿渲染器（仅订阅 DataType::Pose3D 轨道）
        if (const auto* pose3d_cfg =
                dynamic_cast<const Pose3DRendererConfig*>(renderer_ptr.get())) {
            if (pose3d_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::Pose3D, pose3d_cfg->topic);
            if (slice == nullptr || slice->expired_by_decay) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload || latest->data_type != DataType::Pose3D) {
                continue;
            }
            const auto* pose_3d = dynamic_cast<const Pose3DPayload*>(latest->payload.get());
            if (pose_3d == nullptr) {
                continue;
            }

            const ColorRgb color = ResolvePresetColor(pose3d_cfg->color_name, light_theme);
            if (scene.coord_frame == CoordFrame::Map) {
                // 使用 3D 四元数变换局部箭头顶点，完整呈现 6-DOF 空间朝向
                auto to_world_3d = [&](double lx, double ly, double lz) -> ColoredVertex {
                    double rx = 0.0;
                    double ry = 0.0;
                    double rz = 0.0;
                    pose_3d->RotateVector(lx, ly, lz, rx, ry, rz);
                    return ColoredVertex{
                        static_cast<float>(rx + pose_3d->x),
                        static_cast<float>(ry + pose_3d->y),
                        static_cast<float>(rz + pose_3d->z),
                        color.r,
                        color.g,
                        color.b
                    };
                };
                const double s = static_cast<double>(pose3d_cfg->arrow_scale);
                const double z_lift = 0.06;
                const ColoredVertex tail = to_world_3d(0.0, 0.0, z_lift);
                const ColoredVertex tip = to_world_3d(s, 0.0, z_lift);
                const ColoredVertex wing_left = to_world_3d(0.70 * s, 0.24 * s, z_lift);
                const ColoredVertex wing_right = to_world_3d(0.70 * s, -0.24 * s, z_lift);
                const ColoredVertex base_left = to_world_3d(0.0, 0.12 * s, z_lift);
                const ColoredVertex base_right = to_world_3d(0.0, -0.12 * s, z_lift);

                out_lines.push_back(tail);
                out_lines.push_back(tip);
                out_lines.push_back(tip);
                out_lines.push_back(wing_left);
                out_lines.push_back(tip);
                out_lines.push_back(wing_right);
                out_lines.push_back(base_left);
                out_lines.push_back(base_right);
            } else {
                AppendPoseArrow(
                    out_lines, 0.0f, 0.0f, 0.0f, 0.0f, pose3d_cfg->arrow_scale, color);
            }
        }
    }
}

class GlViewportRenderer : public QQuickFramebufferObject::Renderer,
                           protected QOpenGLFunctions_3_3_Core {
public:
    GlViewportRenderer() = default;

    ~GlViewportRenderer() override {
        dynamic_vbo_.destroy();
        dynamic_vao_.destroy();
    }

    void synchronize(QQuickFramebufferObject* item) override {
        const auto* viewport_item = static_cast<GlViewportItem*>(item);
        camera_ = viewport_item->GetCameraSnapshot();
        config_ = viewport_item->GetViewportConfigSnapshot();

        const ViewportSceneData scene = viewport_item->FetchSceneData();
        BuildUnifiedSceneGeometry(
            scene,
            config_.theme == ThemeMode::Light,
            cloud_batches_,
            line_vertices_
        );
    }

    QOpenGLFramebufferObject* createFramebufferObject(const QSize& size) override {
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        format.setSamples(4);
        return new QOpenGLFramebufferObject(size, format);
    }

    void render() override {
        if (!initialized_) {
            InitializeGlResources();
        }

        const QSize fbo_size = framebufferObject()->size();
        glViewport(0, 0, fbo_size.width(), fbo_size.height());

        glEnable(GL_DEPTH_TEST);
        glEnable(GL_PROGRAM_POINT_SIZE);
        if (config_.theme == ThemeMode::Light) {
            glClearColor(0.935f, 0.945f, 0.960f, 1.0f);
        } else {
            glClearColor(0.085f, 0.095f, 0.115f, 1.0f);
        }
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        if (shader_.isLinked()) {
            const QMatrix4x4 mvp = ComputeViewProjectionMatrix(
                camera_,
                static_cast<float>(fbo_size.width()),
                static_cast<float>(fbo_size.height())
            );

            shader_.bind();
            shader_.setUniformValue("u_mvp", mvp);

            dynamic_vao_.bind();
            dynamic_vbo_.bind();

            // 1. 一次性绘制所有启用的网格、坐标轴与位姿箭头线段
            if (!line_vertices_.empty()) {
                shader_.setUniformValue("u_point_size", 1.0f);
                dynamic_vbo_.allocate(
                    line_vertices_.data(),
                    static_cast<int>(line_vertices_.size() * sizeof(ColoredVertex))
                );
                glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(line_vertices_.size()));
            }

            // 2. 按点云渲染器批次绘制各自点大小与颜色的点云
            for (const auto& batch : cloud_batches_) {
                if (batch.vertices.empty()) {
                    continue;
                }
                shader_.setUniformValue("u_point_size", batch.point_size);
                dynamic_vbo_.allocate(
                    batch.vertices.data(),
                    static_cast<int>(batch.vertices.size() * sizeof(ColoredVertex))
                );
                glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(batch.vertices.size()));
            }

            dynamic_vbo_.release();
            dynamic_vao_.release();
            shader_.release();
        }

        glDisable(GL_PROGRAM_POINT_SIZE);
        glDisable(GL_DEPTH_TEST);
        QQuickOpenGLUtils::resetOpenGLState();
    }

private:
    void InitializeGlResources() {
        initializeOpenGLFunctions();

        shader_.addShaderFromSourceCode(QOpenGLShader::Vertex, VERTEX_SHADER_SOURCE);
        shader_.addShaderFromSourceCode(QOpenGLShader::Fragment, FRAGMENT_SHADER_SOURCE);
        shader_.link();

        dynamic_vao_.create();
        dynamic_vao_.bind();

        dynamic_vbo_.create();
        dynamic_vbo_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
        dynamic_vbo_.bind();

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ColoredVertex), nullptr);

        glEnableVertexAttribArray(1);
        glVertexAttribPointer(
            1,
            3,
            GL_FLOAT,
            GL_FALSE,
            sizeof(ColoredVertex),
            reinterpret_cast<void*>(3 * sizeof(float))
        );

        dynamic_vbo_.release();
        dynamic_vao_.release();

        initialized_ = true;
    }

    bool initialized_ = false;
    CameraState camera_;
    ViewportConfig config_;

    std::vector<PointCloudDrawBatch> cloud_batches_;
    std::vector<ColoredVertex> line_vertices_;

    QOpenGLShaderProgram shader_;
    QOpenGLVertexArrayObject dynamic_vao_;
    QOpenGLBuffer dynamic_vbo_{QOpenGLBuffer::VertexBuffer};
};

}  // namespace

GlViewportItem::GlViewportItem(QQuickItem* parent) : QQuickFramebufferObject(parent) {
    setMirrorVertically(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
}

void GlViewportItem::SetGlobalSceneProvider(SceneProvider provider) {
    std::lock_guard<std::mutex> lock(g_scene_provider_mutex);
    g_scene_provider = std::move(provider);
}

QQuickFramebufferObject::Renderer* GlViewportItem::createRenderer() const {
    return new GlViewportRenderer();
}

ViewportSceneData GlViewportItem::FetchSceneData() const {
    std::lock_guard<std::mutex> lock(g_scene_provider_mutex);
    if (g_scene_provider) {
        return g_scene_provider();
    }
    return ViewportSceneData{};
}

void GlViewportItem::SetShowGrid(bool visible) {
    if (viewport_config_.show_grid == visible) {
        return;
    }
    viewport_config_.show_grid = visible;
    emit renderConfigChanged();
    update();
}

void GlViewportItem::SetShowAxes(bool visible) {
    if (viewport_config_.show_axes == visible) {
        return;
    }
    viewport_config_.show_axes = visible;
    emit renderConfigChanged();
    update();
}

void GlViewportItem::SetLightTheme(bool is_light) {
    const ThemeMode next_mode = is_light ? ThemeMode::Light : ThemeMode::Dark;
    if (viewport_config_.theme == next_mode) {
        return;
    }
    viewport_config_.theme = next_mode;
    emit renderConfigChanged();
    update();
}

void GlViewportItem::SetSceneRevision(int revision) {
    if (scene_revision_ == revision) {
        return;
    }
    scene_revision_ = revision;
    emit sceneRevisionChanged();
    update();
}

void GlViewportItem::SetYawDeg(double value) {
    if (std::abs(camera_.yaw_deg - value) < 1e-6) {
        return;
    }
    camera_.yaw_deg = value;
    emit cameraViewChanged();
    update();
}

void GlViewportItem::SetPitchDeg(double value) {
    if (std::abs(camera_.pitch_deg - value) < 1e-6) {
        return;
    }
    camera_.pitch_deg = value;
    emit cameraViewChanged();
    update();
}

void GlViewportItem::SetDistance(double value) {
    if (std::abs(camera_.distance - value) < 1e-6) {
        return;
    }
    camera_.distance = value;
    emit cameraViewChanged();
    update();
}

void GlViewportItem::SetTargetX(double value) {
    if (std::abs(camera_.target_x - value) < 1e-6) {
        return;
    }
    camera_.target_x = value;
    emit cameraViewChanged();
    update();
}

void GlViewportItem::SetTargetY(double value) {
    if (std::abs(camera_.target_y - value) < 1e-6) {
        return;
    }
    camera_.target_y = value;
    emit cameraViewChanged();
    update();
}

void GlViewportItem::SetTargetZ(double value) {
    if (std::abs(camera_.target_z - value) < 1e-6) {
        return;
    }
    camera_.target_z = value;
    emit cameraViewChanged();
    update();
}

void GlViewportItem::mousePressEvent(QMouseEvent* event) {
    last_mouse_pos_ = event->position();

    const bool shift_held = (event->modifiers() & Qt::ShiftModifier) != 0;
    if (event->button() == Qt::RightButton || event->button() == Qt::MiddleButton ||
        (event->button() == Qt::LeftButton && shift_held)) {
        drag_mode_ = DragMode::Pan;
    } else if (event->button() == Qt::LeftButton) {
        drag_mode_ = DragMode::Orbit;
    }

    event->accept();
}

void GlViewportItem::mouseMoveEvent(QMouseEvent* event) {
    if (drag_mode_ == DragMode::None) {
        return;
    }

    const QPointF current_pos = event->position();
    const double dx = current_pos.x() - last_mouse_pos_.x();
    const double dy = current_pos.y() - last_mouse_pos_.y();
    last_mouse_pos_ = current_pos;

    CameraState next = camera_;

    if (drag_mode_ == DragMode::Orbit) {
        next.yaw_deg -= dx * ORBIT_SENSITIVITY_DEG_PER_PX;
        next.pitch_deg = std::clamp(
            next.pitch_deg + dy * ORBIT_SENSITIVITY_DEG_PER_PX,
            MIN_CAMERA_PITCH_DEG,
            MAX_CAMERA_PITCH_DEG
        );
    } else if (drag_mode_ == DragMode::Pan) {
        const double yaw_rad = next.yaw_deg * static_cast<double>(DEG_TO_RAD);
        const double scale = next.distance * PAN_SENSITIVITY_FACTOR;

        // 沿当前相机的水平右向量与前向量在 XY 平面内平移观察焦点
        const double right_x = -std::sin(yaw_rad);
        const double right_y = std::cos(yaw_rad);
        const double forward_x = -std::cos(yaw_rad);
        const double forward_y = -std::sin(yaw_rad);

        next.target_x += (-dx * right_x + dy * forward_x) * scale;
        next.target_y += (-dx * right_y + dy * forward_y) * scale;
    }

    emit cameraInteractionRequested(
        next.yaw_deg,
        next.pitch_deg,
        next.distance,
        next.target_x,
        next.target_y,
        next.target_z
    );
    event->accept();
}

void GlViewportItem::mouseReleaseEvent(QMouseEvent* event) {
    drag_mode_ = DragMode::None;
    event->accept();
}

void GlViewportItem::wheelEvent(QWheelEvent* event) {
    const double delta = static_cast<double>(event->angleDelta().y());
    if (std::abs(delta) < 1e-6) {
        return;
    }

    const double factor = std::exp(-delta * ZOOM_WHEEL_FACTOR);
    const double next_distance = std::clamp(
        camera_.distance * factor,
        MIN_CAMERA_DISTANCE,
        MAX_CAMERA_DISTANCE
    );

    emit cameraInteractionRequested(
        camera_.yaw_deg,
        camera_.pitch_deg,
        next_distance,
        camera_.target_x,
        camera_.target_y,
        camera_.target_z
    );
    event->accept();
}

}  // namespace robot_replay
