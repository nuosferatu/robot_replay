#include "core/selection/scene_picker.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace robot_replay {

namespace {

constexpr float CORE_DEG_TO_RAD = 0.017453292519943295f;
constexpr float CORE_RAD_TO_DEG = 57.29577951308232f;
constexpr float CORE_CAMERA_NEAR_PLANE = 0.1f;
constexpr float CORE_CAMERA_FAR_PLANE = 1000.0f;
constexpr float CORE_ORTHO_EYE_OFFSET = 500.0f;
constexpr float CORE_ORTHO_FAR_PLANE = 1500.0f;
constexpr float PI_F = 3.14159265358979323846f;
constexpr float TWO_PI_F = 6.2831853071795864769f;

PickVec3f operator+(const PickVec3f& a, const PickVec3f& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
PickVec3f operator-(const PickVec3f& a, const PickVec3f& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
PickVec3f operator*(const PickVec3f& a, float s) {
    return {a.x * s, a.y * s, a.z * s};
}

float Dot(const PickVec3f& a, const PickVec3f& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

PickVec3f Cross(const PickVec3f& a, const PickVec3f& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

PickVec3f Normalize(const PickVec3f& v) {
    const float len = std::sqrt(Dot(v, v));
    if (len < 1e-6f) {
        return {0.0f, 0.0f, 1.0f};
    }
    return v * (1.0f / len);
}

struct ClipVec4f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

ClipVec4f MulMat4Vec3(const CoreMat4f& m, const PickVec3f& p) {
    return {
        m.At(0, 0) * p.x + m.At(0, 1) * p.y + m.At(0, 2) * p.z + m.At(0, 3),
        m.At(1, 0) * p.x + m.At(1, 1) * p.y + m.At(1, 2) * p.z + m.At(1, 3),
        m.At(2, 0) * p.x + m.At(2, 1) * p.y + m.At(2, 2) * p.z + m.At(2, 3),
        m.At(3, 0) * p.x + m.At(3, 1) * p.y + m.At(3, 2) * p.z + m.At(3, 3)
    };
}

CoreMat4f MulMat4(const CoreMat4f& a, const CoreMat4f& b) {
    CoreMat4f out;
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.At(row, k) * b.At(k, col);
            }
            out.At(row, col) = sum;
        }
    }
    return out;
}

CoreMat4f MakePerspective(float fov_deg, float aspect, float near_plane, float far_plane) {
    CoreMat4f p;
    p.m.fill(0.0f);
    const float f = 1.0f / std::tan(0.5f * fov_deg * CORE_DEG_TO_RAD);
    p.At(0, 0) = f / aspect;
    p.At(1, 1) = f;
    p.At(2, 2) = (far_plane + near_plane) / (near_plane - far_plane);
    p.At(2, 3) = (2.0f * far_plane * near_plane) / (near_plane - far_plane);
    p.At(3, 2) = -1.0f;
    return p;
}

CoreMat4f MakeOrtho(float left,
                    float right,
                    float bottom,
                    float top,
                    float near_plane,
                    float far_plane) {
    CoreMat4f p;
    p.m.fill(0.0f);
    p.At(0, 0) = 2.0f / (right - left);
    p.At(1, 1) = 2.0f / (top - bottom);
    p.At(2, 2) = -2.0f / (far_plane - near_plane);
    p.At(0, 3) = -(right + left) / (right - left);
    p.At(1, 3) = -(top + bottom) / (top - bottom);
    p.At(2, 3) = -(far_plane + near_plane) / (far_plane - near_plane);
    p.At(3, 3) = 1.0f;
    return p;
}

CoreMat4f MakeLookAt(const PickVec3f& eye, const PickVec3f& center, const PickVec3f& up) {
    const PickVec3f f = Normalize(center - eye);
    const PickVec3f s = Normalize(Cross(f, up));
    const PickVec3f u = Cross(s, f);

    CoreMat4f v;
    v.At(0, 0) = s.x;
    v.At(0, 1) = s.y;
    v.At(0, 2) = s.z;
    v.At(0, 3) = -Dot(s, eye);

    v.At(1, 0) = u.x;
    v.At(1, 1) = u.y;
    v.At(1, 2) = u.z;
    v.At(1, 3) = -Dot(u, eye);

    v.At(2, 0) = -f.x;
    v.At(2, 1) = -f.y;
    v.At(2, 2) = -f.z;
    v.At(2, 3) = Dot(f, eye);

    v.At(3, 0) = 0.0f;
    v.At(3, 1) = 0.0f;
    v.At(3, 2) = 0.0f;
    v.At(3, 3) = 1.0f;
    return v;
}

// -------------------- 刚体变换与共享基础几何体网格生成 --------------------

struct PickTransform3D {
    float tx = 0.0f;
    float ty = 0.0f;
    float tz = 0.0f;
    double qx = 0.0;
    double qy = 0.0;
    double qz = 0.0;
    double qw = 1.0;

    static PickTransform3D Identity() { return {}; }

    static PickTransform3D FromPose2D(double x, double y, double yaw_rad, double z = 0.0) {
        PickTransform3D tf;
        tf.tx = static_cast<float>(x);
        tf.ty = static_cast<float>(y);
        tf.tz = static_cast<float>(z);
        tf.qz = std::sin(yaw_rad * 0.5);
        tf.qw = std::cos(yaw_rad * 0.5);
        return tf;
    }

    static PickTransform3D FromPose3D(const Pose3DPayload& pose) {
        PickTransform3D tf;
        tf.tx = static_cast<float>(pose.x);
        tf.ty = static_cast<float>(pose.y);
        tf.tz = static_cast<float>(pose.z);
        tf.qx = pose.qx;
        tf.qy = pose.qy;
        tf.qz = pose.qz;
        tf.qw = pose.qw;
        return tf;
    }

    PickVec3f ApplyPoint(const PickVec3f& p) const {
        const double vx = p.x;
        const double vy = p.y;
        const double vz = p.z;
        const double cx = 2.0 * (qy * vz - qz * vy);
        const double cy = 2.0 * (qz * vx - qx * vz);
        const double cz = 2.0 * (qx * vy - qy * vx);
        return {
            static_cast<float>(vx + qw * cx + (qy * cz - qz * cy)) + tx,
            static_cast<float>(vy + qw * cy + (qz * cx - qx * cz)) + ty,
            static_cast<float>(vz + qw * cz + (qx * cy - qy * cx)) + tz
        };
    }
};

void MakeOrthonormalBasis(const PickVec3f& axis_unit, PickVec3f& out_u, PickVec3f& out_v) {
    const PickVec3f ref = (std::abs(axis_unit.z) < 0.9f) ? PickVec3f{0.0f, 0.0f, 1.0f}
                                                         : PickVec3f{1.0f, 0.0f, 0.0f};
    out_u = Normalize(Cross(ref, axis_unit));
    out_v = Cross(axis_unit, out_u);
}

void PushTriangle(HighlightGeometry& geom,
                  const PickTransform3D& tf,
                  const PickVec3f& a,
                  const PickVec3f& b,
                  const PickVec3f& c) {
    const PickVec3f wa = tf.ApplyPoint(a);
    const PickVec3f wb = tf.ApplyPoint(b);
    const PickVec3f wc = tf.ApplyPoint(c);
    geom.triangles.push_back({wa, wb, wc});
    geom.bounds.Expand(wa);
    geom.bounds.Expand(wb);
    geom.bounds.Expand(wc);
}

void AppendCylinderGeom(HighlightGeometry& geom,
                        const PickTransform3D& tf,
                        const PickVec3f& p0,
                        const PickVec3f& p1,
                        float radius,
                        int segments = 16,
                        bool cap_start = true,
                        bool cap_end = true) {
    const PickVec3f delta = p1 - p0;
    const float len = std::sqrt(Dot(delta, delta));
    if (len < 1e-5f || radius < 1e-5f) {
        return;
    }
    const PickVec3f axis = delta * (1.0f / len);
    PickVec3f u;
    PickVec3f v;
    MakeOrthonormalBasis(axis, u, v);

    for (int i = 0; i < segments; ++i) {
        const float a0 = TWO_PI_F * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = TWO_PI_F * static_cast<float>(i + 1) / static_cast<float>(segments);
        const PickVec3f n0 = u * std::cos(a0) + v * std::sin(a0);
        const PickVec3f n1 = u * std::cos(a1) + v * std::sin(a1);
        const PickVec3f b0 = p0 + n0 * radius;
        const PickVec3f b1 = p0 + n1 * radius;
        const PickVec3f t0 = p1 + n0 * radius;
        const PickVec3f t1 = p1 + n1 * radius;

        PushTriangle(geom, tf, b0, b1, t1);
        PushTriangle(geom, tf, b0, t1, t0);
        if (cap_start) {
            PushTriangle(geom, tf, p0, b1, b0);
        }
        if (cap_end) {
            PushTriangle(geom, tf, p1, t0, t1);
        }
    }
}

void AppendConeGeom(HighlightGeometry& geom,
                    const PickTransform3D& tf,
                    const PickVec3f& base_center,
                    const PickVec3f& tip,
                    float base_radius,
                    int segments = 16,
                    bool cap_base = true) {
    const PickVec3f delta = tip - base_center;
    const float len = std::sqrt(Dot(delta, delta));
    if (len < 1e-5f || base_radius < 1e-5f) {
        return;
    }
    const PickVec3f axis = delta * (1.0f / len);
    PickVec3f u;
    PickVec3f v;
    MakeOrthonormalBasis(axis, u, v);

    for (int i = 0; i < segments; ++i) {
        const float a0 = TWO_PI_F * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = TWO_PI_F * static_cast<float>(i + 1) / static_cast<float>(segments);
        const PickVec3f r0 = u * std::cos(a0) + v * std::sin(a0);
        const PickVec3f r1 = u * std::cos(a1) + v * std::sin(a1);
        const PickVec3f b0 = base_center + r0 * base_radius;
        const PickVec3f b1 = base_center + r1 * base_radius;

        PushTriangle(geom, tf, b0, b1, tip);
        if (cap_base) {
            PushTriangle(geom, tf, base_center, b1, b0);
        }
    }
}

void AppendSphereGeom(HighlightGeometry& geom,
                      const PickTransform3D& tf,
                      const PickVec3f& center,
                      float radius,
                      int stacks = 10,
                      int slices = 16) {
    if (radius < 1e-5f) {
        return;
    }
    for (int st = 0; st < stacks; ++st) {
        const float phi0 = -0.5f * PI_F + PI_F * static_cast<float>(st) / static_cast<float>(stacks);
        const float phi1 = -0.5f * PI_F + PI_F * static_cast<float>(st + 1) / static_cast<float>(stacks);
        const float cp0 = std::cos(phi0);
        const float sp0 = std::sin(phi0);
        const float cp1 = std::cos(phi1);
        const float sp1 = std::sin(phi1);

        for (int sl = 0; sl < slices; ++sl) {
            const float th0 = TWO_PI_F * static_cast<float>(sl) / static_cast<float>(slices);
            const float th1 = TWO_PI_F * static_cast<float>(sl + 1) / static_cast<float>(slices);

            const PickVec3f n00 = {cp0 * std::cos(th0), cp0 * std::sin(th0), sp0};
            const PickVec3f n10 = {cp0 * std::cos(th1), cp0 * std::sin(th1), sp0};
            const PickVec3f n01 = {cp1 * std::cos(th0), cp1 * std::sin(th0), sp1};
            const PickVec3f n11 = {cp1 * std::cos(th1), cp1 * std::sin(th1), sp1};

            const PickVec3f p00 = center + n00 * radius;
            const PickVec3f p10 = center + n10 * radius;
            const PickVec3f p01 = center + n01 * radius;
            const PickVec3f p11 = center + n11 * radius;

            if (st > 0) {
                PushTriangle(geom, tf, p00, p10, p11);
            }
            if (st + 1 < stacks) {
                PushTriangle(geom, tf, p00, p11, p01);
            }
        }
    }
}

void AppendArrow3DGeom(HighlightGeometry& geom,
                       const PickTransform3D& tf,
                       const PickVec3f& origin,
                       const PickVec3f& dir_unit,
                       float length,
                       float line_radius,
                       float head_ratio,
                       float head_radius) {
    const float clamped_len = std::max(0.05f, length);
    const float ratio = std::clamp(head_ratio, 0.0f, 1.0f);
    const float head_len = clamped_len * ratio;
    const float shaft_len = clamped_len - head_len;

    const PickVec3f joint = origin + dir_unit * shaft_len;
    const PickVec3f tip = origin + dir_unit * clamped_len;

    if (shaft_len > 1e-4f) {
        AppendCylinderGeom(geom, tf, origin, joint, line_radius, 16, true, head_len <= 1e-4f);
    }
    if (head_len > 1e-4f) {
        AppendConeGeom(geom, tf, joint, tip, head_radius, 16, true);
    }
}

void AppendQuad2DGeom(HighlightGeometry& geom,
                      const PickTransform3D& tf,
                      float x0,
                      float y0,
                      float x1,
                      float y1,
                      float z) {
    const PickVec3f a{x0, y0, z};
    const PickVec3f b{x1, y0, z};
    const PickVec3f c{x1, y1, z};
    const PickVec3f d{x0, y1, z};
    PushTriangle(geom, tf, a, b, c);
    PushTriangle(geom, tf, a, c, d);
}

void AppendDisc2DGeom(HighlightGeometry& geom,
                      const PickTransform3D& tf,
                      float cx,
                      float cy,
                      float z,
                      float radius,
                      int segments = 24) {
    if (radius < 1e-5f) {
        return;
    }
    const PickVec3f center{cx, cy, z};
    for (int i = 0; i < segments; ++i) {
        const float a0 = TWO_PI_F * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = TWO_PI_F * static_cast<float>(i + 1) / static_cast<float>(segments);
        const PickVec3f p0{cx + radius * std::cos(a0), cy + radius * std::sin(a0), z};
        const PickVec3f p1{cx + radius * std::cos(a1), cy + radius * std::sin(a1), z};
        PushTriangle(geom, tf, center, p0, p1);
    }
}

void AppendPose2DArrowGeom(HighlightGeometry& geom,
                           const PickTransform3D& tf,
                           float length,
                           float line_radius,
                           float head_ratio,
                           float head_radius,
                           float z = 0.015f) {
    const float clamped_len = std::max(0.05f, length);
    const float ratio = std::clamp(head_ratio, 0.0f, 1.0f);
    const float head_len = clamped_len * ratio;
    const float shaft_len = clamped_len - head_len;

    if (shaft_len > 1e-4f) {
        AppendQuad2DGeom(geom, tf, 0.0f, -line_radius, shaft_len, line_radius, z);
    }
    if (head_len > 1e-4f) {
        PushTriangle(
            geom,
            tf,
            {shaft_len, -head_radius, z},
            {clamped_len, 0.0f, z},
            {shaft_len, head_radius, z}
        );
    }
}

void AppendPose2DRayGeom(HighlightGeometry& geom,
                         const PickTransform3D& tf,
                         float length,
                         float line_radius,
                         float circle_radius) {
    constexpr float Z = 0.015f;
    AppendDisc2DGeom(geom, tf, 0.0f, 0.0f, Z + 0.002f, circle_radius, 24);
    AppendQuad2DGeom(geom, tf, 0.0f, -line_radius, std::max(0.05f, length), line_radius, Z);
}

void AppendGeometryInto(HighlightGeometry& dst, const HighlightGeometry& src) {
    dst.bounds.Expand(src.bounds);
    dst.points.insert(dst.points.end(), src.points.begin(), src.points.end());
    dst.lines.insert(dst.lines.end(), src.lines.begin(), src.lines.end());
    dst.triangles.insert(dst.triangles.end(), src.triangles.begin(), src.triangles.end());
}

// -------------------- 文本格式化辅助 --------------------

std::string FormatFixed(double val, int precision = 3) {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(precision) << val;
    return ss.str();
}

std::string FormatVec2(double x, double y, int precision = 3) {
    return "(" + FormatFixed(x, precision) + ", " + FormatFixed(y, precision) + ")";
}

std::string FormatVec3(double x, double y, double z, int precision = 3) {
    return "(" + FormatFixed(x, precision) + ", " + FormatFixed(y, precision) + ", " +
           FormatFixed(z, precision) + ")";
}

std::string FormatQuat(double qx, double qy, double qz, double qw) {
    return "(" + FormatFixed(qx, 4) + ", " + FormatFixed(qy, 4) + ", " +
           FormatFixed(qz, 4) + ", " + FormatFixed(qw, 4) + ")";
}

void QuaternionToEulerDeg(double qx,
                          double qy,
                          double qz,
                          double qw,
                          double& out_roll_deg,
                          double& out_pitch_deg,
                          double& out_yaw_deg) {
    const double sinr_cosp = 2.0 * (qw * qx + qy * qz);
    const double cosr_cosp = 1.0 - 2.0 * (qx * qx + qy * qy);
    const double roll = std::atan2(sinr_cosp, cosr_cosp);

    const double sinp = std::clamp(2.0 * (qw * qy - qz * qx), -1.0, 1.0);
    const double pitch = std::asin(sinp);

    const double siny_cosp = 2.0 * (qw * qz + qx * qy);
    const double cosy_cosp = 1.0 - 2.0 * (qy * qy + qz * qz);
    const double yaw = std::atan2(siny_cosp, cosy_cosp);

    out_roll_deg = roll * static_cast<double>(CORE_RAD_TO_DEG);
    out_pitch_deg = pitch * static_cast<double>(CORE_RAD_TO_DEG);
    out_yaw_deg = yaw * static_cast<double>(CORE_RAD_TO_DEG);
}

// -------------------- 方案 A 子视锥裁剪与齐次空间几何求交 --------------------

struct SubFrustumNdc {
    float x_min = -1.0f;
    float x_max = 1.0f;
    float y_min = -1.0f;
    float y_max = 1.0f;
    bool is_perspective = true;
};

constexpr float CLIP_EPS = 1e-6f;

float PlaneDistance(const ClipVec4f& c, const SubFrustumNdc& box, int plane_idx) {
    switch (plane_idx) {
        case 0:  // Left:   x - x_min * w >= 0
            return c.x - box.x_min * c.w;
        case 1:  // Right:  x_max * w - x >= 0
            return box.x_max * c.w - c.x;
        case 2:  // Bottom: y - y_min * w >= 0
            return c.y - box.y_min * c.w;
        case 3:  // Top:    y_max * w - y >= 0
            return box.y_max * c.w - c.y;
        case 4:  // Near:   z + w >= 0
            return c.z + c.w;
        case 5:  // Far:    w - z >= 0
            return c.w - c.z;
        default:
            return 0.0f;
    }
}

bool ClipPointInsideBox(const ClipVec4f& c, const SubFrustumNdc& box) {
    if (c.w <= CLIP_EPS) {
        return false;
    }
    for (int p = 0; p < 6; ++p) {
        if (PlaneDistance(c, box, p) < -CLIP_EPS) {
            return false;
        }
    }
    return true;
}

bool WorldPointInsideBox(const CoreMat4f& vp, const PickVec3f& pt, const SubFrustumNdc& box) {
    return ClipPointInsideBox(MulMat4Vec3(vp, pt), box);
}

// 齐次空间 6 平面多边形裁剪（Sutherland-Hodgman），用于精确判定三角形与子视锥是否相交
std::vector<ClipVec4f> ClipTriangleToSubFrustum(const CoreMat4f& vp,
                                                const PickableTrianglePrimitive& tri,
                                                const SubFrustumNdc& box) {
    std::vector<ClipVec4f> poly;
    poly.reserve(10);
    poly.push_back(MulMat4Vec3(vp, tri.a));
    poly.push_back(MulMat4Vec3(vp, tri.b));
    poly.push_back(MulMat4Vec3(vp, tri.c));

    std::vector<ClipVec4f> next;
    next.reserve(10);

    for (int plane = 0; plane < 6; ++plane) {
        if (poly.empty()) {
            return {};
        }
        next.clear();
        const size_t n = poly.size();
        for (size_t i = 0; i < n; ++i) {
            const ClipVec4f& curr = poly[i];
            const ClipVec4f& prev = poly[(i + n - 1) % n];
            const float d_curr = PlaneDistance(curr, box, plane);
            const float d_prev = PlaneDistance(prev, box, plane);
            const bool curr_in = d_curr >= -CLIP_EPS;
            const bool prev_in = d_prev >= -CLIP_EPS;

            if (curr_in != prev_in) {
                const float denom = d_prev - d_curr;
                const float t = (std::abs(denom) > 1e-12f) ? std::clamp(d_prev / denom, 0.0f, 1.0f)
                                                           : 0.0f;
                next.push_back({
                    prev.x + (curr.x - prev.x) * t,
                    prev.y + (curr.y - prev.y) * t,
                    prev.z + (curr.z - prev.z) * t,
                    prev.w + (curr.w - prev.w) * t
                });
            }
            if (curr_in) {
                next.push_back(curr);
            }
        }
        poly.swap(next);
    }

    if (poly.size() < 3) {
        return {};
    }
    return poly;
}

bool ClipLineSegmentToSubFrustum(const CoreMat4f& vp,
                                 const PickableLinePrimitive& seg,
                                 const SubFrustumNdc& box,
                                 ClipVec4f& out_c0,
                                 ClipVec4f& out_c1) {
    const ClipVec4f a = MulMat4Vec3(vp, seg.a);
    const ClipVec4f b = MulMat4Vec3(vp, seg.b);
    float t0 = 0.0f;
    float t1 = 1.0f;

    for (int plane = 0; plane < 6; ++plane) {
        const float da = PlaneDistance(a, box, plane);
        const float db = PlaneDistance(b, box, plane);
        if (da < -CLIP_EPS && db < -CLIP_EPS) {
            return false;
        }
        if (da >= -CLIP_EPS && db >= -CLIP_EPS) {
            continue;
        }
        const float denom = da - db;
        if (std::abs(denom) <= 1e-12f) {
            return false;
        }
        const float t = da / denom;
        if (da < 0.0f) {
            t0 = std::max(t0, t);
        } else {
            t1 = std::min(t1, t);
        }
        if (t0 > t1 + CLIP_EPS) {
            return false;
        }
    }

    out_c0 = {
        a.x + (b.x - a.x) * t0,
        a.y + (b.y - a.y) * t0,
        a.z + (b.z - a.z) * t0,
        a.w + (b.w - a.w) * t0
    };
    out_c1 = {
        a.x + (b.x - a.x) * t1,
        a.y + (b.y - a.y) * t1,
        a.z + (b.z - a.z) * t1,
        a.w + (b.w - a.w) * t1
    };
    return out_c0.w > CLIP_EPS || out_c1.w > CLIP_EPS;
}

// AABB 快速粗剔除：若 8 个角点全在某一条裁剪平面外侧，则整块几何绝不相交
bool AabbMaybeIntersectsSubFrustum(const CoreMat4f& vp,
                                   const PickAabb3f& bounds,
                                   const SubFrustumNdc& box) {
    if (!bounds.valid) {
        return false;
    }
    const PickVec3f corners[8] = {
        {bounds.min_pt.x, bounds.min_pt.y, bounds.min_pt.z},
        {bounds.max_pt.x, bounds.min_pt.y, bounds.min_pt.z},
        {bounds.min_pt.x, bounds.max_pt.y, bounds.min_pt.z},
        {bounds.max_pt.x, bounds.max_pt.y, bounds.min_pt.z},
        {bounds.min_pt.x, bounds.min_pt.y, bounds.max_pt.z},
        {bounds.max_pt.x, bounds.min_pt.y, bounds.max_pt.z},
        {bounds.min_pt.x, bounds.max_pt.y, bounds.max_pt.z},
        {bounds.max_pt.x, bounds.max_pt.y, bounds.max_pt.z}
    };
    ClipVec4f clip_corners[8];
    for (int i = 0; i < 8; ++i) {
        clip_corners[i] = MulMat4Vec3(vp, corners[i]);
    }
    for (int plane = 0; plane < 6; ++plane) {
        bool any_inside = false;
        for (int i = 0; i < 8; ++i) {
            if (PlaneDistance(clip_corners[i], box, plane) >= -CLIP_EPS) {
                any_inside = true;
                break;
            }
        }
        if (!any_inside) {
            return false;
        }
    }
    return true;
}

// -------------------- 方案 A 软光栅线性深度缓冲（用于 VisibleOnly 仅选可见面） --------------------

class SoftwareDepthBuffer {
public:
    SoftwareDepthBuffer(const SubFrustumNdc& box, int width, int height)
        : box_(box),
          width_(std::max(16, std::min(256, width))),
          height_(std::max(16, std::min(256, height))),
          mesh_depth_(static_cast<size_t>(width_ * height_), std::numeric_limits<float>::infinity()),
          combined_depth_(static_cast<size_t>(width_ * height_), std::numeric_limits<float>::infinity()) {}

    void RasterizeOccluderTriangle(const CoreMat4f& vp, const PickableTrianglePrimitive& tri) {
        const auto poly = ClipTriangleToSubFrustum(vp, tri, box_);
        if (poly.size() < 3) {
            return;
        }
        for (size_t i = 1; i + 1 < poly.size(); ++i) {
            RasterizeClipTriangle(poly[0], poly[i], poly[i + 1], true, nullptr);
        }
    }

    void RasterizeOccluderPoint(const CoreMat4f& vp, const PickablePointPrimitive& pt) {
        const ClipVec4f c = MulMat4Vec3(vp, pt.pos);
        if (!ClipPointInsideBox(c, box_)) {
            return;
        }
        float u = 0.0f;
        float v = 0.0f;
        float depth_m = 0.0f;
        if (!ProjectClipToBuffer(c, u, v, depth_m)) {
            return;
        }
        const int px = ClampX(static_cast<int>(std::lround(u)));
        const int py = ClampY(static_cast<int>(std::lround(v)));
        const size_t idx = static_cast<size_t>(py * width_ + px);
        if (depth_m < combined_depth_[idx]) {
            combined_depth_[idx] = depth_m;
        }
    }

    bool IsTriangleVisible(const CoreMat4f& vp, const PickableTrianglePrimitive& tri) const {
        const auto poly = ClipTriangleToSubFrustum(vp, tri, box_);
        if (poly.size() < 3) {
            return false;
        }
        bool visible = false;
        for (size_t i = 1; i + 1 < poly.size(); ++i) {
            RasterizeClipTriangle(poly[0], poly[i], poly[i + 1], false, &visible);
            if (visible) {
                return true;
            }
        }
        return false;
    }

    bool IsLineVisible(const CoreMat4f& vp, const PickableLinePrimitive& seg) const {
        ClipVec4f c0;
        ClipVec4f c1;
        if (!ClipLineSegmentToSubFrustum(vp, seg, box_, c0, c1)) {
            return false;
        }
        float u0 = 0.0f;
        float v0 = 0.0f;
        float d0 = 0.0f;
        float u1 = 0.0f;
        float v1 = 0.0f;
        float d1 = 0.0f;
        if (!ProjectClipToBuffer(c0, u0, v0, d0) || !ProjectClipToBuffer(c1, u1, v1, d1)) {
            return false;
        }
        const int steps = std::max(
            2, static_cast<int>(std::ceil(std::max(std::abs(u1 - u0), std::abs(v1 - v0)))));
        for (int s = 0; s <= steps; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(steps);
            const int px = ClampX(static_cast<int>(std::lround(u0 + (u1 - u0) * t)));
            const int py = ClampY(static_cast<int>(std::lround(v0 + (v1 - v0) * t)));
            const float depth_m = InterpolateDepth(d0, d1, t);
            const size_t idx = static_cast<size_t>(py * width_ + px);
            if (depth_m <= mesh_depth_[idx] + DepthTolerance(depth_m)) {
                return true;
            }
        }
        return false;
    }

    bool IsPointVisible(const CoreMat4f& vp, const PickablePointPrimitive& pt) const {
        const ClipVec4f c = MulMat4Vec3(vp, pt.pos);
        if (!ClipPointInsideBox(c, box_)) {
            return false;
        }
        float u = 0.0f;
        float v = 0.0f;
        float depth_m = 0.0f;
        if (!ProjectClipToBuffer(c, u, v, depth_m)) {
            return false;
        }
        const int px = ClampX(static_cast<int>(std::lround(u)));
        const int py = ClampY(static_cast<int>(std::lround(v)));
        const size_t idx = static_cast<size_t>(py * width_ + px);
        return depth_m <= combined_depth_[idx] + DepthTolerance(depth_m);
    }

private:
    int ClampX(int x) const { return std::clamp(x, 0, width_ - 1); }
    int ClampY(int y) const { return std::clamp(y, 0, height_ - 1); }

    static float DepthTolerance(float depth_m) {
        return std::max(0.025f, depth_m * 0.0025f);
    }

    float InterpolateDepth(float d0, float d1, float t) const {
        if (box_.is_perspective) {
            const float inv = (1.0f - t) / std::max(1e-4f, d0) + t / std::max(1e-4f, d1);
            return (inv > 1e-7f) ? (1.0f / inv) : std::min(d0, d1);
        }
        return d0 + (d1 - d0) * t;
    }

    bool ProjectClipToBuffer(const ClipVec4f& c,
                             float& out_u,
                             float& out_v,
                             float& out_depth_m) const {
        if (c.w <= CLIP_EPS) {
            return false;
        }
        const float inv_w = 1.0f / c.w;
        const float ndc_x = c.x * inv_w;
        const float ndc_y = c.y * inv_w;
        const float ndc_z = c.z * inv_w;

        const float span_x = std::max(1e-6f, box_.x_max - box_.x_min);
        const float span_y = std::max(1e-6f, box_.y_max - box_.y_min);
        out_u = ((ndc_x - box_.x_min) / span_x) * static_cast<float>(width_ - 1);
        out_v = ((ndc_y - box_.y_min) / span_y) * static_cast<float>(height_ - 1);

        if (box_.is_perspective) {
            // 透视投影下 clip.w 即相机观察空间的线性深度（单位：米），避免近远平面非线性精度损失
            out_depth_m = c.w;
        } else {
            out_depth_m = CORE_CAMERA_NEAR_PLANE +
                          0.5f * (ndc_z + 1.0f) * (CORE_ORTHO_FAR_PLANE - CORE_CAMERA_NEAR_PLANE);
        }
        return std::isfinite(out_u) && std::isfinite(out_v) && std::isfinite(out_depth_m);
    }

    static float EdgeFunction(float ax, float ay, float bx, float by, float px, float py) {
        return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
    }

    void TouchSample(int px, int py, float depth_m, bool write_mode, bool* out_visible) const {
        const size_t idx = static_cast<size_t>(ClampY(py) * width_ + ClampX(px));
        if (write_mode) {
            auto* mutable_self = const_cast<SoftwareDepthBuffer*>(this);
            if (depth_m < mutable_self->mesh_depth_[idx]) {
                mutable_self->mesh_depth_[idx] = depth_m;
            }
            if (depth_m < mutable_self->combined_depth_[idx]) {
                mutable_self->combined_depth_[idx] = depth_m;
            }
        } else if (out_visible != nullptr) {
            if (depth_m <= mesh_depth_[idx] + DepthTolerance(depth_m)) {
                *out_visible = true;
            }
        }
    }

    void RasterizeClipTriangle(const ClipVec4f& c0,
                               const ClipVec4f& c1,
                               const ClipVec4f& c2,
                               bool write_mode,
                               bool* out_visible) const {
        float u0 = 0.0f, v0 = 0.0f, d0 = 0.0f;
        float u1 = 0.0f, v1 = 0.0f, d1 = 0.0f;
        float u2 = 0.0f, v2 = 0.0f, d2 = 0.0f;
        if (!ProjectClipToBuffer(c0, u0, v0, d0) ||
            !ProjectClipToBuffer(c1, u1, v1, d1) ||
            !ProjectClipToBuffer(c2, u2, v2, d2)) {
            return;
        }

        // 先采样三个顶点与重心，保证远距离细长箭头/射线不会因亚像素宽度漏检
        const float cx = (u0 + u1 + u2) / 3.0f;
        const float cy = (v0 + v1 + v2) / 3.0f;
        float cd = (d0 + d1 + d2) / 3.0f;
        if (box_.is_perspective) {
            const float inv_avg =
                (1.0f / std::max(1e-4f, d0) + 1.0f / std::max(1e-4f, d1) + 1.0f / std::max(1e-4f, d2)) / 3.0f;
            if (inv_avg > 1e-7f) {
                cd = 1.0f / inv_avg;
            }
        }
        TouchSample(static_cast<int>(std::lround(u0)), static_cast<int>(std::lround(v0)), d0, write_mode, out_visible);
        TouchSample(static_cast<int>(std::lround(u1)), static_cast<int>(std::lround(v1)), d1, write_mode, out_visible);
        TouchSample(static_cast<int>(std::lround(u2)), static_cast<int>(std::lround(v2)), d2, write_mode, out_visible);
        TouchSample(static_cast<int>(std::lround(cx)), static_cast<int>(std::lround(cy)), cd, write_mode, out_visible);
        if (!write_mode && out_visible != nullptr && *out_visible) {
            return;
        }

        const float area = EdgeFunction(u0, v0, u1, v1, u2, v2);
        if (std::abs(area) < 1e-4f) {
            return;
        }
        const float inv_area = 1.0f / area;

        const int min_x = ClampX(static_cast<int>(std::floor(std::min({u0, u1, u2}))));
        const int max_x = ClampX(static_cast<int>(std::ceil(std::max({u0, u1, u2}))));
        const int min_y = ClampY(static_cast<int>(std::floor(std::min({v0, v1, v2}))));
        const int max_y = ClampY(static_cast<int>(std::ceil(std::max({v0, v1, v2}))));

        const float inv_d0 = 1.0f / std::max(1e-4f, d0);
        const float inv_d1 = 1.0f / std::max(1e-4f, d1);
        const float inv_d2 = 1.0f / std::max(1e-4f, d2);

        for (int py = min_y; py <= max_y; ++py) {
            const float fy = static_cast<float>(py) + 0.5f;
            for (int px = min_x; px <= max_x; ++px) {
                const float fx = static_cast<float>(px) + 0.5f;
                const float w0 = EdgeFunction(u1, v1, u2, v2, fx, fy) * inv_area;
                const float w1 = EdgeFunction(u2, v2, u0, v0, fx, fy) * inv_area;
                const float w2 = EdgeFunction(u0, v0, u1, v1, fx, fy) * inv_area;
                if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) {
                    continue;
                }
                float depth_m = w0 * d0 + w1 * d1 + w2 * d2;
                if (box_.is_perspective) {
                    const float inv_d = w0 * inv_d0 + w1 * inv_d1 + w2 * inv_d2;
                    if (inv_d > 1e-7f) {
                        depth_m = 1.0f / inv_d;
                    }
                }
                TouchSample(px, py, depth_m, write_mode, out_visible);
                if (!write_mode && out_visible != nullptr && *out_visible) {
                    return;
                }
            }
        }
    }

    SubFrustumNdc box_;
    int width_ = 64;
    int height_ = 64;
    std::vector<float> mesh_depth_;
    std::vector<float> combined_depth_;
};

// -------------------- 轻量可拾取描述层构建（解耦渲染与拾取，面向未来扩展） --------------------

struct PickablePointCloudGroup {
    std::string renderer_id;
    std::string renderer_name;
    RendererKind renderer_kind = RendererKind::PointCloud;
    DataType data_type = DataType::PointCloud3D;
    std::string topic;
    std::string sync_pose_info;
    int64_t data_ts_ms = 0;
    int64_t snapshot_ts_ms = 0;
    std::string coord_frame;
    float point_size = 3.0f;
    PickAabb3f bounds;
    std::vector<PickablePointPrimitive> world_points;
    std::vector<PickVec3f> local_points;
    std::vector<int> point_tof_ids;    // 非空时记录 MultiTofPoints 每个点所属的 tof_id
    std::vector<int> point_layer_ids;  // 非空时记录 MultiLaser 每个点所属的层编号
};

struct PickableScene {
    uint64_t next_pick_id = 1;
    // 对象级条目，或非海量点的元素级条目（Arrow / Ray / RobotCircle / RobotCylinder / 未来 Line / Face / Cell）
    std::vector<SelectedItem> entities;
    // 元素级点云按组延迟物化：仅对真正命中选框的点构造 SelectedItem 卡片，确保十万点场景也保持毫秒级响应
    std::vector<PickablePointCloudGroup> element_point_groups;
    // 场景中全部实心遮挡三角形（仅在 VisibleOnly 模式下用于软光栅深度缓冲）
    std::vector<PickableTrianglePrimitive> occluder_triangles;
    // 场景中全部点云点（用于点云之间的 VisibleOnly 遮挡判定）
    std::vector<PickablePointPrimitive> occluder_points;
};

void PopulateCommonProvenanceProperties(std::vector<SelectedProperty>& props,
                                        const PickableId& id) {
    props.push_back({"Source", id.renderer_name + " (" + id.renderer_id + ")"});
    props.push_back({"Kind", PickableEntityKindDisplayName(id.entity_kind)});
    props.push_back({"Level", id.level == SelectionGranularity::Object ? "Object" : "Element"});
    props.push_back({"Topic", id.topic});
    props.push_back({"Data Timestamp", std::to_string(id.data_ts_ms) + " ms"});
    props.push_back({"Frame", id.coord_frame});
}

SelectedItem BuildPose2DSelectedItem(uint64_t pick_id,
                                     const Pose2DRendererConfig& cfg,
                                     const DataRecord& record,
                                     const Pose2DPayload& pose,
                                     int64_t snapshot_ts_ms,
                                     CoordFrame coord_frame,
                                     SelectionGranularity level,
                                     PickableEntityKind entity_kind,
                                     const std::string& part_name,
                                     HighlightGeometry geom) {
    SelectedItem item;
    item.id.pick_id = pick_id;
    item.id.renderer_id = cfg.id;
    item.id.renderer_name = cfg.name;
    item.id.renderer_kind = RendererKind::Pose2D;
    item.id.data_type = DataType::Pose2D;
    item.id.topic = cfg.topic;
    item.id.data_ts_ms = record.data_ts_ms;
    item.id.snapshot_ts_ms = snapshot_ts_ms;
    item.id.coord_frame = CoordFrameToString(coord_frame);
    item.id.level = level;
    item.id.entity_kind = entity_kind;
    item.id.part_name = part_name;
    item.id.key = cfg.id + "|" + cfg.topic + "|" + part_name;

    if (level == SelectionGranularity::Object) {
        item.display_title = cfg.name;
        item.badge_text = "Pose 2D";
    } else {
        item.display_title = cfg.name + " · " + PickableEntityKindDisplayName(entity_kind);
        item.badge_text = PickableEntityKindDisplayName(entity_kind);
    }

    const double yaw_deg = pose.yaw_rad * static_cast<double>(CORE_RAD_TO_DEG);
    PopulateCommonProvenanceProperties(item.properties, item.id);
    item.properties.push_back({"Style", cfg.pose_style});
    item.properties.push_back({"Position (X, Y)", FormatVec2(pose.x, pose.y, 3) + " m"});
    item.properties.push_back({"Yaw", FormatFixed(yaw_deg, 2) + " deg (" + FormatFixed(pose.yaw_rad, 4) + " rad)"});

    if (entity_kind == PickableEntityKind::RobotCircle) {
        item.properties.push_back({"Circle Radius", FormatFixed(cfg.robot_radius, 3) + " m"});
    } else if (entity_kind == PickableEntityKind::Ray) {
        item.properties.push_back({"Length", FormatFixed(cfg.length, 3) + " m"});
        item.properties.push_back({"Circle Radius", FormatFixed(cfg.origin_radius, 3) + " m"});
        item.properties.push_back({"Line Radius", FormatFixed(cfg.line_radius, 3) + " m"});
    } else if (entity_kind == PickableEntityKind::Arrow) {
        item.properties.push_back({"Length", FormatFixed(cfg.length, 3) + " m"});
        item.properties.push_back({"Head Radius", FormatFixed(cfg.head_radius, 3) + " m"});
    } else {
        item.properties.push_back({"Length", FormatFixed(cfg.length, 3) + " m"});
        if (cfg.pose_style == "robot") {
            item.properties.push_back({"Robot Radius", FormatFixed(cfg.robot_radius, 3) + " m"});
        }
    }

    JsonValue details = JsonValue::MakeObject();
    details.SetField("style", cfg.pose_style);
    details.SetField("x", pose.x);
    details.SetField("y", pose.y);
    details.SetField("yaw_rad", pose.yaw_rad);
    details.SetField("yaw_deg", yaw_deg);
    details.SetField("length", static_cast<double>(cfg.length));
    details.SetField("robot_radius", static_cast<double>(cfg.robot_radius));
    item.details = std::move(details);
    item.geometry = std::move(geom);
    return item;
}

SelectedItem BuildPose3DSelectedItem(uint64_t pick_id,
                                     const Pose3DRendererConfig& cfg,
                                     const DataRecord& record,
                                     const Pose3DPayload& pose,
                                     int64_t snapshot_ts_ms,
                                     CoordFrame coord_frame,
                                     SelectionGranularity level,
                                     PickableEntityKind entity_kind,
                                     const std::string& part_name,
                                     HighlightGeometry geom) {
    SelectedItem item;
    item.id.pick_id = pick_id;
    item.id.renderer_id = cfg.id;
    item.id.renderer_name = cfg.name;
    item.id.renderer_kind = RendererKind::Pose3D;
    item.id.data_type = DataType::Pose3D;
    item.id.topic = cfg.topic;
    item.id.data_ts_ms = record.data_ts_ms;
    item.id.snapshot_ts_ms = snapshot_ts_ms;
    item.id.coord_frame = CoordFrameToString(coord_frame);
    item.id.level = level;
    item.id.entity_kind = entity_kind;
    item.id.part_name = part_name;
    item.id.key = cfg.id + "|" + cfg.topic + "|" + part_name;

    if (level == SelectionGranularity::Object) {
        item.display_title = cfg.name;
        item.badge_text = "Pose 3D";
    } else {
        item.display_title = cfg.name + " · " + PickableEntityKindDisplayName(entity_kind);
        item.badge_text = PickableEntityKindDisplayName(entity_kind);
    }

    double roll_deg = 0.0;
    double pitch_deg = 0.0;
    double yaw_deg = 0.0;
    QuaternionToEulerDeg(pose.qx, pose.qy, pose.qz, pose.qw, roll_deg, pitch_deg, yaw_deg);

    PopulateCommonProvenanceProperties(item.properties, item.id);
    item.properties.push_back({"Style", cfg.pose_style});
    item.properties.push_back({"Position (X, Y, Z)", FormatVec3(pose.x, pose.y, pose.z, 3) + " m"});
    item.properties.push_back({"Euler (R, P, Y)", FormatVec3(roll_deg, pitch_deg, yaw_deg, 2) + " deg"});
    item.properties.push_back({"Quaternion", FormatQuat(pose.qx, pose.qy, pose.qz, pose.qw)});

    if (entity_kind == PickableEntityKind::RobotCylinder) {
        item.properties.push_back({"Cylinder Radius", FormatFixed(cfg.robot_radius, 3) + " m"});
        item.properties.push_back({"Cylinder Height", FormatFixed(cfg.robot_height, 3) + " m"});
    } else if (entity_kind == PickableEntityKind::Ray) {
        item.properties.push_back({"Length", FormatFixed(cfg.length, 3) + " m"});
        item.properties.push_back({"Sphere Radius", FormatFixed(cfg.origin_radius, 3) + " m"});
        item.properties.push_back({"Line Radius", FormatFixed(cfg.line_radius, 3) + " m"});
    } else if (entity_kind == PickableEntityKind::Arrow) {
        item.properties.push_back({"Length", FormatFixed(cfg.length, 3) + " m"});
        item.properties.push_back({"Head Radius", FormatFixed(cfg.head_radius, 3) + " m"});
    } else {
        item.properties.push_back({"Length", FormatFixed(cfg.length, 3) + " m"});
        if (cfg.pose_style == "robot") {
            item.properties.push_back({"Robot Radius", FormatFixed(cfg.robot_radius, 3) + " m"});
            item.properties.push_back({"Robot Height", FormatFixed(cfg.robot_height, 3) + " m"});
        }
    }

    JsonValue details = JsonValue::MakeObject();
    details.SetField("style", cfg.pose_style);
    details.SetField("x", pose.x);
    details.SetField("y", pose.y);
    details.SetField("z", pose.z);
    details.SetField("qx", pose.qx);
    details.SetField("qy", pose.qy);
    details.SetField("qz", pose.qz);
    details.SetField("qw", pose.qw);
    details.SetField("roll_deg", roll_deg);
    details.SetField("pitch_deg", pitch_deg);
    details.SetField("yaw_deg", yaw_deg);
    details.SetField("length", static_cast<double>(cfg.length));
    details.SetField("robot_radius", static_cast<double>(cfg.robot_radius));
    details.SetField("robot_height", static_cast<double>(cfg.robot_height));
    item.details = std::move(details);
    item.geometry = std::move(geom);
    return item;
}

SelectedItem MaterializePointSelectedItem(uint64_t pick_id,
                                          const PickablePointCloudGroup& group,
                                          size_t idx) {
    const auto& wp = group.world_points[idx];
    const auto& lp = group.local_points[idx];

    SelectedItem item;
    item.id.pick_id = pick_id;
    item.id.renderer_id = group.renderer_id;
    item.id.renderer_name = group.renderer_name;
    item.id.renderer_kind = group.renderer_kind;
    item.id.data_type = group.data_type;
    item.id.topic = group.topic;
    item.id.data_ts_ms = group.data_ts_ms;
    item.id.snapshot_ts_ms = group.snapshot_ts_ms;
    item.id.coord_frame = group.coord_frame;
    item.id.level = SelectionGranularity::Element;
    item.id.entity_kind = PickableEntityKind::Point;
    item.id.element_index = wp.source_index;
    item.id.part_name = "point:" + std::to_string(wp.source_index);
    item.id.key = group.renderer_id + "|" + group.topic + "|point:" + std::to_string(wp.source_index);

    item.display_title = group.renderer_name + " · Point #" + std::to_string(wp.source_index);
    item.badge_text = "Point";

    PopulateCommonProvenanceProperties(item.properties, item.id);
    if (idx < group.point_tof_ids.size() && group.point_tof_ids[idx] >= 0) {
        const int tid = group.point_tof_ids[idx];
        item.properties.push_back({
            "ToF Sensor",
            TofSensorIdToString(static_cast<TofSensorId>(tid)) + " (tof_id=" + std::to_string(tid) + ")"
        });
    }
    if (idx < group.point_layer_ids.size() && group.point_layer_ids[idx] >= 0) {
        item.properties.push_back({"Layer", "slamLaser" + std::to_string(group.point_layer_ids[idx])});
    }
    item.properties.push_back({"Point Index", "#" + std::to_string(wp.source_index)});
    item.properties.push_back({"World (X, Y, Z)", FormatVec3(wp.pos.x, wp.pos.y, wp.pos.z, 3) + " m"});
    if (!group.sync_pose_info.empty()) {
        item.properties.push_back({"Local (X, Y, Z)", FormatVec3(lp.x, lp.y, lp.z, 3) + " m"});
        item.properties.push_back({"Sync Pose", group.sync_pose_info});
    }
    item.properties.push_back({"Intensity", FormatFixed(wp.intensity, 4)});

    JsonValue details = JsonValue::MakeObject();
    details.SetField("point_index", wp.source_index);
    if (idx < group.point_tof_ids.size() && group.point_tof_ids[idx] >= 0) {
        details.SetField("tof_id", static_cast<int64_t>(group.point_tof_ids[idx]));
        details.SetField("tof_sensor", TofSensorIdToString(static_cast<TofSensorId>(group.point_tof_ids[idx])));
    }
    if (idx < group.point_layer_ids.size() && group.point_layer_ids[idx] >= 0) {
        details.SetField("layer_index", static_cast<int64_t>(group.point_layer_ids[idx]));
    }
    details.SetField("x", static_cast<double>(wp.pos.x));
    details.SetField("y", static_cast<double>(wp.pos.y));
    details.SetField("z", static_cast<double>(wp.pos.z));
    details.SetField("local_x", static_cast<double>(lp.x));
    details.SetField("local_y", static_cast<double>(lp.y));
    details.SetField("local_z", static_cast<double>(lp.z));
    details.SetField("intensity", static_cast<double>(wp.intensity));
    if (!group.sync_pose_info.empty()) {
        details.SetField("sync_pose", group.sync_pose_info);
    }
    item.details = std::move(details);

    item.geometry.bounds.Expand(wp.pos);
    item.geometry.points.push_back(wp);
    return item;
}

PickableScene BuildPickableScene(const WorldSnapshot& snapshot,
                                 const std::vector<RendererConfigPtr>& renderers,
                                 CoordFrame coord_frame,
                                 SelectionGranularity granularity,
                                 bool collect_occluders) {
    PickableScene scene;
    if (!snapshot.valid) {
        return scene;
    }

    for (const auto& renderer_ptr : renderers) {
        if (!renderer_ptr || !renderer_ptr->enabled) {
            continue;
        }

        // 参考辅助网格不参与拾取；坐标轴同样不参与拾取，仅在需要遮挡判定时可选忽略（坐标轴是参考物，不挡数据）
        if (renderer_ptr->Kind() == RendererKind::Grid ||
            renderer_ptr->Kind() == RendererKind::Axes ||
            renderer_ptr->Kind() == RendererKind::LogView) {
            continue;
        }

        // 1. 3D 点云渲染器（兼容 PointCloud3D 与 StereoPoints 双目点云）
        if (const auto* cloud_cfg =
                dynamic_cast<const PointCloudRendererConfig*>(renderer_ptr.get())) {
            if (cloud_cfg->topic.empty()) {
                continue;
            }
            DataType resolved_type = DataType::PointCloud3D;
            const TopicSlice* slice = snapshot.FindTopic(DataType::PointCloud3D, cloud_cfg->topic);
            if (slice == nullptr) {
                slice = snapshot.FindTopic(DataType::StereoPoints, cloud_cfg->topic);
                resolved_type = DataType::StereoPoints;
            }
            if (slice == nullptr || slice->IsExpiredAt(snapshot.timestamp_ms, cloud_cfg->decay_ms)) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload || latest->data_type != resolved_type) {
                continue;
            }

            const auto* cloud_payload =
                dynamic_cast<const PointCloudPayload*>(latest->payload.get());
            const auto* stereo_payload =
                dynamic_cast<const StereoPointsPayload*>(latest->payload.get());
            const size_t pt_count =
                cloud_payload != nullptr
                    ? cloud_payload->points.size()
                    : (stereo_payload != nullptr ? stereo_payload->points.size() : 0);
            if (pt_count == 0) {
                continue;
            }

            PickTransform3D sync_tf = PickTransform3D::Identity();
            std::string sync_info;
            if (coord_frame == CoordFrame::Map &&
                !cloud_cfg->sync_pose_type.empty() &&
                !cloud_cfg->sync_pose_topic.empty()) {
                DataType expected_pose_type = DataType::Unknown;
                if (TryParseDataType(cloud_cfg->sync_pose_type, expected_pose_type) &&
                    IsSyncCompatible(resolved_type, expected_pose_type)) {
                    const DataRecord* pose_rec = snapshot.FindSyncedPose(
                        expected_pose_type, cloud_cfg->sync_pose_topic, slice->matched_ts_ms
                    );
                    if (pose_rec != nullptr && pose_rec->payload) {
                        if (expected_pose_type == DataType::Pose2D) {
                            if (const auto* p2 =
                                    dynamic_cast<const Pose2DPayload*>(pose_rec->payload.get())) {
                                sync_tf = PickTransform3D::FromPose2D(p2->x, p2->y, p2->yaw_rad);
                                sync_info =
                                    cloud_cfg->sync_pose_type + ":" + cloud_cfg->sync_pose_topic;
                            }
                        } else if (expected_pose_type == DataType::Pose3D) {
                            if (const auto* p3 =
                                    dynamic_cast<const Pose3DPayload*>(pose_rec->payload.get())) {
                                sync_tf = PickTransform3D::FromPose3D(*p3);
                                sync_info =
                                    cloud_cfg->sync_pose_type + ":" + cloud_cfg->sync_pose_topic;
                            }
                        } else if (expected_pose_type == DataType::GyroOdo) {
                            if (const auto* g =
                                    dynamic_cast<const GyroOdoPayload*>(pose_rec->payload.get())) {
                                sync_tf = PickTransform3D::FromPose2D(
                                    g->pose.x, g->pose.y, g->pose.yaw_rad);
                                sync_info =
                                    cloud_cfg->sync_pose_type + ":" + cloud_cfg->sync_pose_topic;
                            }
                        }
                    }
                }
            }

            PickablePointCloudGroup group;
            group.renderer_id = cloud_cfg->id;
            group.renderer_name = cloud_cfg->name;
            group.renderer_kind = RendererKind::PointCloud;
            group.data_type = resolved_type;
            group.topic = cloud_cfg->topic;
            group.sync_pose_info = sync_info;
            group.data_ts_ms = latest->data_ts_ms;
            group.snapshot_ts_ms = snapshot.timestamp_ms;
            group.coord_frame = CoordFrameToString(coord_frame);
            group.point_size = cloud_cfg->point_size;
            group.world_points.reserve(pt_count);
            group.local_points.reserve(pt_count);

            float min_intensity = std::numeric_limits<float>::infinity();
            float max_intensity = -std::numeric_limits<float>::infinity();

            for (size_t i = 0; i < pt_count; ++i) {
                PickVec3f local_pt;
                float intensity = 0.0f;
                if (cloud_payload != nullptr) {
                    const auto& pt = cloud_payload->points[i];
                    local_pt = {pt.x, pt.y, pt.z};
                    intensity = pt.intensity;
                } else {
                    const auto& pt = stereo_payload->points[i];
                    local_pt = {pt.x, pt.y, pt.z};
                    intensity = static_cast<float>(pt.classify);
                }

                PickablePointPrimitive wp;
                wp.pos = sync_tf.ApplyPoint(local_pt);
                wp.intensity = intensity;
                wp.point_size = cloud_cfg->point_size;
                wp.source_index = static_cast<int64_t>(i);

                group.bounds.Expand(wp.pos);
                group.world_points.push_back(wp);
                group.local_points.push_back(local_pt);
                min_intensity = std::min(min_intensity, intensity);
                max_intensity = std::max(max_intensity, intensity);

                if (collect_occluders) {
                    scene.occluder_points.push_back(wp);
                }
            }

            if (granularity == SelectionGranularity::Object) {
                SelectedItem obj;
                obj.id.pick_id = scene.next_pick_id++;
                obj.id.renderer_id = group.renderer_id;
                obj.id.renderer_name = group.renderer_name;
                obj.id.renderer_kind = RendererKind::PointCloud;
                obj.id.data_type = resolved_type;
                obj.id.topic = group.topic;
                obj.id.data_ts_ms = group.data_ts_ms;
                obj.id.snapshot_ts_ms = group.snapshot_ts_ms;
                obj.id.coord_frame = group.coord_frame;
                obj.id.level = SelectionGranularity::Object;
                obj.id.entity_kind = PickableEntityKind::PointCloudObject;
                obj.id.part_name = "cloud";
                obj.id.key = group.renderer_id + "|" + group.topic + "|object";

                obj.display_title = group.renderer_name;
                obj.badge_text =
                    (resolved_type == DataType::StereoPoints) ? "Stereo Points" : "Point Cloud";

                PopulateCommonProvenanceProperties(obj.properties, obj.id);
                obj.properties.push_back({"Point Count", std::to_string(group.world_points.size())});
                obj.properties.push_back({
                    "Bounds Min",
                    FormatVec3(group.bounds.min_pt.x, group.bounds.min_pt.y, group.bounds.min_pt.z, 3) + " m"
                });
                obj.properties.push_back({
                    "Bounds Max",
                    FormatVec3(group.bounds.max_pt.x, group.bounds.max_pt.y, group.bounds.max_pt.z, 3) + " m"
                });
                obj.properties.push_back({
                    "Intensity Range",
                    "[" + FormatFixed(min_intensity, 3) + ", " + FormatFixed(max_intensity, 3) + "]"
                });
                if (!group.sync_pose_info.empty()) {
                    obj.properties.push_back({"Sync Pose", group.sync_pose_info});
                }

                JsonValue details = JsonValue::MakeObject();
                details.SetField("point_count", static_cast<int64_t>(group.world_points.size()));
                details.SetField("intensity_min", static_cast<double>(min_intensity));
                details.SetField("intensity_max", static_cast<double>(max_intensity));
                if (!group.sync_pose_info.empty()) {
                    details.SetField("sync_pose", group.sync_pose_info);
                }
                obj.details = std::move(details);

                obj.geometry.bounds = group.bounds;
                obj.geometry.points = std::move(group.world_points);
                scene.entities.push_back(std::move(obj));
            } else {
                scene.element_point_groups.push_back(std::move(group));
            }
            continue;
        }

        // 1b. 多路 ToF 聚合点云渲染器（仅支持 Pose3D 位姿同步，支持对象级与元素级拾取）
        if (const auto* multi_tof_cfg =
                dynamic_cast<const MultiTofPointsRendererConfig*>(renderer_ptr.get())) {
            if (multi_tof_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                snapshot.FindTopic(DataType::MultiTofPoints, multi_tof_cfg->topic);
            if (slice == nullptr ||
                slice->IsExpiredAt(snapshot.timestamp_ms, multi_tof_cfg->decay_ms)) {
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

            const Pose3DPayload* sync_pose_3d = nullptr;
            std::string sync_info;
            if (coord_frame == CoordFrame::Map &&
                !multi_tof_cfg->sync_pose_type.empty() &&
                !multi_tof_cfg->sync_pose_topic.empty()) {
                DataType expected_pose_type = DataType::Unknown;
                if (TryParseDataType(multi_tof_cfg->sync_pose_type, expected_pose_type) &&
                    IsSyncCompatible(DataType::MultiTofPoints, expected_pose_type) &&
                    expected_pose_type == DataType::Pose3D) {
                    const DataRecord* pose_rec = snapshot.FindSyncedPose(
                        DataType::Pose3D, multi_tof_cfg->sync_pose_topic, slice->matched_ts_ms
                    );
                    if (pose_rec != nullptr && pose_rec->payload) {
                        sync_pose_3d = dynamic_cast<const Pose3DPayload*>(pose_rec->payload.get());
                        if (sync_pose_3d != nullptr) {
                            sync_info =
                                multi_tof_cfg->sync_pose_type + ":" + multi_tof_cfg->sync_pose_topic;
                        }
                    }
                }
            }

            const size_t total_points = multi_payload->TotalPointCount();
            PickablePointCloudGroup group;
            group.renderer_id = multi_tof_cfg->id;
            group.renderer_name = multi_tof_cfg->name;
            group.renderer_kind = RendererKind::MultiTofPoints;
            group.data_type = DataType::MultiTofPoints;
            group.topic = multi_tof_cfg->topic;
            group.sync_pose_info = sync_info;
            group.data_ts_ms = latest->data_ts_ms;
            group.snapshot_ts_ms = snapshot.timestamp_ms;
            group.coord_frame = CoordFrameToString(coord_frame);
            group.point_size = multi_tof_cfg->point_size;
            group.world_points.reserve(total_points);
            group.local_points.reserve(total_points);
            group.point_tof_ids.reserve(total_points);

            int64_t running_index = 0;
            std::array<int64_t, MULTI_TOF_SENSOR_COUNT> sensor_counts = {0, 0, 0};
            for (size_t sensor_idx = 0; sensor_idx < MULTI_TOF_SENSOR_COUNT; ++sensor_idx) {
                const auto& sub_opt = multi_payload->sub_clouds[sensor_idx];
                if (!sub_opt.has_value() || sub_opt->points.empty()) {
                    continue;
                }
                sensor_counts[sensor_idx] = static_cast<int64_t>(sub_opt->points.size());
                for (const auto& pt : sub_opt->points) {
                    float wx = pt.x;
                    float wy = pt.y;
                    float wz = pt.z;
                    if (sync_pose_3d != nullptr) {
                        double rx = 0.0;
                        double ry = 0.0;
                        double rz = 0.0;
                        sync_pose_3d->RotateVector(pt.x, pt.y, pt.z, rx, ry, rz);
                        wx = static_cast<float>(rx + sync_pose_3d->x);
                        wy = static_cast<float>(ry + sync_pose_3d->y);
                        wz = static_cast<float>(rz + sync_pose_3d->z);
                    }

                    PickablePointPrimitive wp;
                    wp.pos = {wx, wy, wz};
                    wp.intensity = pt.confidence;
                    wp.point_size = multi_tof_cfg->point_size;
                    wp.source_index = running_index++;

                    group.bounds.Expand(wp.pos);
                    group.world_points.push_back(wp);
                    group.local_points.push_back({pt.x, pt.y, pt.z});
                    group.point_tof_ids.push_back(static_cast<int>(sensor_idx));

                    if (collect_occluders) {
                        scene.occluder_points.push_back(wp);
                    }
                }
            }

            if (granularity == SelectionGranularity::Object) {
                SelectedItem obj;
                obj.id.pick_id = scene.next_pick_id++;
                obj.id.renderer_id = group.renderer_id;
                obj.id.renderer_name = group.renderer_name;
                obj.id.renderer_kind = RendererKind::MultiTofPoints;
                obj.id.data_type = DataType::MultiTofPoints;
                obj.id.topic = group.topic;
                obj.id.data_ts_ms = group.data_ts_ms;
                obj.id.snapshot_ts_ms = group.snapshot_ts_ms;
                obj.id.coord_frame = group.coord_frame;
                obj.id.level = SelectionGranularity::Object;
                obj.id.entity_kind = PickableEntityKind::MultiTofPointsObject;
                obj.id.part_name = "multi_tof_points";
                obj.id.key = group.renderer_id + "|" + group.topic + "|object";

                obj.display_title = group.renderer_name;
                obj.badge_text = "Multi ToF";

                PopulateCommonProvenanceProperties(obj.properties, obj.id);
                obj.properties.push_back({"Total Points", std::to_string(group.world_points.size())});
                obj.properties.push_back({"Top (tof_id=0)", std::to_string(sensor_counts[0])});
                obj.properties.push_back({"Rear (tof_id=1)", std::to_string(sensor_counts[1])});
                obj.properties.push_back({"Bottom (tof_id=2)", std::to_string(sensor_counts[2])});
                if (!group.sync_pose_info.empty()) {
                    obj.properties.push_back({"Sync Pose", group.sync_pose_info});
                }

                JsonValue details = JsonValue::MakeObject();
                details.SetField("total_point_count", static_cast<int64_t>(group.world_points.size()));
                details.SetField("top_point_count", sensor_counts[0]);
                details.SetField("rear_point_count", sensor_counts[1]);
                details.SetField("bottom_point_count", sensor_counts[2]);
                if (!group.sync_pose_info.empty()) {
                    details.SetField("sync_pose", group.sync_pose_info);
                }
                obj.details = std::move(details);

                obj.geometry.bounds = group.bounds;
                obj.geometry.points = std::move(group.world_points);
                scene.entities.push_back(std::move(obj));
            } else {
                scene.element_point_groups.push_back(std::move(group));
            }
            continue;
        }

        // 1c. 多层激光扫描渲染器（MultiLaser，支持 Pose2D / Pose3D / GyroOdo 位姿同步）
        if (const auto* multi_laser_cfg =
                dynamic_cast<const MultiLaserRendererConfig*>(renderer_ptr.get())) {
            if (multi_laser_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice =
                snapshot.FindTopic(DataType::MultiLaser, multi_laser_cfg->topic);
            if (slice == nullptr ||
                slice->IsExpiredAt(snapshot.timestamp_ms, multi_laser_cfg->decay_ms)) {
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

            PickTransform3D sync_tf = PickTransform3D::Identity();
            std::string sync_info;
            if (coord_frame == CoordFrame::Map &&
                !multi_laser_cfg->sync_pose_type.empty() &&
                !multi_laser_cfg->sync_pose_topic.empty()) {
                DataType expected_pose_type = DataType::Unknown;
                if (TryParseDataType(multi_laser_cfg->sync_pose_type, expected_pose_type) &&
                    IsSyncCompatible(DataType::MultiLaser, expected_pose_type)) {
                    const DataRecord* pose_rec = snapshot.FindSyncedPose(
                        expected_pose_type, multi_laser_cfg->sync_pose_topic, slice->matched_ts_ms
                    );
                    if (pose_rec != nullptr && pose_rec->payload) {
                        if (expected_pose_type == DataType::Pose2D) {
                            if (const auto* p2 =
                                    dynamic_cast<const Pose2DPayload*>(pose_rec->payload.get())) {
                                sync_tf = PickTransform3D::FromPose2D(p2->x, p2->y, p2->yaw_rad);
                                sync_info = multi_laser_cfg->sync_pose_type + ":" +
                                            multi_laser_cfg->sync_pose_topic;
                            }
                        } else if (expected_pose_type == DataType::Pose3D) {
                            if (const auto* p3 =
                                    dynamic_cast<const Pose3DPayload*>(pose_rec->payload.get())) {
                                sync_tf = PickTransform3D::FromPose3D(*p3);
                                sync_info = multi_laser_cfg->sync_pose_type + ":" +
                                            multi_laser_cfg->sync_pose_topic;
                            }
                        } else if (expected_pose_type == DataType::GyroOdo) {
                            if (const auto* g =
                                    dynamic_cast<const GyroOdoPayload*>(pose_rec->payload.get())) {
                                sync_tf = PickTransform3D::FromPose2D(
                                    g->pose.x, g->pose.y, g->pose.yaw_rad);
                                sync_info = multi_laser_cfg->sync_pose_type + ":" +
                                            multi_laser_cfg->sync_pose_topic;
                            }
                        }
                    }
                }
            }

            const size_t total_beams = ml_payload->TotalBeamCount();
            PickablePointCloudGroup group;
            group.renderer_id = multi_laser_cfg->id;
            group.renderer_name = multi_laser_cfg->name;
            group.renderer_kind = RendererKind::MultiLaser;
            group.data_type = DataType::MultiLaser;
            group.topic = multi_laser_cfg->topic;
            group.sync_pose_info = sync_info;
            group.data_ts_ms = latest->data_ts_ms;
            group.snapshot_ts_ms = snapshot.timestamp_ms;
            group.coord_frame = CoordFrameToString(coord_frame);
            group.point_size = multi_laser_cfg->point_size;
            group.world_points.reserve(total_beams);
            group.local_points.reserve(total_beams);
            group.point_layer_ids.reserve(total_beams);

            int64_t running_index = 0;
            for (size_t layer_idx = 0; layer_idx < ml_payload->scans.size(); ++layer_idx) {
                const float layer_z =
                    static_cast<float>(layer_idx) * multi_laser_cfg->layer_height_step;
                for (const auto& beam : ml_payload->scans[layer_idx]) {
                    const PickVec3f local_pt{
                        beam.rho * std::cos(beam.theta),
                        beam.rho * std::sin(beam.theta),
                        layer_z
                    };
                    PickablePointPrimitive wp;
                    wp.pos = sync_tf.ApplyPoint(local_pt);
                    wp.intensity = static_cast<float>(beam.intensity);
                    wp.point_size = multi_laser_cfg->point_size;
                    wp.source_index = running_index++;

                    group.bounds.Expand(wp.pos);
                    group.world_points.push_back(wp);
                    group.local_points.push_back(local_pt);
                    group.point_layer_ids.push_back(static_cast<int>(layer_idx));

                    if (collect_occluders) {
                        scene.occluder_points.push_back(wp);
                    }
                }
            }

            if (granularity == SelectionGranularity::Object) {
                SelectedItem obj;
                obj.id.pick_id = scene.next_pick_id++;
                obj.id.renderer_id = group.renderer_id;
                obj.id.renderer_name = group.renderer_name;
                obj.id.renderer_kind = RendererKind::MultiLaser;
                obj.id.data_type = DataType::MultiLaser;
                obj.id.topic = group.topic;
                obj.id.data_ts_ms = group.data_ts_ms;
                obj.id.snapshot_ts_ms = group.snapshot_ts_ms;
                obj.id.coord_frame = group.coord_frame;
                obj.id.level = SelectionGranularity::Object;
                obj.id.entity_kind = PickableEntityKind::MultiLaserObject;
                obj.id.part_name = "multi_laser";
                obj.id.key = group.renderer_id + "|" + group.topic + "|object";

                obj.display_title = group.renderer_name;
                obj.badge_text = "Multi Laser";

                PopulateCommonProvenanceProperties(obj.properties, obj.id);
                obj.properties.push_back({"Layer Count", std::to_string(ml_payload->scans.size())});
                obj.properties.push_back({"Total Beams", std::to_string(group.world_points.size())});
                obj.properties.push_back(
                    {"Layer Step", FormatFixed(multi_laser_cfg->layer_height_step, 3) + " m"});
                if (!group.sync_pose_info.empty()) {
                    obj.properties.push_back({"Sync Pose", group.sync_pose_info});
                }

                JsonValue details = JsonValue::MakeObject();
                details.SetField("layer_count", static_cast<int64_t>(ml_payload->scans.size()));
                details.SetField("total_beam_count", static_cast<int64_t>(group.world_points.size()));
                details.SetField("layer_height_step", static_cast<double>(multi_laser_cfg->layer_height_step));
                if (!group.sync_pose_info.empty()) {
                    details.SetField("sync_pose", group.sync_pose_info);
                }
                obj.details = std::move(details);

                obj.geometry.bounds = group.bounds;
                obj.geometry.points = std::move(group.world_points);
                scene.entities.push_back(std::move(obj));
            } else {
                scene.element_point_groups.push_back(std::move(group));
            }
            continue;
        }

        // 2. 2D 平面位姿渲染器（同时兼容 Pose2D 与 GyroOdo；元素级下 robot 拆分为圆形机身与箭头）
        if (const auto* pose2d_cfg =
                dynamic_cast<const Pose2DRendererConfig*>(renderer_ptr.get())) {
            if (pose2d_cfg->topic.empty()) {
                continue;
            }
            DataType resolved_type = DataType::Pose2D;
            const TopicSlice* slice = snapshot.FindTopic(DataType::Pose2D, pose2d_cfg->topic);
            if (slice == nullptr) {
                slice = snapshot.FindTopic(DataType::GyroOdo, pose2d_cfg->topic);
                resolved_type = DataType::GyroOdo;
            }
            if (slice == nullptr || slice->IsExpiredAt(snapshot.timestamp_ms, pose2d_cfg->decay_ms)) {
                continue;
            }
            const DataRecord* latest = slice->LatestRecord();
            if (latest == nullptr || !latest->payload || latest->data_type != resolved_type) {
                continue;
            }

            Pose2DPayload synthesized_pose2d;
            const Pose2DPayload* pose_2d =
                dynamic_cast<const Pose2DPayload*>(latest->payload.get());
            const GyroOdoPayload* gyro_odo =
                dynamic_cast<const GyroOdoPayload*>(latest->payload.get());
            if (pose_2d == nullptr) {
                if (gyro_odo == nullptr) {
                    continue;
                }
                synthesized_pose2d.x = gyro_odo->pose.x;
                synthesized_pose2d.y = gyro_odo->pose.y;
                synthesized_pose2d.yaw_rad = gyro_odo->pose.yaw_rad;
                pose_2d = &synthesized_pose2d;
            }

            auto enrich_if_gyro_odo = [&](SelectedItem item) -> SelectedItem {
                if (gyro_odo != nullptr) {
                    item.id.data_type = DataType::GyroOdo;
                    if (item.id.level == SelectionGranularity::Object) {
                        item.id.entity_kind = PickableEntityKind::GyroOdoObject;
                        item.badge_text = "GyroOdo";
                    }
                    item.properties.push_back({
                        "OdoGyro Pose",
                        FormatVec2(gyro_odo->odo_gyro_pose.x, gyro_odo->odo_gyro_pose.y, 3) +
                            " m, yaw=" + FormatFixed(gyro_odo->odo_gyro_pose.yaw_rad, 3) + " rad"
                    });
                    item.properties.push_back({
                        "Velocity (v, w)",
                        FormatVec2(gyro_odo->actual_v, gyro_odo->actual_w, 3)
                    });
                    item.properties.push_back({
                        "Euler (R, P, Y)",
                        FormatVec3(gyro_odo->euler.x, gyro_odo->euler.y, gyro_odo->euler.z, 3) + " rad"
                    });
                    item.details.SetField("actual_v", gyro_odo->actual_v);
                    item.details.SetField("actual_w", gyro_odo->actual_w);
                }
                return item;
            };

            const PickTransform3D tf = (coord_frame == CoordFrame::Map)
                                           ? PickTransform3D::FromPose2D(
                                                 pose_2d->x, pose_2d->y, pose_2d->yaw_rad)
                                           : PickTransform3D::Identity();

            if (pose2d_cfg->pose_style == "ray") {
                HighlightGeometry ray_geom;
                AppendPose2DRayGeom(
                    ray_geom, tf, pose2d_cfg->length, pose2d_cfg->line_radius,
                    pose2d_cfg->origin_radius
                );
                if (collect_occluders) {
                    scene.occluder_triangles.insert(
                        scene.occluder_triangles.end(),
                        ray_geom.triangles.begin(),
                        ray_geom.triangles.end()
                    );
                }
                const PickableEntityKind kind = (granularity == SelectionGranularity::Object)
                                                    ? PickableEntityKind::Pose2DObject
                                                    : PickableEntityKind::Ray;
                const std::string part = (granularity == SelectionGranularity::Object) ? "object" : "ray";
                scene.entities.push_back(enrich_if_gyro_odo(BuildPose2DSelectedItem(
                    scene.next_pick_id++, *pose2d_cfg, *latest, *pose_2d,
                    snapshot.timestamp_ms, coord_frame, granularity, kind, part, std::move(ray_geom)
                )));
            } else if (pose2d_cfg->pose_style == "robot") {
                constexpr float Z = 0.015f;
                HighlightGeometry body_geom;
                AppendDisc2DGeom(body_geom, tf, 0.0f, 0.0f, Z, std::max(0.01f, pose2d_cfg->robot_radius), 36);

                HighlightGeometry arrow_geom;
                AppendPose2DArrowGeom(
                    arrow_geom, tf, pose2d_cfg->length, pose2d_cfg->line_radius,
                    pose2d_cfg->head_ratio, pose2d_cfg->head_radius, Z + 0.004f
                );

                if (collect_occluders) {
                    scene.occluder_triangles.insert(
                        scene.occluder_triangles.end(),
                        body_geom.triangles.begin(),
                        body_geom.triangles.end()
                    );
                    scene.occluder_triangles.insert(
                        scene.occluder_triangles.end(),
                        arrow_geom.triangles.begin(),
                        arrow_geom.triangles.end()
                    );
                }

                if (granularity == SelectionGranularity::Object) {
                    HighlightGeometry combined = std::move(body_geom);
                    AppendGeometryInto(combined, arrow_geom);
                    scene.entities.push_back(enrich_if_gyro_odo(BuildPose2DSelectedItem(
                        scene.next_pick_id++, *pose2d_cfg, *latest, *pose_2d,
                        snapshot.timestamp_ms, coord_frame, SelectionGranularity::Object,
                        PickableEntityKind::Pose2DObject, "object", std::move(combined)
                    )));
                } else {
                    scene.entities.push_back(enrich_if_gyro_odo(BuildPose2DSelectedItem(
                        scene.next_pick_id++, *pose2d_cfg, *latest, *pose_2d,
                        snapshot.timestamp_ms, coord_frame, SelectionGranularity::Element,
                        PickableEntityKind::RobotCircle, "robot_circle", std::move(body_geom)
                    )));
                    scene.entities.push_back(enrich_if_gyro_odo(BuildPose2DSelectedItem(
                        scene.next_pick_id++, *pose2d_cfg, *latest, *pose_2d,
                        snapshot.timestamp_ms, coord_frame, SelectionGranularity::Element,
                        PickableEntityKind::Arrow, "arrow", std::move(arrow_geom)
                    )));
                }
            } else {
                HighlightGeometry arrow_geom;
                AppendPose2DArrowGeom(
                    arrow_geom, tf, pose2d_cfg->length, pose2d_cfg->line_radius,
                    pose2d_cfg->head_ratio, pose2d_cfg->head_radius
                );
                if (collect_occluders) {
                    scene.occluder_triangles.insert(
                        scene.occluder_triangles.end(),
                        arrow_geom.triangles.begin(),
                        arrow_geom.triangles.end()
                    );
                }
                const PickableEntityKind kind = (granularity == SelectionGranularity::Object)
                                                    ? PickableEntityKind::Pose2DObject
                                                    : PickableEntityKind::Arrow;
                const std::string part = (granularity == SelectionGranularity::Object) ? "object" : "arrow";
                scene.entities.push_back(enrich_if_gyro_odo(BuildPose2DSelectedItem(
                    scene.next_pick_id++, *pose2d_cfg, *latest, *pose_2d,
                    snapshot.timestamp_ms, coord_frame, granularity, kind, part, std::move(arrow_geom)
                )));
            }
            continue;
        }

        // 3. 3D 空间位姿渲染器（arrow / ray / robot；元素级下 robot 拆分为圆柱机身与箭头两个独立元素）
        if (const auto* pose3d_cfg =
                dynamic_cast<const Pose3DRendererConfig*>(renderer_ptr.get())) {
            if (pose3d_cfg->topic.empty()) {
                continue;
            }
            const TopicSlice* slice = snapshot.FindTopic(DataType::Pose3D, pose3d_cfg->topic);
            if (slice == nullptr || slice->IsExpiredAt(snapshot.timestamp_ms, pose3d_cfg->decay_ms)) {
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

            const PickTransform3D tf = (coord_frame == CoordFrame::Map)
                                           ? PickTransform3D::FromPose3D(*pose_3d)
                                           : PickTransform3D::Identity();

            if (pose3d_cfg->pose_style == "ray") {
                HighlightGeometry ray_geom;
                AppendSphereGeom(ray_geom, tf, {0.0f, 0.0f, 0.0f}, pose3d_cfg->origin_radius, 12, 18);
                AppendCylinderGeom(
                    ray_geom, tf, {0.0f, 0.0f, 0.0f}, {pose3d_cfg->length, 0.0f, 0.0f},
                    pose3d_cfg->line_radius, 16
                );
                if (collect_occluders) {
                    scene.occluder_triangles.insert(
                        scene.occluder_triangles.end(),
                        ray_geom.triangles.begin(),
                        ray_geom.triangles.end()
                    );
                }
                const PickableEntityKind kind = (granularity == SelectionGranularity::Object)
                                                    ? PickableEntityKind::Pose3DObject
                                                    : PickableEntityKind::Ray;
                const std::string part = (granularity == SelectionGranularity::Object) ? "object" : "ray";
                scene.entities.push_back(BuildPose3DSelectedItem(
                    scene.next_pick_id++, *pose3d_cfg, *latest, *pose_3d,
                    snapshot.timestamp_ms, coord_frame, granularity, kind, part, std::move(ray_geom)
                ));
            } else if (pose3d_cfg->pose_style == "robot") {
                const float radius = std::max(0.01f, pose3d_cfg->robot_radius);
                const float height = std::max(0.01f, pose3d_cfg->robot_height);

                HighlightGeometry body_geom;
                AppendCylinderGeom(
                    body_geom, tf, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, height},
                    radius, 32, true, true
                );

                HighlightGeometry arrow_geom;
                AppendArrow3DGeom(
                    arrow_geom, tf, {0.0f, 0.0f, height * 0.5f}, {1.0f, 0.0f, 0.0f},
                    pose3d_cfg->length, pose3d_cfg->line_radius,
                    pose3d_cfg->head_ratio, pose3d_cfg->head_radius
                );

                if (collect_occluders) {
                    scene.occluder_triangles.insert(
                        scene.occluder_triangles.end(),
                        body_geom.triangles.begin(),
                        body_geom.triangles.end()
                    );
                    scene.occluder_triangles.insert(
                        scene.occluder_triangles.end(),
                        arrow_geom.triangles.begin(),
                        arrow_geom.triangles.end()
                    );
                }

                if (granularity == SelectionGranularity::Object) {
                    HighlightGeometry combined = std::move(body_geom);
                    AppendGeometryInto(combined, arrow_geom);
                    scene.entities.push_back(BuildPose3DSelectedItem(
                        scene.next_pick_id++, *pose3d_cfg, *latest, *pose_3d,
                        snapshot.timestamp_ms, coord_frame, SelectionGranularity::Object,
                        PickableEntityKind::Pose3DObject, "object", std::move(combined)
                    ));
                } else {
                    scene.entities.push_back(BuildPose3DSelectedItem(
                        scene.next_pick_id++, *pose3d_cfg, *latest, *pose_3d,
                        snapshot.timestamp_ms, coord_frame, SelectionGranularity::Element,
                        PickableEntityKind::RobotCylinder, "robot_cylinder", std::move(body_geom)
                    ));
                    scene.entities.push_back(BuildPose3DSelectedItem(
                        scene.next_pick_id++, *pose3d_cfg, *latest, *pose_3d,
                        snapshot.timestamp_ms, coord_frame, SelectionGranularity::Element,
                        PickableEntityKind::Arrow, "arrow", std::move(arrow_geom)
                    ));
                }
            } else {
                HighlightGeometry arrow_geom;
                AppendArrow3DGeom(
                    arrow_geom, tf, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f},
                    pose3d_cfg->length, pose3d_cfg->line_radius,
                    pose3d_cfg->head_ratio, pose3d_cfg->head_radius
                );
                if (collect_occluders) {
                    scene.occluder_triangles.insert(
                        scene.occluder_triangles.end(),
                        arrow_geom.triangles.begin(),
                        arrow_geom.triangles.end()
                    );
                }
                const PickableEntityKind kind = (granularity == SelectionGranularity::Object)
                                                    ? PickableEntityKind::Pose3DObject
                                                    : PickableEntityKind::Arrow;
                const std::string part = (granularity == SelectionGranularity::Object) ? "object" : "arrow";
                scene.entities.push_back(BuildPose3DSelectedItem(
                    scene.next_pick_id++, *pose3d_cfg, *latest, *pose_3d,
                    snapshot.timestamp_ms, coord_frame, granularity, kind, part, std::move(arrow_geom)
                ));
            }
        }
    }

    return scene;
}

bool TestGeometryMatchesBox(const HighlightGeometry& geom,
                            const CoreMat4f& vp,
                            const SubFrustumNdc& box,
                            SelectionContainment containment,
                            const SoftwareDepthBuffer* depth_buf) {
    if (geom.Empty()) {
        return false;
    }
    if (!AabbMaybeIntersectsSubFrustum(vp, geom.bounds, box)) {
        return false;
    }

    if (containment == SelectionContainment::Contain) {
        // 完全包含：所有组成图元的顶点/点均必须落在子视锥内
        for (const auto& pt : geom.points) {
            if (!WorldPointInsideBox(vp, pt.pos, box)) {
                return false;
            }
        }
        for (const auto& seg : geom.lines) {
            if (!WorldPointInsideBox(vp, seg.a, box) || !WorldPointInsideBox(vp, seg.b, box)) {
                return false;
            }
        }
        for (const auto& tri : geom.triangles) {
            if (!WorldPointInsideBox(vp, tri.a, box) ||
                !WorldPointInsideBox(vp, tri.b, box) ||
                !WorldPointInsideBox(vp, tri.c, box)) {
                return false;
            }
        }

        if (depth_buf == nullptr) {
            return true;
        }
        // VisibleOnly：至少存在一个未被遮挡的可见部位
        for (const auto& tri : geom.triangles) {
            if (depth_buf->IsTriangleVisible(vp, tri)) {
                return true;
            }
        }
        for (const auto& seg : geom.lines) {
            if (depth_buf->IsLineVisible(vp, seg)) {
                return true;
            }
        }
        for (const auto& pt : geom.points) {
            if (depth_buf->IsPointVisible(vp, pt)) {
                return true;
            }
        }
        return false;
    }

    // Intersect：任意组成图元与子视锥相交（并在 VisibleOnly 模式下至少有可见部位）
    for (const auto& tri : geom.triangles) {
        if (!ClipTriangleToSubFrustum(vp, tri, box).empty()) {
            if (depth_buf == nullptr || depth_buf->IsTriangleVisible(vp, tri)) {
                return true;
            }
        }
    }
    for (const auto& seg : geom.lines) {
        ClipVec4f c0;
        ClipVec4f c1;
        if (ClipLineSegmentToSubFrustum(vp, seg, box, c0, c1)) {
            if (depth_buf == nullptr || depth_buf->IsLineVisible(vp, seg)) {
                return true;
            }
        }
    }
    for (const auto& pt : geom.points) {
        if (WorldPointInsideBox(vp, pt.pos, box)) {
            if (depth_buf == nullptr || depth_buf->IsPointVisible(vp, pt)) {
                return true;
            }
        }
    }
    return false;
}

}  // namespace

CoreMat4f ComputeCoreViewProjectionMatrix(const CameraState& camera,
                                          float viewport_width,
                                          float viewport_height) {
    const float aspect = (viewport_height > 1.0f) ? (viewport_width / viewport_height) : 1.0f;

    CoreMat4f projection;
    if (camera.view_mode == CameraViewMode::Perspective) {
        projection = MakePerspective(
            static_cast<float>(camera.fov_deg),
            aspect,
            CORE_CAMERA_NEAR_PLANE,
            CORE_CAMERA_FAR_PLANE
        );
    } else {
        const float half_height = static_cast<float>(camera.distance) *
                                  std::tan(0.5f * static_cast<float>(camera.fov_deg) * CORE_DEG_TO_RAD);
        const float half_width = half_height * aspect;
        projection = MakeOrtho(
            -half_width,
            half_width,
            -half_height,
            half_height,
            CORE_CAMERA_NEAR_PLANE,
            CORE_ORTHO_FAR_PLANE
        );
    }

    const float yaw_rad = static_cast<float>(camera.yaw_deg) * CORE_DEG_TO_RAD;
    const PickVec3f target{
        static_cast<float>(camera.target_x),
        static_cast<float>(camera.target_y),
        static_cast<float>(camera.target_z)
    };

    PickVec3f eye;
    PickVec3f up{0.0f, 0.0f, 1.0f};
    if (camera.view_mode == CameraViewMode::TopOrtho) {
        eye = target + PickVec3f{0.0f, 0.0f, CORE_ORTHO_EYE_OFFSET};
        up = {-std::cos(yaw_rad), -std::sin(yaw_rad), 0.0f};
    } else if (camera.view_mode == CameraViewMode::SideOrtho) {
        eye = target + PickVec3f{
            CORE_ORTHO_EYE_OFFSET * std::cos(yaw_rad),
            CORE_ORTHO_EYE_OFFSET * std::sin(yaw_rad),
            0.0f
        };
    } else {
        const float pitch_rad = static_cast<float>(camera.pitch_deg) * CORE_DEG_TO_RAD;
        const float dist = static_cast<float>(camera.distance);
        const float cos_pitch = std::cos(pitch_rad);
        eye = target + PickVec3f{
            dist * cos_pitch * std::cos(yaw_rad),
            dist * cos_pitch * std::sin(yaw_rad),
            dist * std::sin(pitch_rad)
        };
    }

    const CoreMat4f view = MakeLookAt(eye, target, up);
    return MulMat4(projection, view);
}

BoxSelectionResult ExecuteBoxSelection(
    const WorldSnapshot& snapshot,
    const std::vector<RendererConfigPtr>& renderers,
    CoordFrame coord_frame,
    const CameraState& camera,
    const ScreenSelectionBox& box,
    const SelectionOptions& options,
    size_t max_item_cards) {
    BoxSelectionResult result;
    result.snapshot_ts_ms = snapshot.timestamp_ms;
    result.highlight_snapshot.highlight_style = options.highlight_style;

    if (!snapshot.valid) {
        return result;
    }

    const float vw = static_cast<float>(std::max(1.0, box.viewport_width));
    const float vh = static_cast<float>(std::max(1.0, box.viewport_height));

    SubFrustumNdc ndc_box;
    ndc_box.is_perspective = (camera.view_mode == CameraViewMode::Perspective);
    int box_px_w = 128;
    int box_px_h = 128;

    if (box.use_ndc) {
        ndc_box.x_min = static_cast<float>(std::clamp(std::min(box.x0, box.x1), -1.0, 1.0));
        ndc_box.x_max = static_cast<float>(std::clamp(std::max(box.x0, box.x1), -1.0, 1.0));
        ndc_box.y_min = static_cast<float>(std::clamp(std::min(box.y0, box.y1), -1.0, 1.0));
        ndc_box.y_max = static_cast<float>(std::clamp(std::max(box.y0, box.y1), -1.0, 1.0));
        box_px_w = static_cast<int>(std::ceil(0.5f * (ndc_box.x_max - ndc_box.x_min) * vw));
        box_px_h = static_cast<int>(std::ceil(0.5f * (ndc_box.y_max - ndc_box.y_min) * vh));
    } else {
        const double rx_min = std::clamp(std::min(box.x0, box.x1), 0.0, static_cast<double>(vw));
        const double rx_max = std::clamp(std::max(box.x0, box.x1), 0.0, static_cast<double>(vw));
        const double ry_min = std::clamp(std::min(box.y0, box.y1), 0.0, static_cast<double>(vh));
        const double ry_max = std::clamp(std::max(box.y0, box.y1), 0.0, static_cast<double>(vh));

        ndc_box.x_min = static_cast<float>(2.0 * (rx_min / static_cast<double>(vw)) - 1.0);
        ndc_box.x_max = static_cast<float>(2.0 * (rx_max / static_cast<double>(vw)) - 1.0);
        // QML 屏幕坐标 Y 向下，转换为 OpenGL NDC Y 向上
        ndc_box.y_min = static_cast<float>(1.0 - 2.0 * (ry_max / static_cast<double>(vh)));
        ndc_box.y_max = static_cast<float>(1.0 - 2.0 * (ry_min / static_cast<double>(vh)));
        box_px_w = static_cast<int>(std::ceil(rx_max - rx_min));
        box_px_h = static_cast<int>(std::ceil(ry_max - ry_min));
    }

    if (ndc_box.x_max - ndc_box.x_min < 1e-6f || ndc_box.y_max - ndc_box.y_min < 1e-6f) {
        return result;
    }

    const CoreMat4f vp = ComputeCoreViewProjectionMatrix(camera, vw, vh);
    const bool visible_only = (options.occlusion == SelectionOcclusion::VisibleOnly);
    PickableScene scene = BuildPickableScene(
        snapshot, renderers, coord_frame, options.granularity, visible_only
    );

    std::unique_ptr<SoftwareDepthBuffer> depth_buf;
    if (visible_only) {
        const int max_dim = std::max(box_px_w, box_px_h);
        int buf_w = std::max(16, box_px_w);
        int buf_h = std::max(16, box_px_h);
        if (max_dim > 256) {
            const float scale = 256.0f / static_cast<float>(max_dim);
            buf_w = std::max(16, static_cast<int>(std::lround(static_cast<float>(box_px_w) * scale)));
            buf_h = std::max(16, static_cast<int>(std::lround(static_cast<float>(box_px_h) * scale)));
        }
        depth_buf = std::make_unique<SoftwareDepthBuffer>(ndc_box, buf_w, buf_h);
        for (const auto& tri : scene.occluder_triangles) {
            depth_buf->RasterizeOccluderTriangle(vp, tri);
        }
        for (const auto& pt : scene.occluder_points) {
            depth_buf->RasterizeOccluderPoint(vp, pt);
        }
    }

    // 1. 判定对象级实体与非点云元素级实体（Arrow / Ray / RobotCircle / RobotCylinder 等）
    for (auto& entity : scene.entities) {
        if (!TestGeometryMatchesBox(
                entity.geometry, vp, ndc_box, options.containment, depth_buf.get())) {
            continue;
        }
        ++result.total_matched_count;

        if (entity.geometry.bounds.valid) {
            result.highlight_snapshot.item_bounds.push_back(entity.geometry.bounds);
        }
        result.highlight_snapshot.points.insert(
            result.highlight_snapshot.points.end(),
            entity.geometry.points.begin(),
            entity.geometry.points.end()
        );
        result.highlight_snapshot.lines.insert(
            result.highlight_snapshot.lines.end(),
            entity.geometry.lines.begin(),
            entity.geometry.lines.end()
        );
        result.highlight_snapshot.triangles.insert(
            result.highlight_snapshot.triangles.end(),
            entity.geometry.triangles.begin(),
            entity.geometry.triangles.end()
        );

        if (result.items.size() < max_item_cards) {
            result.items.push_back(std::move(entity));
        }
    }

    // 2. 判定元素级点云点（延迟物化卡片，但全部命中点均加入 3D 高亮快照）
    for (const auto& group : scene.element_point_groups) {
        if (!AabbMaybeIntersectsSubFrustum(vp, group.bounds, ndc_box)) {
            continue;
        }
        for (size_t i = 0; i < group.world_points.size(); ++i) {
            const auto& wp = group.world_points[i];
            if (!WorldPointInsideBox(vp, wp.pos, ndc_box)) {
                continue;
            }
            if (depth_buf != nullptr && !depth_buf->IsPointVisible(vp, wp)) {
                continue;
            }
            ++result.total_matched_count;
            result.highlight_snapshot.points.push_back(wp);

            if (result.items.size() < max_item_cards) {
                SelectedItem pt_item = MaterializePointSelectedItem(scene.next_pick_id++, group, i);
                if (pt_item.geometry.bounds.valid) {
                    result.highlight_snapshot.item_bounds.push_back(pt_item.geometry.bounds);
                }
                result.items.push_back(std::move(pt_item));
            }
        }
    }

    return result;
}

}  // namespace robot_replay
