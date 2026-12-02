#include "rpc/record_codec.h"

#include <algorithm>
#include <memory>
#include <type_traits>

namespace robot_replay::rpc {

namespace {

template <typename TMarker>
void EncodeCoreMarkerMeta(const TMarker& m, MarkerPrimitive* dst) {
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

void DecodeCoreMarkerMeta(const MarkerPrimitive& src, robot_replay::MarkerPrimitive& dst) {
    std::visit(
        [&src](auto& m) {
            if (src.has_color()) {
                m.color = robot_replay::ColorRGBA{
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

void EncodeCoreMarkerPrimitive(const robot_replay::MarkerPrimitive& src, MarkerPrimitive* dst) {
    std::visit(
        [dst](const auto& m) {
            using T = std::decay_t<decltype(m)>;
            EncodeCoreMarkerMeta(m, dst);
            if constexpr (std::is_same_v<T, robot_replay::MarkerRect2D>) {
                auto* out = dst->mutable_rect_2d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_width(m.width);
                out->set_height(m.height);
                out->set_yaw_rad(m.yaw_rad);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerCircle2D>) {
                auto* out = dst->mutable_circle_2d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_radius(m.radius);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerLine2D>) {
                auto* out = dst->mutable_line_2d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerArrow2D>) {
                auto* out = dst->mutable_arrow_2d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerText2D>) {
                auto* out = dst->mutable_text_2d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_height(m.height);
                out->set_yaw_rad(m.yaw_rad);
                out->set_text(m.text);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerTriangle2D>) {
                auto* out = dst->mutable_triangle_2d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_x2(m.x2);
                out->set_y2(m.y2);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerPolygon2D>) {
                auto* out = dst->mutable_polygon_2d();
                out->mutable_vertices()->Reserve(static_cast<int>(m.vertices.size()));
                for (const auto& v : m.vertices) {
                    auto* p = out->add_vertices();
                    p->set_x(v.x);
                    p->set_y(v.y);
                }
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerSphere3D>) {
                auto* out = dst->mutable_sphere_3d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_z(m.z);
                out->set_radius(m.radius);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerCube3D>) {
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
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerCone3D>) {
                auto* out = dst->mutable_cone_3d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_z0(m.z0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_z1(m.z1);
                out->set_base_radius(m.base_radius);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerCylinder3D>) {
                auto* out = dst->mutable_cylinder_3d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_z0(m.z0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_z1(m.z1);
                out->set_radius(m.radius);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerLine3D>) {
                auto* out = dst->mutable_line_3d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_z0(m.z0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_z1(m.z1);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerArrow3D>) {
                auto* out = dst->mutable_arrow_3d();
                out->set_x0(m.x0);
                out->set_y0(m.y0);
                out->set_z0(m.z0);
                out->set_x1(m.x1);
                out->set_y1(m.y1);
                out->set_z1(m.z1);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerText3D>) {
                auto* out = dst->mutable_text_3d();
                out->set_x(m.x);
                out->set_y(m.y);
                out->set_z(m.z);
                out->set_height(m.height);
                out->set_text(m.text);
            } else if constexpr (std::is_same_v<T, robot_replay::MarkerPolygon3D>) {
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

bool DecodeCoreMarkerPrimitive(const MarkerPrimitive& src, robot_replay::MarkerPrimitive& dst) {
    bool ok = false;
    switch (src.primitive_case()) {
        case MarkerPrimitive::kRect2D: {
            const auto& m = src.rect_2d();
            robot_replay::MarkerRect2D v;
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
            robot_replay::MarkerCircle2D v;
            v.x = m.x();
            v.y = m.y();
            v.radius = m.radius();
            dst = std::move(v);
            ok = true;
            break;
        }
        case MarkerPrimitive::kLine2D: {
            const auto& m = src.line_2d();
            robot_replay::MarkerLine2D v;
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
            robot_replay::MarkerArrow2D v;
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
            robot_replay::MarkerText2D v;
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
            robot_replay::MarkerTriangle2D v;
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
            robot_replay::MarkerPolygon2D poly;
            poly.vertices.reserve(static_cast<size_t>(m.vertices_size()));
            for (const auto& v : m.vertices()) {
                poly.vertices.push_back(robot_replay::MarkerPoint2d{v.x(), v.y()});
            }
            dst = std::move(poly);
            ok = true;
            break;
        }
        case MarkerPrimitive::kSphere3D: {
            const auto& m = src.sphere_3d();
            robot_replay::MarkerSphere3D v;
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
            robot_replay::MarkerCube3D cube;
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
            robot_replay::MarkerCone3D v;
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
            robot_replay::MarkerCylinder3D v;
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
            robot_replay::MarkerLine3D v;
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
            robot_replay::MarkerArrow3D v;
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
            robot_replay::MarkerText3D v;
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
            robot_replay::MarkerPolygon3D poly;
            poly.vertices.reserve(static_cast<size_t>(m.vertices_size()));
            for (const auto& v : m.vertices()) {
                poly.vertices.push_back(robot_replay::MarkerPoint3d{v.x(), v.y(), v.z()});
            }
            dst = std::move(poly);
            ok = true;
            break;
        }
        case MarkerPrimitive::PRIMITIVE_NOT_SET:
            return false;
    }
    if (ok) {
        DecodeCoreMarkerMeta(src, dst);
    }
    return ok;
}

}  // namespace

DataType ToProtoDataType(robot_replay::DataType type) {
    switch (type) {
        case robot_replay::DataType::PointCloud3D:
            return DATA_TYPE_POINT_CLOUD_3D;
        case robot_replay::DataType::MultiTofPoints:
            return DATA_TYPE_MULTI_TOF_POINTS;
        case robot_replay::DataType::StereoPoints:
            return DATA_TYPE_STEREO_POINTS;
        case robot_replay::DataType::MultiLaser:
            return DATA_TYPE_MULTI_LASER;
        case robot_replay::DataType::Pose2D:
            return DATA_TYPE_POSE_2D;
        case robot_replay::DataType::Pose3D:
            return DATA_TYPE_POSE_3D;
        case robot_replay::DataType::GyroOdo:
            return DATA_TYPE_GYRO_ODO;
        case robot_replay::DataType::TextLog:
            return DATA_TYPE_TEXT_LOG;
        case robot_replay::DataType::Details:
            return DATA_TYPE_DETAILS;
        case robot_replay::DataType::Images:
            return DATA_TYPE_IMAGES;
        case robot_replay::DataType::Path:
            return DATA_TYPE_PATH;
        case robot_replay::DataType::MarkerArray:
            return DATA_TYPE_MARKER_ARRAY;
        case robot_replay::DataType::OccupancyMap3D:
            return DATA_TYPE_OCCUPANCY_MAP_3D;
        case robot_replay::DataType::Unknown:
            return DATA_TYPE_UNKNOWN;
    }
    return DATA_TYPE_UNKNOWN;
}

robot_replay::DataType FromProtoDataTypeToCore(DataType type) {
    switch (type) {
        case DATA_TYPE_POINT_CLOUD_3D:
            return robot_replay::DataType::PointCloud3D;
        case DATA_TYPE_MULTI_TOF_POINTS:
            return robot_replay::DataType::MultiTofPoints;
        case DATA_TYPE_STEREO_POINTS:
            return robot_replay::DataType::StereoPoints;
        case DATA_TYPE_MULTI_LASER:
            return robot_replay::DataType::MultiLaser;
        case DATA_TYPE_POSE_2D:
            return robot_replay::DataType::Pose2D;
        case DATA_TYPE_POSE_3D:
            return robot_replay::DataType::Pose3D;
        case DATA_TYPE_GYRO_ODO:
            return robot_replay::DataType::GyroOdo;
        case DATA_TYPE_TEXT_LOG:
            return robot_replay::DataType::TextLog;
        case DATA_TYPE_DETAILS:
            return robot_replay::DataType::Details;
        case DATA_TYPE_IMAGES:
            return robot_replay::DataType::Images;
        case DATA_TYPE_PATH:
            return robot_replay::DataType::Path;
        case DATA_TYPE_MARKER_ARRAY:
            return robot_replay::DataType::MarkerArray;
        case DATA_TYPE_OCCUPANCY_MAP_3D:
            return robot_replay::DataType::OccupancyMap3D;
        default:
            return robot_replay::DataType::Unknown;
    }
}

bool IsSupportedRpcDataType(robot_replay::DataType type) {
    return type != robot_replay::DataType::Unknown;
}

bool EncodeDataRecord(const robot_replay::DataRecord& record,
                      const std::string& session_id,
                      uint64_t seq,
                      DataEnvelope& out_envelope) {
    if (!record.payload || !IsSupportedRpcDataType(record.data_type)) {
        return false;
    }

    out_envelope.Clear();
    out_envelope.set_session_id(session_id);
    out_envelope.set_seq(seq);
    out_envelope.set_topic(record.topic);
    out_envelope.set_data_type(ToProtoDataType(record.data_type));
    out_envelope.set_data_ts_ms(record.data_ts_ms);
    out_envelope.set_arrival_ts_ms(record.arrival_ts_ms);
    if (!record.frame_id.empty()) {
        out_envelope.set_frame_id(record.frame_id);
    }

    switch (record.data_type) {
        case robot_replay::DataType::PointCloud3D: {
            const auto* src =
                dynamic_cast<const robot_replay::PointCloudPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_point_cloud_3d();
            dst->mutable_points()->Reserve(static_cast<int>(src->points.size()));
            for (const auto& pt : src->points) {
                auto* p = dst->add_points();
                p->set_x(pt.x);
                p->set_y(pt.y);
                p->set_z(pt.z);
                p->set_intensity(pt.intensity);
            }
            return true;
        }
        case robot_replay::DataType::MultiTofPoints: {
            const auto* src =
                dynamic_cast<const robot_replay::MultiTofPointsPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_multi_tof_points();
            for (size_t i = 0; i < MULTI_TOF_SENSOR_COUNT; ++i) {
                if (!src->sub_clouds[i].has_value()) {
                    continue;
                }
                const auto& sub = *src->sub_clouds[i];
                auto* dst_sub = dst->add_sub_clouds();
                dst_sub->set_sensor_id(static_cast<uint32_t>(sub.sensor_id));
                dst_sub->set_exposure(static_cast<uint32_t>(sub.exposure));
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
        case robot_replay::DataType::StereoPoints: {
            const auto* src =
                dynamic_cast<const robot_replay::StereoPointsPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_stereo_points();
            dst->set_slam_pose_x(src->slam_pose_x);
            dst->set_slam_pose_y(src->slam_pose_y);
            dst->set_slam_pose_yaw_rad(src->slam_pose_yaw_rad);
            dst->set_odom_pose_x(src->odom_pose_x);
            dst->set_odom_pose_y(src->odom_pose_y);
            dst->set_odom_pose_yaw_rad(src->odom_pose_yaw_rad);
            dst->set_yaw_speed(src->yaw_speed);
            dst->set_sub_version(src->sub_version);
            dst->set_point_size(src->point_size);
            for (uint16_t cnt : src->classify_counts) {
                dst->add_classify_counts(cnt);
            }
            dst->mutable_points()->Reserve(static_cast<int>(src->points.size()));
            for (const auto& pt : src->points) {
                auto* p = dst->add_points();
                p->set_x(pt.x);
                p->set_y(pt.y);
                p->set_z(pt.z);
                p->set_correct_z(pt.correct_z);
                p->set_classify(pt.classify);
                p->set_cluster_id(pt.cluster_id);
            }
            if (src->cluster_info.has_value()) {
                const auto& ci = *src->cluster_info;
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
            if (src->disparity_info.has_value()) {
                const auto& di = *src->disparity_info;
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
        case robot_replay::DataType::MultiLaser: {
            const auto* src =
                dynamic_cast<const robot_replay::MultiLaserPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_multi_laser();
            dst->set_id(src->id);
            dst->set_max_range(src->max_range);
            for (const auto& scan : src->scans) {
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
        case robot_replay::DataType::Pose2D: {
            const auto* src = dynamic_cast<const robot_replay::Pose2DPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_pose_2d();
            dst->set_x(src->x);
            dst->set_y(src->y);
            dst->set_yaw_rad(src->yaw_rad);
            return true;
        }
        case robot_replay::DataType::Pose3D: {
            const auto* src = dynamic_cast<const robot_replay::Pose3DPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_pose_3d();
            dst->set_x(src->x);
            dst->set_y(src->y);
            dst->set_z(src->z);
            dst->set_qx(src->qx);
            dst->set_qy(src->qy);
            dst->set_qz(src->qz);
            dst->set_qw(src->qw);
            return true;
        }
        case robot_replay::DataType::GyroOdo: {
            const auto* src =
                dynamic_cast<const robot_replay::GyroOdoPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_gyro_odo();
            auto set_pose2d = [](Pose2DPayload* p, const robot_replay::GyroOdoPose2D& s) {
                p->set_x(s.x);
                p->set_y(s.y);
                p->set_yaw_rad(s.yaw_rad);
            };
            auto set_vec3 = [](Vec3d* v, const robot_replay::GyroOdoVec3& s) {
                v->set_x(s.x);
                v->set_y(s.y);
                v->set_z(s.z);
            };
            set_pose2d(dst->mutable_pose(), src->pose);
            set_pose2d(dst->mutable_odo_gyro_pose(), src->odo_gyro_pose);
            set_pose2d(dst->mutable_revised_pose(), src->revised_pose);
            set_vec3(dst->mutable_acceleration(), src->acceleration);
            set_vec3(dst->mutable_euler(), src->euler);
            set_vec3(dst->mutable_angular_vel(), src->angular_vel);
            dst->set_actual_v(src->actual_v);
            dst->set_actual_w(src->actual_w);
            dst->set_desired_v(src->desired_v);
            dst->set_desired_w(src->desired_w);
            dst->set_wheel_left(src->wheel_left);
            dst->set_wheel_right(src->wheel_right);
            dst->set_mcu_timestamp(src->mcu_timestamp);
            dst->set_current_left(src->current_left);
            dst->set_current_right(src->current_right);
            if (src->mouse.has_value()) {
                const auto& m = *src->mouse;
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
        case robot_replay::DataType::TextLog: {
            const auto* src =
                dynamic_cast<const robot_replay::TextLogPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_text_log();
            dst->set_tag(src->tag);
            dst->set_content(src->content);
            for (const auto& [k, v] : src->fields) {
                (*dst->mutable_fields())[k] = v;
            }
            return true;
        }
        case robot_replay::DataType::Details: {
            const auto* src =
                dynamic_cast<const robot_replay::DetailsPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_details();
            for (const auto& [k, v] : src->entries) {
                auto* e = dst->add_entries();
                e->set_key(k);
                e->set_value(v);
            }
            return true;
        }
        case robot_replay::DataType::Images: {
            const auto* src =
                dynamic_cast<const robot_replay::ImagesPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_images();
            for (const auto& [k, path] : src->items) {
                auto* item = dst->add_items();
                item->set_key(k);
                item->set_path(path);
            }
            return true;
        }
        case robot_replay::DataType::Path: {
            const auto* src = dynamic_cast<const robot_replay::PathPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_path();
            for (const auto& sp : src->paths) {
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
        case robot_replay::DataType::MarkerArray: {
            const auto* src =
                dynamic_cast<const robot_replay::MarkerArrayPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_marker_array();
            dst->mutable_markers()->Reserve(static_cast<int>(src->markers.size()));
            for (const auto& prim : src->markers) {
                EncodeCoreMarkerPrimitive(prim, dst->add_markers());
            }
            return true;
        }
        case robot_replay::DataType::OccupancyMap3D: {
            const auto* src =
                dynamic_cast<const robot_replay::OccupancyMap3DPayload*>(record.payload.get());
            if (src == nullptr) {
                return false;
            }
            auto* dst = out_envelope.mutable_occupancy_map_3d();
            dst->set_voxel_size_x(src->voxel_size_x);
            dst->set_voxel_size_y(src->voxel_size_y);
            dst->set_voxel_size_z(src->voxel_size_z);
            const int n = static_cast<int>(src->voxels.size());
            dst->mutable_xs()->Reserve(n);
            dst->mutable_ys()->Reserve(n);
            dst->mutable_zs()->Reserve(n);

            bool any_value = false;
            bool any_color = false;
            bool any_label = false;
            for (const auto& v : src->voxels) {
                dst->add_xs(v.x);
                dst->add_ys(v.y);
                dst->add_zs(v.z);
                if (v.value != 1.0f) any_value = true;
                if (v.color.has_value()) any_color = true;
                if (v.label != 0U) any_label = true;
            }
            if (any_value) {
                dst->mutable_values()->Reserve(n);
                for (const auto& v : src->voxels) {
                    dst->add_values(v.value);
                }
            }
            if (any_color) {
                dst->mutable_rgba_packed()->Reserve(n);
                for (const auto& v : src->voxels) {
                    dst->add_rgba_packed(v.color.has_value() ? v.color->PackRgba32() : 0U);
                }
            }
            if (any_label) {
                dst->mutable_labels()->Reserve(n);
                for (const auto& v : src->voxels) {
                    dst->add_labels(v.label);
                }
            }
            return true;
        }
        case robot_replay::DataType::Unknown:
            return false;
    }
    return false;
}

bool DecodeDataRecord(const DataEnvelope& envelope, robot_replay::DataRecord& out_record) {
    out_record = robot_replay::DataRecord{};
    out_record.topic = envelope.topic();
    out_record.data_type = FromProtoDataTypeToCore(envelope.data_type());
    out_record.data_ts_ms = envelope.data_ts_ms();
    out_record.arrival_ts_ms = envelope.arrival_ts_ms();
    out_record.frame_id = envelope.frame_id();

    switch (envelope.payload_case()) {
        case DataEnvelope::kPointCloud3D: {
            auto payload = std::make_shared<robot_replay::PointCloudPayload>();
            const auto& src = envelope.point_cloud_3d();
            payload->points.reserve(static_cast<size_t>(src.points_size()));
            for (const auto& pt : src.points()) {
                payload->points.push_back(robot_replay::Point3f{
                    pt.x(), pt.y(), pt.z(), pt.intensity()});
            }
            out_record.data_type = robot_replay::DataType::PointCloud3D;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kMultiTofPoints: {
            auto payload = std::make_shared<robot_replay::MultiTofPointsPayload>();
            const auto& src = envelope.multi_tof_points();
            for (const auto& src_sub : src.sub_clouds()) {
                if (src_sub.sensor_id() >= MULTI_TOF_SENSOR_COUNT) {
                    continue;
                }
                robot_replay::TofSubCloud sub;
                sub.sensor_id = static_cast<robot_replay::TofSensorId>(src_sub.sensor_id());
                sub.exposure = static_cast<robot_replay::TofExposureType>(src_sub.exposure());
                sub.expose_time = src_sub.expose_time();
                sub.frame_timestamp_ms = src_sub.frame_timestamp_ms();
                sub.points.reserve(static_cast<size_t>(src_sub.points_size()));
                for (const auto& pt : src_sub.points()) {
                    sub.points.push_back(robot_replay::TofPoint3D{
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
                payload->sub_clouds[src_sub.sensor_id()] = std::move(sub);
            }
            out_record.data_type = robot_replay::DataType::MultiTofPoints;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kStereoPoints: {
            auto payload = std::make_shared<robot_replay::StereoPointsPayload>();
            const auto& src = envelope.stereo_points();
            payload->slam_pose_x = src.slam_pose_x();
            payload->slam_pose_y = src.slam_pose_y();
            payload->slam_pose_yaw_rad = src.slam_pose_yaw_rad();
            payload->odom_pose_x = src.odom_pose_x();
            payload->odom_pose_y = src.odom_pose_y();
            payload->odom_pose_yaw_rad = src.odom_pose_yaw_rad();
            payload->yaw_speed = src.yaw_speed();
            payload->sub_version = static_cast<uint8_t>(src.sub_version());
            payload->point_size = static_cast<uint8_t>(src.point_size());
            const int count_n = std::min(
                src.classify_counts_size(), static_cast<int>(robot_replay::STEREO_CLASSIFY_COUNT));
            for (int i = 0; i < count_n; ++i) {
                payload->classify_counts[static_cast<size_t>(i)] =
                    static_cast<uint16_t>(src.classify_counts(i));
            }
            payload->points.reserve(static_cast<size_t>(src.points_size()));
            for (const auto& pt : src.points()) {
                payload->points.push_back(robot_replay::StereoPoint3D{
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
                robot_replay::StereoClusterInfo ci;
                ci.item_version = static_cast<uint16_t>(src_ci.item_version());
                ci.detection_cluster_count = static_cast<uint8_t>(src_ci.detection_cluster_count());
                ci.led_on = src_ci.led_on();
                ci.version = static_cast<uint8_t>(src_ci.version());
                ci.clusters.reserve(static_cast<size_t>(src_ci.clusters_size()));
                for (const auto& src_c : src_ci.clusters()) {
                    robot_replay::StereoCluster c;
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
                            robot_replay::Point3f{p.x(), p.y(), p.z(), p.intensity()};
                    }
                    ci.clusters.push_back(std::move(c));
                }
                payload->cluster_info = std::move(ci);
            }
            if (src.has_disparity_info()) {
                const auto& src_di = src.disparity_info();
                robot_replay::StereoDisparityMeta di;
                di.item_version = static_cast<uint16_t>(src_di.item_version());
                di.width = static_cast<int16_t>(src_di.width());
                di.height = static_cast<int16_t>(src_di.height());
                di.horizontal_offset = static_cast<int16_t>(src_di.horizontal_offset());
                di.vertical_offset = static_cast<int16_t>(src_di.vertical_offset());
                di.source_path = src_di.source_path();
                di.source_offset = src_di.source_offset();
                payload->disparity_info = std::move(di);
            }
            out_record.data_type = robot_replay::DataType::StereoPoints;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kMultiLaser: {
            auto payload = std::make_shared<robot_replay::MultiLaserPayload>();
            const auto& src = envelope.multi_laser();
            payload->id = src.id();
            payload->max_range = src.max_range();
            payload->scans.reserve(static_cast<size_t>(src.scans_size()));
            for (const auto& src_scan : src.scans()) {
                robot_replay::MultiLaserPayload::Scan scan;
                scan.reserve(static_cast<size_t>(src_scan.beams_size()));
                for (const auto& b : src_scan.beams()) {
                    scan.push_back(robot_replay::LaserBeam{
                        b.rho(),
                        b.theta(),
                        static_cast<uint16_t>(b.intensity()),
                        static_cast<uint16_t>(b.flag())
                    });
                }
                payload->scans.push_back(std::move(scan));
            }
            out_record.data_type = robot_replay::DataType::MultiLaser;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kPose2D: {
            auto payload = std::make_shared<robot_replay::Pose2DPayload>();
            const auto& src = envelope.pose_2d();
            payload->x = src.x();
            payload->y = src.y();
            payload->yaw_rad = src.yaw_rad();
            out_record.data_type = robot_replay::DataType::Pose2D;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kPose3D: {
            auto payload = std::make_shared<robot_replay::Pose3DPayload>();
            const auto& src = envelope.pose_3d();
            payload->x = src.x();
            payload->y = src.y();
            payload->z = src.z();
            payload->qx = src.qx();
            payload->qy = src.qy();
            payload->qz = src.qz();
            payload->qw = src.qw();
            out_record.data_type = robot_replay::DataType::Pose3D;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kGyroOdo: {
            auto payload = std::make_shared<robot_replay::GyroOdoPayload>();
            const auto& src = envelope.gyro_odo();
            if (src.has_pose()) {
                payload->pose = robot_replay::GyroOdoPose2D{
                    src.pose().x(), src.pose().y(), src.pose().yaw_rad()};
            }
            if (src.has_odo_gyro_pose()) {
                payload->odo_gyro_pose = robot_replay::GyroOdoPose2D{
                    src.odo_gyro_pose().x(),
                    src.odo_gyro_pose().y(),
                    src.odo_gyro_pose().yaw_rad()
                };
            }
            if (src.has_revised_pose()) {
                payload->revised_pose = robot_replay::GyroOdoPose2D{
                    src.revised_pose().x(),
                    src.revised_pose().y(),
                    src.revised_pose().yaw_rad()
                };
            }
            if (src.has_acceleration()) {
                payload->acceleration = robot_replay::GyroOdoVec3{
                    src.acceleration().x(), src.acceleration().y(), src.acceleration().z()};
            }
            if (src.has_euler()) {
                payload->euler = robot_replay::GyroOdoVec3{
                    src.euler().x(), src.euler().y(), src.euler().z()};
            }
            if (src.has_angular_vel()) {
                payload->angular_vel = robot_replay::GyroOdoVec3{
                    src.angular_vel().x(), src.angular_vel().y(), src.angular_vel().z()};
            }
            payload->actual_v = src.actual_v();
            payload->actual_w = src.actual_w();
            payload->desired_v = src.desired_v();
            payload->desired_w = src.desired_w();
            payload->wheel_left = src.wheel_left();
            payload->wheel_right = src.wheel_right();
            payload->mcu_timestamp = src.mcu_timestamp();
            payload->current_left = src.current_left();
            payload->current_right = src.current_right();
            if (src.has_mouse()) {
                const auto& m = src.mouse();
                robot_replay::GyroOdoMouse dst_m;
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
                payload->mouse = dst_m;
            }
            out_record.data_type = robot_replay::DataType::GyroOdo;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kTextLog: {
            auto payload = std::make_shared<robot_replay::TextLogPayload>();
            const auto& src = envelope.text_log();
            payload->tag = src.tag();
            payload->content = src.content();
            for (const auto& [k, v] : src.fields()) {
                payload->fields[k] = v;
            }
            out_record.data_type = robot_replay::DataType::TextLog;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kDetails: {
            auto payload = std::make_shared<robot_replay::DetailsPayload>();
            const auto& src = envelope.details();
            payload->entries.reserve(static_cast<size_t>(src.entries_size()));
            for (const auto& e : src.entries()) {
                payload->entries.emplace_back(e.key(), e.value());
            }
            out_record.data_type = robot_replay::DataType::Details;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kImages: {
            auto payload = std::make_shared<robot_replay::ImagesPayload>();
            const auto& src = envelope.images();
            payload->items.reserve(static_cast<size_t>(src.items_size()));
            for (const auto& item : src.items()) {
                payload->items.emplace_back(item.key(), item.path());
            }
            out_record.data_type = robot_replay::DataType::Images;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kPath: {
            auto payload = std::make_shared<robot_replay::PathPayload>();
            const auto& src = envelope.path();
            payload->paths.reserve(static_cast<size_t>(src.paths_size()));
            for (const auto& sp : src.paths()) {
                robot_replay::SinglePath dst_sp;
                dst_sp.track_id = sp.track_id();
                dst_sp.label = sp.label();
                if (sp.has_color()) {
                    dst_sp.color = robot_replay::ColorRGBA{
                        sp.color().r(), sp.color().g(), sp.color().b(), sp.color().a()
                    };
                }
                dst_sp.points.reserve(static_cast<size_t>(sp.points_size()));
                for (const auto& pt : sp.points()) {
                    dst_sp.points.push_back(robot_replay::PathPoint{
                        pt.x(), pt.y(), pt.z(), pt.dir_x(), pt.dir_y(), pt.dir_z()});
                }
                payload->paths.push_back(std::move(dst_sp));
            }
            out_record.data_type = robot_replay::DataType::Path;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kMarkerArray: {
            auto payload = std::make_shared<robot_replay::MarkerArrayPayload>();
            const auto& src = envelope.marker_array();
            payload->markers.reserve(static_cast<size_t>(src.markers_size()));
            for (const auto& prim : src.markers()) {
                robot_replay::MarkerPrimitive decoded;
                if (DecodeCoreMarkerPrimitive(prim, decoded)) {
                    payload->markers.push_back(std::move(decoded));
                }
            }
            out_record.data_type = robot_replay::DataType::MarkerArray;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::kOccupancyMap3D: {
            auto payload = std::make_shared<robot_replay::OccupancyMap3DPayload>();
            const auto& src = envelope.occupancy_map_3d();
            payload->voxel_size_x = src.voxel_size_x() > 0.0f ? src.voxel_size_x() : 0.05f;
            payload->voxel_size_y = src.voxel_size_y() > 0.0f ? src.voxel_size_y() : 0.05f;
            payload->voxel_size_z = src.voxel_size_z() > 0.0f ? src.voxel_size_z() : 0.05f;
            const int n = std::min({src.xs_size(), src.ys_size(), src.zs_size()});
            payload->voxels.reserve(static_cast<size_t>(n));
            const bool has_values = (src.values_size() == n);
            const bool has_colors = (src.rgba_packed_size() == n);
            const bool has_labels = (src.labels_size() == n);
            for (int i = 0; i < n; ++i) {
                robot_replay::Voxel3D v;
                v.x = src.xs(i);
                v.y = src.ys(i);
                v.z = src.zs(i);
                if (has_values) {
                    v.value = src.values(i);
                }
                if (has_colors && src.rgba_packed(i) != 0U) {
                    v.color = robot_replay::ColorRGBA::UnpackRgba32(src.rgba_packed(i));
                }
                if (has_labels) {
                    v.label = src.labels(i);
                }
                payload->voxels.push_back(std::move(v));
            }
            out_record.data_type = robot_replay::DataType::OccupancyMap3D;
            out_record.payload = std::move(payload);
            return true;
        }
        case DataEnvelope::PAYLOAD_NOT_SET:
            return false;
    }
    return false;
}

}  // namespace robot_replay::rpc
