#include "render/gl_viewport_item.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include <QCursor>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QMouseEvent>
#include <QOpenGLBuffer>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFramebufferObjectFormat>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QPainter>
#include <QQuickOpenGLUtils>
#include <QQuickWindow>
#include <QStringList>
#include <QVector2D>
#include <QVector4D>
#include <QWheelEvent>

#include "render/camera_math.h"
#include "render/stl_loader.h"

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
    float a = 1.0f;
};

struct ShadedVertex {
    float x;
    float y;
    float z;
    float nx;
    float ny;
    float nz;
    float r;
    float g;
    float b;
    float a = 1.0f;
};

struct TextQuadVertex {
    float x;
    float y;
    float z;
    float u;
    float v;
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

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

// 2D 地面文本与 3D 朝向相机文本的统一绘制项（锚点均为单行首行 / 多行最后一行左下角）
struct TextDrawItem {
    std::string text;
    Vec3f anchor;
    Vec3f ground_right{1.0f, 0.0f, 0.0f};
    Vec3f ground_up{0.0f, 1.0f, 0.0f};
    float line_height_m = 0.4f;
    bool is_billboard = false;
    bool wireframe_box = false;
    ColorRgb color;
    float alpha = 1.0f;
};

Vec3f operator+(const Vec3f& a, const Vec3f& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3f operator-(const Vec3f& a, const Vec3f& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3f operator*(const Vec3f& a, float s) { return {a.x * s, a.y * s, a.z * s}; }

float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3f Cross(const Vec3f& a, const Vec3f& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

Vec3f Normalize(const Vec3f& v) {
    const float len = std::sqrt(Dot(v, v));
    if (len < 1e-6f) {
        return {0.0f, 0.0f, 1.0f};
    }
    return v * (1.0f / len);
}

struct RigidTransform3D {
    float tx = 0.0f;
    float ty = 0.0f;
    float tz = 0.0f;
    double qx = 0.0;
    double qy = 0.0;
    double qz = 0.0;
    double qw = 1.0;

    static RigidTransform3D Identity() { return {}; }

    static RigidTransform3D FromPose2D(double x, double y, double yaw_rad, double z = 0.0) {
        RigidTransform3D tf;
        tf.tx = static_cast<float>(x);
        tf.ty = static_cast<float>(y);
        tf.tz = static_cast<float>(z);
        tf.qz = std::sin(yaw_rad * 0.5);
        tf.qw = std::cos(yaw_rad * 0.5);
        return tf;
    }

    static RigidTransform3D FromPose3D(const Pose3DPayload& pose) {
        RigidTransform3D tf;
        tf.tx = static_cast<float>(pose.x);
        tf.ty = static_cast<float>(pose.y);
        tf.tz = static_cast<float>(pose.z);
        tf.qx = pose.qx;
        tf.qy = pose.qy;
        tf.qz = pose.qz;
        tf.qw = pose.qw;
        return tf;
    }

    Vec3f RotateDir(const Vec3f& v) const {
        const double vx = v.x;
        const double vy = v.y;
        const double vz = v.z;
        const double cx = 2.0 * (qy * vz - qz * vy);
        const double cy = 2.0 * (qz * vx - qx * vz);
        const double cz = 2.0 * (qx * vy - qy * vx);
        return {
            static_cast<float>(vx + qw * cx + (qy * cz - qz * cy)),
            static_cast<float>(vy + qw * cy + (qz * cx - qx * cz)),
            static_cast<float>(vz + qw * cz + (qx * cy - qy * cx))
        };
    }

    Vec3f ApplyPoint(const Vec3f& p) const {
        const Vec3f r = RotateDir(p);
        return {r.x + tx, r.y + ty, r.z + tz};
    }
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

ColorRgb LerpColor(const ColorRgb& a, const ColorRgb& b, float t) {
    return {
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t
    };
}

ColorRgb SampleGradientStops(const ColorRgb* stops, size_t count, float t) {
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const float scaled = clamped * static_cast<float>(count - 1);
    const size_t idx = std::min(count - 2, static_cast<size_t>(scaled));
    const float frac = scaled - static_cast<float>(idx);
    return LerpColor(stops[idx], stops[idx + 1], frac);
}

// 按所选色彩映射表对归一化值 t ∈ [0, 1] 采样 RGB 颜色
ColorRgb SampleColormap(const std::string& colormap, float t) {
    const float v = std::clamp(t, 0.0f, 1.0f);
    if (colormap == "grayscale") {
        const float g = 0.12f + 0.86f * v;
        return {g, g, g};
    }
    if (colormap == "viridis") {
        static constexpr ColorRgb STOPS[] = {
            {0.267f, 0.005f, 0.329f},
            {0.282f, 0.141f, 0.458f},
            {0.230f, 0.322f, 0.546f},
            {0.128f, 0.567f, 0.551f},
            {0.369f, 0.789f, 0.383f},
            {0.993f, 0.906f, 0.144f}
        };
        return SampleGradientStops(STOPS, sizeof(STOPS) / sizeof(STOPS[0]), v);
    }
    if (colormap == "plasma") {
        static constexpr ColorRgb STOPS[] = {
            {0.050f, 0.030f, 0.528f},
            {0.417f, 0.001f, 0.658f},
            {0.693f, 0.165f, 0.565f},
            {0.881f, 0.393f, 0.383f},
            {0.988f, 0.652f, 0.211f},
            {0.940f, 0.975f, 0.131f}
        };
        return SampleGradientStops(STOPS, sizeof(STOPS) / sizeof(STOPS[0]), v);
    }
    if (colormap == "turbo") {
        static constexpr ColorRgb STOPS[] = {
            {0.190f, 0.072f, 0.232f},
            {0.251f, 0.388f, 0.847f},
            {0.135f, 0.745f, 0.780f},
            {0.525f, 0.940f, 0.330f},
            {0.960f, 0.750f, 0.145f},
            {0.895f, 0.265f, 0.095f},
            {0.480f, 0.016f, 0.012f}
        };
        return SampleGradientStops(STOPS, sizeof(STOPS) / sizeof(STOPS[0]), v);
    }
    if (colormap == "rainbow") {
        static constexpr ColorRgb STOPS[] = {
            {0.48f, 0.12f, 0.92f},
            {0.12f, 0.45f, 0.98f},
            {0.10f, 0.85f, 0.82f},
            {0.22f, 0.88f, 0.26f},
            {0.98f, 0.86f, 0.16f},
            {0.96f, 0.24f, 0.18f}
        };
        return SampleGradientStops(STOPS, sizeof(STOPS) / sizeof(STOPS[0]), v);
    }
    // 默认 jet（蓝 -> 青 -> 绿 -> 黄 -> 红）
    static constexpr ColorRgb JET_STOPS[] = {
        {0.00f, 0.08f, 0.65f},
        {0.00f, 0.45f, 0.98f},
        {0.05f, 0.88f, 0.92f},
        {0.38f, 0.92f, 0.30f},
        {0.98f, 0.84f, 0.08f},
        {0.92f, 0.16f, 0.08f}
    };
    return SampleGradientStops(JET_STOPS, sizeof(JET_STOPS) / sizeof(JET_STOPS[0]), v);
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
layout(location = 1) in vec4 in_color;

uniform mat4 u_mvp;
uniform float u_point_size;

out vec4 frag_color;

void main() {
    gl_Position = u_mvp * vec4(in_position, 1.0);
    gl_PointSize = u_point_size;
    frag_color = in_color;
}
)";

const char* FRAGMENT_SHADER_SOURCE = R"(#version 330 core
in vec4 frag_color;
out vec4 out_color;

void main() {
    out_color = frag_color;
}
)";

const char* MESH_VERTEX_SHADER_SOURCE = R"(#version 330 core
layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_color;

uniform mat4 u_mvp;

out vec3 frag_normal;
out vec4 frag_color;

void main() {
    gl_Position = u_mvp * vec4(in_position, 1.0);
    frag_normal = in_normal;
    frag_color = in_color;
}
)";

const char* MESH_FRAGMENT_SHADER_SOURCE = R"(#version 330 core
in vec3 frag_normal;
in vec4 frag_color;
out vec4 out_color;

void main() {
    float nlen = length(frag_normal);
    if (nlen < 0.01) {
        out_color = frag_color;
        return;
    }
    vec3 n = frag_normal / nlen;
    vec3 l1 = normalize(vec3(0.45, 0.35, 0.82));
    vec3 l2 = normalize(vec3(-0.55, -0.35, -0.25));
    float d1 = max(dot(n, l1), 0.0);
    float d2 = max(dot(n, l2), 0.0);
    float shade = 0.52 + 0.40 * d1 + 0.14 * d2;
    out_color = vec4(clamp(frag_color.rgb * shade, 0.0, 1.0), frag_color.a);
}
)";

// 2D 地面文本与 3D 朝向相机文本纹理着色器
const char* TEXT_VERTEX_SHADER_SOURCE = R"(#version 330 core
layout(location = 0) in vec3 in_position;
layout(location = 1) in vec2 in_uv;

uniform mat4 u_mvp;

out vec2 frag_uv;

void main() {
    gl_Position = u_mvp * vec4(in_position, 1.0);
    frag_uv = in_uv;
}
)";

const char* TEXT_FRAGMENT_SHADER_SOURCE = R"(#version 330 core
in vec2 frag_uv;

uniform sampler2D u_tex;
uniform vec4 u_color;

out vec4 out_color;

void main() {
    vec4 texel = texture(u_tex, frag_uv);
    float a = texel.a * u_color.a;
    if (a < 0.01) {
        discard;
    }
    out_color = vec4(u_color.rgb * texel.rgb, a);
}
)";

// 选中高亮着色器（网格/线段外围轮廓描边、半透明混合色、3D 包围盒共用）
const char* HIGHLIGHT_MESH_VERTEX_SHADER = R"(#version 330 core
layout(location = 0) in vec3 in_position;

uniform mat4 u_mvp;
uniform vec2 u_clip_offset;
uniform float u_depth_bias;

void main() {
    vec4 pos = u_mvp * vec4(in_position, 1.0);
    pos.xy += u_clip_offset * pos.w;
    pos.z -= u_depth_bias * pos.w;
    gl_Position = pos;
}
)";

const char* HIGHLIGHT_MESH_FRAGMENT_SHADER = R"(#version 330 core
uniform vec4 u_color;
out vec4 out_color;

void main() {
    out_color = u_color;
}
)";

// 选中点云空心描边环着色器（通过 gl_PointCoord 绘制外圈，内部镂空形成 3D 残影圆环）
const char* HIGHLIGHT_POINT_VERTEX_SHADER = R"(#version 330 core
layout(location = 0) in vec3 in_position;
layout(location = 1) in float in_point_size;

uniform mat4 u_mvp;

void main() {
    vec4 pos = u_mvp * vec4(in_position, 1.0);
    pos.z -= 0.0004 * pos.w;
    gl_Position = pos;
    gl_PointSize = in_point_size;
}
)";

const char* HIGHLIGHT_POINT_FRAGMENT_SHADER = R"(#version 330 core
uniform vec4 u_color;
uniform int u_hollow_ring;
out vec4 out_color;

void main() {
    vec2 d = gl_PointCoord - vec2(0.5, 0.5);
    float r = length(d);
    if (r > 0.5) {
        discard;
    }
    if (u_hollow_ring != 0 && r < 0.27) {
        discard;
    }
    out_color = u_color;
}
)";

struct HighlightPosVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct HighlightPointVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float size = 8.0f;
};

void AppendAabbWireframeLines(std::vector<HighlightPosVertex>& out_lines,
                              const PickAabb3f& b) {
    if (!b.valid) {
        return;
    }
    const HighlightPosVertex c000{b.min_pt.x, b.min_pt.y, b.min_pt.z};
    const HighlightPosVertex c100{b.max_pt.x, b.min_pt.y, b.min_pt.z};
    const HighlightPosVertex c010{b.min_pt.x, b.max_pt.y, b.min_pt.z};
    const HighlightPosVertex c110{b.max_pt.x, b.max_pt.y, b.min_pt.z};
    const HighlightPosVertex c001{b.min_pt.x, b.min_pt.y, b.max_pt.z};
    const HighlightPosVertex c101{b.max_pt.x, b.min_pt.y, b.max_pt.z};
    const HighlightPosVertex c011{b.min_pt.x, b.max_pt.y, b.max_pt.z};
    const HighlightPosVertex c111{b.max_pt.x, b.max_pt.y, b.max_pt.z};

    const HighlightPosVertex edges[24] = {
        c000, c100, c100, c110, c110, c010, c010, c000,
        c001, c101, c101, c111, c111, c011, c011, c001,
        c000, c001, c100, c101, c110, c111, c010, c011
    };
    out_lines.insert(out_lines.end(), std::begin(edges), std::end(edges));
}

// -------------------- 3D / 2D 网格几何体构建工具 --------------------

void PushTri(std::vector<ShadedVertex>& out_tris,
             const RigidTransform3D& tf,
             const Vec3f& a,
             const Vec3f& b,
             const Vec3f& c,
             const Vec3f& na,
             const Vec3f& nb,
             const Vec3f& nc,
             const ColorRgb& color,
             bool unlit = false,
             float alpha = 1.0f) {
    const Vec3f wa = tf.ApplyPoint(a);
    const Vec3f wb = tf.ApplyPoint(b);
    const Vec3f wc = tf.ApplyPoint(c);
    const Vec3f wna = unlit ? Vec3f{0.0f, 0.0f, 0.0f} : tf.RotateDir(na);
    const Vec3f wnb = unlit ? Vec3f{0.0f, 0.0f, 0.0f} : tf.RotateDir(nb);
    const Vec3f wnc = unlit ? Vec3f{0.0f, 0.0f, 0.0f} : tf.RotateDir(nc);
    out_tris.push_back({wa.x, wa.y, wa.z, wna.x, wna.y, wna.z, color.r, color.g, color.b, alpha});
    out_tris.push_back({wb.x, wb.y, wb.z, wnb.x, wnb.y, wnb.z, color.r, color.g, color.b, alpha});
    out_tris.push_back({wc.x, wc.y, wc.z, wnc.x, wnc.y, wnc.z, color.r, color.g, color.b, alpha});
}

void PushLineSeg(std::vector<ColoredVertex>& out_lines,
                 const RigidTransform3D& tf,
                 const Vec3f& a,
                 const Vec3f& b,
                 const ColorRgb& color,
                 float alpha = 1.0f) {
    const Vec3f wa = tf.ApplyPoint(a);
    const Vec3f wb = tf.ApplyPoint(b);
    out_lines.push_back({wa.x, wa.y, wa.z, color.r, color.g, color.b, alpha});
    out_lines.push_back({wb.x, wb.y, wb.z, color.r, color.g, color.b, alpha});
}

void MakeOrthonormalBasis(const Vec3f& axis_unit, Vec3f& out_u, Vec3f& out_v) {
    const Vec3f ref = (std::abs(axis_unit.z) < 0.9f) ? Vec3f{0.0f, 0.0f, 1.0f}
                                                     : Vec3f{1.0f, 0.0f, 0.0f};
    out_u = Normalize(Cross(ref, axis_unit));
    out_v = Cross(axis_unit, out_u);
}

void AppendCylinder3D(std::vector<ShadedVertex>& out_tris,
                      const RigidTransform3D& tf,
                      const Vec3f& p0,
                      const Vec3f& p1,
                      float radius,
                      const ColorRgb& color,
                      int segments = 16,
                      bool cap_start = true,
                      bool cap_end = true,
                      float alpha = 1.0f) {
    const Vec3f delta = p1 - p0;
    const float len = std::sqrt(Dot(delta, delta));
    if (len < 1e-5f || radius < 1e-5f) {
        return;
    }
    const Vec3f axis = delta * (1.0f / len);
    Vec3f u, v;
    MakeOrthonormalBasis(axis, u, v);

    constexpr float TWO_PI = 6.2831853071795864769f;
    for (int i = 0; i < segments; ++i) {
        const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(segments);
        const Vec3f n0 = u * std::cos(a0) + v * std::sin(a0);
        const Vec3f n1 = u * std::cos(a1) + v * std::sin(a1);
        const Vec3f b0 = p0 + n0 * radius;
        const Vec3f b1 = p0 + n1 * radius;
        const Vec3f t0 = p1 + n0 * radius;
        const Vec3f t1 = p1 + n1 * radius;

        PushTri(out_tris, tf, b0, b1, t1, n0, n1, n1, color, false, alpha);
        PushTri(out_tris, tf, b0, t1, t0, n0, n1, n0, color, false, alpha);

        if (cap_start) {
            const Vec3f neg_axis = axis * -1.0f;
            PushTri(out_tris, tf, p0, b1, b0, neg_axis, neg_axis, neg_axis, color, false, alpha);
        }
        if (cap_end) {
            PushTri(out_tris, tf, p1, t0, t1, axis, axis, axis, color, false, alpha);
        }
    }
}

void AppendCone3D(std::vector<ShadedVertex>& out_tris,
                  const RigidTransform3D& tf,
                  const Vec3f& base_center,
                  const Vec3f& tip,
                  float base_radius,
                  const ColorRgb& color,
                  int segments = 16,
                  bool cap_base = true,
                  float alpha = 1.0f) {
    const Vec3f delta = tip - base_center;
    const float len = std::sqrt(Dot(delta, delta));
    if (len < 1e-5f || base_radius < 1e-5f) {
        return;
    }
    const Vec3f axis = delta * (1.0f / len);
    Vec3f u, v;
    MakeOrthonormalBasis(axis, u, v);

    const float slope = base_radius / len;
    constexpr float TWO_PI = 6.2831853071795864769f;
    for (int i = 0; i < segments; ++i) {
        const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(segments);
        const float am = 0.5f * (a0 + a1);
        const Vec3f r0 = u * std::cos(a0) + v * std::sin(a0);
        const Vec3f r1 = u * std::cos(a1) + v * std::sin(a1);
        const Vec3f rm = u * std::cos(am) + v * std::sin(am);
        const Vec3f n0 = Normalize(r0 + axis * slope);
        const Vec3f n1 = Normalize(r1 + axis * slope);
        const Vec3f nm = Normalize(rm + axis * slope);

        const Vec3f b0 = base_center + r0 * base_radius;
        const Vec3f b1 = base_center + r1 * base_radius;

        PushTri(out_tris, tf, b0, b1, tip, n0, n1, nm, color, false, alpha);

        if (cap_base) {
            const Vec3f neg_axis = axis * -1.0f;
            PushTri(out_tris, tf, base_center, b1, b0, neg_axis, neg_axis, neg_axis, color, false, alpha);
        }
    }
}

void AppendSphere3D(std::vector<ShadedVertex>& out_tris,
                    const RigidTransform3D& tf,
                    const Vec3f& center,
                    float radius,
                    const ColorRgb& color,
                    int stacks = 10,
                    int slices = 16,
                    float alpha = 1.0f) {
    if (radius < 1e-5f) {
        return;
    }
    constexpr float PI = 3.14159265358979323846f;
    constexpr float TWO_PI = 6.2831853071795864769f;
    for (int st = 0; st < stacks; ++st) {
        const float phi0 = -0.5f * PI + PI * static_cast<float>(st) / static_cast<float>(stacks);
        const float phi1 = -0.5f * PI + PI * static_cast<float>(st + 1) / static_cast<float>(stacks);
        const float cp0 = std::cos(phi0);
        const float sp0 = std::sin(phi0);
        const float cp1 = std::cos(phi1);
        const float sp1 = std::sin(phi1);

        for (int sl = 0; sl < slices; ++sl) {
            const float th0 = TWO_PI * static_cast<float>(sl) / static_cast<float>(slices);
            const float th1 = TWO_PI * static_cast<float>(sl + 1) / static_cast<float>(slices);

            const Vec3f n00 = {cp0 * std::cos(th0), cp0 * std::sin(th0), sp0};
            const Vec3f n10 = {cp0 * std::cos(th1), cp0 * std::sin(th1), sp0};
            const Vec3f n01 = {cp1 * std::cos(th0), cp1 * std::sin(th0), sp1};
            const Vec3f n11 = {cp1 * std::cos(th1), cp1 * std::sin(th1), sp1};

            const Vec3f p00 = center + n00 * radius;
            const Vec3f p10 = center + n10 * radius;
            const Vec3f p01 = center + n01 * radius;
            const Vec3f p11 = center + n11 * radius;

            if (st > 0) {
                PushTri(out_tris, tf, p00, p10, p11, n00, n10, n11, color, false, alpha);
            }
            if (st + 1 < stacks) {
                PushTri(out_tris, tf, p00, p11, p01, n00, n11, n01, color, false, alpha);
            }
        }
    }
}

void AppendArrow3D(std::vector<ShadedVertex>& out_tris,
                   const RigidTransform3D& tf,
                   const Vec3f& origin,
                   const Vec3f& dir_unit,
                   float length,
                   float line_radius,
                   float head_ratio,
                   float head_radius,
                   const ColorRgb& color,
                   float alpha = 1.0f) {
    const float clamped_len = std::max(0.01f, length);
    const float ratio = std::clamp(head_ratio, 0.0f, 1.0f);
    const float head_len = clamped_len * ratio;
    const float shaft_len = clamped_len - head_len;

    const Vec3f joint = origin + dir_unit * shaft_len;
    const Vec3f tip = origin + dir_unit * clamped_len;

    if (shaft_len > 1e-4f) {
        AppendCylinder3D(out_tris, tf, origin, joint, line_radius, color, 16, true, head_len <= 1e-4f, alpha);
    }
    if (head_len > 1e-4f) {
        AppendCone3D(out_tris, tf, joint, tip, head_radius, color, 16, true, alpha);
    }
}

void AppendQuad2D(std::vector<ShadedVertex>& out_tris,
                  const RigidTransform3D& tf,
                  float x0,
                  float y0,
                  float x1,
                  float y1,
                  float z,
                  const ColorRgb& color,
                  float alpha = 1.0f) {
    const Vec3f a{x0, y0, z};
    const Vec3f b{x1, y0, z};
    const Vec3f c{x1, y1, z};
    const Vec3f d{x0, y1, z};
    const Vec3f n{0.0f, 0.0f, 0.0f};
    PushTri(out_tris, tf, a, b, c, n, n, n, color, true, alpha);
    PushTri(out_tris, tf, a, c, d, n, n, n, color, true, alpha);
}

void AppendDisc2D(std::vector<ShadedVertex>& out_tris,
                  const RigidTransform3D& tf,
                  float cx,
                  float cy,
                  float z,
                  float radius,
                  const ColorRgb& color,
                  int segments = 24,
                  float alpha = 1.0f) {
    if (radius < 1e-5f) {
        return;
    }
    constexpr float TWO_PI = 6.2831853071795864769f;
    const Vec3f center{cx, cy, z};
    const Vec3f n{0.0f, 0.0f, 0.0f};
    for (int i = 0; i < segments; ++i) {
        const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(segments);
        const Vec3f p0{cx + radius * std::cos(a0), cy + radius * std::sin(a0), z};
        const Vec3f p1{cx + radius * std::cos(a1), cy + radius * std::sin(a1), z};
        PushTri(out_tris, tf, center, p0, p1, n, n, n, color, true, alpha);
    }
}

// 2D 平面箭头：一条矩形线带一个小三角形箭头
void AppendPose2DArrow(std::vector<ShadedVertex>& out_tris,
                       const RigidTransform3D& tf,
                       float length,
                       float line_radius,
                       float head_ratio,
                       float head_radius,
                       const ColorRgb& color,
                       float z = 0.015f,
                       float alpha = 1.0f) {
    const float clamped_len = std::max(0.01f, length);
    const float ratio = std::clamp(head_ratio, 0.0f, 1.0f);
    const float head_len = clamped_len * ratio;
    const float shaft_len = clamped_len - head_len;

    if (shaft_len > 1e-4f) {
        AppendQuad2D(out_tris, tf, 0.0f, -line_radius, shaft_len, line_radius, z, color, alpha);
    }
    if (head_len > 1e-4f) {
        const Vec3f n{0.0f, 0.0f, 0.0f};
        PushTri(
            out_tris,
            tf,
            {shaft_len, -head_radius, z},
            {clamped_len, 0.0f, z},
            {shaft_len, head_radius, z},
            n, n, n,
            color,
            true,
            alpha
        );
    }
}

// 2D 射线位姿：一个圆点 + 一条指向朝向的线
void AppendPose2DRay(std::vector<ShadedVertex>& out_tris,
                     const RigidTransform3D& tf,
                     float length,
                     float line_radius,
                     float circle_radius,
                     const ColorRgb& color) {
    constexpr float Z = 0.015f;
    AppendDisc2D(out_tris, tf, 0.0f, 0.0f, Z + 0.002f, circle_radius, color, 24);
    AppendQuad2D(out_tris, tf, 0.0f, -line_radius, std::max(0.05f, length), line_radius, Z, color);
}

// 2D 机器人样式：圆形主体 + 2D 方向箭头
void AppendPose2DRobot(std::vector<ShadedVertex>& out_tris,
                       const RigidTransform3D& tf,
                       float robot_radius,
                       const ColorRgb& robot_color,
                       float arrow_length,
                       float line_radius,
                       float head_ratio,
                       float head_radius,
                       const ColorRgb& arrow_color) {
    constexpr float Z = 0.015f;
    AppendDisc2D(out_tris, tf, 0.0f, 0.0f, Z, std::max(0.01f, robot_radius), robot_color, 36);
    AppendPose2DArrow(
        out_tris,
        tf,
        arrow_length,
        line_radius,
        head_ratio,
        head_radius,
        arrow_color,
        Z + 0.004f
    );
}

// 3D 机器人样式：圆柱体主体 + 中部高度 3D 方向箭头
void AppendPose3DRobot(std::vector<ShadedVertex>& out_tris,
                       const RigidTransform3D& tf,
                       float robot_radius,
                       float robot_height,
                       const ColorRgb& robot_color,
                       float arrow_length,
                       float line_radius,
                       float head_ratio,
                       float head_radius,
                       const ColorRgb& arrow_color) {
    const float radius = std::max(0.01f, robot_radius);
    const float height = std::max(0.01f, robot_height);
    AppendCylinder3D(
        out_tris,
        tf,
        {0.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, height},
        radius,
        robot_color,
        32,
        true,
        true
    );

    const float arrow_z = height * 0.5f;
    AppendArrow3D(
        out_tris,
        tf,
        {0.0f, 0.0f, arrow_z},
        {1.0f, 0.0f, 0.0f},
        arrow_length,
        line_radius,
        head_ratio,
        head_radius,
        arrow_color
    );
}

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

// 根据 Axes 渲染器的几何样式（flat / arrow）、颜色模式（rgb / solid / custom）及长度/粗细/箭头参数生成坐标轴
void AppendAxesRenderer(std::vector<ShadedVertex>& out_tris,
                        const AxesRendererConfig& renderer,
                        bool light_theme) {
    const float len = std::max(0.05f, renderer.axis_length);
    const float radius = std::max(0.002f, renderer.line_radius);
    const bool is_arrow = (renderer.shape_style == "arrow");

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

    const RigidTransform3D tf = RigidTransform3D::Identity();
    const Vec3f dirs[3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
    const ColorRgb colors[3] = {cx, cy, cz};

    // 原点连接球，确保三轴交汇处无缝饱满
    const ColorRgb origin_color = ResolvePresetColor("white", light_theme);
    AppendSphere3D(out_tris, tf, {0.0f, 0.0f, 0.0f}, radius * 1.15f, origin_color, 8, 12);

    for (int i = 0; i < 3; ++i) {
        if (is_arrow) {
            AppendArrow3D(
                out_tris,
                tf,
                {0.0f, 0.0f, 0.0f},
                dirs[i],
                len,
                radius,
                renderer.head_ratio,
                renderer.head_radius,
                colors[i]
            );
        } else {
            AppendCylinder3D(out_tris, tf, {0.0f, 0.0f, 0.0f}, dirs[i] * len, radius, colors[i], 16);
        }
    }
}

// -------------------- Path & MarkerArray 几何构建与位姿同步工具 --------------------

// 统一解析与数据帧自身时间戳 matched_ts_ms 对应的同步位姿变换（Decay 期间严格不随更新后的位姿漂移）
RigidTransform3D ResolveSyncTransform(const ViewportSceneData& scene,
                                      DataType source_type,
                                      const std::string& sync_pose_type,
                                      const std::string& sync_pose_topic,
                                      int64_t data_ts_ms) {
    if (scene.coord_frame != CoordFrame::Map || sync_pose_type.empty() || sync_pose_topic.empty()) {
        return RigidTransform3D::Identity();
    }
    DataType expected_pose_type = DataType::Unknown;
    if (!TryParseDataType(sync_pose_type, expected_pose_type) ||
        !IsSyncCompatible(source_type, expected_pose_type)) {
        return RigidTransform3D::Identity();
    }
    const DataRecord* pose_rec =
        scene.snapshot.FindSyncedPose(expected_pose_type, sync_pose_topic, data_ts_ms);
    if (pose_rec == nullptr || !pose_rec->payload) {
        return RigidTransform3D::Identity();
    }
    if (expected_pose_type == DataType::Pose2D) {
        if (const auto* p2 = dynamic_cast<const Pose2DPayload*>(pose_rec->payload.get())) {
            return RigidTransform3D::FromPose2D(p2->x, p2->y, p2->yaw_rad);
        }
    } else if (expected_pose_type == DataType::Pose3D) {
        if (const auto* p3 = dynamic_cast<const Pose3DPayload*>(pose_rec->payload.get())) {
            return RigidTransform3D::FromPose3D(*p3);
        }
    } else if (expected_pose_type == DataType::GyroOdo) {
        if (const auto* g = dynamic_cast<const GyroOdoPayload*>(pose_rec->payload.get())) {
            return RigidTransform3D::FromPose2D(g->pose.x, g->pose.y, g->pose.yaw_rad);
        }
    }
    return RigidTransform3D::Identity();
}

// MultiLaser 各层内置区分配色表（参考 base_tools_2 MultiLaserColors.hpp，不提供单层自定义选色）
ColorRgb ResolveMultiLaserLayerColor(size_t layer_index, bool light_theme) {
    static constexpr std::array<ColorRgb, 16> DARK_PALETTE = {{
        {1.00f, 0.22f, 0.22f}, {0.20f, 0.90f, 0.35f}, {0.28f, 0.55f, 1.00f}, {0.98f, 0.88f, 0.20f},
        {0.95f, 0.30f, 0.90f}, {0.18f, 0.88f, 0.95f}, {1.00f, 0.56f, 0.15f}, {0.62f, 0.35f, 1.00f},
        {0.58f, 0.95f, 0.22f}, {0.18f, 0.62f, 1.00f}, {1.00f, 0.25f, 0.58f}, {0.20f, 0.95f, 0.62f},
        {1.00f, 0.76f, 0.52f}, {0.76f, 0.56f, 1.00f}, {0.55f, 0.78f, 1.00f}, {0.92f, 0.94f, 0.97f}
    }};
    static constexpr std::array<ColorRgb, 16> LIGHT_PALETTE = {{
        {0.82f, 0.14f, 0.14f}, {0.10f, 0.60f, 0.22f}, {0.14f, 0.36f, 0.84f}, {0.74f, 0.58f, 0.04f},
        {0.72f, 0.16f, 0.68f}, {0.06f, 0.56f, 0.66f}, {0.82f, 0.40f, 0.04f}, {0.44f, 0.20f, 0.78f},
        {0.36f, 0.64f, 0.08f}, {0.08f, 0.44f, 0.80f}, {0.80f, 0.12f, 0.42f}, {0.06f, 0.62f, 0.40f},
        {0.76f, 0.48f, 0.22f}, {0.52f, 0.34f, 0.78f}, {0.26f, 0.50f, 0.78f}, {0.28f, 0.32f, 0.38f}
    }};
    const auto& palette = light_theme ? LIGHT_PALETTE : DARK_PALETTE;
    return palette[layer_index % palette.size()];
}

// 欧拉角（ZYX：Roll-Pitch-Yaw）旋转三维向量
Vec3f RotateRpy(const Vec3f& v, float roll, float pitch, float yaw) {
    const float cr = std::cos(roll);
    const float sr = std::sin(roll);
    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);

    // Rx(roll)
    const float x1 = v.x;
    const float y1 = cr * v.y - sr * v.z;
    const float z1 = sr * v.y + cr * v.z;
    // Ry(pitch)
    const float x2 = cp * x1 + sp * z1;
    const float y2 = y1;
    const float z2 = -sp * x1 + cp * z1;
    // Rz(yaw)
    return {cy * x2 - sy * y2, sy * x2 + cy * y2, z2};
}

// 2D 简单多边形耳切三角化（同时支持凸多边形与凹多边形；退化时回退扇形剖分）
std::vector<std::array<size_t, 3>> TriangulatePolygon2D(
    const std::vector<std::pair<float, float>>& pts) {
    std::vector<std::array<size_t, 3>> tris;
    const size_t n = pts.size();
    if (n < 3) {
        return tris;
    }
    if (n == 3) {
        tris.push_back({0, 1, 2});
        return tris;
    }

    auto cross2 = [](const std::pair<float, float>& a,
                     const std::pair<float, float>& b,
                     const std::pair<float, float>& c) -> float {
        return (b.first - a.first) * (c.second - a.second) -
               (b.second - a.second) * (c.first - a.first);
    };

    float signed_area2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const auto& a = pts[i];
        const auto& b = pts[(i + 1) % n];
        signed_area2 += a.first * b.second - b.first * a.second;
    }
    const bool ccw = (signed_area2 >= 0.0f);

    std::vector<size_t> remaining(n);
    for (size_t i = 0; i < n; ++i) {
        remaining[i] = ccw ? i : (n - 1 - i);
    }

    auto point_in_tri = [&](const std::pair<float, float>& p,
                            const std::pair<float, float>& a,
                            const std::pair<float, float>& b,
                            const std::pair<float, float>& c) -> bool {
        const float c1 = cross2(a, b, p);
        const float c2 = cross2(b, c, p);
        const float c3 = cross2(c, a, p);
        return c1 >= -1e-6f && c2 >= -1e-6f && c3 >= -1e-6f;
    };

    size_t guard = 0;
    const size_t max_iters = n * n + 16;
    while (remaining.size() > 3 && guard++ < max_iters) {
        bool ear_found = false;
        const size_t m = remaining.size();
        for (size_t i = 0; i < m; ++i) {
            const size_t i_prev = remaining[(i + m - 1) % m];
            const size_t i_curr = remaining[i];
            const size_t i_next = remaining[(i + 1) % m];
            if (cross2(pts[i_prev], pts[i_curr], pts[i_next]) <= 1e-7f) {
                continue;
            }
            bool contains_other = false;
            for (size_t j = 0; j < m; ++j) {
                const size_t idx = remaining[j];
                if (idx == i_prev || idx == i_curr || idx == i_next) {
                    continue;
                }
                if (point_in_tri(pts[idx], pts[i_prev], pts[i_curr], pts[i_next])) {
                    contains_other = true;
                    break;
                }
            }
            if (!contains_other) {
                tris.push_back({i_prev, i_curr, i_next});
                remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(i));
                ear_found = true;
                break;
            }
        }
        if (!ear_found) {
            break;
        }
    }

    if (remaining.size() == 3) {
        tris.push_back({remaining[0], remaining[1], remaining[2]});
    } else if (remaining.size() > 3) {
        for (size_t i = 1; i + 1 < remaining.size(); ++i) {
            tris.push_back({remaining[0], remaining[i], remaining[i + 1]});
        }
    }
    return tris;
}

Vec3f RotateQuat(const Vec3f& v, double qx, double qy, double qz, double qw) {
    const double norm = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    if (norm < 1e-8) {
        return v;
    }
    const double x = qx / norm;
    const double y = qy / norm;
    const double z = qz / norm;
    const double w = qw / norm;
    const double vx = static_cast<double>(v.x);
    const double vy = static_cast<double>(v.y);
    const double vz = static_cast<double>(v.z);
    const double tx = 2.0 * (y * vz - z * vy);
    const double ty = 2.0 * (z * vx - x * vz);
    const double tz = 2.0 * (x * vy - y * vx);
    return {
        static_cast<float>(vx + w * tx + (y * tz - z * ty)),
        static_cast<float>(vy + w * ty + (z * tx - x * tz)),
        static_cast<float>(vz + w * tz + (x * ty - y * tx))
    };
}

void AppendBox3D(std::vector<ShadedVertex>& out_tris,
                 std::vector<ColoredVertex>& out_lines,
                 const RigidTransform3D& tf,
                 const MarkerCube3D& cube,
                 const ColorRgb& color,
                 float alpha,
                 bool wireframe) {
    const float hx = static_cast<float>(std::max(1e-4, cube.size_x * 0.5));
    const float hy = static_cast<float>(std::max(1e-4, cube.size_y * 0.5));
    const float hz = static_cast<float>(std::max(1e-4, cube.size_z * 0.5));
    const Vec3f center{
        static_cast<float>(cube.x),
        static_cast<float>(cube.y),
        static_cast<float>(cube.z)
    };
    const float r = static_cast<float>(cube.roll_rad);
    const float p = static_cast<float>(cube.pitch_rad);
    const float y = static_cast<float>(cube.yaw_rad);
    auto rotate_local = [&](const Vec3f& v) -> Vec3f {
        if (cube.use_quaternion) {
            return RotateQuat(v, cube.qx, cube.qy, cube.qz, cube.qw);
        }
        return RotateRpy(v, r, p, y);
    };

    const Vec3f local_corners[8] = {
        {-hx, -hy, -hz}, {hx, -hy, -hz}, {hx, hy, -hz}, {-hx, hy, -hz},
        {-hx, -hy, hz},  {hx, -hy, hz},  {hx, hy, hz},  {-hx, hy, hz}
    };
    Vec3f c[8];
    for (int i = 0; i < 8; ++i) {
        c[i] = center + rotate_local(local_corners[i]);
    }

    if (wireframe) {
        static constexpr int EDGES[12][2] = {
            {0, 1}, {1, 2}, {2, 3}, {3, 0},
            {4, 5}, {5, 6}, {6, 7}, {7, 4},
            {0, 4}, {1, 5}, {2, 6}, {3, 7}
        };
        for (const auto& e : EDGES) {
            PushLineSeg(out_lines, tf, c[e[0]], c[e[1]], color, alpha);
        }
        return;
    }

    struct FaceSpec {
        int idx[4];
        Vec3f local_normal;
    };
    static constexpr FaceSpec FACES[6] = {
        {{0, 3, 2, 1}, {0.0f, 0.0f, -1.0f}},
        {{4, 5, 6, 7}, {0.0f, 0.0f, 1.0f}},
        {{0, 1, 5, 4}, {0.0f, -1.0f, 0.0f}},
        {{2, 3, 7, 6}, {0.0f, 1.0f, 0.0f}},
        {{1, 2, 6, 5}, {1.0f, 0.0f, 0.0f}},
        {{3, 0, 4, 7}, {-1.0f, 0.0f, 0.0f}}
    };
    for (const auto& f : FACES) {
        const Vec3f n = Normalize(rotate_local(f.local_normal));
        PushTri(out_tris, tf, c[f.idx[0]], c[f.idx[1]], c[f.idx[2]], n, n, n, color, false, alpha);
        PushTri(out_tris, tf, c[f.idx[0]], c[f.idx[2]], c[f.idx[3]], n, n, n, color, false, alpha);
    }
}

void AppendSphereWireframe3D(std::vector<ColoredVertex>& out_lines,
                             const RigidTransform3D& tf,
                             const Vec3f& center,
                             float radius,
                             const ColorRgb& color,
                             float alpha) {
    if (radius < 1e-5f) {
        return;
    }
    constexpr float PI = 3.14159265358979323846f;
    constexpr float TWO_PI = 6.2831853071795864769f;
    constexpr int RING_SEGMENTS = 24;
    // 5 条纬线
    for (int r = 1; r <= 5; ++r) {
        const float phi = -0.5f * PI + PI * static_cast<float>(r) / 6.0f;
        const float cp = std::cos(phi);
        const float sp = std::sin(phi);
        for (int i = 0; i < RING_SEGMENTS; ++i) {
            const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(RING_SEGMENTS);
            const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(RING_SEGMENTS);
            const Vec3f p0 = center + Vec3f{cp * std::cos(a0), cp * std::sin(a0), sp} * radius;
            const Vec3f p1 = center + Vec3f{cp * std::cos(a1), cp * std::sin(a1), sp} * radius;
            PushLineSeg(out_lines, tf, p0, p1, color, alpha);
        }
    }
    // 8 条经线
    constexpr int MERIDIANS = 8;
    constexpr int MERIDIAN_STEPS = 16;
    for (int m = 0; m < MERIDIANS; ++m) {
        const float th = PI * static_cast<float>(m) / static_cast<float>(MERIDIANS);
        const float ct = std::cos(th);
        const float st = std::sin(th);
        for (int s = 0; s < MERIDIAN_STEPS; ++s) {
            const float phi0 = TWO_PI * static_cast<float>(s) / static_cast<float>(MERIDIAN_STEPS);
            const float phi1 = TWO_PI * static_cast<float>(s + 1) / static_cast<float>(MERIDIAN_STEPS);
            const Vec3f p0 = center + Vec3f{std::cos(phi0) * ct, std::cos(phi0) * st, std::sin(phi0)} * radius;
            const Vec3f p1 = center + Vec3f{std::cos(phi1) * ct, std::cos(phi1) * st, std::sin(phi1)} * radius;
            PushLineSeg(out_lines, tf, p0, p1, color, alpha);
        }
    }
}

void AppendCylinderWireframe3D(std::vector<ColoredVertex>& out_lines,
                               const RigidTransform3D& tf,
                               const Vec3f& p0,
                               const Vec3f& p1,
                               float radius,
                               const ColorRgb& color,
                               float alpha) {
    const Vec3f delta = p1 - p0;
    const float len = std::sqrt(Dot(delta, delta));
    if (len < 1e-5f || radius < 1e-5f) {
        return;
    }
    const Vec3f axis = delta * (1.0f / len);
    Vec3f u, v;
    MakeOrthonormalBasis(axis, u, v);

    constexpr float TWO_PI = 6.2831853071795864769f;
    constexpr int SEGMENTS = 24;
    for (int i = 0; i < SEGMENTS; ++i) {
        const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(SEGMENTS);
        const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(SEGMENTS);
        const Vec3f d0 = (u * std::cos(a0) + v * std::sin(a0)) * radius;
        const Vec3f d1 = (u * std::cos(a1) + v * std::sin(a1)) * radius;
        PushLineSeg(out_lines, tf, p0 + d0, p0 + d1, color, alpha);
        PushLineSeg(out_lines, tf, p1 + d0, p1 + d1, color, alpha);
        if (i % 3 == 0) {
            PushLineSeg(out_lines, tf, p0 + d0, p1 + d0, color, alpha);
        }
    }
}

void AppendConeWireframe3D(std::vector<ColoredVertex>& out_lines,
                           const RigidTransform3D& tf,
                           const Vec3f& base_center,
                           const Vec3f& tip,
                           float base_radius,
                           const ColorRgb& color,
                           float alpha) {
    const Vec3f delta = tip - base_center;
    const float len = std::sqrt(Dot(delta, delta));
    if (len < 1e-5f || base_radius < 1e-5f) {
        return;
    }
    const Vec3f axis = delta * (1.0f / len);
    Vec3f u, v;
    MakeOrthonormalBasis(axis, u, v);

    constexpr float TWO_PI = 6.2831853071795864769f;
    constexpr int SEGMENTS = 24;
    for (int i = 0; i < SEGMENTS; ++i) {
        const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(SEGMENTS);
        const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(SEGMENTS);
        const Vec3f b0 = base_center + (u * std::cos(a0) + v * std::sin(a0)) * base_radius;
        const Vec3f b1 = base_center + (u * std::cos(a1) + v * std::sin(a1)) * base_radius;
        PushLineSeg(out_lines, tf, b0, b1, color, alpha);
        if (i % 3 == 0) {
            PushLineSeg(out_lines, tf, b0, tip, color, alpha);
        }
    }
}

ColorRgb ResolvePathTrackPaletteColor(size_t index, bool light_theme) {
    static constexpr ColorRgb DARK_PALETTE[] = {
        {0.22f, 0.86f, 0.48f},  // green
        {0.24f, 0.78f, 0.98f},  // cyan
        {0.98f, 0.68f, 0.18f},  // amber
        {0.96f, 0.36f, 0.42f},  // coral red
        {0.68f, 0.48f, 0.98f},  // violet
        {0.96f, 0.88f, 0.24f},  // yellow
        {0.98f, 0.42f, 0.78f},  // pink
        {0.32f, 0.92f, 0.76f},  // teal
        {0.44f, 0.64f, 0.98f},  // sky blue
        {0.96f, 0.52f, 0.22f},  // orange
        {0.64f, 0.94f, 0.30f},  // lime
        {0.86f, 0.56f, 0.94f}   // lavender
    };
    static constexpr ColorRgb LIGHT_PALETTE[] = {
        {0.08f, 0.58f, 0.28f},
        {0.04f, 0.48f, 0.78f},
        {0.82f, 0.46f, 0.04f},
        {0.82f, 0.16f, 0.22f},
        {0.46f, 0.22f, 0.78f},
        {0.68f, 0.54f, 0.02f},
        {0.78f, 0.16f, 0.52f},
        {0.04f, 0.58f, 0.48f},
        {0.14f, 0.36f, 0.82f},
        {0.82f, 0.30f, 0.06f},
        {0.34f, 0.62f, 0.06f},
        {0.62f, 0.22f, 0.72f}
    };
    constexpr size_t COUNT = sizeof(DARK_PALETTE) / sizeof(DARK_PALETTE[0]);
    const size_t slot = index % COUNT;
    return light_theme ? LIGHT_PALETTE[slot] : DARK_PALETTE[slot];
}

void AppendPathRenderer(std::vector<ShadedVertex>& out_tris,
                        std::vector<ShadedVertex>& out_translucent_tris,
                        const PathRendererConfig& cfg,
                        const PathPayload& payload,
                        const RigidTransform3D& tf,
                        bool light_theme) {
    const ColorRgb fallback_color = ResolvePresetColor(cfg.color_name, light_theme);
    const bool uniform_mode = (cfg.color_mode == "uniform");
    const float seg_radius = std::max(0.001f, cfg.line_width * 0.5f);

    for (size_t path_idx = 0; path_idx < payload.paths.size(); ++path_idx) {
        const auto& single_path = payload.paths[path_idx];
        const auto& pts = single_path.points;
        if (pts.empty()) {
            continue;
        }

        ColorRgb color = fallback_color;
        float alpha = 1.0f;
        if (!uniform_mode) {
            if (single_path.color.has_value()) {
                color = {
                    std::clamp(single_path.color->r, 0.0f, 1.0f),
                    std::clamp(single_path.color->g, 0.0f, 1.0f),
                    std::clamp(single_path.color->b, 0.0f, 1.0f)
                };
                alpha = std::clamp(single_path.color->a, 0.05f, 1.0f);
            } else if (payload.paths.size() > 1 || single_path.track_id >= 0) {
                const size_t palette_key = (single_path.track_id >= 0)
                                               ? static_cast<size_t>(single_path.track_id)
                                               : path_idx;
                color = ResolvePathTrackPaletteColor(palette_key, light_theme);
            }
        }
        auto& target_tris = (alpha < 0.999f) ? out_translucent_tris : out_tris;

        // 绘制完整路径折线段（使用圆柱管段保证在 macOS OpenGL 3.3 Core 下线宽严格生效）
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const Vec3f p0{
                static_cast<float>(pts[i].x),
                static_cast<float>(pts[i].y),
                static_cast<float>(pts[i].z)
            };
            const Vec3f p1{
                static_cast<float>(pts[i + 1].x),
                static_cast<float>(pts[i + 1].y),
                static_cast<float>(pts[i + 1].z)
            };
            AppendCylinder3D(target_tris, tf, p0, p1, seg_radius, color, 8, true, true, alpha);
        }

        // 可选：在每个带有效 XYZ 朝向向量的航点处绘制方向箭头
        if (cfg.show_orientation) {
            for (const auto& pt : pts) {
                const Vec3f dir{
                    static_cast<float>(pt.dir_x),
                    static_cast<float>(pt.dir_y),
                    static_cast<float>(pt.dir_z)
                };
                const float dir_len = std::sqrt(Dot(dir, dir));
                if (dir_len < 1e-5f) {
                    continue;
                }
                const Vec3f pos{
                    static_cast<float>(pt.x),
                    static_cast<float>(pt.y),
                    static_cast<float>(pt.z)
                };
                AppendArrow3D(
                    target_tris,
                    tf,
                    pos,
                    dir * (1.0f / dir_len),
                    cfg.arrow_length,
                    cfg.arrow_line_radius,
                    cfg.arrow_head_ratio,
                    cfg.arrow_head_radius,
                    color,
                    alpha
                );
            }
        }
    }
}

void AppendMarkerArrayRenderer(std::vector<ColoredVertex>& out_lines,
                               std::vector<ColoredVertex>& out_translucent_lines,
                               std::vector<ShadedVertex>& out_tris,
                               std::vector<ShadedVertex>& out_translucent_tris,
                               std::vector<TextDrawItem>& out_texts,
                               const MarkerArrayRendererConfig& cfg,
                               const MarkerArrayPayload& payload,
                               const RigidTransform3D& tf,
                               bool light_theme) {
    const ColorRgb fallback_color = ResolvePresetColor(cfg.color_name, light_theme);
    const float fallback_alpha = std::clamp(cfg.alpha, 0.05f, 1.0f);
    const bool use_primitive_style = (cfg.color_mode != "uniform");
    const bool wireframe = (cfg.render_mode == "wireframe");
    const float line_w = std::max(0.002f, cfg.line_width);
    const float line_r = line_w * 0.5f;
    constexpr float Z_2D = 0.008f;
    constexpr float TWO_PI = 6.2831853071795864769f;

    for (const auto& primitive : payload.markers) {
        std::visit(
            [&](const auto& m) {
                using T = std::decay_t<decltype(m)>;

                ColorRgb color = fallback_color;
                float alpha = fallback_alpha;
                if (use_primitive_style) {
                    if (m.color.has_value()) {
                        color = {
                            std::clamp(m.color->r, 0.0f, 1.0f),
                            std::clamp(m.color->g, 0.0f, 1.0f),
                            std::clamp(m.color->b, 0.0f, 1.0f)
                        };
                        alpha = std::clamp(m.color->a, 0.05f, 1.0f);
                    }
                    if (m.alpha.has_value()) {
                        alpha = std::clamp(*m.alpha, 0.05f, 1.0f);
                    }
                }
                auto& dst_lines = (alpha < 0.999f) ? out_translucent_lines : out_lines;
                auto& dst_tris = (alpha < 0.999f) ? out_translucent_tris : out_tris;

                // 1. 2D 方块
                if constexpr (std::is_same_v<T, MarkerRect2D>) {
                    const float cx = static_cast<float>(m.x);
                    const float cy = static_cast<float>(m.y);
                    const float hw = static_cast<float>(std::max(1e-4, m.width * 0.5));
                    const float hh = static_cast<float>(std::max(1e-4, m.height * 0.5));
                    const float c = static_cast<float>(std::cos(m.yaw_rad));
                    const float s = static_cast<float>(std::sin(m.yaw_rad));
                    auto rot2 = [&](float lx, float ly) -> Vec3f {
                        return {cx + lx * c - ly * s, cy + lx * s + ly * c, Z_2D};
                    };
                    const Vec3f p0 = rot2(-hw, -hh);
                    const Vec3f p1 = rot2(hw, -hh);
                    const Vec3f p2 = rot2(hw, hh);
                    const Vec3f p3 = rot2(-hw, hh);
                    if (wireframe) {
                        PushLineSeg(dst_lines, tf, p0, p1, color, alpha);
                        PushLineSeg(dst_lines, tf, p1, p2, color, alpha);
                        PushLineSeg(dst_lines, tf, p2, p3, color, alpha);
                        PushLineSeg(dst_lines, tf, p3, p0, color, alpha);
                    } else {
                        const Vec3f n{0.0f, 0.0f, 0.0f};
                        PushTri(dst_tris, tf, p0, p1, p2, n, n, n, color, true, alpha);
                        PushTri(dst_tris, tf, p0, p2, p3, n, n, n, color, true, alpha);
                    }
                }
                // 2. 2D 圆
                else if constexpr (std::is_same_v<T, MarkerCircle2D>) {
                    const float cx = static_cast<float>(m.x);
                    const float cy = static_cast<float>(m.y);
                    const float r = static_cast<float>(std::max(1e-4, m.radius));
                    constexpr int SEGMENTS = 32;
                    if (wireframe) {
                        for (int i = 0; i < SEGMENTS; ++i) {
                            const float a0 = TWO_PI * static_cast<float>(i) / static_cast<float>(SEGMENTS);
                            const float a1 = TWO_PI * static_cast<float>(i + 1) / static_cast<float>(SEGMENTS);
                            PushLineSeg(
                                dst_lines, tf,
                                {cx + r * std::cos(a0), cy + r * std::sin(a0), Z_2D},
                                {cx + r * std::cos(a1), cy + r * std::sin(a1), Z_2D},
                                color, alpha
                            );
                        }
                    } else {
                        AppendDisc2D(dst_tris, tf, cx, cy, Z_2D, r, color, SEGMENTS, alpha);
                    }
                }
                // 3. 2D 线段
                else if constexpr (std::is_same_v<T, MarkerLine2D>) {
                    const Vec3f p0{static_cast<float>(m.x0), static_cast<float>(m.y0), Z_2D + 0.002f};
                    const Vec3f p1{static_cast<float>(m.x1), static_cast<float>(m.y1), Z_2D + 0.002f};
                    if (wireframe) {
                        PushLineSeg(dst_lines, tf, p0, p1, color, alpha);
                    } else {
                        const float dx = p1.x - p0.x;
                        const float dy = p1.y - p0.y;
                        const float len = std::hypot(dx, dy);
                        if (len > 1e-5f) {
                            const float nx = (-dy / len) * line_r;
                            const float ny = (dx / len) * line_r;
                            const Vec3f a{p0.x + nx, p0.y + ny, p0.z};
                            const Vec3f b{p0.x - nx, p0.y - ny, p0.z};
                            const Vec3f c{p1.x - nx, p1.y - ny, p1.z};
                            const Vec3f d{p1.x + nx, p1.y + ny, p1.z};
                            const Vec3f n{0.0f, 0.0f, 0.0f};
                            PushTri(dst_tris, tf, a, b, c, n, n, n, color, true, alpha);
                            PushTri(dst_tris, tf, a, c, d, n, n, n, color, true, alpha);
                        }
                    }
                }
                // 4. 2D 箭头
                else if constexpr (std::is_same_v<T, MarkerArrow2D>) {
                    const float dx = static_cast<float>(m.x1 - m.x0);
                    const float dy = static_cast<float>(m.y1 - m.y0);
                    const float len = std::hypot(dx, dy);
                    if (len > 1e-5f) {
                        const float ux = dx / len;
                        const float uy = dy / len;
                        const float head_len = std::clamp(len * 0.28f, line_w * 1.5f, len * 0.55f);
                        const float shaft_len = std::max(0.0f, len - head_len);
                        const float head_half_w = std::max(line_w * 1.4f, head_len * 0.45f);
                        const float z = Z_2D + 0.003f;
                        const Vec3f p0{static_cast<float>(m.x0), static_cast<float>(m.y0), z};
                        const Vec3f p1{static_cast<float>(m.x1), static_cast<float>(m.y1), z};
                        const Vec3f joint{p0.x + ux * shaft_len, p0.y + uy * shaft_len, z};
                        const Vec3f left{joint.x - uy * head_half_w, joint.y + ux * head_half_w, z};
                        const Vec3f right{joint.x + uy * head_half_w, joint.y - ux * head_half_w, z};

                        if (wireframe) {
                            PushLineSeg(dst_lines, tf, p0, joint, color, alpha);
                            PushLineSeg(dst_lines, tf, left, p1, color, alpha);
                            PushLineSeg(dst_lines, tf, p1, right, color, alpha);
                            PushLineSeg(dst_lines, tf, right, left, color, alpha);
                        } else {
                            const Vec3f n{0.0f, 0.0f, 0.0f};
                            if (shaft_len > 1e-4f) {
                                const float nx = -uy * line_r;
                                const float ny = ux * line_r;
                                const Vec3f s0{p0.x + nx, p0.y + ny, z};
                                const Vec3f s1{p0.x - nx, p0.y - ny, z};
                                const Vec3f s2{joint.x - nx, joint.y - ny, z};
                                const Vec3f s3{joint.x + nx, joint.y + ny, z};
                                PushTri(dst_tris, tf, s0, s1, s2, n, n, n, color, true, alpha);
                                PushTri(dst_tris, tf, s0, s2, s3, n, n, n, color, true, alpha);
                            }
                            PushTri(dst_tris, tf, right, p1, left, n, n, n, color, true, alpha);
                        }
                    }
                }
                // 5. 2D 地面文本（z=0 平面，左下角锚定）
                else if constexpr (std::is_same_v<T, MarkerText2D>) {
                    if (!m.text.empty()) {
                        const float c = static_cast<float>(std::cos(m.yaw_rad));
                        const float s = static_cast<float>(std::sin(m.yaw_rad));
                        TextDrawItem item;
                        item.text = m.text;
                        item.anchor = tf.ApplyPoint(
                            {static_cast<float>(m.x), static_cast<float>(m.y), Z_2D + 0.004f}
                        );
                        item.ground_right = Normalize(tf.RotateDir({c, s, 0.0f}));
                        item.ground_up = Normalize(tf.RotateDir({-s, c, 0.0f}));
                        item.line_height_m = static_cast<float>(std::max(0.05, m.height));
                        item.is_billboard = false;
                        item.wireframe_box = wireframe;
                        item.color = color;
                        item.alpha = alpha;
                        out_texts.push_back(std::move(item));
                    }
                }
                // 6. 2D 三角形
                else if constexpr (std::is_same_v<T, MarkerTriangle2D>) {
                    const Vec3f p0{static_cast<float>(m.x0), static_cast<float>(m.y0), Z_2D};
                    const Vec3f p1{static_cast<float>(m.x1), static_cast<float>(m.y1), Z_2D};
                    const Vec3f p2{static_cast<float>(m.x2), static_cast<float>(m.y2), Z_2D};
                    if (wireframe) {
                        PushLineSeg(dst_lines, tf, p0, p1, color, alpha);
                        PushLineSeg(dst_lines, tf, p1, p2, color, alpha);
                        PushLineSeg(dst_lines, tf, p2, p0, color, alpha);
                    } else {
                        const Vec3f n{0.0f, 0.0f, 0.0f};
                        PushTri(dst_tris, tf, p0, p1, p2, n, n, n, color, true, alpha);
                    }
                }
                // 7. 2D 多边形
                else if constexpr (std::is_same_v<T, MarkerPolygon2D>) {
                    const size_t n_pts = m.vertices.size();
                    if (n_pts >= 3) {
                        if (wireframe) {
                            for (size_t i = 0; i < n_pts; ++i) {
                                const auto& a = m.vertices[i];
                                const auto& b = m.vertices[(i + 1) % n_pts];
                                PushLineSeg(
                                    dst_lines, tf,
                                    {static_cast<float>(a.x), static_cast<float>(a.y), Z_2D},
                                    {static_cast<float>(b.x), static_cast<float>(b.y), Z_2D},
                                    color, alpha
                                );
                            }
                        } else {
                            std::vector<std::pair<float, float>> pts2d;
                            pts2d.reserve(n_pts);
                            for (const auto& v : m.vertices) {
                                pts2d.emplace_back(static_cast<float>(v.x), static_cast<float>(v.y));
                            }
                            const auto tris = TriangulatePolygon2D(pts2d);
                            const Vec3f n{0.0f, 0.0f, 0.0f};
                            for (const auto& tri : tris) {
                                PushTri(
                                    dst_tris, tf,
                                    {pts2d[tri[0]].first, pts2d[tri[0]].second, Z_2D},
                                    {pts2d[tri[1]].first, pts2d[tri[1]].second, Z_2D},
                                    {pts2d[tri[2]].first, pts2d[tri[2]].second, Z_2D},
                                    n, n, n, color, true, alpha
                                );
                            }
                        }
                    }
                }
                // 8. 3D 球体
                else if constexpr (std::is_same_v<T, MarkerSphere3D>) {
                    const Vec3f center{
                        static_cast<float>(m.x), static_cast<float>(m.y), static_cast<float>(m.z)
                    };
                    const float radius = static_cast<float>(std::max(1e-4, m.radius));
                    if (wireframe) {
                        AppendSphereWireframe3D(dst_lines, tf, center, radius, color, alpha);
                    } else {
                        AppendSphere3D(dst_tris, tf, center, radius, color, 12, 20, alpha);
                    }
                }
                // 9. 3D 立方体（支持欧拉角或四元数姿态）
                else if constexpr (std::is_same_v<T, MarkerCube3D>) {
                    AppendBox3D(dst_tris, dst_lines, tf, m, color, alpha, wireframe);
                }
                // 10. 3D 圆锥
                else if constexpr (std::is_same_v<T, MarkerCone3D>) {
                    const Vec3f p0{static_cast<float>(m.x0), static_cast<float>(m.y0), static_cast<float>(m.z0)};
                    const Vec3f p1{static_cast<float>(m.x1), static_cast<float>(m.y1), static_cast<float>(m.z1)};
                    const float r = static_cast<float>(std::max(1e-4, m.base_radius));
                    if (wireframe) {
                        AppendConeWireframe3D(dst_lines, tf, p0, p1, r, color, alpha);
                    } else {
                        AppendCone3D(dst_tris, tf, p0, p1, r, color, 20, true, alpha);
                    }
                }
                // 11. 3D 圆柱
                else if constexpr (std::is_same_v<T, MarkerCylinder3D>) {
                    const Vec3f p0{static_cast<float>(m.x0), static_cast<float>(m.y0), static_cast<float>(m.z0)};
                    const Vec3f p1{static_cast<float>(m.x1), static_cast<float>(m.y1), static_cast<float>(m.z1)};
                    const float r = static_cast<float>(std::max(1e-4, m.radius));
                    if (wireframe) {
                        AppendCylinderWireframe3D(dst_lines, tf, p0, p1, r, color, alpha);
                    } else {
                        AppendCylinder3D(dst_tris, tf, p0, p1, r, color, 20, true, true, alpha);
                    }
                }
                // 12. 3D 线段
                else if constexpr (std::is_same_v<T, MarkerLine3D>) {
                    const Vec3f p0{static_cast<float>(m.x0), static_cast<float>(m.y0), static_cast<float>(m.z0)};
                    const Vec3f p1{static_cast<float>(m.x1), static_cast<float>(m.y1), static_cast<float>(m.z1)};
                    if (wireframe) {
                        PushLineSeg(dst_lines, tf, p0, p1, color, alpha);
                    } else {
                        AppendCylinder3D(dst_tris, tf, p0, p1, line_r, color, 8, true, true, alpha);
                    }
                }
                // 13. 3D 箭头
                else if constexpr (std::is_same_v<T, MarkerArrow3D>) {
                    const Vec3f p0{static_cast<float>(m.x0), static_cast<float>(m.y0), static_cast<float>(m.z0)};
                    const Vec3f p1{static_cast<float>(m.x1), static_cast<float>(m.y1), static_cast<float>(m.z1)};
                    const Vec3f delta = p1 - p0;
                    const float len = std::sqrt(Dot(delta, delta));
                    if (len > 1e-5f) {
                        const Vec3f dir = delta * (1.0f / len);
                        const float head_ratio = 0.28f;
                        const float head_len = len * head_ratio;
                        const float head_radius = std::clamp(
                            std::max(line_w * 1.6f, head_len * 0.42f), line_r, len * 0.35f
                        );
                        if (wireframe) {
                            const Vec3f joint = p0 + dir * (len - head_len);
                            PushLineSeg(dst_lines, tf, p0, joint, color, alpha);
                            AppendConeWireframe3D(dst_lines, tf, joint, p1, head_radius, color, alpha);
                        } else {
                            AppendArrow3D(
                                dst_tris, tf, p0, dir, len, line_r, head_ratio, head_radius, color, alpha
                            );
                        }
                    }
                }
                // 14. 3D 朝向相机文本（始终面向相机，单行首行 / 多行最后一行左下角锚定在 (x, y, z)）
                else if constexpr (std::is_same_v<T, MarkerText3D>) {
                    if (!m.text.empty()) {
                        TextDrawItem item;
                        item.text = m.text;
                        item.anchor = tf.ApplyPoint(
                            {static_cast<float>(m.x), static_cast<float>(m.y), static_cast<float>(m.z)}
                        );
                        item.line_height_m = static_cast<float>(std::max(0.05, m.height));
                        item.is_billboard = true;
                        item.wireframe_box = wireframe;
                        item.color = color;
                        item.alpha = alpha;
                        out_texts.push_back(std::move(item));
                    }
                }
                // 15. 3D 多边形
                else if constexpr (std::is_same_v<T, MarkerPolygon3D>) {
                    const size_t n_pts = m.vertices.size();
                    if (n_pts >= 3) {
                        std::vector<Vec3f> pts3d;
                        pts3d.reserve(n_pts);
                        for (const auto& v : m.vertices) {
                            pts3d.push_back(
                                {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}
                            );
                        }
                        if (wireframe) {
                            for (size_t i = 0; i < n_pts; ++i) {
                                PushLineSeg(dst_lines, tf, pts3d[i], pts3d[(i + 1) % n_pts], color, alpha);
                            }
                        } else {
                            // 使用 Newell 法计算多边形最佳拟合平面法向，并投影到该平面进行耳切三角化
                            Vec3f normal{0.0f, 0.0f, 0.0f};
                            Vec3f centroid{0.0f, 0.0f, 0.0f};
                            for (size_t i = 0; i < n_pts; ++i) {
                                const Vec3f& curr = pts3d[i];
                                const Vec3f& next = pts3d[(i + 1) % n_pts];
                                normal.x += (curr.y - next.y) * (curr.z + next.z);
                                normal.y += (curr.z - next.z) * (curr.x + next.x);
                                normal.z += (curr.x - next.x) * (curr.y + next.y);
                                centroid = centroid + curr;
                            }
                            centroid = centroid * (1.0f / static_cast<float>(n_pts));
                            const float nlen = std::sqrt(Dot(normal, normal));
                            const Vec3f unit_n =
                                (nlen > 1e-6f) ? (normal * (1.0f / nlen)) : Vec3f{0.0f, 0.0f, 1.0f};
                            Vec3f u, v;
                            MakeOrthonormalBasis(unit_n, u, v);
                            std::vector<std::pair<float, float>> proj;
                            proj.reserve(n_pts);
                            for (const auto& pt : pts3d) {
                                const Vec3f rel = pt - centroid;
                                proj.emplace_back(Dot(rel, u), Dot(rel, v));
                            }
                            const auto tris = TriangulatePolygon2D(proj);
                            for (const auto& tri : tris) {
                                PushTri(
                                    dst_tris, tf,
                                    pts3d[tri[0]], pts3d[tri[1]], pts3d[tri[2]],
                                    unit_n, unit_n, unit_n, color, false, alpha
                                );
                            }
                        }
                    }
                }
            },
            primitive
        );
    }
}

void AppendStaticStlSpec(std::vector<ColoredVertex>& out_lines,
                         std::vector<ColoredVertex>& out_translucent_lines,
                         std::vector<ShadedVertex>& out_tris,
                         std::vector<ShadedVertex>& out_translucent_tris,
                         const StaticModelRenderSpec& spec,
                         bool light_theme) {
    if (spec.model_path.empty()) {
        return;
    }

    static std::mutex s_stl_cache_mutex;
    static std::unordered_map<std::string, std::vector<StlTriangle>> s_stl_cache;
    std::vector<StlTriangle> tris;
    {
        std::lock_guard<std::mutex> lock(s_stl_cache_mutex);
        auto it = s_stl_cache.find(spec.model_path);
        if (it == s_stl_cache.end()) {
            std::string err;
            std::vector<StlTriangle> loaded;
            if (LoadStlTriangles(spec.model_path, loaded, err)) {
                it = s_stl_cache.emplace(spec.model_path, std::move(loaded)).first;
            } else {
                it = s_stl_cache.emplace(spec.model_path, std::vector<StlTriangle>{}).first;
            }
        }
        tris = it->second;
    }
    if (tris.empty()) {
        return;
    }

    const ColorRgb color = ResolvePresetColor(spec.color_name, light_theme);
    const float alpha = std::clamp(spec.alpha, 0.05f, 1.0f);
    const bool wireframe = (spec.render_mode == "wireframe");
    const float s = std::clamp(spec.scale, 0.001f, 1000.0f);
    const float yaw_rad = spec.yaw_deg * 3.14159265358979323846f / 180.0f;
    const float cy = std::cos(yaw_rad);
    const float sy = std::sin(yaw_rad);
    auto xform_pt = [&](const std::array<float, 3>& p) -> Vec3f {
        const float px = p[0] * s;
        const float py = p[1] * s;
        const float pz = p[2] * s;
        return {
            px * cy - py * sy + spec.offset_x,
            px * sy + py * cy + spec.offset_y,
            pz + spec.offset_z
        };
    };
    auto xform_n = [&](const std::array<float, 3>& n) -> Vec3f {
        return Normalize({n[0] * cy - n[1] * sy, n[0] * sy + n[1] * cy, n[2]});
    };

    if (wireframe) {
        auto& target = (alpha < 0.999f) ? out_translucent_lines : out_lines;
        target.reserve(target.size() + tris.size() * 6);
        for (const auto& t : tris) {
            const Vec3f v0 = xform_pt(t.v0);
            const Vec3f v1 = xform_pt(t.v1);
            const Vec3f v2 = xform_pt(t.v2);
            target.push_back({v0.x, v0.y, v0.z, color.r, color.g, color.b, alpha});
            target.push_back({v1.x, v1.y, v1.z, color.r, color.g, color.b, alpha});
            target.push_back({v1.x, v1.y, v1.z, color.r, color.g, color.b, alpha});
            target.push_back({v2.x, v2.y, v2.z, color.r, color.g, color.b, alpha});
            target.push_back({v2.x, v2.y, v2.z, color.r, color.g, color.b, alpha});
            target.push_back({v0.x, v0.y, v0.z, color.r, color.g, color.b, alpha});
        }
        return;
    }

    auto& target = (alpha < 0.999f) ? out_translucent_tris : out_tris;
    target.reserve(target.size() + tris.size() * 3);
    for (const auto& t : tris) {
        const Vec3f v0 = xform_pt(t.v0);
        const Vec3f v1 = xform_pt(t.v1);
        const Vec3f v2 = xform_pt(t.v2);
        const Vec3f n = xform_n(t.normal);
        target.push_back({v0.x, v0.y, v0.z, n.x, n.y, n.z, color.r, color.g, color.b, alpha});
        target.push_back({v1.x, v1.y, v1.z, n.x, n.y, n.z, color.r, color.g, color.b, alpha});
        target.push_back({v2.x, v2.y, v2.z, n.x, n.y, n.z, color.r, color.g, color.b, alpha});
    }
}

// 批量 3D 体素占据地图渲染（单次顶点缓冲组装，支持数千~数万体素高效绘制）
void AppendOccupancyMap3DRenderer(std::vector<ColoredVertex>& out_lines,
                                  std::vector<ColoredVertex>& out_translucent_lines,
                                  std::vector<ShadedVertex>& out_tris,
                                  std::vector<ShadedVertex>& out_translucent_tris,
                                  const OccupancyMap3DRendererConfig& cfg,
                                  const OccupancyMap3DPayload& payload,
                                  const RigidTransform3D& tf,
                                  bool light_theme) {
    if (payload.voxels.empty()) {
        return;
    }

    const float scale = std::clamp(cfg.voxel_scale, 0.1f, 1.0f);
    const float hx = std::max(1e-4f, payload.voxel_size_x * 0.5f * scale);
    const float hy = std::max(1e-4f, payload.voxel_size_y * 0.5f * scale);
    const float hz = std::max(1e-4f, payload.voxel_size_z * 0.5f * scale);
    const bool wireframe = (cfg.render_mode == "wireframe");
    const ColorRgb solid_color = ResolvePresetColor(cfg.color_name, light_theme);
    const float base_alpha = std::clamp(cfg.alpha, 0.05f, 1.0f);
    const float range_span = std::max(1e-5f, cfg.max_value - cfg.min_value);

    // 预计算变换后的局部基向量与 6 个面法向，避免逐体素重复做四元数旋转
    const Vec3f rx = tf.RotateDir({hx, 0.0f, 0.0f});
    const Vec3f ry = tf.RotateDir({0.0f, hy, 0.0f});
    const Vec3f rz = tf.RotateDir({0.0f, 0.0f, hz});

    const Vec3f face_normals[6] = {
        Normalize(tf.RotateDir({0.0f, 0.0f, -1.0f})),
        Normalize(tf.RotateDir({0.0f, 0.0f, 1.0f})),
        Normalize(tf.RotateDir({0.0f, -1.0f, 0.0f})),
        Normalize(tf.RotateDir({0.0f, 1.0f, 0.0f})),
        Normalize(tf.RotateDir({1.0f, 0.0f, 0.0f})),
        Normalize(tf.RotateDir({-1.0f, 0.0f, 0.0f}))
    };

    static constexpr int FACE_IDX[6][4] = {
        {0, 3, 2, 1},
        {4, 5, 6, 7},
        {0, 1, 5, 4},
        {2, 3, 7, 6},
        {1, 2, 6, 5},
        {3, 0, 4, 7}
    };
    static constexpr int EDGE_IDX[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7}
    };

    const bool uniform_alpha = (cfg.color_mode != "auto");
    if (uniform_alpha) {
        if (wireframe) {
            auto& target = (base_alpha < 0.999f) ? out_translucent_lines : out_lines;
            target.reserve(target.size() + payload.voxels.size() * 24);
        } else {
            auto& target = (base_alpha < 0.999f) ? out_translucent_tris : out_tris;
            target.reserve(target.size() + payload.voxels.size() * 36);
        }
    }

    for (const auto& voxel : payload.voxels) {
        ColorRgb color = solid_color;
        float alpha = base_alpha;

        if (cfg.color_mode == "auto") {
            if (voxel.color.has_value()) {
                color = {
                    std::clamp(voxel.color->r, 0.0f, 1.0f),
                    std::clamp(voxel.color->g, 0.0f, 1.0f),
                    std::clamp(voxel.color->b, 0.0f, 1.0f)
                };
                alpha = std::clamp(voxel.color->a * base_alpha, 0.05f, 1.0f);
            }
        } else if (cfg.color_mode == "height") {
            const float t = (voxel.z - cfg.min_value) / range_span;
            color = SampleColormap(cfg.colormap, t);
        } else if (cfg.color_mode == "value") {
            const float t = (voxel.value - cfg.min_value) / range_span;
            color = SampleColormap(cfg.colormap, t);
        }

        const Vec3f wc = tf.ApplyPoint({voxel.x, voxel.y, voxel.z});
        const Vec3f c[8] = {
            wc - rx - ry - rz,
            wc + rx - ry - rz,
            wc + rx + ry - rz,
            wc - rx + ry - rz,
            wc - rx - ry + rz,
            wc + rx - ry + rz,
            wc + rx + ry + rz,
            wc - rx + ry + rz
        };

        if (wireframe) {
            auto& dst_lines = (alpha < 0.999f) ? out_translucent_lines : out_lines;
            for (const auto& e : EDGE_IDX) {
                const Vec3f& a = c[e[0]];
                const Vec3f& b = c[e[1]];
                dst_lines.push_back({a.x, a.y, a.z, color.r, color.g, color.b, alpha});
                dst_lines.push_back({b.x, b.y, b.z, color.r, color.g, color.b, alpha});
            }
        } else {
            auto& dst_tris = (alpha < 0.999f) ? out_translucent_tris : out_tris;
            for (int f = 0; f < 6; ++f) {
                const Vec3f& n = face_normals[f];
                const Vec3f& v0 = c[FACE_IDX[f][0]];
                const Vec3f& v1 = c[FACE_IDX[f][1]];
                const Vec3f& v2 = c[FACE_IDX[f][2]];
                const Vec3f& v3 = c[FACE_IDX[f][3]];
                dst_tris.push_back({v0.x, v0.y, v0.z, n.x, n.y, n.z, color.r, color.g, color.b, alpha});
                dst_tris.push_back({v1.x, v1.y, v1.z, n.x, n.y, n.z, color.r, color.g, color.b, alpha});
                dst_tris.push_back({v2.x, v2.y, v2.z, n.x, n.y, n.z, color.r, color.g, color.b, alpha});
                dst_tris.push_back({v0.x, v0.y, v0.z, n.x, n.y, n.z, color.r, color.g, color.b, alpha});
                dst_tris.push_back({v2.x, v2.y, v2.z, n.x, n.y, n.z, color.r, color.g, color.b, alpha});
                dst_tris.push_back({v3.x, v3.y, v3.z, n.x, n.y, n.z, color.r, color.g, color.b, alpha});
            }
        }
    }
}

// 统一遍历所有启用的渲染器（Grid / Axes / PointCloud / Pose2D / Pose3D / Path / MarkerArray）组装本帧 OpenGL 绘制批次
void BuildUnifiedSceneGeometry(const ViewportSceneData& scene,
                               bool light_theme,
                               std::vector<PointCloudDrawBatch>& out_clouds,
                               std::vector<ColoredVertex>& out_lines,
                               std::vector<ColoredVertex>& out_translucent_lines,
                               std::vector<ShadedVertex>& out_tris,
                               std::vector<ShadedVertex>& out_translucent_tris,
                               std::vector<TextDrawItem>& out_texts) {
    out_clouds.clear();
    out_lines.clear();
    out_translucent_lines.clear();
    out_tris.clear();
    out_translucent_tris.clear();
    out_texts.clear();

    for (const auto& renderer_ptr : scene.renderers) {
        if (!renderer_ptr || !renderer_ptr->enabled) {
            continue;
        }

        // 1. 网格渲染器（不依赖快照，支持任意多份不同分辨率/配色）
        if (const auto* grid = dynamic_cast<const GridRendererConfig*>(renderer_ptr.get())) {
            AppendGridRenderer(out_lines, *grid, light_theme);
            continue;
        }

        // 2. 坐标轴渲染器（不依赖快照，支持扁平柱体与箭头样式）
        if (const auto* axes = dynamic_cast<const AxesRendererConfig*>(renderer_ptr.get())) {
            AppendAxesRenderer(out_tris, *axes, light_theme);
            continue;
        }

        if (!scene.snapshot.valid) {
            continue;
        }

        // 3. 点云渲染器（同时兼容 PointCloud3D 与 StereoPoints 双目点云，支持纯色/色彩映射及严格位姿同步）
        if (const auto* cloud_cfg =
                dynamic_cast<const PointCloudRendererConfig*>(renderer_ptr.get())) {
            if (cloud_cfg->topic.empty()) {
                continue;
            }
            DataType resolved_type = DataType::PointCloud3D;
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::PointCloud3D, cloud_cfg->topic);
            if (slice == nullptr) {
                slice = scene.snapshot.FindTopic(DataType::StereoPoints, cloud_cfg->topic);
                resolved_type = DataType::StereoPoints;
            }
            if (slice == nullptr ||
                slice->IsExpiredAt(scene.snapshot.timestamp_ms, cloud_cfg->decay_ms)) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload || latest->data_type != resolved_type) {
                continue;
            }

            const bool use_colormap = (cloud_cfg->color_mode == "colormap");
            const ColorRgb solid_color = ResolvePresetColor(cloud_cfg->color_name, light_theme);
            const float range_min = cloud_cfg->min_value;
            const float range_span = cloud_cfg->max_value - cloud_cfg->min_value;

            const RigidTransform3D sync_tf = ResolveSyncTransform(
                scene,
                resolved_type,
                cloud_cfg->sync_pose_type,
                cloud_cfg->sync_pose_topic,
                slice->matched_ts_ms
            );

            PointCloudDrawBatch batch;
            batch.point_size = cloud_cfg->point_size;

            if (const auto* cloud_payload =
                    dynamic_cast<const PointCloudPayload*>(latest->payload.get())) {
                if (cloud_payload->points.empty()) {
                    continue;
                }
                batch.vertices.reserve(cloud_payload->points.size());
                for (const auto& pt : cloud_payload->points) {
                    const Vec3f wp = sync_tf.ApplyPoint({pt.x, pt.y, pt.z});
                    ColorRgb pt_color = solid_color;
                    if (use_colormap) {
                        const float norm = (std::abs(range_span) > 1e-6f)
                                               ? ((pt.intensity - range_min) / range_span)
                                               : 0.0f;
                        pt_color = SampleColormap(cloud_cfg->colormap, norm);
                    }
                    batch.vertices.push_back(
                        {wp.x, wp.y, wp.z, pt_color.r, pt_color.g, pt_color.b, 1.0f});
                }
            } else if (const auto* stereo_payload =
                           dynamic_cast<const StereoPointsPayload*>(latest->payload.get())) {
                if (stereo_payload->points.empty()) {
                    continue;
                }
                batch.vertices.reserve(stereo_payload->points.size());
                for (const auto& pt : stereo_payload->points) {
                    const Vec3f wp = sync_tf.ApplyPoint({pt.x, pt.y, pt.z});
                    ColorRgb pt_color = solid_color;
                    if (use_colormap) {
                        const float intensity = static_cast<float>(pt.classify);
                        const float norm = (std::abs(range_span) > 1e-6f)
                                               ? ((intensity - range_min) / range_span)
                                               : 0.0f;
                        pt_color = SampleColormap(cloud_cfg->colormap, norm);
                    }
                    batch.vertices.push_back(
                        {wp.x, wp.y, wp.z, pt_color.r, pt_color.g, pt_color.b, 1.0f});
                }
            } else {
                continue;
            }

            if (!batch.vertices.empty()) {
                out_clouds.push_back(std::move(batch));
            }
            continue;
        }

        // 3b. 多路 ToF 聚合点云专用渲染器（单消息内三个 tof_id 子点云使用各自独立选择的颜色渲染，仅支持 Pose3D 位姿同步）
        if (const auto* multi_tof_cfg =
                dynamic_cast<const MultiTofPointsRendererConfig*>(renderer_ptr.get())) {
            if (multi_tof_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::MultiTofPoints, multi_tof_cfg->topic);
            if (slice == nullptr ||
                slice->IsExpiredAt(scene.snapshot.timestamp_ms, multi_tof_cfg->decay_ms)) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload ||
                latest->data_type != DataType::MultiTofPoints) {
                continue;
            }
            const auto* multi_payload =
                dynamic_cast<const MultiTofPointsPayload*>(latest->payload.get());
            if (multi_payload == nullptr || !multi_payload->HasAnyPoints()) {
                continue;
            }

            const RigidTransform3D sync_tf = ResolveSyncTransform(
                scene,
                DataType::MultiTofPoints,
                multi_tof_cfg->sync_pose_type,
                multi_tof_cfg->sync_pose_topic,
                slice->matched_ts_ms
            );

            const std::array<ColorRgb, MULTI_TOF_SENSOR_COUNT> sensor_colors = {
                ResolvePresetColor(multi_tof_cfg->top_color, light_theme),
                ResolvePresetColor(multi_tof_cfg->rear_color, light_theme),
                ResolvePresetColor(multi_tof_cfg->bottom_color, light_theme)
            };

            PointCloudDrawBatch batch;
            batch.point_size = multi_tof_cfg->point_size;
            batch.vertices.reserve(multi_payload->TotalPointCount());

            for (size_t sensor_idx = 0; sensor_idx < MULTI_TOF_SENSOR_COUNT; ++sensor_idx) {
                const auto& sub_opt = multi_payload->sub_clouds[sensor_idx];
                if (!sub_opt.has_value() || sub_opt->points.empty()) {
                    continue;
                }
                const ColorRgb color = sensor_colors[sensor_idx];
                for (const auto& pt : sub_opt->points) {
                    const Vec3f wp = sync_tf.ApplyPoint({pt.x, pt.y, pt.z});
                    batch.vertices.push_back({wp.x, wp.y, wp.z, color.r, color.g, color.b, 1.0f});
                }
            }

            if (!batch.vertices.empty()) {
                out_clouds.push_back(std::move(batch));
            }
            continue;
        }

        // 3c. 多层激光扫描（MultiLaser）专用渲染器（支持每层同色/异色与每层间隔高度配置，支持 Pose2D/Pose3D/GyroOdo 同步）
        if (const auto* multi_laser_cfg =
                dynamic_cast<const MultiLaserRendererConfig*>(renderer_ptr.get())) {
            if (multi_laser_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::MultiLaser, multi_laser_cfg->topic);
            if (slice == nullptr ||
                slice->IsExpiredAt(scene.snapshot.timestamp_ms, multi_laser_cfg->decay_ms)) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload ||
                latest->data_type != DataType::MultiLaser) {
                continue;
            }
            const auto* ml_payload =
                dynamic_cast<const MultiLaserPayload*>(latest->payload.get());
            if (ml_payload == nullptr || ml_payload->TotalBeamCount() == 0) {
                continue;
            }

            const RigidTransform3D sync_tf = ResolveSyncTransform(
                scene,
                DataType::MultiLaser,
                multi_laser_cfg->sync_pose_type,
                multi_laser_cfg->sync_pose_topic,
                slice->matched_ts_ms
            );

            const bool uniform_color = (multi_laser_cfg->color_mode == "uniform");
            const ColorRgb solid_color =
                ResolvePresetColor(multi_laser_cfg->color_name, light_theme);

            PointCloudDrawBatch batch;
            batch.point_size = multi_laser_cfg->point_size;
            batch.vertices.reserve(ml_payload->TotalBeamCount());

            for (size_t layer_idx = 0; layer_idx < ml_payload->scans.size(); ++layer_idx) {
                const auto& scan = ml_payload->scans[layer_idx];
                if (scan.empty()) {
                    continue;
                }
                const float layer_z =
                    static_cast<float>(layer_idx) * multi_laser_cfg->layer_height_step;
                const ColorRgb color =
                    uniform_color ? solid_color
                                  : ResolveMultiLaserLayerColor(layer_idx, light_theme);
                for (const auto& beam : scan) {
                    const float lx = beam.rho * std::cos(beam.theta);
                    const float ly = beam.rho * std::sin(beam.theta);
                    const Vec3f wp = sync_tf.ApplyPoint({lx, ly, layer_z});
                    batch.vertices.push_back({wp.x, wp.y, wp.z, color.r, color.g, color.b, 1.0f});
                }
            }

            if (!batch.vertices.empty()) {
                out_clouds.push_back(std::move(batch));
            }
            continue;
        }

        // 4. 2D 平面位姿渲染器（同时兼容 Pose2D 与 GyroOdo，支持 arrow / ray / robot 三种 2D 样式）
        if (const auto* pose2d_cfg =
                dynamic_cast<const Pose2DRendererConfig*>(renderer_ptr.get())) {
            if (pose2d_cfg->topic.empty()) {
                continue;
            }
            DataType resolved_type = DataType::Pose2D;
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::Pose2D, pose2d_cfg->topic);
            if (slice == nullptr) {
                slice = scene.snapshot.FindTopic(DataType::GyroOdo, pose2d_cfg->topic);
                resolved_type = DataType::GyroOdo;
            }
            if (slice == nullptr ||
                slice->IsExpiredAt(scene.snapshot.timestamp_ms, pose2d_cfg->decay_ms)) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload || latest->data_type != resolved_type) {
                continue;
            }

            double px = 0.0;
            double py = 0.0;
            double pyaw = 0.0;
            if (const auto* pose_2d = dynamic_cast<const Pose2DPayload*>(latest->payload.get())) {
                px = pose_2d->x;
                py = pose_2d->y;
                pyaw = pose_2d->yaw_rad;
            } else if (const auto* gyro_odo =
                           dynamic_cast<const GyroOdoPayload*>(latest->payload.get())) {
                px = gyro_odo->pose.x;
                py = gyro_odo->pose.y;
                pyaw = gyro_odo->pose.yaw_rad;
            } else {
                continue;
            }

            const ColorRgb color = ResolvePresetColor(pose2d_cfg->color_name, light_theme);
            const RigidTransform3D tf = (scene.coord_frame == CoordFrame::Map)
                                            ? RigidTransform3D::FromPose2D(px, py, pyaw)
                                            : RigidTransform3D::Identity();

            if (pose2d_cfg->pose_style == "ray") {
                AppendPose2DRay(
                    out_tris, tf, pose2d_cfg->length, pose2d_cfg->line_radius,
                    pose2d_cfg->origin_radius, color
                );
            } else if (pose2d_cfg->pose_style == "robot") {
                const ColorRgb robot_color =
                    ResolvePresetColor(pose2d_cfg->robot_color, light_theme);
                AppendPose2DRobot(
                    out_tris, tf, pose2d_cfg->robot_radius, robot_color,
                    pose2d_cfg->length, pose2d_cfg->line_radius,
                    pose2d_cfg->head_ratio, pose2d_cfg->head_radius, color
                );
            } else {
                AppendPose2DArrow(
                    out_tris, tf, pose2d_cfg->length, pose2d_cfg->line_radius,
                    pose2d_cfg->head_ratio, pose2d_cfg->head_radius, color
                );
            }
            continue;
        }

        // 5. 3D 空间位姿渲染器（支持 arrow / ray / robot 三种 3D 样式）
        if (const auto* pose3d_cfg =
                dynamic_cast<const Pose3DRendererConfig*>(renderer_ptr.get())) {
            if (pose3d_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::Pose3D, pose3d_cfg->topic);
            if (slice == nullptr ||
                slice->IsExpiredAt(scene.snapshot.timestamp_ms, pose3d_cfg->decay_ms)) {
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
            const RigidTransform3D tf = (scene.coord_frame == CoordFrame::Map)
                                            ? RigidTransform3D::FromPose3D(*pose_3d)
                                            : RigidTransform3D::Identity();

            if (pose3d_cfg->pose_style == "ray") {
                AppendSphere3D(
                    out_tris, tf, {0.0f, 0.0f, 0.0f}, pose3d_cfg->origin_radius, color, 12, 18
                );
                AppendCylinder3D(
                    out_tris, tf, {0.0f, 0.0f, 0.0f}, {pose3d_cfg->length, 0.0f, 0.0f},
                    pose3d_cfg->line_radius, color, 16
                );
            } else if (pose3d_cfg->pose_style == "robot") {
                const ColorRgb robot_color =
                    ResolvePresetColor(pose3d_cfg->robot_color, light_theme);
                AppendPose3DRobot(
                    out_tris, tf, pose3d_cfg->robot_radius, pose3d_cfg->robot_height, robot_color,
                    pose3d_cfg->length, pose3d_cfg->line_radius,
                    pose3d_cfg->head_ratio, pose3d_cfg->head_radius, color
                );
            } else {
                AppendArrow3D(
                    out_tris, tf, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, pose3d_cfg->length,
                    pose3d_cfg->line_radius, pose3d_cfg->head_ratio, pose3d_cfg->head_radius, color
                );
            }
            continue;
        }

        // 6. 多路径渲染器（支持完整多路径线宽、可选 XYZ 朝向箭头、Decay 与位姿同步）
        if (const auto* path_cfg =
                dynamic_cast<const PathRendererConfig*>(renderer_ptr.get())) {
            if (path_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice = scene.snapshot.FindTopic(DataType::Path, path_cfg->topic);
            if (slice == nullptr ||
                slice->IsExpiredAt(scene.snapshot.timestamp_ms, path_cfg->decay_ms)) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload || latest->data_type != DataType::Path) {
                continue;
            }
            const auto* path_payload = dynamic_cast<const PathPayload*>(latest->payload.get());
            if (path_payload == nullptr || path_payload->paths.empty()) {
                continue;
            }

            const RigidTransform3D sync_tf = ResolveSyncTransform(
                scene,
                DataType::Path,
                path_cfg->sync_pose_type,
                path_cfg->sync_pose_topic,
                slice->matched_ts_ms
            );
            AppendPathRenderer(
                out_tris, out_translucent_tris, *path_cfg, *path_payload, sync_tf, light_theme
            );
            continue;
        }

        // 7. 通用几何图元数组渲染器（支持 15 种 2D/3D 图元、逐图元颜色/透明度、填充/线框、Decay 与位姿同步）
        if (const auto* marker_cfg =
                dynamic_cast<const MarkerArrayRendererConfig*>(renderer_ptr.get())) {
            if (marker_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::MarkerArray, marker_cfg->topic);
            if (slice == nullptr ||
                slice->IsExpiredAt(scene.snapshot.timestamp_ms, marker_cfg->decay_ms)) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload ||
                latest->data_type != DataType::MarkerArray) {
                continue;
            }
            const auto* marker_payload =
                dynamic_cast<const MarkerArrayPayload*>(latest->payload.get());
            if (marker_payload == nullptr || marker_payload->markers.empty()) {
                continue;
            }

            const RigidTransform3D sync_tf = ResolveSyncTransform(
                scene,
                DataType::MarkerArray,
                marker_cfg->sync_pose_type,
                marker_cfg->sync_pose_topic,
                slice->matched_ts_ms
            );
            AppendMarkerArrayRenderer(
                out_lines,
                out_translucent_lines,
                out_tris,
                out_translucent_tris,
                out_texts,
                *marker_cfg,
                *marker_payload,
                sync_tf,
                light_theme
            );
            continue;
        }

        // 8. 稀疏 3D 占据地图渲染器（支持批量体素渲染、按高度/值/逐体素着色、填充/线框、透明度与位姿同步）
        if (const auto* occ_cfg =
                dynamic_cast<const OccupancyMap3DRendererConfig*>(renderer_ptr.get())) {
            if (occ_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                scene.snapshot.FindTopic(DataType::OccupancyMap3D, occ_cfg->topic);
            if (slice == nullptr ||
                slice->IsExpiredAt(scene.snapshot.timestamp_ms, occ_cfg->decay_ms)) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload ||
                latest->data_type != DataType::OccupancyMap3D) {
                continue;
            }
            const auto* occ_payload =
                dynamic_cast<const OccupancyMap3DPayload*>(latest->payload.get());
            if (occ_payload == nullptr || occ_payload->voxels.empty()) {
                continue;
            }

            const RigidTransform3D sync_tf = ResolveSyncTransform(
                scene,
                DataType::OccupancyMap3D,
                occ_cfg->sync_pose_type,
                occ_cfg->sync_pose_topic,
                slice->matched_ts_ms
            );
            AppendOccupancyMap3DRenderer(
                out_lines,
                out_translucent_lines,
                out_tris,
                out_translucent_tris,
                *occ_cfg,
                *occ_payload,
                sync_tf,
                light_theme
            );
            continue;
        }

        // 9. 静态 STL 三维参考模型渲染器
        if (const auto* stl_cfg =
                dynamic_cast<const StaticStlRendererConfig*>(renderer_ptr.get())) {
            if (!stl_cfg->model_path.empty()) {
                StaticModelRenderSpec spec;
                spec.model_path = stl_cfg->model_path;
                spec.color_name = stl_cfg->color_name;
                spec.alpha = stl_cfg->alpha;
                spec.render_mode = stl_cfg->render_mode;
                spec.scale = stl_cfg->scale;
                spec.offset_x = stl_cfg->offset_x;
                spec.offset_y = stl_cfg->offset_y;
                spec.offset_z = stl_cfg->offset_z;
                spec.yaw_deg = stl_cfg->yaw_deg;
                AppendStaticStlSpec(
                    out_lines, out_translucent_lines, out_tris, out_translucent_tris,
                    spec, light_theme);
            }
        }
    }

    // 10. Workspace 参数配置窗口中启用的静态 STL 模型
    for (const auto& spec : scene.workspace_static_models) {
        if (!spec.model_path.empty()) {
            AppendStaticStlSpec(
                out_lines, out_translucent_lines, out_tris, out_translucent_tris,
                spec, light_theme);
        }
    }
}

class GlViewportRenderer : public QQuickFramebufferObject::Renderer,
                           protected QOpenGLFunctions_3_3_Core {
public:
    GlViewportRenderer() = default;

    ~GlViewportRenderer() override {
        for (const auto& [_, entry] : text_texture_cache_) {
            if (entry.texture_id != 0) {
                glDeleteTextures(1, &entry.texture_id);
            }
        }
        text_texture_cache_.clear();
        text_vbo_.destroy();
        text_vao_.destroy();
        dynamic_vbo_.destroy();
        dynamic_vao_.destroy();
        mesh_vbo_.destroy();
        mesh_vao_.destroy();
        hl_pos_vbo_.destroy();
        hl_pos_vao_.destroy();
        hl_pt_vbo_.destroy();
        hl_pt_vao_.destroy();
    }

    void synchronize(QQuickFramebufferObject* item) override {
        const auto* viewport_item = static_cast<GlViewportItem*>(item);
        camera_ = viewport_item->GetCameraSnapshot();
        config_ = viewport_item->GetViewportConfigSnapshot();
        device_pixel_ratio_ = (viewport_item->window() != nullptr)
                                  ? static_cast<float>(viewport_item->window()->effectiveDevicePixelRatio())
                                  : 1.0f;

        const ViewportSceneData scene = viewport_item->FetchSceneData();
        BuildUnifiedSceneGeometry(
            scene,
            config_.theme == ThemeMode::Light,
            cloud_batches_,
            line_vertices_,
            translucent_line_vertices_,
            mesh_vertices_,
            translucent_mesh_vertices_,
            text_items_
        );

        // 仅当选中高亮快照版本号、高亮样式或屏幕缩放比变化时更新冻结几何缓冲，播放过程中零重复拷贝
        if (scene.selection_highlight.revision != highlight_revision_ ||
            scene.selection_highlight.highlight_style != highlight_style_ ||
            std::abs(device_pixel_ratio_ - highlight_dpr_) > 1e-3f) {
            highlight_revision_ = scene.selection_highlight.revision;
            highlight_style_ = scene.selection_highlight.highlight_style;
            highlight_dpr_ = device_pixel_ratio_;

            hl_tri_vertices_.clear();
            hl_tri_vertices_.reserve(scene.selection_highlight.triangles.size() * 3);
            for (const auto& tri : scene.selection_highlight.triangles) {
                hl_tri_vertices_.push_back({tri.a.x, tri.a.y, tri.a.z});
                hl_tri_vertices_.push_back({tri.b.x, tri.b.y, tri.b.z});
                hl_tri_vertices_.push_back({tri.c.x, tri.c.y, tri.c.z});
            }

            hl_line_vertices_.clear();
            hl_line_vertices_.reserve(scene.selection_highlight.lines.size() * 2);
            for (const auto& seg : scene.selection_highlight.lines) {
                hl_line_vertices_.push_back({seg.a.x, seg.a.y, seg.a.z});
                hl_line_vertices_.push_back({seg.b.x, seg.b.y, seg.b.z});
            }

            hl_point_vertices_.clear();
            hl_point_vertices_.reserve(scene.selection_highlight.points.size());
            for (const auto& pt : scene.selection_highlight.points) {
                const float ring_size = std::max(8.0f, pt.point_size + 5.0f) * device_pixel_ratio_;
                hl_point_vertices_.push_back({pt.pos.x, pt.pos.y, pt.pos.z, ring_size});
            }

            hl_bbox_vertices_.clear();
            hl_bbox_vertices_.reserve(scene.selection_highlight.item_bounds.size() * 24);
            for (const auto& b : scene.selection_highlight.item_bounds) {
                AppendAabbWireframeLines(hl_bbox_vertices_, b);
            }
        }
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

        const QMatrix4x4 mvp = ComputeViewProjectionMatrix(
            camera_,
            static_cast<float>(fbo_size.width()),
            static_cast<float>(fbo_size.height())
        );

        if (shader_.isLinked()) {
            shader_.bind();
            shader_.setUniformValue("u_mvp", mvp);

            dynamic_vao_.bind();
            dynamic_vbo_.bind();

            // 1. 绘制网格线段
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

        // 3. 绘制所有不透明 3D/2D 实体三角网格（坐标轴、位姿、路径、不透明图元）
        if (mesh_shader_.isLinked() && !mesh_vertices_.empty()) {
            mesh_shader_.bind();
            mesh_shader_.setUniformValue("u_mvp", mvp);

            mesh_vao_.bind();
            mesh_vbo_.bind();
            mesh_vbo_.allocate(
                mesh_vertices_.data(),
                static_cast<int>(mesh_vertices_.size() * sizeof(ShadedVertex))
            );
            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(mesh_vertices_.size()));
            mesh_vbo_.release();
            mesh_vao_.release();
            mesh_shader_.release();
        }

        // 4. 半透明图元阶段（透明线框与透明填充网格，开启 Alpha 混合并关闭深度写以免遮挡背景）
        if (!translucent_line_vertices_.empty() || !translucent_mesh_vertices_.empty()) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);

            if (shader_.isLinked() && !translucent_line_vertices_.empty()) {
                shader_.bind();
                shader_.setUniformValue("u_mvp", mvp);
                shader_.setUniformValue("u_point_size", 1.0f);
                dynamic_vao_.bind();
                dynamic_vbo_.bind();
                dynamic_vbo_.allocate(
                    translucent_line_vertices_.data(),
                    static_cast<int>(translucent_line_vertices_.size() * sizeof(ColoredVertex))
                );
                glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(translucent_line_vertices_.size()));
                dynamic_vbo_.release();
                dynamic_vao_.release();
                shader_.release();
            }

            if (mesh_shader_.isLinked() && !translucent_mesh_vertices_.empty()) {
                mesh_shader_.bind();
                mesh_shader_.setUniformValue("u_mvp", mvp);
                mesh_vao_.bind();
                mesh_vbo_.bind();
                mesh_vbo_.allocate(
                    translucent_mesh_vertices_.data(),
                    static_cast<int>(translucent_mesh_vertices_.size() * sizeof(ShadedVertex))
                );
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(translucent_mesh_vertices_.size()));
                mesh_vbo_.release();
                mesh_vao_.release();
                mesh_shader_.release();
            }

            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }

        // 5. 绘制 2D 地面文本与 3D 朝向相机文本（均以单行首行 / 多行最后一行左下角为锚点）
        RenderTextItems(mvp);

        // 6. 绘制冻结的选中高亮残影（可扩展策略：外围轮廓描边 / 半透明混合色 / 3D 包围盒）
        RenderSelectionHighlight(mvp, fbo_size);

        glDisable(GL_PROGRAM_POINT_SIZE);
        glDisable(GL_DEPTH_TEST);
        QQuickOpenGLUtils::resetOpenGLState();
    }

private:
    struct CachedTextTexture {
        GLuint texture_id = 0;
        float img_width_px = 1.0f;
        float img_height_px = 1.0f;
        float single_line_height_px = 1.0f;
    };

    const CachedTextTexture* GetOrCreateTextTexture(const std::string& text) {
        if (text.empty()) {
            return nullptr;
        }
        if (const auto it = text_texture_cache_.find(text); it != text_texture_cache_.end()) {
            return &it->second;
        }

        // 简单上限保护，避免异常日志下缓存无限增长
        if (text_texture_cache_.size() >= 256) {
            for (const auto& [_, entry] : text_texture_cache_) {
                if (entry.texture_id != 0) {
                    glDeleteTextures(1, &entry.texture_id);
                }
            }
            text_texture_cache_.clear();
        }

        const QString qtext = QString::fromUtf8(text.c_str(), static_cast<qsizetype>(text.size()));
        const QStringList lines = qtext.split(QLatin1Char('\n'));
        if (lines.isEmpty()) {
            return nullptr;
        }

        QFont font;
        if (font.family().isEmpty()) {
            font.setFamily(QStringLiteral("Sarasa UI SC"));
        }
        font.setPixelSize(48);
        font.setWeight(QFont::Medium);
        const QFontMetricsF fm(font);

        const qreal line_h = std::max<qreal>(12.0, std::ceil(fm.height()));
        const qreal line_step = std::max<qreal>(line_h, std::ceil(fm.lineSpacing()));
        qreal max_w = 8.0;
        for (const QString& ln : lines) {
            max_w = std::max(max_w, std::ceil(fm.horizontalAdvance(ln)));
        }

        constexpr int PAD_PX = 2;
        const int img_w = std::max(8, static_cast<int>(max_w) + PAD_PX * 2);
        const int img_h = std::max(
            8,
            static_cast<int>(line_h + static_cast<qreal>(lines.size() - 1) * line_step) + PAD_PX * 2
        );

        QImage image(img_w, img_h, QImage::Format_RGBA8888);
        image.fill(Qt::transparent);

        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::TextAntialiasing, true);
        painter.setFont(font);
        painter.setPen(QColor(255, 255, 255, 255));
        for (int i = 0; i < lines.size(); ++i) {
            const qreal baseline_y =
                static_cast<qreal>(PAD_PX) + fm.ascent() + static_cast<qreal>(i) * line_step;
            painter.drawText(QPointF(static_cast<qreal>(PAD_PX), baseline_y), lines[i]);
        }
        painter.end();

        GLuint tex_id = 0;
        glGenTextures(1, &tex_id);
        glBindTexture(GL_TEXTURE_2D, tex_id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(
            GL_TEXTURE_2D,
            0,
            GL_RGBA,
            image.width(),
            image.height(),
            0,
            GL_RGBA,
            GL_UNSIGNED_BYTE,
            image.constBits()
        );
        glBindTexture(GL_TEXTURE_2D, 0);

        CachedTextTexture entry;
        entry.texture_id = tex_id;
        entry.img_width_px = static_cast<float>(image.width());
        entry.img_height_px = static_cast<float>(image.height());
        entry.single_line_height_px = static_cast<float>(line_h);

        auto [ins_it, _] = text_texture_cache_.emplace(text, entry);
        return &ins_it->second;
    }

    void RenderTextItems(const QMatrix4x4& mvp) {
        if (text_items_.empty() || !text_shader_.isLinked()) {
            return;
        }

        QVector3D cam_right_q;
        QVector3D cam_up_q;
        ComputeCameraBasis(camera_, cam_right_q, cam_up_q);
        const Vec3f cam_right{cam_right_q.x(), cam_right_q.y(), cam_right_q.z()};
        const Vec3f cam_up{cam_up_q.x(), cam_up_q.y(), cam_up_q.z()};

        std::vector<ColoredVertex> text_wireframe_lines;

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);

        text_shader_.bind();
        text_shader_.setUniformValue("u_mvp", mvp);
        text_shader_.setUniformValue("u_tex", 0);
        glActiveTexture(GL_TEXTURE0);

        text_vao_.bind();
        text_vbo_.bind();

        for (const auto& item : text_items_) {
            const CachedTextTexture* tex = GetOrCreateTextTexture(item.text);
            if (tex == nullptr || tex->texture_id == 0) {
                continue;
            }

            const float scale = item.line_height_m / std::max(1.0f, tex->single_line_height_px);
            const float world_w = tex->img_width_px * scale;
            const float world_h = tex->img_height_px * scale;

            const Vec3f right_axis = item.is_billboard ? cam_right : item.ground_right;
            const Vec3f up_axis = item.is_billboard ? cam_up : item.ground_up;

            // 锚点 item.anchor 精确对应整块文本矩形的左下角：
            // 单行时为第一行左下角；多行时为最后一行左下角。
            const Vec3f bl = item.anchor;
            const Vec3f br = item.anchor + right_axis * world_w;
            const Vec3f tr = item.anchor + right_axis * world_w + up_axis * world_h;
            const Vec3f tl = item.anchor + up_axis * world_h;

            const TextQuadVertex quad[6] = {
                {bl.x, bl.y, bl.z, 0.0f, 1.0f},
                {br.x, br.y, br.z, 1.0f, 1.0f},
                {tr.x, tr.y, tr.z, 1.0f, 0.0f},
                {bl.x, bl.y, bl.z, 0.0f, 1.0f},
                {tr.x, tr.y, tr.z, 1.0f, 0.0f},
                {tl.x, tl.y, tl.z, 0.0f, 0.0f}
            };

            text_shader_.setUniformValue(
                "u_color",
                QVector4D(item.color.r, item.color.g, item.color.b, item.alpha)
            );
            glBindTexture(GL_TEXTURE_2D, tex->texture_id);
            text_vbo_.allocate(quad, static_cast<int>(sizeof(quad)));
            glDrawArrays(GL_TRIANGLES, 0, 6);

            if (item.wireframe_box) {
                const RigidTransform3D id = RigidTransform3D::Identity();
                PushLineSeg(text_wireframe_lines, id, bl, br, item.color, item.alpha);
                PushLineSeg(text_wireframe_lines, id, br, tr, item.color, item.alpha);
                PushLineSeg(text_wireframe_lines, id, tr, tl, item.color, item.alpha);
                PushLineSeg(text_wireframe_lines, id, tl, bl, item.color, item.alpha);
            }
        }

        glBindTexture(GL_TEXTURE_2D, 0);
        text_vbo_.release();
        text_vao_.release();
        text_shader_.release();

        if (!text_wireframe_lines.empty() && shader_.isLinked()) {
            shader_.bind();
            shader_.setUniformValue("u_mvp", mvp);
            shader_.setUniformValue("u_point_size", 1.0f);
            dynamic_vao_.bind();
            dynamic_vbo_.bind();
            dynamic_vbo_.allocate(
                text_wireframe_lines.data(),
                static_cast<int>(text_wireframe_lines.size() * sizeof(ColoredVertex))
            );
            glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(text_wireframe_lines.size()));
            dynamic_vbo_.release();
            dynamic_vao_.release();
            shader_.release();
        }

        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    void RenderSelectionHighlight(const QMatrix4x4& mvp, const QSize& fbo_size) {
        if (hl_tri_vertices_.empty() && hl_line_vertices_.empty() &&
            hl_point_vertices_.empty() && hl_bbox_vertices_.empty()) {
            return;
        }

        const bool is_light = (config_.theme == ThemeMode::Light);
        const QVector4D hl_color = is_light
                                       ? QVector4D(0.95f, 0.42f, 0.04f, 1.0f)
                                       : QVector4D(1.00f, 0.80f, 0.16f, 1.0f);

        // 策略 3：3D 包围盒线框高亮
        if (highlight_style_ == SelectionHighlightStyle::BoundingBox) {
            if (hl_mesh_shader_.isLinked() && !hl_bbox_vertices_.empty()) {
                hl_mesh_shader_.bind();
                hl_mesh_shader_.setUniformValue("u_mvp", mvp);
                hl_mesh_shader_.setUniformValue("u_clip_offset", QVector2D(0.0f, 0.0f));
                hl_mesh_shader_.setUniformValue("u_depth_bias", 0.0005f);
                hl_mesh_shader_.setUniformValue("u_color", hl_color);

                hl_pos_vao_.bind();
                hl_pos_vbo_.bind();
                hl_pos_vbo_.allocate(
                    hl_bbox_vertices_.data(),
                    static_cast<int>(hl_bbox_vertices_.size() * sizeof(HighlightPosVertex))
                );
                glDepthMask(GL_FALSE);
                glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(hl_bbox_vertices_.size()));
                glDepthMask(GL_TRUE);
                hl_pos_vbo_.release();
                hl_pos_vao_.release();
                hl_mesh_shader_.release();
            }
            return;
        }

        // 策略 2：半透明混合色高亮
        if (highlight_style_ == SelectionHighlightStyle::TranslucentTint) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);

            if (hl_mesh_shader_.isLinked() && !hl_tri_vertices_.empty()) {
                const QVector4D tint_color(hl_color.x(), hl_color.y(), hl_color.z(), 0.34f);
                hl_mesh_shader_.bind();
                hl_mesh_shader_.setUniformValue("u_mvp", mvp);
                hl_mesh_shader_.setUniformValue("u_clip_offset", QVector2D(0.0f, 0.0f));
                hl_mesh_shader_.setUniformValue("u_depth_bias", 0.0006f);
                hl_mesh_shader_.setUniformValue("u_color", tint_color);

                hl_pos_vao_.bind();
                hl_pos_vbo_.bind();
                hl_pos_vbo_.allocate(
                    hl_tri_vertices_.data(),
                    static_cast<int>(hl_tri_vertices_.size() * sizeof(HighlightPosVertex))
                );
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(hl_tri_vertices_.size()));
                hl_pos_vbo_.release();
                hl_pos_vao_.release();
                hl_mesh_shader_.release();
            }

            if (hl_mesh_shader_.isLinked() && !hl_line_vertices_.empty()) {
                const QVector4D line_tint(hl_color.x(), hl_color.y(), hl_color.z(), 0.85f);
                hl_mesh_shader_.bind();
                hl_mesh_shader_.setUniformValue("u_mvp", mvp);
                hl_mesh_shader_.setUniformValue("u_clip_offset", QVector2D(0.0f, 0.0f));
                hl_mesh_shader_.setUniformValue("u_depth_bias", 0.0006f);
                hl_mesh_shader_.setUniformValue("u_color", line_tint);

                hl_pos_vao_.bind();
                hl_pos_vbo_.bind();
                hl_pos_vbo_.allocate(
                    hl_line_vertices_.data(),
                    static_cast<int>(hl_line_vertices_.size() * sizeof(HighlightPosVertex))
                );
                glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(hl_line_vertices_.size()));
                hl_pos_vbo_.release();
                hl_pos_vao_.release();
                hl_mesh_shader_.release();
            }

            if (hl_point_shader_.isLinked() && !hl_point_vertices_.empty()) {
                const QVector4D pt_tint(hl_color.x(), hl_color.y(), hl_color.z(), 0.72f);
                hl_point_shader_.bind();
                hl_point_shader_.setUniformValue("u_mvp", mvp);
                hl_point_shader_.setUniformValue("u_color", pt_tint);
                hl_point_shader_.setUniformValue("u_hollow_ring", 0);

                hl_pt_vao_.bind();
                hl_pt_vbo_.bind();
                hl_pt_vbo_.allocate(
                    hl_point_vertices_.data(),
                    static_cast<int>(hl_point_vertices_.size() * sizeof(HighlightPointVertex))
                );
                glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(hl_point_vertices_.size()));
                hl_pt_vbo_.release();
                hl_pt_vao_.release();
                hl_point_shader_.release();
            }

            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
            return;
        }

        // 策略 1（默认）：模板遮罩 + 屏幕空间 8 向偏移外围轮廓描边（播放后原地保留空心 3D 残影轮廓）
        if (hl_mesh_shader_.isLinked() && !hl_tri_vertices_.empty()) {
            const float fbo_w = static_cast<float>(std::max(1, fbo_size.width()));
            const float fbo_h = static_cast<float>(std::max(1, fbo_size.height()));
            const float outline_px = 2.1f * std::max(1.0f, device_pixel_ratio_);
            const float clip_dx = (2.0f * outline_px) / fbo_w;
            const float clip_dy = (2.0f * outline_px) / fbo_h;

            hl_mesh_shader_.bind();
            hl_mesh_shader_.setUniformValue("u_mvp", mvp);

            hl_pos_vao_.bind();
            hl_pos_vbo_.bind();
            hl_pos_vbo_.allocate(
                hl_tri_vertices_.data(),
                static_cast<int>(hl_tri_vertices_.size() * sizeof(HighlightPosVertex))
            );

            // Pass 1：仅写入模板缓冲，完整遮罩选中网格的投影内部区域（不写颜色、不写深度）
            glClearStencil(0);
            glClear(GL_STENCIL_BUFFER_BIT);
            glEnable(GL_STENCIL_TEST);
            glStencilMask(0xFF);
            glStencilFunc(GL_ALWAYS, 1, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDepthMask(GL_FALSE);
            glDisable(GL_DEPTH_TEST);

            hl_mesh_shader_.setUniformValue("u_clip_offset", QVector2D(0.0f, 0.0f));
            hl_mesh_shader_.setUniformValue("u_depth_bias", 0.0f);
            hl_mesh_shader_.setUniformValue("u_color", hl_color);
            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(hl_tri_vertices_.size()));

            // Pass 2：仅在模板值 != 1 的区域沿屏幕空间 8 方向轻微扩展绘制，呈现等宽平滑外围轮廓描边
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glStencilMask(0x00);
            glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);

            static constexpr float DIRS[8][2] = {
                {1.0f, 0.0f}, {0.70710678f, 0.70710678f},
                {0.0f, 1.0f}, {-0.70710678f, 0.70710678f},
                {-1.0f, 0.0f}, {-0.70710678f, -0.70710678f},
                {0.0f, -1.0f}, {0.70710678f, -0.70710678f}
            };
            hl_mesh_shader_.setUniformValue("u_depth_bias", 0.0005f);
            for (int d = 0; d < 8; ++d) {
                hl_mesh_shader_.setUniformValue(
                    "u_clip_offset", QVector2D(DIRS[d][0] * clip_dx, DIRS[d][1] * clip_dy)
                );
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(hl_tri_vertices_.size()));
            }

            glStencilMask(0xFF);
            glDisable(GL_STENCIL_TEST);
            glDepthFunc(GL_LESS);
            glDepthMask(GL_TRUE);

            hl_pos_vbo_.release();
            hl_pos_vao_.release();
            hl_mesh_shader_.release();
        }

        // 选中线段高亮（面向未来线段数据类型预留）
        if (hl_mesh_shader_.isLinked() && !hl_line_vertices_.empty()) {
            hl_mesh_shader_.bind();
            hl_mesh_shader_.setUniformValue("u_mvp", mvp);
            hl_mesh_shader_.setUniformValue("u_clip_offset", QVector2D(0.0f, 0.0f));
            hl_mesh_shader_.setUniformValue("u_depth_bias", 0.0005f);
            hl_mesh_shader_.setUniformValue("u_color", hl_color);

            hl_pos_vao_.bind();
            hl_pos_vbo_.bind();
            hl_pos_vbo_.allocate(
                hl_line_vertices_.data(),
                static_cast<int>(hl_line_vertices_.size() * sizeof(HighlightPosVertex))
            );
            glDepthMask(GL_FALSE);
            glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(hl_line_vertices_.size()));
            glDepthMask(GL_TRUE);
            hl_pos_vbo_.release();
            hl_pos_vao_.release();
            hl_mesh_shader_.release();
        }

        // 选中点云点：使用空心圆环描边着色器，播放后原地保留空心圆环残影
        if (hl_point_shader_.isLinked() && !hl_point_vertices_.empty()) {
            hl_point_shader_.bind();
            hl_point_shader_.setUniformValue("u_mvp", mvp);
            hl_point_shader_.setUniformValue("u_color", hl_color);
            hl_point_shader_.setUniformValue("u_hollow_ring", 1);

            hl_pt_vao_.bind();
            hl_pt_vbo_.bind();
            hl_pt_vbo_.allocate(
                hl_point_vertices_.data(),
                static_cast<int>(hl_point_vertices_.size() * sizeof(HighlightPointVertex))
            );
            glDepthMask(GL_FALSE);
            glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(hl_point_vertices_.size()));
            glDepthMask(GL_TRUE);
            hl_pt_vbo_.release();
            hl_pt_vao_.release();
            hl_point_shader_.release();
        }
    }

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
            4,
            GL_FLOAT,
            GL_FALSE,
            sizeof(ColoredVertex),
            reinterpret_cast<void*>(3 * sizeof(float))
        );

        dynamic_vbo_.release();
        dynamic_vao_.release();

        mesh_shader_.addShaderFromSourceCode(QOpenGLShader::Vertex, MESH_VERTEX_SHADER_SOURCE);
        mesh_shader_.addShaderFromSourceCode(QOpenGLShader::Fragment, MESH_FRAGMENT_SHADER_SOURCE);
        mesh_shader_.link();

        mesh_vao_.create();
        mesh_vao_.bind();

        mesh_vbo_.create();
        mesh_vbo_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
        mesh_vbo_.bind();

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ShadedVertex), nullptr);

        glEnableVertexAttribArray(1);
        glVertexAttribPointer(
            1,
            3,
            GL_FLOAT,
            GL_FALSE,
            sizeof(ShadedVertex),
            reinterpret_cast<void*>(3 * sizeof(float))
        );

        glEnableVertexAttribArray(2);
        glVertexAttribPointer(
            2,
            4,
            GL_FLOAT,
            GL_FALSE,
            sizeof(ShadedVertex),
            reinterpret_cast<void*>(6 * sizeof(float))
        );

        mesh_vbo_.release();
        mesh_vao_.release();

        text_shader_.addShaderFromSourceCode(QOpenGLShader::Vertex, TEXT_VERTEX_SHADER_SOURCE);
        text_shader_.addShaderFromSourceCode(QOpenGLShader::Fragment, TEXT_FRAGMENT_SHADER_SOURCE);
        text_shader_.link();

        text_vao_.create();
        text_vao_.bind();
        text_vbo_.create();
        text_vbo_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
        text_vbo_.bind();
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TextQuadVertex), nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(
            1,
            2,
            GL_FLOAT,
            GL_FALSE,
            sizeof(TextQuadVertex),
            reinterpret_cast<void*>(3 * sizeof(float))
        );
        text_vbo_.release();
        text_vao_.release();

        hl_mesh_shader_.addShaderFromSourceCode(QOpenGLShader::Vertex, HIGHLIGHT_MESH_VERTEX_SHADER);
        hl_mesh_shader_.addShaderFromSourceCode(QOpenGLShader::Fragment, HIGHLIGHT_MESH_FRAGMENT_SHADER);
        hl_mesh_shader_.link();

        hl_pos_vao_.create();
        hl_pos_vao_.bind();
        hl_pos_vbo_.create();
        hl_pos_vbo_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
        hl_pos_vbo_.bind();
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(HighlightPosVertex), nullptr);
        hl_pos_vbo_.release();
        hl_pos_vao_.release();

        hl_point_shader_.addShaderFromSourceCode(QOpenGLShader::Vertex, HIGHLIGHT_POINT_VERTEX_SHADER);
        hl_point_shader_.addShaderFromSourceCode(QOpenGLShader::Fragment, HIGHLIGHT_POINT_FRAGMENT_SHADER);
        hl_point_shader_.link();

        hl_pt_vao_.create();
        hl_pt_vao_.bind();
        hl_pt_vbo_.create();
        hl_pt_vbo_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
        hl_pt_vbo_.bind();
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(HighlightPointVertex), nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(
            1,
            1,
            GL_FLOAT,
            GL_FALSE,
            sizeof(HighlightPointVertex),
            reinterpret_cast<void*>(3 * sizeof(float))
        );
        hl_pt_vbo_.release();
        hl_pt_vao_.release();

        initialized_ = true;
    }

    bool initialized_ = false;
    CameraState camera_;
    ViewportConfig config_;
    float device_pixel_ratio_ = 1.0f;

    std::vector<PointCloudDrawBatch> cloud_batches_;
    std::vector<ColoredVertex> line_vertices_;
    std::vector<ColoredVertex> translucent_line_vertices_;
    std::vector<ShadedVertex> mesh_vertices_;
    std::vector<ShadedVertex> translucent_mesh_vertices_;
    std::vector<TextDrawItem> text_items_;
    std::unordered_map<std::string, CachedTextTexture> text_texture_cache_;

    uint64_t highlight_revision_ = 0;
    SelectionHighlightStyle highlight_style_ = SelectionHighlightStyle::Outline;
    float highlight_dpr_ = 1.0f;
    std::vector<HighlightPosVertex> hl_tri_vertices_;
    std::vector<HighlightPosVertex> hl_line_vertices_;
    std::vector<HighlightPointVertex> hl_point_vertices_;
    std::vector<HighlightPosVertex> hl_bbox_vertices_;

    QOpenGLShaderProgram shader_;
    QOpenGLVertexArrayObject dynamic_vao_;
    QOpenGLBuffer dynamic_vbo_{QOpenGLBuffer::VertexBuffer};

    QOpenGLShaderProgram mesh_shader_;
    QOpenGLVertexArrayObject mesh_vao_;
    QOpenGLBuffer mesh_vbo_{QOpenGLBuffer::VertexBuffer};

    QOpenGLShaderProgram text_shader_;
    QOpenGLVertexArrayObject text_vao_;
    QOpenGLBuffer text_vbo_{QOpenGLBuffer::VertexBuffer};

    QOpenGLShaderProgram hl_mesh_shader_;
    QOpenGLVertexArrayObject hl_pos_vao_;
    QOpenGLBuffer hl_pos_vbo_{QOpenGLBuffer::VertexBuffer};

    QOpenGLShaderProgram hl_point_shader_;
    QOpenGLVertexArrayObject hl_pt_vao_;
    QOpenGLBuffer hl_pt_vbo_{QOpenGLBuffer::VertexBuffer};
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

void GlViewportItem::SetViewMode(const QString& mode) {
    CameraViewMode parsed = CameraViewMode::Perspective;
    if (!TryParseCameraViewMode(mode.toStdString(), parsed)) {
        return;
    }
    if (camera_.view_mode == parsed) {
        return;
    }
    camera_.view_mode = parsed;
    emit cameraViewChanged();
    update();
}

void GlViewportItem::SetSelectToolActive(bool active) {
    if (select_tool_active_ == active) {
        return;
    }
    select_tool_active_ = active;
    if (select_tool_active_) {
        drag_mode_ = DragMode::None;
        drag_moved_ = false;
        setCursor(Qt::CrossCursor);
    } else {
        unsetCursor();
        if (selection_dragging_ || drag_mode_ == DragMode::BoxSelect) {
            selection_dragging_ = false;
            selection_rect_ = QRectF();
            if (drag_mode_ == DragMode::BoxSelect) {
                drag_mode_ = DragMode::None;
            }
            emit selectionOverlayChanged();
        }
    }
    emit selectionToolChanged();
}

void GlViewportItem::SetHasSelection(bool has_selection) {
    if (has_selection_ == has_selection) {
        return;
    }
    has_selection_ = has_selection;
    emit selectionToolChanged();
}

void GlViewportItem::mousePressEvent(QMouseEvent* event) {
    press_mouse_pos_ = event->position();
    last_mouse_pos_ = press_mouse_pos_;
    drag_moved_ = false;
    drag_mode_ = DragMode::None;

    if (select_tool_active_) {
        // 选择模式下仅响应左键框选/点击清空，禁用中键和右键平移（以及 Shift+左键平移）
        if (event->button() == Qt::LeftButton) {
            drag_mode_ = DragMode::BoxSelect;
            selection_rect_ = QRectF(press_mouse_pos_, press_mouse_pos_);
        }
        event->accept();
        return;
    }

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
    const double total_move = (current_pos - press_mouse_pos_).manhattanLength();
    if (total_move >= 4.0) {
        drag_moved_ = true;
    }

    if (drag_mode_ == DragMode::BoxSelect) {
        const double clamped_x = std::clamp(current_pos.x(), 0.0, std::max(0.0, width()));
        const double clamped_y = std::clamp(current_pos.y(), 0.0, std::max(0.0, height()));
        const double x0 = std::min(press_mouse_pos_.x(), clamped_x);
        const double y0 = std::min(press_mouse_pos_.y(), clamped_y);
        const double x1 = std::max(press_mouse_pos_.x(), clamped_x);
        const double y1 = std::max(press_mouse_pos_.y(), clamped_y);
        selection_rect_ = QRectF(x0, y0, x1 - x0, y1 - y0);
        if (drag_moved_) {
            selection_dragging_ = true;
            emit selectionOverlayChanged();
        }
        last_mouse_pos_ = current_pos;
        event->accept();
        return;
    }

    const double dx = current_pos.x() - last_mouse_pos_.x();
    const double dy = current_pos.y() - last_mouse_pos_.y();
    last_mouse_pos_ = current_pos;

    CameraState next = camera_;

    if (drag_mode_ == DragMode::Orbit) {
        next.yaw_deg -= dx * ORBIT_SENSITIVITY_DEG_PER_PX;
        // 正交俯视图与正交侧视图下旋转均锁定为绕 Z 轴旋转，保持原透视俯仰角不变以便无损切回
        if (next.view_mode == CameraViewMode::Perspective) {
            next.pitch_deg = std::clamp(
                next.pitch_deg + dy * ORBIT_SENSITIVITY_DEG_PER_PX,
                MIN_CAMERA_PITCH_DEG,
                MAX_CAMERA_PITCH_DEG
            );
        }
    } else if (drag_mode_ == DragMode::Pan) {
        const double yaw_rad = next.yaw_deg * static_cast<double>(DEG_TO_RAD);
        const double right_x = -std::sin(yaw_rad);
        const double right_y = std::cos(yaw_rad);
        const double forward_x = -std::cos(yaw_rad);
        const double forward_y = -std::sin(yaw_rad);

        if (next.view_mode == CameraViewMode::TopOrtho) {
            const double world_per_px =
                (2.0 * next.distance * std::tan(0.5 * next.fov_deg * static_cast<double>(DEG_TO_RAD))) /
                std::max(1.0, static_cast<double>(height()));
            next.target_x += (-dx * right_x + dy * forward_x) * world_per_px;
            next.target_y += (-dx * right_y + dy * forward_y) * world_per_px;
        } else if (next.view_mode == CameraViewMode::SideOrtho) {
            const double world_per_px =
                (2.0 * next.distance * std::tan(0.5 * next.fov_deg * static_cast<double>(DEG_TO_RAD))) /
                std::max(1.0, static_cast<double>(height()));
            next.target_x += (-dx * right_x) * world_per_px;
            next.target_y += (-dx * right_y) * world_per_px;
            next.target_z += dy * world_per_px;
        } else {
            const double scale = next.distance * PAN_SENSITIVITY_FACTOR;
            // 沿当前相机的水平右向量与前向量在 XY 平面内平移观察焦点
            next.target_x += (-dx * right_x + dy * forward_x) * scale;
            next.target_y += (-dx * right_y + dy * forward_y) * scale;
        }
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
    const DragMode finished_mode = drag_mode_;
    const bool was_moved = drag_moved_;
    const QRectF finished_rect = selection_rect_;

    drag_mode_ = DragMode::None;
    drag_moved_ = false;

    if (selection_dragging_) {
        selection_dragging_ = false;
        selection_rect_ = QRectF();
        emit selectionOverlayChanged();
    }

    if (finished_mode == DragMode::BoxSelect) {
        if (was_moved && finished_rect.width() >= 2.0 && finished_rect.height() >= 2.0) {
            emit boxSelectionCommitted(
                finished_rect.left(),
                finished_rect.top(),
                finished_rect.right(),
                finished_rect.bottom(),
                std::max(1.0, width()),
                std::max(1.0, height())
            );
        } else if (has_selection_) {
            // 轻点视口取消当前选中
            emit clearSelectionRequested();
        }
    } else if (finished_mode == DragMode::Orbit && !was_moved && has_selection_) {
        // 浏览模式下左键单击屏幕（无拖拽旋转）同样取消当前选中
        emit clearSelectionRequested();
    }

    event->accept();
}

void GlViewportItem::wheelEvent(QWheelEvent* event) {
    if (select_tool_active_) {
        // 选择模式下禁用鼠标滚轮缩放
        event->accept();
        return;
    }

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
