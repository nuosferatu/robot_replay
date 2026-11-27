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

inline QVector3D ComputeCameraEye(const CameraState& camera) {
    const float yaw_rad = static_cast<float>(camera.yaw_deg) * DEG_TO_RAD;
    const float pitch_rad = static_cast<float>(camera.pitch_deg) * DEG_TO_RAD;
    const float dist = static_cast<float>(camera.distance);

    const float cos_pitch = std::cos(pitch_rad);
    const float offset_x = dist * cos_pitch * std::cos(yaw_rad);
    const float offset_y = dist * cos_pitch * std::sin(yaw_rad);
    const float offset_z = dist * std::sin(pitch_rad);

    return QVector3D(
        static_cast<float>(camera.target_x) + offset_x,
        static_cast<float>(camera.target_y) + offset_y,
        static_cast<float>(camera.target_z) + offset_z
    );
}

inline QMatrix4x4 ComputeViewProjectionMatrix(const CameraState& camera,
                                              float viewport_width,
                                              float viewport_height) {
    const float aspect = (viewport_height > 1.0f)
                             ? (viewport_width / viewport_height)
                             : 1.0f;

    QMatrix4x4 projection;
    projection.perspective(
        static_cast<float>(camera.fov_deg),
        aspect,
        CAMERA_NEAR_PLANE,
        CAMERA_FAR_PLANE
    );

    const QVector3D eye = ComputeCameraEye(camera);
    const QVector3D target(
        static_cast<float>(camera.target_x),
        static_cast<float>(camera.target_y),
        static_cast<float>(camera.target_z)
    );
    const QVector3D world_up(0.0f, 0.0f, 1.0f);

    QMatrix4x4 view;
    view.lookAt(eye, target, world_up);

    return projection * view;
}

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_RENDER_CAMERA_MATH_H_
