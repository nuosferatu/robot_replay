#ifndef ROBOT_REPLAY_RENDER_CAMERA_MATH_H_
#define ROBOT_REPLAY_RENDER_CAMERA_MATH_H_

#include <cmath>

#include <QMatrix4x4>
#include <QVector3D>

#include "core/state/app_state.h"

namespace robot_replay {

constexpr float DEG_TO_RAD = 0.017453292519943295f;
constexpr float CAMERA_NEAR_PLANE = 0.1f;
constexpr float CAMERA_FAR_PLANE = 1000.0f;
constexpr float ORTHO_EYE_OFFSET = 500.0f;
constexpr float ORTHO_FAR_PLANE = 1500.0f;

inline QVector3D ComputeCameraEye(const CameraState& camera) {
    const float yaw_rad = static_cast<float>(camera.yaw_deg) * DEG_TO_RAD;
    const QVector3D target(
        static_cast<float>(camera.target_x),
        static_cast<float>(camera.target_y),
        static_cast<float>(camera.target_z)
    );

    if (camera.view_mode == CameraViewMode::TopOrtho) {
        return target + QVector3D(0.0f, 0.0f, ORTHO_EYE_OFFSET);
    }
    if (camera.view_mode == CameraViewMode::SideOrtho) {
        return target + QVector3D(
            ORTHO_EYE_OFFSET * std::cos(yaw_rad),
            ORTHO_EYE_OFFSET * std::sin(yaw_rad),
            0.0f
        );
    }

    const float pitch_rad = static_cast<float>(camera.pitch_deg) * DEG_TO_RAD;
    const float dist = static_cast<float>(camera.distance);

    const float cos_pitch = std::cos(pitch_rad);
    const float offset_x = dist * cos_pitch * std::cos(yaw_rad);
    const float offset_y = dist * cos_pitch * std::sin(yaw_rad);
    const float offset_z = dist * std::sin(pitch_rad);

    return target + QVector3D(offset_x, offset_y, offset_z);
}

inline QVector3D ComputeCameraUp(const CameraState& camera) {
    if (camera.view_mode == CameraViewMode::TopOrtho) {
        // 俯视正交下令屏幕“上方向”与透视视角的水平前方向 (-cos(yaw), -sin(yaw), 0) 完全一致，
        // 确保透视/俯视/侧视切换时 X/Y 轴朝向零跳变且保持相对一致
        const float yaw_rad = static_cast<float>(camera.yaw_deg) * DEG_TO_RAD;
        return QVector3D(-std::cos(yaw_rad), -std::sin(yaw_rad), 0.0f);
    }
    return QVector3D(0.0f, 0.0f, 1.0f);
}

// 计算当前相机的屏幕右方向与屏幕上方单位向量（用于 3D 朝向相机文本等 Billboard 渲染）
inline void ComputeCameraBasis(const CameraState& camera,
                               QVector3D& out_right,
                               QVector3D& out_up) {
    const QVector3D eye = ComputeCameraEye(camera);
    const QVector3D target(
        static_cast<float>(camera.target_x),
        static_cast<float>(camera.target_y),
        static_cast<float>(camera.target_z)
    );
    const QVector3D world_up = ComputeCameraUp(camera);
    const QVector3D forward = (target - eye).normalized();
    out_right = QVector3D::crossProduct(forward, world_up).normalized();
    out_up = QVector3D::crossProduct(out_right, forward).normalized();
}

inline QMatrix4x4 ComputeViewProjectionMatrix(const CameraState& camera,
                                              float viewport_width,
                                              float viewport_height) {
    const float aspect = (viewport_height > 1.0f)
                             ? (viewport_width / viewport_height)
                             : 1.0f;

    QMatrix4x4 projection;
    if (camera.view_mode == CameraViewMode::Perspective) {
        projection.perspective(
            static_cast<float>(camera.fov_deg),
            aspect,
            CAMERA_NEAR_PLANE,
            CAMERA_FAR_PLANE
        );
    } else {
        // 以焦点平面处的透视可见高度作为正交视口高度，保证透视与正交视图之间缩放比例严格一致
        const float half_height = static_cast<float>(camera.distance) *
                                  std::tan(0.5f * static_cast<float>(camera.fov_deg) * DEG_TO_RAD);
        const float half_width = half_height * aspect;
        projection.ortho(
            -half_width,
            half_width,
            -half_height,
            half_height,
            CAMERA_NEAR_PLANE,
            ORTHO_FAR_PLANE
        );
    }

    const QVector3D eye = ComputeCameraEye(camera);
    const QVector3D target(
        static_cast<float>(camera.target_x),
        static_cast<float>(camera.target_y),
        static_cast<float>(camera.target_z)
    );
    const QVector3D up = ComputeCameraUp(camera);

    QMatrix4x4 view;
    view.lookAt(eye, target, up);

    return projection * view;
}

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_RENDER_CAMERA_MATH_H_
