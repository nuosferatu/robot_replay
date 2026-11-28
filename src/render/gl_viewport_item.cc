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

const char* MESH_VERTEX_SHADER_SOURCE = R"(#version 330 core
layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec3 in_color;

uniform mat4 u_mvp;

out vec3 frag_normal;
out vec3 frag_color;

void main() {
    gl_Position = u_mvp * vec4(in_position, 1.0);
    frag_normal = in_normal;
    frag_color = in_color;
}
)";

const char* MESH_FRAGMENT_SHADER_SOURCE = R"(#version 330 core
in vec3 frag_normal;
in vec3 frag_color;
out vec4 out_color;

void main() {
    float nlen = length(frag_normal);
    if (nlen < 0.01) {
        out_color = vec4(frag_color, 1.0);
        return;
    }
    vec3 n = frag_normal / nlen;
    vec3 l1 = normalize(vec3(0.45, 0.35, 0.82));
    vec3 l2 = normalize(vec3(-0.55, -0.35, -0.25));
    float d1 = max(dot(n, l1), 0.0);
    float d2 = max(dot(n, l2), 0.0);
    float shade = 0.52 + 0.40 * d1 + 0.14 * d2;
    out_color = vec4(clamp(frag_color * shade, 0.0, 1.0), 1.0);
}
)";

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
             bool unlit = false) {
    const Vec3f wa = tf.ApplyPoint(a);
    const Vec3f wb = tf.ApplyPoint(b);
    const Vec3f wc = tf.ApplyPoint(c);
    const Vec3f wna = unlit ? Vec3f{0.0f, 0.0f, 0.0f} : tf.RotateDir(na);
    const Vec3f wnb = unlit ? Vec3f{0.0f, 0.0f, 0.0f} : tf.RotateDir(nb);
    const Vec3f wnc = unlit ? Vec3f{0.0f, 0.0f, 0.0f} : tf.RotateDir(nc);
    out_tris.push_back({wa.x, wa.y, wa.z, wna.x, wna.y, wna.z, color.r, color.g, color.b});
    out_tris.push_back({wb.x, wb.y, wb.z, wnb.x, wnb.y, wnb.z, color.r, color.g, color.b});
    out_tris.push_back({wc.x, wc.y, wc.z, wnc.x, wnc.y, wnc.z, color.r, color.g, color.b});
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
                      bool cap_end = true) {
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

        PushTri(out_tris, tf, b0, b1, t1, n0, n1, n1, color);
        PushTri(out_tris, tf, b0, t1, t0, n0, n1, n0, color);

        if (cap_start) {
            const Vec3f neg_axis = axis * -1.0f;
            PushTri(out_tris, tf, p0, b1, b0, neg_axis, neg_axis, neg_axis, color);
        }
        if (cap_end) {
            PushTri(out_tris, tf, p1, t0, t1, axis, axis, axis, color);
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
                  bool cap_base = true) {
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

        PushTri(out_tris, tf, b0, b1, tip, n0, n1, nm, color);

        if (cap_base) {
            const Vec3f neg_axis = axis * -1.0f;
            PushTri(out_tris, tf, base_center, b1, b0, neg_axis, neg_axis, neg_axis, color);
        }
    }
}

void AppendSphere3D(std::vector<ShadedVertex>& out_tris,
                    const RigidTransform3D& tf,
                    const Vec3f& center,
                    float radius,
                    const ColorRgb& color,
                    int stacks = 10,
                    int slices = 16) {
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
                PushTri(out_tris, tf, p00, p10, p11, n00, n10, n11, color);
            }
            if (st + 1 < stacks) {
                PushTri(out_tris, tf, p00, p11, p01, n00, n11, n01, color);
            }
        }
    }
}

void AppendBox3D(std::vector<ShadedVertex>& out_tris,
                 const RigidTransform3D& tf,
                 float cx,
                 float cy,
                 float cz,
                 float sx,
                 float sy,
                 float sz,
                 const ColorRgb& color) {
    const float hx = sx * 0.5f;
    const float hy = sy * 0.5f;
    const float hz = sz * 0.5f;
    const Vec3f v000{cx - hx, cy - hy, cz - hz};
    const Vec3f v100{cx + hx, cy - hy, cz - hz};
    const Vec3f v110{cx + hx, cy + hy, cz - hz};
    const Vec3f v010{cx - hx, cy + hy, cz - hz};
    const Vec3f v001{cx - hx, cy - hy, cz + hz};
    const Vec3f v101{cx + hx, cy - hy, cz + hz};
    const Vec3f v111{cx + hx, cy + hy, cz + hz};
    const Vec3f v011{cx - hx, cy + hy, cz + hz};

    auto quad = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d, const Vec3f& n) {
        PushTri(out_tris, tf, a, b, c, n, n, n, color);
        PushTri(out_tris, tf, a, c, d, n, n, n, color);
    };
    quad(v001, v101, v111, v011, {0.0f, 0.0f, 1.0f});   // +Z
    quad(v000, v010, v110, v100, {0.0f, 0.0f, -1.0f});  // -Z
    quad(v100, v110, v111, v101, {1.0f, 0.0f, 0.0f});   // +X
    quad(v000, v001, v011, v010, {-1.0f, 0.0f, 0.0f});  // -X
    quad(v010, v011, v111, v110, {0.0f, 1.0f, 0.0f});   // +Y
    quad(v000, v100, v101, v001, {0.0f, -1.0f, 0.0f});  // -Y
}

void AppendArrow3D(std::vector<ShadedVertex>& out_tris,
                   const RigidTransform3D& tf,
                   const Vec3f& dir_unit,
                   float length,
                   float line_radius,
                   float head_ratio,
                   float head_radius,
                   const ColorRgb& color) {
    const float clamped_len = std::max(0.05f, length);
    const float ratio = std::clamp(head_ratio, 0.0f, 1.0f);
    const float head_len = clamped_len * ratio;
    const float shaft_len = clamped_len - head_len;

    const Vec3f origin{0.0f, 0.0f, 0.0f};
    const Vec3f joint = dir_unit * shaft_len;
    const Vec3f tip = dir_unit * clamped_len;

    if (shaft_len > 1e-4f) {
        AppendCylinder3D(out_tris, tf, origin, joint, line_radius, color, 16, true, head_len <= 1e-4f);
    }
    if (head_len > 1e-4f) {
        AppendCone3D(out_tris, tf, joint, tip, head_radius, color, 16, true);
    }
}

void AppendQuad2D(std::vector<ShadedVertex>& out_tris,
                  const RigidTransform3D& tf,
                  float x0,
                  float y0,
                  float x1,
                  float y1,
                  float z,
                  const ColorRgb& color) {
    const Vec3f a{x0, y0, z};
    const Vec3f b{x1, y0, z};
    const Vec3f c{x1, y1, z};
    const Vec3f d{x0, y1, z};
    const Vec3f n{0.0f, 0.0f, 0.0f};
    PushTri(out_tris, tf, a, b, c, n, n, n, color, true);
    PushTri(out_tris, tf, a, c, d, n, n, n, color, true);
}

void AppendDisc2D(std::vector<ShadedVertex>& out_tris,
                  const RigidTransform3D& tf,
                  float cx,
                  float cy,
                  float z,
                  float radius,
                  const ColorRgb& color,
                  int segments = 24) {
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
        PushTri(out_tris, tf, center, p0, p1, n, n, n, color, true);
    }
}

// 2D 平面箭头：一条矩形线带一个小三角形箭头
void AppendPose2DArrow(std::vector<ShadedVertex>& out_tris,
                       const RigidTransform3D& tf,
                       float length,
                       float line_radius,
                       float head_ratio,
                       float head_radius,
                       const ColorRgb& color) {
    const float clamped_len = std::max(0.05f, length);
    const float ratio = std::clamp(head_ratio, 0.0f, 1.0f);
    const float head_len = clamped_len * ratio;
    const float shaft_len = clamped_len - head_len;
    constexpr float Z = 0.015f;

    if (shaft_len > 1e-4f) {
        AppendQuad2D(out_tris, tf, 0.0f, -line_radius, shaft_len, line_radius, Z, color);
    }
    if (head_len > 1e-4f) {
        const Vec3f n{0.0f, 0.0f, 0.0f};
        PushTri(
            out_tris,
            tf,
            {shaft_len, -head_radius, Z},
            {clamped_len, 0.0f, Z},
            {shaft_len, head_radius, Z},
            n, n, n,
            color,
            true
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

// 2D 机器人俯视轮廓：带斜切车头、左右轮与前向指示三角
void AppendPose2DRobot(std::vector<ShadedVertex>& out_tris,
                       const RigidTransform3D& tf,
                       float length,
                       const ColorRgb& color,
                       bool light_theme) {
    const float L = std::max(0.1f, length);
    const float W = L * 0.64f;
    const float hx = L * 0.5f;
    const float hy = W * 0.5f;
    const float chamfer_x = L * 0.28f;
    const float chamfer_y = W * 0.34f;
    constexpr float Z = 0.015f;
    const Vec3f n{0.0f, 0.0f, 0.0f};

    // 左右轮子
    const ColorRgb wheel_color = light_theme ? ColorRgb{0.20f, 0.23f, 0.28f}
                                             : ColorRgb{0.16f, 0.19f, 0.24f};
    const float wheel_w = L * 0.34f;
    const float wheel_t = W * 0.14f;
    AppendQuad2D(out_tris, tf, -wheel_w * 0.5f, hy, wheel_w * 0.5f, hy + wheel_t, Z - 0.002f, wheel_color);
    AppendQuad2D(out_tris, tf, -wheel_w * 0.5f, -hy - wheel_t, wheel_w * 0.5f, -hy, Z - 0.002f, wheel_color);

    // 车身主体矩形 + 车头斜切梯形
    AppendQuad2D(out_tris, tf, -hx, -hy, chamfer_x, hy, Z, color);
    PushTri(out_tris, tf, {chamfer_x, -hy, Z}, {hx, -chamfer_y, Z}, {hx, chamfer_y, Z}, n, n, n, color, true);
    PushTri(out_tris, tf, {chamfer_x, -hy, Z}, {hx, chamfer_y, Z}, {chamfer_x, hy, Z}, n, n, n, color, true);

    // 居中前向箭头指示
    const ColorRgb accent = light_theme ? ColorRgb{0.97f, 0.98f, 0.99f}
                                        : ColorRgb{0.10f, 0.12f, 0.15f};
    PushTri(
        out_tris,
        tf,
        {-hx * 0.25f, -hy * 0.36f, Z + 0.004f},
        {hx * 0.72f, 0.0f, Z + 0.004f},
        {-hx * 0.25f, hy * 0.36f, Z + 0.004f},
        n, n, n,
        accent,
        true
    );
}

// 3D 机器人立体模型：底盘、四轮、顶部激光雷达圆盘与前向指示器
void AppendPose3DRobot(std::vector<ShadedVertex>& out_tris,
                       const RigidTransform3D& tf,
                       float length,
                       const ColorRgb& color,
                       bool light_theme) {
    const float L = std::max(0.1f, length);
    const float W = L * 0.62f;
    const float H = L * 0.26f;
    const float wheel_r = L * 0.11f;
    const float wheel_w = W * 0.16f;
    const float body_z = wheel_r + H * 0.5f;

    const ColorRgb dark_part = light_theme ? ColorRgb{0.22f, 0.25f, 0.30f}
                                           : ColorRgb{0.20f, 0.23f, 0.28f};
    const ColorRgb bright_part = light_theme ? ColorRgb{0.96f, 0.97f, 0.99f}
                                             : ColorRgb{0.92f, 0.95f, 0.98f};

    // 主底盘
    AppendBox3D(out_tris, tf, 0.0f, 0.0f, body_z, L * 0.86f, W, H, color);
    // 车头保险杠
    AppendBox3D(out_tris, tf, L * 0.45f, 0.0f, body_z - H * 0.12f, L * 0.10f, W * 0.76f, H * 0.55f, bright_part);

    // 四个圆柱车轮
    const float wx_offsets[2] = {-L * 0.26f, L * 0.26f};
    const float wy_signs[2] = {-1.0f, 1.0f};
    for (float wx : wx_offsets) {
        for (float s : wy_signs) {
            const float y0 = s * (W * 0.5f);
            const float y1 = s * (W * 0.5f + wheel_w);
            AppendCylinder3D(
                out_tris,
                tf,
                {wx, std::min(y0, y1), wheel_r},
                {wx, std::max(y0, y1), wheel_r},
                wheel_r,
                dark_part,
                14
            );
        }
    }

    // 顶部传感器塔（圆柱）+ 前向指向圆锥小标
    const float top_z = body_z + H * 0.5f;
    const float sensor_h = H * 0.45f;
    AppendCylinder3D(
        out_tris,
        tf,
        {L * 0.12f, 0.0f, top_z},
        {L * 0.12f, 0.0f, top_z + sensor_h},
        W * 0.18f,
        dark_part,
        16
    );
    AppendCone3D(
        out_tris,
        tf,
        {L * 0.22f, 0.0f, top_z + sensor_h * 0.5f},
        {L * 0.46f, 0.0f, top_z + sensor_h * 0.5f},
        H * 0.22f,
        bright_part,
        12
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

// 统一遍历所有启用的渲染器（Grid / Axes / PointCloud / Pose2D / Pose3D）组装本帧 OpenGL 绘制批次
void BuildUnifiedSceneGeometry(const ViewportSceneData& scene,
                               bool light_theme,
                               std::vector<PointCloudDrawBatch>& out_clouds,
                               std::vector<ColoredVertex>& out_lines,
                               std::vector<ShadedVertex>& out_tris) {
    out_clouds.clear();
    out_lines.clear();
    out_tris.clear();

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

        // 3. 点云渲染器（支持纯色模式与基于 intensity 的色彩映射模式）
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

            const bool use_colormap = (cloud_cfg->color_mode == "colormap");
            const ColorRgb solid_color = ResolvePresetColor(cloud_cfg->color_name, light_theme);
            const float range_min = cloud_cfg->min_value;
            const float range_span = cloud_cfg->max_value - cloud_cfg->min_value;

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

                ColorRgb pt_color = solid_color;
                if (use_colormap) {
                    const float norm = (std::abs(range_span) > 1e-6f)
                                           ? ((pt.intensity - range_min) / range_span)
                                           : 0.0f;
                    pt_color = SampleColormap(cloud_cfg->colormap, norm);
                }

                batch.vertices.push_back({wx, wy, wz, pt_color.r, pt_color.g, pt_color.b});
            }

            out_clouds.push_back(std::move(batch));
            continue;
        }

        // 4. 2D 平面位姿渲染器（支持 arrow / ray / robot 三种 2D 样式）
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
            const RigidTransform3D tf = (scene.coord_frame == CoordFrame::Map)
                                            ? RigidTransform3D::FromPose2D(
                                                  pose_2d->x, pose_2d->y, pose_2d->yaw_rad)
                                            : RigidTransform3D::Identity();

            if (pose2d_cfg->pose_style == "ray") {
                AppendPose2DRay(
                    out_tris, tf, pose2d_cfg->length, pose2d_cfg->line_radius,
                    pose2d_cfg->origin_radius, color
                );
            } else if (pose2d_cfg->pose_style == "robot") {
                AppendPose2DRobot(out_tris, tf, pose2d_cfg->length, color, light_theme);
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
                AppendPose3DRobot(out_tris, tf, pose3d_cfg->length, color, light_theme);
            } else {
                AppendArrow3D(
                    out_tris, tf, {1.0f, 0.0f, 0.0f}, pose3d_cfg->length,
                    pose3d_cfg->line_radius, pose3d_cfg->head_ratio, pose3d_cfg->head_radius, color
                );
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
        mesh_vbo_.destroy();
        mesh_vao_.destroy();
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
            line_vertices_,
            mesh_vertices_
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

        // 3. 绘制所有 3D/2D 实体三角网格（坐标轴圆柱/圆锥、位姿箭头/射线/机器人模型）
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
            3,
            GL_FLOAT,
            GL_FALSE,
            sizeof(ShadedVertex),
            reinterpret_cast<void*>(6 * sizeof(float))
        );

        mesh_vbo_.release();
        mesh_vao_.release();

        initialized_ = true;
    }

    bool initialized_ = false;
    CameraState camera_;
    ViewportConfig config_;

    std::vector<PointCloudDrawBatch> cloud_batches_;
    std::vector<ColoredVertex> line_vertices_;
    std::vector<ShadedVertex> mesh_vertices_;

    QOpenGLShaderProgram shader_;
    QOpenGLVertexArrayObject dynamic_vao_;
    QOpenGLBuffer dynamic_vbo_{QOpenGLBuffer::VertexBuffer};

    QOpenGLShaderProgram mesh_shader_;
    QOpenGLVertexArrayObject mesh_vao_;
    QOpenGLBuffer mesh_vbo_{QOpenGLBuffer::VertexBuffer};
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
