#include "rpc/algo_message_codec.h"

#include <algorithm>
#include <type_traits>

namespace robot_replay::rpc {

namespace {

template <typename TMarker>
void EncodeAlgoMarkerMeta(const TMarker& m, MarkerPrimitive* dst) {
    if (m.color.has_value()) {
        auto* c = dst->mutable_color();
        c->set_r(m.color->r);
        c->set_g(m.color->g);
        c->set_b(m.color->b);
        c->set_a(m.color->a);
    }
    if (m.alpha.has_value()) {
        dst->set_override_alpha(true);
        dst->set_alpha(*m.alpha);
    }
    if (!m.ns.empty()) {
        dst->set_ns(m.ns);
    }
    if (m.id != 0) {
        dst->set_id(m.id);
    }
}

void DecodeAlgoMarkerMeta(const MarkerPrimitive& src, algo::MarkerPrimitive& dst) {
    std::visit(
        [&src](auto& m) {
            if (src.has_color()) {
                m.color = algo::ColorRGBA{
                    src.color().r(), src.color().g(), src.color().b(), src.color().a()
                };
            }
            if (src.override_alpha()) {
                m.alpha = src.alpha();
            }
            m.ns = src.ns();
            m.id = src.id();
        },
        dst
    );
}

void EncodeAlgoMarkerPrimitive(const algo::MarkerPrimitive& src, MarkerPrimitive* dst) {
    std::visit(
        [dst](const auto& m) {
            using T = std::decay_t<decltype(m)>;
            EncodeAlgoMarkerMeta(m, dst);
            if constexpr (std::is_same_v<T, algo::MarkerRect2D>) {
                auto* out = dst->mutable_rect_2d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_width(m.width);
                out->set_height(m.height);
                out->set_yaw_rad(m.yaw_rad);
            } else if constexpr (std::is_same_v<T, algo::MarkerCircle2D>) {
                auto* out = dst->mutable_circle_2d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_radius(m.radius);
            } else if constexpr (std::is_same_v<T, algo::MarkerLine2D>) {
                auto* out = dst->mutable_line_2d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
            } else if constexpr (std::is_same_v<T, algo::MarkerArrow2D>) {
                auto* out = dst->mutable_arrow_2d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
            } else if constexpr (std::is_same_v<T, algo::MarkerText2D>) {
                auto* out = dst->mutable_text_2d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_height(m.height);
                out->set_yaw_rad(m.yaw_rad);
                out->set_text(m.text);
            } else if constexpr (std::is_same_v<T, algo::MarkerTriangle2D>) {
                auto* out = dst->mutable_triangle_2d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_x2(m.x2);
                out->set_y2(m.y2);
            } else if constexpr (std::is_same_v<T, algo::MarkerPolygon2D>) {
                auto* out = dst->mutable_polygon_2d();
                out->mutable_vertices()->Reserve(static_cast<int>(m.vertices.size()));
                for (const auto& v : m.vertices) {
                    auto* p = out->add_vertices();
                    p->set_x(v.x);
                    p->set_y(v.y);
                }
            } else if constexpr (std::is_same_v<T, algo::MarkerSphere3D>) {
                auto* out = dst->mutable_sphere_3d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_z(m.z);
                out->set_radius(m.radius);
            } else if constexpr (std::is_same_v<T, algo::MarkerCube3D>) {
                auto* out = dst->mutable_cube_3d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_z(m.z);
                out->set_size_x(m.size_x);
                out->set_size_y(m.size_y);
                out->set_size_z(m.size_z);
                out->set_roll_rad(m.roll_rad);
                out->set_pitch_rad(m.pitch_rad);
                out->set_yaw_rad(m.yaw_rad);
                out->set_use_quaternion(m.use_quaternion);
                out->set_qx(m.qx);
                out->set_qy(m.qy);
                out->set_qz(m.qz);
                out->set_qw(m.qw);
            } else if constexpr (std::is_same_v<T, algo::MarkerCone3D>) {
                auto* out = dst->mutable_cone_3d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_z0(m.z0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_z1(m.z1);
                out->set_base_radius(m.base_radius);
            } else if constexpr (std::is_same_v<T, algo::MarkerCylinder3D>) {
                auto* out = dst->mutable_cylinder_3d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_z0(m.z0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_z1(m.z1);
                out->set_radius(m.radius);
            } else if constexpr (std::is_same_v<T, algo::MarkerLine3D>) {
                auto* out = dst->mutable_line_3d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_z0(m.z0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_z1(m.z1);
            } else if constexpr (std::is_same_v<T, algo::MarkerArrow3D>) {
                auto* out = dst->mutable_arrow_3d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_z0(m.z0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_z1(m.z1);
            } else if constexpr (std::is_same_v<T, algo::MarkerText3D>) {
                auto* out = dst->mutable_text_3d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_z(m.z);
                out->set_height(m.height);
                out->set_text(m.text);
            } else if constexpr (std::is_same_v<T, algo::MarkerPolygon3D>) {
                auto* out = dst->mutable_polygon_3d();
                out->mutable_vertices()->Reserve(static_cast<int>(m.vertices.size()));
                for (const auto& v : m.vertices) {
                    auto* p = out->add_vertices();
                    p->set_x(v.x);
                    p->set_y(v.y);
                    p->set_z(v.z);
                }
            }
        },
        src
    );
}

bool DecodeAlgoMarkerPrimitive(const MarkerPrimitive& src, algo::MarkerPrimitive& dst) {
    bool ok = false;
    switch (src.primitive_case()) {
        case MarkerPrimitive::kRect2D: {
            const auto& m = src.rect_2d();
            algo::MarkerRect2D v;
            v.x = m.x();
            v.y = m.y();
            v.width = m.width();
            v.height = m.height();
            v.yaw_rad = m.yaw_rad();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kCircle2D: {
            const auto& m = src.circle_2d();
            algo::MarkerCircle2D v;
            v.x = m.x();
            v.y = m.y();
            v.radius = m.radius();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kLine2D: {
            const auto& m = src.line_2d();
            algo::MarkerLine2D v;
            v.x0 = m.x0();
            v.y0 = m.y0();
            v.x1 = m.x1();
            v.y1 = m.y1();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kArrow2D: {
            const auto& m = src.arrow_2d();
            algo::MarkerArrow2D v;
            v.x0 = m.x0();
            v.y0 = m.y0();
            v.x1 = m.x1();
            v.y1 = m.y1();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kText2D: {
            const auto& m = src.text_2d();
            algo::MarkerText2D v;
            v.x = m.x();
            v.y = m.y();
            v.height = m.height();
            v.yaw_rad = m.yaw_rad();
            v.text = m.text();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kTriangle2D: {
            const auto& m = src.triangle_2d();
            algo::MarkerTriangle2D v;
            v.x0 = m.x0();
            v.y0 = m.y0();
            v.x1 = m.x1();
            v.y1 = m.y1();
            v.x2 = m.x2();
            v.y2 = m.y2();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kPolygon2D: {
            const auto& m = src.polygon_2d();
            algo::MarkerPolygon2D poly;
            poly.vertices.reserve(static_cast<size_t>(m.vertices_size()));
            for (const auto& v : m.vertices()) {
                poly.vertices.push_back(algo::MarkerPoint2d{v.x(), v.y()});
            }
            dst = std::move(poly);
            ok = true;
            break;
        }
        case MarkerPrimitive::kSphere3D: {
            const auto& m = src.sphere_3d();
            algo::MarkerSphere3D v;
            v.x = m.x();
            v.y = m.y();
            v.z = m.z();
            v.radius = m.radius();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kCube3D: {
            const auto& m = src.cube_3d();
            algo::MarkerCube3D cube;
            cube.x = m.x();
            cube.y = m.y();
            cube.z = m.z();
            cube.size_x = m.size_x();
            cube.size_y = m.size_y();
            cube.size_z = m.size_z();
            cube.roll_rad = m.roll_rad();
            cube.pitch_rad = m.pitch_rad();
            cube.yaw_rad = m.yaw_rad();
            cube.use_quaternion = m.use_quaternion();
            cube.qx = m.qx();
            cube.qy = m.qy();
            cube.qz = m.qz();
            cube.qw = (m.use_quaternion() || m.qw() != 0.0) ? m.qw() : 1.0;
            dst = std::move(cube);
            ok = true;
            break;
        }
        case MarkerPrimitive::kCone3D: {
            const auto& m = src.cone_3d();
            algo::MarkerCone3D v;
            v.x0 = m.x0();
            v.y0 = m.y0();
            v.z0 = m.z0();
            v.x1 = m.x1();
            v.y1 = m.y1();
            v.z1 = m.z1();
            v.base_radius = m.base_radius();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kCylinder3D: {
            const auto& m = src.cylinder_3d();
            algo::MarkerCylinder3D v;
            v.x0 = m.x0();
            v.y0 = m.y0();
            v.z0 = m.z0();
            v.x1 = m.x1();
            v.y1 = m.y1();
            v.z1 = m.z1();
            v.radius = m.radius();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kLine3D: {
            const auto& m = src.line_3d();
            algo::MarkerLine3D v;
            v.x0 = m.x0();
            v.y0 = m.y0();
            v.z0 = m.z0();
            v.x1 = m.x1();
            v.y1 = m.y1();
            v.z1 = m.z1();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kArrow3D: {
            const auto& m = src.arrow_3d();
            algo::MarkerArrow3D v;
            v.x0 = m.x0();
            v.y0 = m.y0();
            v.z0 = m.z0();
            v.x1 = m.x1();
            v.y1 = m.y1();
            v.z1 = m.z1();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kText3D: {
            const auto& m = src.text_3d();
            algo::MarkerText3D v;
            v.x = m.x();
            v.y = m.y();
            v.z = m.z();
            v.height = m.height();
            v.text = m.text();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kPolygon3D: {
            const auto& m = src.polygon_3d();
            algo::MarkerPolygon3D poly;
            poly.vertices.reserve(static_cast<size_t>(m.vertices_size()));
            for (const auto& v : m.vertices()) {
                poly.vertices.push_back(algo::MarkerPoint3d{v.x(), v.y(), v.z()});
            }
            dst = std::move(poly);
            ok = true;
            break;
        }
        case MarkerPrimitive::PRIMITIVE_NOT_SET:
            return false;
    }
    if (ok) {
        DecodeAlgoMarkerMeta(src, dst);
    }
    return ok;
}

}  // namespace

DataType ToProtoDataType(algo::DataType type) {
    switch (type) {
        case algo::DataType::PointCloud3D:
            return DATA_TYPE_POINT_CLOUD_3D;
        case algo::DataType::MultiTofPoints:
            return DATA_TYPE_MULTI_TOF_POINTS;
        case algo::DataType::StereoPoints:
            return DATA_TYPE_STEREO_POINTS;
        case algo::DataType::MultiLaser:
            return DATA_TYPE_MULTI_LASER;
        case algo::DataType::Pose2D:
            return DATA_TYPE_POSE_2D;
        case algo::DataType::Pose3D:
            return DATA_TYPE_POSE_3D;
        case algo::DataType::GyroOdo:
            return DATA_TYPE_GYRO_ODO;
        case algo::DataType::TextLog:
            return DATA_TYPE_TEXT_LOG;
        case algo::DataType::Details:
            return DATA_TYPE_DETAILS;
        case algo::DataType::Images:
            return DATA_TYPE_IMAGES;
        case algo::DataType::Path:
            return DATA_TYPE_PATH;
        case algo::DataType::MarkerArray:
            return DATA_TYPE_MARKER_ARRAY;
        case algo::DataType::OccupancyMap3D:
            return DATA_TYPE_OCCUPANCY_MAP_3D;
        case algo::DataType::Unknown:
            return DATA_TYPE_UNKNOWN;
    }
    return DATA_TYPE_UNKNOWN;
}

algo::DataType FromProtoDataType(DataType type) {
    switch (type) {
        case DATA_TYPE_POINT_CLOUD_3D:
            return algo::DataType::PointCloud3D;
        case DATA_TYPE_MULTI_TOF_POINTS:
            return algo::DataType::MultiTofPoints;
        case DATA_TYPE_STEREO_POINTS:
            return algo::DataType::StereoPoints;
        case DATA_TYPE_MULTI_LASER:
            return algo::DataType::MultiLaser;
        case DATA_TYPE_POSE_2D:
            return algo::DataType::Pose2D;
        case DATA_TYPE_POSE_3D:
            return algo::DataType::Pose3D;
        case DATA_TYPE_GYRO_ODO:
            return algo::DataType::GyroOdo;
        case DATA_TYPE_TEXT_LOG:
            return algo::DataType::TextLog;
        case DATA_TYPE_DETAILS:
            return algo::DataType::Details;
        case DATA_TYPE_IMAGES:
            return algo::DataType::Images;
        case DATA_TYPE_PATH:
            return algo::DataType::Path;
        case DATA_TYPE_MARKER_ARRAY:
            return algo::DataType::MarkerArray;
        case DATA_TYPE_OCCUPANCY_MAP_3D:
            return algo::DataType::OccupancyMap3D;
        default:
            return algo::DataType::Unknown;
    }
}

bool EncodeAlgoMessage(const algo::AlgoMessage& message,
                       const std::string& session_id,
                       uint64_t seq,
                       DataEnvelope& out_envelope) {
    out_envelope.Clear();
    out_envelope.set_session_id(session_id);
    out_envelope.set_seq(seq);
    out_envelope.set_topic(message.topic);
    out_envelope.set_data_type(ToProtoDataType(message.data_type));
    out_envelope.set_data_ts_ms(message.data_ts_ms);
    out_envelope.set_arrival_ts_ms(message.arrival_ts_ms);
    if (!message.frame_id.empty()) {
        out_envelope.set_frame_id(message.frame_id);
    }

    if (const auto* cloud = std::get_if<algo::PointCloud3D>(&message.payload)) {
        auto* dst = out_envelope.mutable_point_cloud_3d();
        dst->mutable_points()->Reserve(static_cast<int>(cloud->points.size()));
        for (const auto& pt : cloud->points) {
            auto* p = dst->add_points();
            p->set_x(pt.x);
            p->set_y(pt.y);
            p->set_z(pt.z);
            p->set_intensity(pt.intensity);
        }
        return true;
    }

    if (const auto* multi_tof = std::get_if<algo::MultiTofPoints>(&message.payload)) {
        auto* dst = out_envelope.mutable_multi_tof_points();
        for (const auto& sub : multi_tof->sub_clouds) {
            auto* dst_sub = dst->add_sub_clouds();
            dst_sub->set_sensor_id(sub.sensor_id);
            dst_sub->set_exposure(sub.exposure);
            dst_sub->set_expose_time(sub.expose_time);
            dst_sub->set_frame_timestamp_ms(sub.frame_timestamp_ms);
            dst_sub->mutable_points()->Reserve(static_cast<int>(sub.points.size()));
            for (const auto& pt : sub.points) {
                auto* p = dst_sub->add_points();
                p->set_x(pt.x);
                p->set_y(pt.y);
                p->set_z(pt.z);
                p->set_amplitude(pt.amplitude);
                p->set_row(pt.row);
                p->set_col(pt.col);
                p->set_confidence(pt.confidence);
                p->set_flag(pt.flag);
            }
        }
        return true;
    }

    if (const auto* stereo = std::get_if<algo::StereoPoints>(&message.payload)) {
        auto* dst = out_envelope.mutable_stereo_points();
        dst->set_slam_pose_x(stereo->slam_pose_x);
        dst->set_slam_pose_y(stereo->slam_pose_y);
        dst->set_slam_pose_yaw_rad(stereo->slam_pose_yaw_rad);
        dst->set_odom_pose_x(stereo->odom_pose_x);
        dst->set_odom_pose_y(stereo->odom_pose_y);
        dst->set_odom_pose_yaw_rad(stereo->odom_pose_yaw_rad);
        dst->set_yaw_speed(stereo->yaw_speed);
        dst->set_sub_version(stereo->sub_version);
        dst->set_point_size(stereo->point_size);
        for (uint16_t cnt : stereo->classify_counts) {
            dst->add_classify_counts(cnt);
        }
        dst->mutable_points()->Reserve(static_cast<int>(stereo->points.size()));
        for (const auto& pt : stereo->points) {
            auto* p = dst->add_points();
            p->set_x(pt.x);
            p->set_y(pt.y);
            p->set_z(pt.z);
            p->set_correct_z(pt.correct_z);
            p->set_classify(pt.classify);
            p->set_cluster_id(pt.cluster_id);
        }
        if (stereo->cluster_info.has_value()) {
            const auto& ci = *stereo->cluster_info;
            auto* dst_ci = dst->mutable_cluster_info();
            dst_ci->set_item_version(ci.item_version);
            dst_ci->set_detection_cluster_count(ci.detection_cluster_count);
            dst_ci->set_led_on(ci.led_on);
            dst_ci->set_version(ci.version);
            for (const auto& c : ci.clusters) {
                auto* dst_c = dst_ci->add_clusters();
                dst_c->set_classify(c.classify);
                dst_c->set_object_class(c.object_class);
                dst_c->set_room_class(c.room_class);
                dst_c->set_corners_valid(c.corners_valid);
                dst_c->set_begin_index(c.begin_index);
                dst_c->set_point_count(c.point_count);
                for (int16_t v : c.detection_box) {
                    dst_c->add_detection_box(v);
                }
                dst_c->set_confidence(c.confidence);
                for (int16_t v : c.pixel_range) {
                    dst_c->add_pixel_range(v);
                }
                for (const auto& corner : c.corners) {
                    auto* p = dst_c->add_corners();
                    p->set_x(corner.x);
                    p->set_y(corner.y);
                    p->set_z(corner.z);
                    p->set_intensity(corner.intensity);
                }
            }
        }
        if (stereo->disparity_info.has_value()) {
            const auto& di = *stereo->disparity_info;
            auto* dst_di = dst->mutable_disparity_info();
            dst_di->set_item_version(di.item_version);
            dst_di->set_width(di.width);
            dst_di->set_height(di.height);
            dst_di->set_horizontal_offset(di.horizontal_offset);
            dst_di->set_vertical_offset(di.vertical_offset);
            dst_di->set_source_path(di.source_path);
            dst_di->set_source_offset(di.source_offset);
        }
        return true;
    }

    if (const auto* laser = std::get_if<algo::MultiLaser>(&message.payload)) {
        auto* dst = out_envelope.mutable_multi_laser();
        dst->set_id(laser->id);
        dst->set_max_range(laser->max_range);
        for (const auto& scan : laser->scans) {
            auto* dst_scan = dst->add_scans();
            dst_scan->mutable_beams()->Reserve(static_cast<int>(scan.size()));
            for (const auto& beam : scan) {
                auto* b = dst_scan->add_beams();
                b->set_rho(beam.rho);
                b->set_theta(beam.theta);
                b->set_intensity(beam.intensity);
                b->set_flag(beam.flag);
            }
        }
        return true;
    }

    if (const auto* pose2d = std::get_if<algo::Pose2D>(&message.payload)) {
        auto* dst = out_envelope.mutable_pose_2d();
        dst->set_x(pose2d->x);
        dst->set_y(pose2d->y);
        dst->set_yaw_rad(pose2d->yaw_rad);
        return true;
    }

    if (const auto* pose3d = std::get_if<algo::Pose3D>(&message.payload)) {
        auto* dst = out_envelope.mutable_pose_3d();
        dst->set_x(pose3d->x);
        dst->set_y(pose3d->y);
        dst->set_z(pose3d->z);
        dst->set_qx(pose3d->qx);
        dst->set_qy(pose3d->qy);
        dst->set_qz(pose3d->qz);
        dst->set_qw(pose3d->qw);
        return true;
    }

    if (const auto* gyro = std::get_if<algo::GyroOdo>(&message.payload)) {
        auto* dst = out_envelope.mutable_gyro_odo();
        auto set_pose2d = [](Pose2DPayload* p, const algo::Pose2D& src) {
            p->set_x(src.x);
            p->set_y(src.y);
            p->set_yaw_rad(src.yaw_rad);
        };
        auto set_vec3 = [](Vec3d* v, const algo::Vec3d& src) {
            v->set_x(src.x);
            v->set_y(src.y);
            v->set_z(src.z);
        };
        set_pose2d(dst->mutable_pose(), gyro->pose);
        set_pose2d(dst->mutable_odo_gyro_pose(), gyro->odo_gyro_pose);
        set_pose2d(dst->mutable_revised_pose(), gyro->revised_pose);
        set_vec3(dst->mutable_acceleration(), gyro->acceleration);
        set_vec3(dst->mutable_euler(), gyro->euler);
        set_vec3(dst->mutable_angular_vel(), gyro->angular_vel);
        dst->set_actual_v(gyro->actual_v);
        dst->set_actual_w(gyro->actual_w);
        dst->set_desired_v(gyro->desired_v);
        dst->set_desired_w(gyro->desired_w);
        dst->set_wheel_left(gyro->wheel_left);
        dst->set_wheel_right(gyro->wheel_right);
        dst->set_mcu_timestamp(gyro->mcu_timestamp);
        dst->set_current_left(gyro->current_left);
        dst->set_current_right(gyro->current_right);
        if (gyro->mouse.has_value()) {
            const auto& m = *gyro->mouse;
            auto* dst_m = dst->mutable_mouse();
            dst_m->set_x(m.x);
            dst_m->set_y(m.y);
            dst_m->set_image_quality(m.image_quality);
            dst_m->set_shutter(m.shutter);
            dst_m->set_lt_src(m.lt_src);
            dst_m->set_init_ok(m.init_ok);
            dst_m->set_frame_avg(m.frame_avg);
            dst_m->set_qrd(m.qrd);
            dst_m->set_dirty(m.dirty);
            dst_m->set_mouse_valid_cnt(m.mouse_valid_cnt);
        }
        return true;
    }

    if (const auto* text_log = std::get_if<algo::TextLog>(&message.payload)) {
        auto* dst = out_envelope.mutable_text_log();
        dst->set_tag(text_log->tag);
        dst->set_content(text_log->content);
        for (const auto& [k, v] : text_log->fields) {
            (*dst->mutable_fields())[k] = v;
        }
        return true;
    }

    if (const auto* details = std::get_if<algo::Details>(&message.payload)) {
        auto* dst = out_envelope.mutable_details();
        for (const auto& [k, v] : details->entries) {
            auto* e = dst->add_entries();
            e->set_key(k);
            e->set_value(v);
        }
        return true;
    }

    if (const auto* images = std::get_if<algo::Images>(&message.payload)) {
        auto* dst = out_envelope.mutable_images();
        for (const auto& [k, path] : images->items) {
            auto* item = dst->add_items();
            item->set_key(k);
            item->set_path(path);
        }
        return true;
    }

    if (const auto* path = std::get_if<algo::Path>(&message.payload)) {
        auto* dst = out_envelope.mutable_path();
        for (const auto& sp : path->paths) {
            auto* dst_sp = dst->add_paths();
            dst_sp->set_track_id(sp.track_id);
            if (!sp.label.empty()) {
                dst_sp->set_label(sp.label);
            }
            if (sp.color.has_value()) {
                auto* c = dst_sp->mutable_color();
                c->set_r(sp.color->r);
                c->set_g(sp.color->g);
                c->set_b(sp.color->b);
                c->set_a(sp.color->a);
            }
            dst_sp->mutable_points()->Reserve(static_cast<int>(sp.points.size()));
            for (const auto& pt : sp.points) {
                auto* p = dst_sp->add_points();
                p->set_x(pt.x);
                p->set_y(pt.y);
                p->set_z(pt.z);
                p->set_dir_x(pt.dir_x);
                p->set_dir_y(pt.dir_y);
                p->set_dir_z(pt.dir_z);
            }
        }
        return true;
    }

    if (const auto* marker_array = std::get_if<algo::MarkerArray>(&message.payload)) {
        auto* dst = out_envelope.mutable_marker_array();
        dst->mutable_markers()->Reserve(static_cast<int>(marker_array->markers.size()));
        for (const auto& prim : marker_array->markers) {
            EncodeAlgoMarkerPrimitive(prim, dst->add_markers());
        }
        return true;
    }

    if (const auto* occ = std::get_if<algo::OccupancyMap3D>(&message.payload)) {
        auto* dst = out_envelope.mutable_occupancy_map_3d();
        dst->set_voxel_size_x(occ->voxel_size_x);
        dst->set_voxel_size_y(occ->voxel_size_y);
        dst->set_voxel_size_z(occ->voxel_size_z);
        const int n = static_cast<int>(occ->voxels.size());
        dst->mutable_xs()->Reserve(n);
        dst->mutable_ys()->Reserve(n);
        dst->mutable_zs()->Reserve(n);

        bool any_value = false;
        bool any_color = false;
        bool any_label = false;
        for (const auto& v : occ->voxels) {
            dst->add_xs(v.x);
            dst->add_ys(v.y);
            dst->add_zs(v.z);
            if (v.value != 1.0f) any_value = true;
            if (v.color.has_value()) any_color = true;
            if (v.label != 0U) any_label = true;
        }
        if (any_value) {
            dst->mutable_values()->Reserve(n);
            for (const auto& v : occ->voxels) {
                dst->add_values(v.value);
            }
        }
        if (any_color) {
            dst->mutable_rgba_packed()->Reserve(n);
            for (const auto& v : occ->voxels) {
                dst->add_rgba_packed(v.color.has_value() ? v.color->PackRgba32() : 0U);
            }
        }
        if (any_label) {
            dst->mutable_labels()->Reserve(n);
            for (const auto& v : occ->voxels) {
                dst->add_labels(v.label);
            }
        }
        return true;
    }

    return false;
}

bool DecodeAlgoMessage(const DataEnvelope& envelope, algo::AlgoMessage& out_message) {
    out_message = algo::AlgoMessage{};
    out_message.topic = envelope.topic();
    out_message.data_type = FromProtoDataType(envelope.data_type());
    out_message.data_ts_ms = envelope.data_ts_ms();
    out_message.arrival_ts_ms = envelope.arrival_ts_ms();
    out_message.frame_id = envelope.frame_id();

    switch (envelope.payload_case()) {
        case DataEnvelope::kPointCloud3D: {
            algo::PointCloud3D cloud;
            const auto& src = envelope.point_cloud_3d();
            cloud.points.reserve(static_cast<size_t>(src.points_size()));
            for (const auto& pt : src.points()) {
                cloud.points.push_back(algo::Point3f{pt.x(), pt.y(), pt.z(), pt.intensity()});
            }
            out_message.data_type = algo::DataType::PointCloud3D;
            out_message.payload = std::move(cloud);
            return true;
        }
        case DataEnvelope::kMultiTofPoints: {
            algo::MultiTofPoints multi_tof;
            const auto& src = envelope.multi_tof_points();
            multi_tof.sub_clouds.reserve(static_cast<size_t>(src.sub_clouds_size()));
            for (const auto& src_sub : src.sub_clouds()) {
                algo::TofSubCloud sub;
                sub.sensor_id = static_cast<uint8_t>(src_sub.sensor_id());
                sub.exposure = static_cast<uint8_t>(src_sub.exposure());
                sub.expose_time = src_sub.expose_time();
                sub.frame_timestamp_ms = src_sub.frame_timestamp_ms();
                sub.points.reserve(static_cast<size_t>(src_sub.points_size()));
                for (const auto& pt : src_sub.points()) {
                    sub.points.push_back(algo::TofPoint3D{
                        pt.x(),
                        pt.y(),
                        pt.z(),
                        static_cast<uint16_t>(pt.amplitude()),
                        static_cast<uint8_t>(pt.row()),
                        static_cast<uint8_t>(pt.col()),
                        pt.confidence(),
                        static_cast<uint8_t>(pt.flag())
                    });
                }
                multi_tof.sub_clouds.push_back(std::move(sub));
            }
            out_message.data_type = algo::DataType::MultiTofPoints;
            out_message.payload = std::move(multi_tof);
            return true;
        }
        case DataEnvelope::kStereoPoints: {
            algo::StereoPoints stereo;
            const auto& src = envelope.stereo_points();
            stereo.slam_pose_x = src.slam_pose_x();
            stereo.slam_pose_y = src.slam_pose_y();
            stereo.slam_pose_yaw_rad = src.slam_pose_yaw_rad();
            stereo.odom_pose_x = src.odom_pose_x();
            stereo.odom_pose_y = src.odom_pose_y();
            stereo.odom_pose_yaw_rad = src.odom_pose_yaw_rad();
            stereo.yaw_speed = src.yaw_speed();
            stereo.sub_version = static_cast<uint8_t>(src.sub_version());
            stereo.point_size = static_cast<uint8_t>(src.point_size());
            const int count_n = std::min(
                src.classify_counts_size(), static_cast<int>(algo::STEREO_CLASSIFY_COUNT));
            for (int i = 0; i < count_n; ++i) {
                stereo.classify_counts[static_cast<size_t>(i)] =
                    static_cast<uint16_t>(src.classify_counts(i));
            }
            stereo.points.reserve(static_cast<size_t>(src.points_size()));
            for (const auto& pt : src.points()) {
                stereo.points.push_back(algo::StereoPoint3D{
                    pt.x(),
                    pt.y(),
                    pt.z(),
                    pt.correct_z(),
                    static_cast<uint8_t>(pt.classify()),
                    pt.cluster_id()
                });
            }
            if (src.has_cluster_info()) {
                const auto& src_ci = src.cluster_info();
                algo::StereoClusterInfo ci;
                ci.item_version = static_cast<uint16_t>(src_ci.item_version());
                ci.detection_cluster_count = static_cast<uint8_t>(src_ci.detection_cluster_count());
                ci.led_on = src_ci.led_on();
                ci.version = static_cast<uint8_t>(src_ci.version());
                ci.clusters.reserve(static_cast<size_t>(src_ci.clusters_size()));
                for (const auto& src_c : src_ci.clusters()) {
                    algo::StereoCluster c;
                    c.classify = static_cast<uint8_t>(src_c.classify());
                    c.object_class = static_cast<uint8_t>(src_c.object_class());
                    c.room_class = static_cast<uint8_t>(src_c.room_class());
                    c.corners_valid = src_c.corners_valid();
                    c.begin_index = static_cast<uint16_t>(src_c.begin_index());
                    c.point_count = static_cast<uint16_t>(src_c.point_count());
                    const int db_n = std::min(src_c.detection_box_size(), 4);
                    for (int i = 0; i < db_n; ++i) {
                        c.detection_box[static_cast<size_t>(i)] =
                            static_cast<int16_t>(src_c.detection_box(i));
                    }
                    c.confidence = src_c.confidence();
                    const int pr_n = std::min(src_c.pixel_range_size(), 4);
                    for (int i = 0; i < pr_n; ++i) {
                        c.pixel_range[static_cast<size_t>(i)] =
                            static_cast<int16_t>(src_c.pixel_range(i));
                    }
                    const int cn_n = std::min(src_c.corners_size(), 4);
                    for (int i = 0; i < cn_n; ++i) {
                        const auto& p = src_c.corners(i);
                        c.corners[static_cast<size_t>(i)] =
                            algo::Point3f{p.x(), p.y(), p.z(), p.intensity()};
                    }
                    ci.clusters.push_back(std::move(c));
                }
                stereo.cluster_info = std::move(ci);
            }
            if (src.has_disparity_info()) {
                const auto& src_di = src.disparity_info();
                algo::StereoDisparityMeta di;
                di.item_version = static_cast<uint16_t>(src_di.item_version());
                di.width = static_cast<int16_t>(src_di.width());
                di.height = static_cast<int16_t>(src_di.height());
                di.horizontal_offset = static_cast<int16_t>(src_di.horizontal_offset());
                di.vertical_offset = static_cast<int16_t>(src_di.vertical_offset());
                di.source_path = src_di.source_path();
                di.source_offset = src_di.source_offset();
                stereo.disparity_info = std::move(di);
            }
            out_message.data_type = algo::DataType::StereoPoints;
            out_message.payload = std::move(stereo);
            return true;
        }
        case DataEnvelope::kMultiLaser: {
            algo::MultiLaser laser;
            const auto& src = envelope.multi_laser();
            laser.id = src.id();
            laser.max_range = src.max_range();
            laser.scans.reserve(static_cast<size_t>(src.scans_size()));
            for (const auto& src_scan : src.scans()) {
                algo::MultiLaser::Scan scan;
                scan.reserve(static_cast<size_t>(src_scan.beams_size()));
                for (const auto& b : src_scan.beams()) {
                    scan.push_back(algo::LaserBeam{
                        b.rho(),
                        b.theta(),
                        static_cast<uint16_t>(b.intensity()),
                        static_cast<uint16_t>(b.flag())
                    });
                }
                laser.scans.push_back(std::move(scan));
            }
            out_message.data_type = algo::DataType::MultiLaser;
            out_message.payload = std::move(laser);
            return true;
        }
        case DataEnvelope::kPose2D: {
            const auto& src = envelope.pose_2d();
            out_message.data_type = algo::DataType::Pose2D;
            out_message.payload = algo::Pose2D{src.x(), src.y(), src.yaw_rad()};
            return true;
        }
        case DataEnvelope::kPose3D: {
            const auto& src = envelope.pose_3d();
            out_message.data_type = algo::DataType::Pose3D;
            out_message.payload = algo::Pose3D{
                src.x(), src.y(), src.z(), src.qx(), src.qy(), src.qz(), src.qw()};
            return true;
        }
        case DataEnvelope::kGyroOdo: {
            algo::GyroOdo gyro;
            const auto& src = envelope.gyro_odo();
            if (src.has_pose()) {
                gyro.pose = algo::Pose2D{
                    src.pose().x(), src.pose().y(), src.pose().yaw_rad()};
            }
            if (src.has_odo_gyro_pose()) {
                gyro.odo_gyro_pose = algo::Pose2D{
                    src.odo_gyro_pose().x(),
                    src.odo_gyro_pose().y(),
                    src.odo_gyro_pose().yaw_rad()
                };
            }
            if (src.has_revised_pose()) {
                gyro.revised_pose = algo::Pose2D{
                    src.revised_pose().x(),
                    src.revised_pose().y(),
                    src.revised_pose().yaw_rad()
                };
            }
            if (src.has_acceleration()) {
                gyro.acceleration = algo::Vec3d{
                    src.acceleration().x(), src.acceleration().y(), src.acceleration().z()};
            }
            if (src.has_euler()) {
                gyro.euler = algo::Vec3d{src.euler().x(), src.euler().y(), src.euler().z()};
            }
            if (src.has_angular_vel()) {
                gyro.angular_vel = algo::Vec3d{
                    src.angular_vel().x(), src.angular_vel().y(), src.angular_vel().z()};
            }
            gyro.actual_v = src.actual_v();
            gyro.actual_w = src.actual_w();
            gyro.desired_v = src.desired_v();
            gyro.desired_w = src.desired_w();
            gyro.wheel_left = src.wheel_left();
            gyro.wheel_right = src.wheel_right();
            gyro.mcu_timestamp = src.mcu_timestamp();
            gyro.current_left = src.current_left();
            gyro.current_right = src.current_right();
            if (src.has_mouse()) {
                const auto& m = src.mouse();
                algo::GyroOdoMouse dst_m;
                dst_m.x = m.x();
                dst_m.y = m.y();
                dst_m.image_quality = static_cast<uint16_t>(m.image_quality());
                dst_m.shutter = static_cast<uint8_t>(m.shutter());
                dst_m.lt_src = static_cast<uint8_t>(m.lt_src());
                dst_m.init_ok = static_cast<uint8_t>(m.init_ok());
                dst_m.frame_avg = static_cast<uint8_t>(m.frame_avg());
                dst_m.qrd = static_cast<uint8_t>(m.qrd());
                dst_m.dirty = static_cast<uint8_t>(m.dirty());
                dst_m.mouse_valid_cnt = m.mouse_valid_cnt();
                gyro.mouse = dst_m;
            }
            out_message.data_type = algo::DataType::GyroOdo;
            out_message.payload = std::move(gyro);
            return true;
        }
        case DataEnvelope::kTextLog: {
            algo::TextLog log;
            const auto& src = envelope.text_log();
            log.tag = src.tag();
            log.content = src.content();
            for (const auto& [k, v] : src.fields()) {
                log.fields[k] = v;
            }
            out_message.data_type = algo::DataType::TextLog;
            out_message.payload = std::move(log);
            return true;
        }
        case DataEnvelope::kDetails: {
            algo::Details details;
            const auto& src = envelope.details();
            details.entries.reserve(static_cast<size_t>(src.entries_size()));
            for (const auto& e : src.entries()) {
                details.entries.emplace_back(e.key(), e.value());
            }
            out_message.data_type = algo::DataType::Details;
            out_message.payload = std::move(details);
            return true;
        }
        case DataEnvelope::kImages: {
            algo::Images images;
            const auto& src = envelope.images();
            images.items.reserve(static_cast<size_t>(src.items_size()));
            for (const auto& item : src.items()) {
                images.items.emplace_back(item.key(), item.path());
            }
            out_message.data_type = algo::DataType::Images;
            out_message.payload = std::move(images);
            return true;
        }
        case DataEnvelope::kPath: {
            algo::Path path;
            const auto& src = envelope.path();
            path.paths.reserve(static_cast<size_t>(src.paths_size()));
            for (const auto& sp : src.paths()) {
                algo::SinglePath dst_sp;
                dst_sp.track_id = sp.track_id();
                dst_sp.label = sp.label();
                if (sp.has_color()) {
                    dst_sp.color = algo::ColorRGBA{
                        sp.color().r(), sp.color().g(), sp.color().b(), sp.color().a()
                    };
                }
                dst_sp.points.reserve(static_cast<size_t>(sp.points_size()));
                for (const auto& pt : sp.points()) {
                    dst_sp.points.push_back(algo::PathPoint{
                        pt.x(), pt.y(), pt.z(), pt.dir_x(), pt.dir_y(), pt.dir_z()});
                }
                path.paths.push_back(std::move(dst_sp));
            }
            out_message.data_type = algo::DataType::Path;
            out_message.payload = std::move(path);
            return true;
        }
        case DataEnvelope::kMarkerArray: {
            algo::MarkerArray arr;
            const auto& src = envelope.marker_array();
            arr.markers.reserve(static_cast<size_t>(src.markers_size()));
            for (const auto& prim : src.markers()) {
                algo::MarkerPrimitive decoded;
                if (DecodeAlgoMarkerPrimitive(prim, decoded)) {
                    arr.markers.push_back(std::move(decoded));
                }
            }
            out_message.data_type = algo::DataType::MarkerArray;
            out_message.payload = std::move(arr);
            return true;
        }
        case DataEnvelope::kOccupancyMap3D: {
            algo::OccupancyMap3D occ;
            const auto& src = envelope.occupancy_map_3d();
            occ.voxel_size_x = src.voxel_size_x() > 0.0f ? src.voxel_size_x() : 0.05f;
            occ.voxel_size_y = src.voxel_size_y() > 0.0f ? src.voxel_size_y() : 0.05f;
            occ.voxel_size_z = src.voxel_size_z() > 0.0f ? src.voxel_size_z() : 0.05f;
            const int n = std::min({src.xs_size(), src.ys_size(), src.zs_size()});
            occ.voxels.reserve(static_cast<size_t>(n));
            const bool has_values = (src.values_size() == n);
            const bool has_colors = (src.rgba_packed_size() == n);
            const bool has_labels = (src.labels_size() == n);
            for (int i = 0; i < n; ++i) {
                algo::Voxel3D v;
                v.x = src.xs(i);
                v.y = src.ys(i);
                v.z = src.zs(i);
                if (has_values) {
                    v.value = src.values(i);
                }
                if (has_colors && src.rgba_packed(i) != 0U) {
                    v.color = algo::ColorRGBA::UnpackRgba32(src.rgba_packed(i));
                }
                if (has_labels) {
                    v.label = src.labels(i);
                }
                occ.voxels.push_back(std::move(v));
            }
            out_message.data_type = algo::DataType::OccupancyMap3D;
            out_message.payload = std::move(occ);
            return true;
        }
        case DataEnvelope::PAYLOAD_NOT_SET:
            return false;
    }
    return false;
}

}  // namespace robot_replay::rpc
