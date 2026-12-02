#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "algo/echo_algo.h"
#include "core/model/data_types.h"
#include "core/parsers/text_log_stream_parser.h"
#include "core/state/app_controller.h"
#include "rpc/algo_message_codec.h"
#include "rpc/algo_runner.h"
#include "rpc/grpc_algo_bridge.h"
#include "rpc/grpc_echo_workspace.h"
#include "rpc/record_codec.h"
#include "rpc/subprocess_manager.h"
#include "rpc/tof_dynamic_obstacle_sim_workspace.h"

namespace {

int g_failed_checks = 0;

void ExpectTrue(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "[FAIL] " << message << "\n";
        ++g_failed_checks;
    }
}

void ExpectNear(double actual, double expected, double eps, const std::string& message) {
    if (std::abs(actual - expected) > eps) {
        std::cerr << "[FAIL] " << message
                  << " (actual=" << actual << ", expected=" << expected << ")\n";
        ++g_failed_checks;
    }
}

robot_replay::DataRecord MakeSamplePointCloud(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::PointCloudPayload>();
    payload->points.push_back(robot_replay::Point3f{1.25f, -2.5f, 0.75f, 0.9f});
    payload->points.push_back(robot_replay::Point3f{3.0f, 4.0f, 5.0f, 0.5f});
    robot_replay::DataRecord rec;
    rec.topic = "/input/lidar/front";
    rec.data_type = robot_replay::DataType::PointCloud3D;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleMultiTof(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::MultiTofPointsPayload>();
    robot_replay::TofSubCloud top;
    top.sensor_id = robot_replay::TofSensorId::Top;
    top.exposure = robot_replay::TofExposureType::Flood;
    top.expose_time = 120;
    top.frame_timestamp_ms = static_cast<uint32_t>(ts_ms);
    top.points.push_back(robot_replay::TofPoint3D{0.5f, 0.2f, 0.1f, 300, 4, 8, 0.95f, 1});
    payload->sub_clouds[static_cast<size_t>(robot_replay::TofSensorId::Top)] = std::move(top);

    robot_replay::DataRecord rec;
    rec.topic = "/input/tof/multi";
    rec.data_type = robot_replay::DataType::MultiTofPoints;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleStereoPoints(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::StereoPointsPayload>();
    payload->slam_pose_x = 1.1;
    payload->slam_pose_y = 2.2;
    payload->slam_pose_yaw_rad = 0.3;
    payload->odom_pose_x = 1.0;
    payload->odom_pose_y = 2.0;
    payload->odom_pose_yaw_rad = 0.25;
    payload->yaw_speed = 0.15f;
    payload->sub_version = 2;
    payload->point_size = 16;
    payload->classify_counts[2] = 5;
    payload->points.push_back(robot_replay::StereoPoint3D{0.5f, 0.6f, 0.7f, 0.65f, 2, 7});

    robot_replay::StereoClusterInfo ci;
    ci.item_version = 3;
    ci.detection_cluster_count = 1;
    ci.led_on = true;
    ci.version = 4;
    robot_replay::StereoCluster c;
    c.classify = 2;
    c.object_class = 9;
    c.room_class = 1;
    c.corners_valid = true;
    c.begin_index = 0;
    c.point_count = 1;
    c.detection_box = {10, 20, 30, 40};
    c.confidence = 0.88f;
    c.pixel_range = {1, 2, 3, 4};
    c.corners = {
        robot_replay::Point3f{0.1f, 0.2f, 0.3f, 1.0f},
        robot_replay::Point3f{0.4f, 0.5f, 0.6f, 1.0f},
        robot_replay::Point3f{0.7f, 0.8f, 0.9f, 1.0f},
        robot_replay::Point3f{1.0f, 1.1f, 1.2f, 1.0f}
    };
    ci.clusters.push_back(c);
    payload->cluster_info = std::move(ci);

    robot_replay::StereoDisparityMeta di;
    di.item_version = 1;
    di.width = 640;
    di.height = 480;
    di.horizontal_offset = -5;
    di.vertical_offset = 12;
    di.source_path = "/tmp/NAV_binId19.log";
    di.source_offset = 4096;
    payload->disparity_info = std::move(di);

    robot_replay::DataRecord rec;
    rec.topic = "/input/stereo/points";
    rec.data_type = robot_replay::DataType::StereoPoints;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleMultiLaser(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::MultiLaserPayload>();
    payload->id = 42;
    payload->max_range = 12.0f;
    payload->scans.push_back({
        robot_replay::LaserBeam{1.5f, 0.1f, 200, 1},
        robot_replay::LaserBeam{2.5f, 0.2f, 250, 2}
    });
    payload->scans.push_back({robot_replay::LaserBeam{3.5f, -0.3f, 180, 0}});

    robot_replay::DataRecord rec;
    rec.topic = "/input/rrldr/multi_laser";
    rec.data_type = robot_replay::DataType::MultiLaser;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSamplePose2D(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::Pose2DPayload>();
    payload->x = 2.0;
    payload->y = -3.0;
    payload->yaw_rad = 1.2;

    robot_replay::DataRecord rec;
    rec.topic = "/input/pose2d";
    rec.data_type = robot_replay::DataType::Pose2D;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSamplePose3D(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::Pose3DPayload>(
        robot_replay::Pose3DPayload::FromPositionYaw(1.5, -0.75, 0.25, 0.5)
    );
    robot_replay::DataRecord rec;
    rec.topic = "/input/localization/pose";
    rec.data_type = robot_replay::DataType::Pose3D;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleGyroOdo(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::GyroOdoPayload>();
    payload->pose = {1.0, 2.0, 0.5};
    payload->odo_gyro_pose = {1.1, 2.1, 0.52};
    payload->revised_pose = {1.05, 2.05, 0.51};
    payload->acceleration = {0.1, -0.2, 9.81};
    payload->euler = {0.01, -0.02, 0.5};
    payload->angular_vel = {0.0, 0.0, 0.25};
    payload->actual_v = 0.35;
    payload->actual_w = 0.12;
    payload->desired_v = 0.4;
    payload->desired_w = 0.1;
    payload->wheel_left = 1024;
    payload->wheel_right = 1030;
    payload->mcu_timestamp = 987654321ULL;
    payload->current_left = 0.45;
    payload->current_right = 0.48;
    payload->mouse = robot_replay::GyroOdoMouse{12, -8, 180, 3, 1, 1, 64, 5, 0, 99};

    robot_replay::DataRecord rec;
    rec.topic = "/input/rrldr/gyro_odo";
    rec.data_type = robot_replay::DataType::GyroOdo;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleTextLog(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::TextLogPayload>();
    payload->tag = "WARN";
    payload->content = "sensor frame delayed";
    payload->fields["module"] = "perceptor";

    robot_replay::DataRecord rec;
    rec.topic = "/input/log/runtime";
    rec.data_type = robot_replay::DataType::TextLog;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleDetails(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::DetailsPayload>();
    payload->entries.emplace_back("state", "cleaning");
    payload->entries.emplace_back("battery", "87%");

    robot_replay::DataRecord rec;
    rec.topic = "/input/details/system";
    rec.data_type = robot_replay::DataType::Details;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleImages(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::ImagesPayload>();
    payload->items.emplace_back("front", "/tmp/cam_front/001.png");
    payload->items.emplace_back("stereo", "/tmp/cam_stereo/001.png");

    robot_replay::DataRecord rec;
    rec.topic = "/input/camera/front";
    rec.data_type = robot_replay::DataType::Images;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSamplePath(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::PathPayload>();
    robot_replay::SinglePath sp1;
    sp1.track_id = 7;
    sp1.label = "track_alpha";
    sp1.color = robot_replay::ColorRGBA{0.9f, 0.2f, 0.3f, 0.8f};
    sp1.points.push_back(robot_replay::PathPoint{0.0, 0.0, 0.0, 1.0, 0.0, 0.0});
    sp1.points.push_back(robot_replay::PathPoint{1.0, 2.0, 0.5, 0.0, 1.0, 0.0});
    payload->paths.push_back(std::move(sp1));

    robot_replay::SinglePath sp2;
    sp2.track_id = 12;
    sp2.label = "track_beta";
    sp2.points.push_back(robot_replay::PathPoint{2.0, 1.0, 0.0, 0.0, 1.0, 0.0});
    sp2.points.push_back(robot_replay::PathPoint{3.0, 2.0, 0.2, 1.0, 0.0, 0.0});
    payload->paths.push_back(std::move(sp2));

    robot_replay::DataRecord rec;
    rec.topic = "/input/path/global";
    rec.data_type = robot_replay::DataType::Path;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.frame_id = "map";
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleMarkerArray(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::MarkerArrayPayload>();
    robot_replay::MarkerRect2D rect;
    rect.x = 1.0;
    rect.y = 2.0;
    rect.width = 3.0;
    rect.height = 4.0;
    rect.yaw_rad = 0.5;
    rect.color = robot_replay::ColorRGBA{1.0f, 0.5f, 0.25f, 0.75f};
    rect.alpha = 0.6f;
    rect.ns = "obstacles";
    rect.id = 101;
    payload->markers.push_back(std::move(rect));

    robot_replay::MarkerCircle2D circle;
    circle.x = 0.5;
    circle.y = -0.5;
    circle.radius = 1.2;
    payload->markers.push_back(std::move(circle));

    robot_replay::MarkerLine2D line2d;
    line2d.x0 = 0.0;
    line2d.y0 = 0.0;
    line2d.x1 = 1.0;
    line2d.y1 = 2.0;
    payload->markers.push_back(std::move(line2d));

    robot_replay::MarkerArrow2D arrow2d;
    arrow2d.x0 = 1.0;
    arrow2d.y0 = 1.0;
    arrow2d.x1 = 2.0;
    arrow2d.y1 = 3.0;
    payload->markers.push_back(std::move(arrow2d));

    robot_replay::MarkerText2D text2d;
    text2d.x = 0.0;
    text2d.y = 1.0;
    text2d.height = 0.3;
    text2d.yaw_rad = 0.2;
    text2d.text = "hello2d";
    payload->markers.push_back(std::move(text2d));

    robot_replay::MarkerTriangle2D tri2d;
    tri2d.x0 = 0.0;
    tri2d.y0 = 0.0;
    tri2d.x1 = 1.0;
    tri2d.y1 = 0.0;
    tri2d.x2 = 0.0;
    tri2d.y2 = 1.0;
    payload->markers.push_back(std::move(tri2d));

    robot_replay::MarkerPolygon2D poly2d;
    poly2d.vertices = {{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}};
    payload->markers.push_back(std::move(poly2d));

    robot_replay::MarkerSphere3D sphere;
    sphere.x = 1.0;
    sphere.y = 2.0;
    sphere.z = 3.0;
    sphere.radius = 0.4;
    payload->markers.push_back(std::move(sphere));

    robot_replay::MarkerCube3D cube;
    cube.x = 1.0;
    cube.y = 2.0;
    cube.z = 3.0;
    cube.size_x = 0.5;
    cube.size_y = 0.6;
    cube.size_z = 0.7;
    cube.use_quaternion = true;
    cube.qx = 0.0;
    cube.qy = 0.0;
    cube.qz = 0.70710678;
    cube.qw = 0.70710678;
    cube.color = robot_replay::ColorRGBA{0.1f, 0.8f, 0.9f, 0.5f};
    cube.ns = "obb";
    cube.id = 42;
    payload->markers.push_back(std::move(cube));

    robot_replay::MarkerCone3D cone;
    cone.x0 = 0.0;
    cone.y0 = 0.0;
    cone.z0 = 0.0;
    cone.x1 = 0.0;
    cone.y1 = 0.0;
    cone.z1 = 1.0;
    cone.base_radius = 0.3;
    payload->markers.push_back(std::move(cone));

    robot_replay::MarkerCylinder3D cyl;
    cyl.x0 = 0.0;
    cyl.y0 = 0.0;
    cyl.z0 = 0.0;
    cyl.x1 = 1.0;
    cyl.y1 = 0.0;
    cyl.z1 = 0.0;
    cyl.radius = 0.2;
    payload->markers.push_back(std::move(cyl));

    robot_replay::MarkerLine3D line3d;
    line3d.x0 = 0.0;
    line3d.y0 = 0.0;
    line3d.z0 = 0.0;
    line3d.x1 = 1.0;
    line3d.y1 = 2.0;
    line3d.z1 = 3.0;
    payload->markers.push_back(std::move(line3d));

    robot_replay::MarkerArrow3D arrow3d;
    arrow3d.x0 = 0.0;
    arrow3d.y0 = 0.0;
    arrow3d.z0 = 0.0;
    arrow3d.x1 = 3.0;
    arrow3d.y1 = 2.0;
    arrow3d.z1 = 1.0;
    payload->markers.push_back(std::move(arrow3d));

    robot_replay::MarkerText3D text3d;
    text3d.x = 1.0;
    text3d.y = 2.0;
    text3d.z = 3.0;
    text3d.height = 0.5;
    text3d.text = "hello3d";
    payload->markers.push_back(std::move(text3d));

    robot_replay::MarkerPolygon3D poly3d;
    poly3d.vertices = {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.5}, {0.0, 1.0, 1.0}};
    payload->markers.push_back(std::move(poly3d));

    robot_replay::DataRecord rec;
    rec.topic = "/input/markers/all";
    rec.data_type = robot_replay::DataType::MarkerArray;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.frame_id = "base_link";
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleOccupancyMap3D(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::OccupancyMap3DPayload>();
    payload->voxel_size_x = 0.08f;
    payload->voxel_size_y = 0.08f;
    payload->voxel_size_z = 0.05f;
    robot_replay::Voxel3D v0;
    v0.x = 1.0f;
    v0.y = 2.0f;
    v0.z = 0.1f;
    v0.value = 0.92f;
    v0.label = 3;
    v0.color = robot_replay::ColorRGBA{0.2f, 0.6f, 1.0f, 0.8f};
    payload->voxels.push_back(v0);

    robot_replay::Voxel3D v1;
    v1.x = 1.08f;
    v1.y = 2.0f;
    v1.z = 0.15f;
    v1.value = 0.55f;
    v1.label = 1;
    payload->voxels.push_back(v1);

    robot_replay::DataRecord rec;
    rec.topic = "/input/map/occupancy_3d";
    rec.data_type = robot_replay::DataType::OccupancyMap3D;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.frame_id = "map";
    rec.payload = std::move(payload);
    return rec;
}

// 测试 1：验证全部 13 种平台数据类型（含 15 种 Marker 图元颜色/透明度/四元数、Path 逐轨迹颜色与 OccupancyMap3D）的无损往返
void TestCodecAndEchoStaticLibRoundTrip() {
    robot_replay::algo::EchoAlgo echo_algo("/echo");
    std::vector<robot_replay::algo::AlgoMessage> outputs;
    robot_replay::algo::AlgoInitConfig init_cfg;
    init_cfg.session_id = "unit_test";
    init_cfg.output_prefix = "/echo";

    std::string init_err;
    ExpectTrue(
        echo_algo.Init(
            init_cfg,
            [&outputs](robot_replay::algo::AlgoMessage msg) { outputs.push_back(std::move(msg)); },
            init_err
        ),
        "EchoAlgo::Init should succeed"
    );

    const std::vector<robot_replay::DataRecord> inputs = {
        MakeSamplePointCloud(1000),
        MakeSampleMultiTof(1010),
        MakeSampleStereoPoints(1020),
        MakeSampleMultiLaser(1030),
        MakeSamplePose2D(1040),
        MakeSamplePose3D(1050),
        MakeSampleGyroOdo(1060),
        MakeSampleTextLog(1070),
        MakeSampleDetails(1080),
        MakeSampleImages(1090),
        MakeSamplePath(1100),
        MakeSampleMarkerArray(1110),
        MakeSampleOccupancyMap3D(1120)
    };

    for (size_t i = 0; i < inputs.size(); ++i) {
        robot_replay::rpc::DataEnvelope in_env;
        ExpectTrue(
            robot_replay::rpc::EncodeDataRecord(inputs[i], "unit_test", i + 1, in_env),
            "EncodeDataRecord should succeed for type " +
                robot_replay::DataTypeToString(inputs[i].data_type)
        );

        robot_replay::algo::AlgoMessage algo_in;
        ExpectTrue(
            robot_replay::rpc::DecodeAlgoMessage(in_env, algo_in),
            "DecodeAlgoMessage should succeed for type " +
                robot_replay::DataTypeToString(inputs[i].data_type)
        );

        echo_algo.OnInput(algo_in);
    }

    ExpectTrue(outputs.size() == inputs.size(), "EchoAlgo should emit all 13 records");

    std::vector<robot_replay::DataRecord> decoded_all;
    decoded_all.reserve(outputs.size());
    for (size_t i = 0; i < outputs.size(); ++i) {
        robot_replay::rpc::DataEnvelope out_env;
        ExpectTrue(
            robot_replay::rpc::EncodeAlgoMessage(outputs[i], "unit_test", i + 1, out_env),
            "EncodeAlgoMessage should succeed for output " + std::to_string(i)
        );

        robot_replay::DataRecord decoded;
        ExpectTrue(
            robot_replay::rpc::DecodeDataRecord(out_env, decoded),
            "DecodeDataRecord should succeed for output " + std::to_string(i)
        );

        ExpectTrue(decoded.topic == "/echo" + inputs[i].topic,
                   "Echo topic should carry /echo prefix: " + decoded.topic);
        ExpectTrue(decoded.data_type == inputs[i].data_type, "DataType must match");
        ExpectTrue(decoded.data_ts_ms == inputs[i].data_ts_ms, "Timestamp must match");
        ExpectTrue(decoded.payload != nullptr, "Decoded payload must not be null");
        decoded_all.push_back(std::move(decoded));
    }

    // 重点校验新增的 6 种复杂载荷字段无损
    const auto* stereo =
        dynamic_cast<const robot_replay::StereoPointsPayload*>(decoded_all[2].payload.get());
    ExpectTrue(stereo != nullptr && stereo->points.size() == 1 && stereo->cluster_info.has_value() &&
                   stereo->disparity_info.has_value(),
               "StereoPoints payload with cluster & disparity should round-trip");
    if (stereo != nullptr && stereo->cluster_info.has_value() && stereo->disparity_info.has_value()) {
        ExpectNear(stereo->slam_pose_x, 1.1, 1e-6, "StereoPoints slam_pose_x");
        ExpectTrue(stereo->classify_counts[2] == 5, "StereoPoints classify_counts[2]");
        ExpectTrue(stereo->cluster_info->clusters.size() == 1 &&
                       stereo->cluster_info->clusters[0].detection_box[3] == 40,
                   "StereoPoints cluster detection_box");
        ExpectTrue(stereo->disparity_info->source_path == "/tmp/NAV_binId19.log" &&
                       stereo->disparity_info->source_offset == 4096,
                   "StereoPoints disparity meta");
    }

    const auto* laser =
        dynamic_cast<const robot_replay::MultiLaserPayload*>(decoded_all[3].payload.get());
    ExpectTrue(laser != nullptr && laser->id == 42 && laser->scans.size() == 2 &&
                   laser->TotalBeamCount() == 3,
               "MultiLaser payload should round-trip");

    const auto* gyro =
        dynamic_cast<const robot_replay::GyroOdoPayload*>(decoded_all[6].payload.get());
    ExpectTrue(gyro != nullptr && gyro->mouse.has_value() && gyro->wheel_left == 1024 &&
                   gyro->mcu_timestamp == 987654321ULL && gyro->mouse->mouse_valid_cnt == 99,
               "GyroOdo payload with mouse should round-trip");

    const auto* details =
        dynamic_cast<const robot_replay::DetailsPayload*>(decoded_all[8].payload.get());
    ExpectTrue(details != nullptr && details->entries.size() == 2 &&
                   details->entries[1].first == "battery" && details->entries[1].second == "87%",
               "Details payload should round-trip");

    const auto* images =
        dynamic_cast<const robot_replay::ImagesPayload*>(decoded_all[9].payload.get());
    ExpectTrue(images != nullptr && images->items.size() == 2 &&
                   images->items[0].second == "/tmp/cam_front/001.png",
               "Images payload should round-trip");

    const auto* path = dynamic_cast<const robot_replay::PathPayload*>(decoded_all[10].payload.get());
    ExpectTrue(path != nullptr && path->paths.size() == 2 && decoded_all[10].frame_id == "map",
               "Path payload with 2 tracks & frame_id should round-trip");
    if (path != nullptr && path->paths.size() == 2) {
        ExpectTrue(path->paths[0].track_id == 7 && path->paths[0].label == "track_alpha" &&
                       path->paths[0].color.has_value(),
                   "Path[0] track_id, label and color should round-trip");
        if (path->paths[0].color.has_value()) {
            ExpectNear(path->paths[0].color->r, 0.9, 1e-5, "Path[0] color.r");
            ExpectNear(path->paths[0].color->a, 0.8, 1e-5, "Path[0] color.a");
        }
        ExpectTrue(path->paths[1].track_id == 12 && !path->paths[1].color.has_value(),
                   "Path[1] track_id without explicit color should round-trip");
    }

    const auto* markers =
        dynamic_cast<const robot_replay::MarkerArrayPayload*>(decoded_all[11].payload.get());
    ExpectTrue(markers != nullptr && markers->markers.size() == 15 &&
                   decoded_all[11].frame_id == "base_link",
               "MarkerArray payload with all 15 primitive variants & frame_id should round-trip");
    if (markers != nullptr && markers->markers.size() == 15) {
        const auto* rect = std::get_if<robot_replay::MarkerRect2D>(&markers->markers[0]);
        ExpectTrue(rect != nullptr && rect->color.has_value() && rect->alpha.has_value() &&
                       rect->ns == "obstacles" && rect->id == 101,
                   "MarkerRect2D per-primitive color/alpha/ns/id should round-trip");
        if (rect != nullptr && rect->color.has_value() && rect->alpha.has_value()) {
            ExpectNear(rect->color->g, 0.5, 1e-5, "MarkerRect2D color.g");
            ExpectNear(*rect->alpha, 0.6, 1e-5, "MarkerRect2D alpha");
        }
        const auto* cube = std::get_if<robot_replay::MarkerCube3D>(&markers->markers[8]);
        ExpectTrue(cube != nullptr && cube->use_quaternion && cube->color.has_value() &&
                       cube->ns == "obb" && cube->id == 42,
                   "MarkerCube3D quaternion & per-primitive metadata should round-trip");
        if (cube != nullptr) {
            ExpectNear(cube->qz, 0.70710678, 1e-5, "MarkerCube3D qz");
        }
        const auto* text3d = std::get_if<robot_replay::MarkerText3D>(&markers->markers[13]);
        ExpectTrue(text3d != nullptr && text3d->text == "hello3d",
                   "MarkerText3D variant should round-trip");
        const auto* poly3d = std::get_if<robot_replay::MarkerPolygon3D>(&markers->markers[14]);
        ExpectTrue(poly3d != nullptr && poly3d->vertices.size() == 3,
                   "MarkerPolygon3D variant should round-trip");
    }

    const auto* occ =
        dynamic_cast<const robot_replay::OccupancyMap3DPayload*>(decoded_all[12].payload.get());
    ExpectTrue(occ != nullptr && occ->voxels.size() == 2 && decoded_all[12].frame_id == "map",
               "OccupancyMap3D payload should round-trip");
    if (occ != nullptr && occ->voxels.size() == 2) {
        ExpectNear(occ->voxel_size_x, 0.08, 1e-5, "OccupancyMap3D voxel_size_x");
        ExpectNear(occ->voxels[0].value, 0.92, 1e-5, "OccupancyMap3D voxel[0].value");
        ExpectTrue(occ->voxels[0].label == 3 && occ->voxels[0].color.has_value(),
                   "OccupancyMap3D voxel[0] label & color should round-trip");
        ExpectTrue(occ->voxels[1].label == 1 && !occ->voxels[1].color.has_value(),
                   "OccupancyMap3D voxel[1] without color should round-trip");
    }

    echo_algo.Shutdown();
}

// 测试 2：Attach 模式（TCP 动态端口）+ 按需订阅过滤 + 输出拦截钩子
void TestAttachModeTcpBridge() {
    auto module = std::make_unique<robot_replay::algo::EchoAlgo>("/echo");
    robot_replay::rpc::AlgoRunner runner(std::move(module));

    std::string err;
    ExpectTrue(runner.Start("127.0.0.1:0", err), "AlgoRunner TCP start should succeed: " + err);
    ExpectTrue(runner.BoundPort() > 0, "AlgoRunner should bind a dynamic TCP port");

    const std::string endpoint = "127.0.0.1:" + std::to_string(runner.BoundPort());

    std::mutex pub_mutex;
    std::vector<robot_replay::DataRecord> published;
    robot_replay::SimulationContext ctx(
        robot_replay::JsonValue::MakeObject(),
        [&pub_mutex, &published](robot_replay::DataRecord rec) {
            std::lock_guard<std::mutex> lock(pub_mutex);
            published.push_back(std::move(rec));
        }
    );

    robot_replay::rpc::GrpcAlgoBridge bridge;
    robot_replay::rpc::GrpcAlgoBridgeOptions opts;
    opts.mode = robot_replay::rpc::ALGO_MODE_ATTACH;
    opts.endpoint = endpoint;
    opts.output_prefix = "/echo_attach";
    opts.auto_subscribe = true;
    // 仅按需订阅 Pose3D 与 MarkerArray，TextLog 不应发送给算法
    opts.override_subscriptions.push_back(
        robot_replay::rpc::CoreSubscriptionSpec{robot_replay::DataType::Pose3D, "*"}
    );
    opts.override_subscriptions.push_back(
        robot_replay::rpc::CoreSubscriptionSpec{robot_replay::DataType::MarkerArray, "*"}
    );
    opts.output_hook = [](robot_replay::DataRecord& rec) {
        rec.topic += "/hooked";
        return true;
    };

    ExpectTrue(bridge.Start(ctx, opts, err), "Attach GrpcAlgoBridge::Start should succeed: " + err);

    ctx.DispatchInput(MakeSamplePose3D(2000));
    ctx.DispatchInput(MakeSampleTextLog(2010));
    ctx.DispatchInput(MakeSampleMarkerArray(2020));

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < deadline) {
        {
            std::lock_guard<std::mutex> lock(pub_mutex);
            if (published.size() >= 2) {
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }

    bridge.Stop();
    runner.Shutdown();

    std::lock_guard<std::mutex> lock(pub_mutex);
    ExpectTrue(published.size() == 2,
               "Only subscribed Pose3D & MarkerArray should be echoed (got " +
                   std::to_string(published.size()) + ")");
    if (published.size() == 2) {
        ExpectTrue(published[0].topic == "/echo_attach/input/localization/pose/hooked",
                   "Hooked Pose3D topic matches: " + published[0].topic);
        ExpectTrue(published[1].topic == "/echo_attach/input/markers/all/hooked",
                   "Hooked MarkerArray topic matches: " + published[1].topic);
    }
}

// 测试 3：Managed 模式拉起真实独立进程 echo_algo_server（UDS）+ AppController/PlaybackController 端到端闭环
void TestManagedSubprocessWithPlaybackController() {
    const std::string server_bin = ROBOT_REPLAY_ECHO_SERVER_BIN;
    const std::string demo_dir = std::string(ROBOT_REPLAY_SOURCE_DIR) + "/sample_data/demo_run";

    ExpectTrue(std::filesystem::exists(server_bin),
               "echo_algo_server binary must exist: " + server_bin);
    ExpectTrue(std::filesystem::exists(demo_dir),
               "sample_data/demo_run must exist: " + demo_dir);

    robot_replay::AppController app(robot_replay::DualBufferConfig{}, {});
    app.RegisterWorkspace(
        robot_replay::rpc::GrpcEchoWorkspace::WORKSPACE_NAME,
        [server_bin]() { return std::make_unique<robot_replay::rpc::GrpcEchoWorkspace>(server_bin); }
    );

    const auto& avail = app.GetState().available_workspaces;
    ExpectTrue(
        std::find(avail.begin(), avail.end(), robot_replay::rpc::GrpcEchoWorkspace::WORKSPACE_NAME) !=
            avail.end(),
        "grpc_echo_test workspace should appear in available_workspaces"
    );

    robot_replay::JsonValue switch_args = robot_replay::JsonValue::MakeObject();
    switch_args.SetField("name", robot_replay::rpc::GrpcEchoWorkspace::WORKSPACE_NAME);
    const auto switch_res = app.ExecuteCommand("workspace.select", switch_args);
    ExpectTrue(switch_res.ok,
               "Switching to grpc_echo_test should succeed: " + switch_res.error_message);

    ExpectTrue(app.Playback().SetDirectory(demo_dir), "SetDirectory(demo_run) should succeed");
    ExpectTrue(app.Playback().SetTargetSpeed("MAX"), "SetTargetSpeed(MAX) should succeed");
    ExpectTrue(app.Playback().Play(), "Play() should launch managed echo_algo_server and start");

    auto has_prefix = [](const std::vector<std::string>& topics, const std::string& prefix) {
        return std::any_of(topics.begin(), topics.end(), [&prefix](const std::string& t) {
            return t.rfind(prefix, 0) == 0;
        });
    };

    bool saw_echo_cloud = false;
    bool saw_echo_pose = false;
    bool saw_echo_log = false;
    bool saw_echo_details = false;
    bool saw_echo_images = false;
    bool saw_echo_markers = false;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (std::chrono::steady_clock::now() < deadline) {
        app.TickPlayback(50);

        saw_echo_cloud = has_prefix(
            app.Playback().Store().ListTopicsByType(robot_replay::DataType::PointCloud3D), "/echo/"
        );
        saw_echo_pose = has_prefix(
            app.Playback().Store().ListTopicsByType(robot_replay::DataType::Pose3D), "/echo/"
        );
        saw_echo_log = has_prefix(
            app.Playback().Store().ListTopicsByType(robot_replay::DataType::TextLog), "/echo/"
        );
        saw_echo_details = has_prefix(
            app.Playback().Store().ListTopicsByType(robot_replay::DataType::Details), "/echo/"
        );
        saw_echo_images = has_prefix(
            app.Playback().Store().ListTopicsByType(robot_replay::DataType::Images), "/echo/"
        );
        saw_echo_markers = has_prefix(
            app.Playback().Store().ListTopicsByType(robot_replay::DataType::MarkerArray), "/echo/"
        );

        if (saw_echo_cloud && saw_echo_pose && saw_echo_log && saw_echo_details &&
            saw_echo_images && saw_echo_markers && app.Playback().GetState().loading_finished) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    ExpectTrue(saw_echo_cloud, "TimelineStore should contain echoed PointCloud3D topic");
    ExpectTrue(saw_echo_pose, "TimelineStore should contain echoed Pose3D topic");
    ExpectTrue(saw_echo_log, "TimelineStore should contain echoed TextLog topic");
    ExpectTrue(saw_echo_details, "TimelineStore should contain echoed Details topic");
    ExpectTrue(saw_echo_images, "TimelineStore should contain echoed Images topic");
    ExpectTrue(saw_echo_markers, "TimelineStore should contain echoed MarkerArray topic");

    if (saw_echo_cloud) {
        const auto echo_ts = app.Playback().Store().ListUniqueTimestamps(
            robot_replay::DataType::PointCloud3D, "/echo/input/lidar/front_ground"
        );
        ExpectTrue(!echo_ts.empty(), "Echoed lidar track should have timestamps");
        if (!echo_ts.empty()) {
            const int64_t ts = echo_ts.front();
            const auto orig_recs = app.Playback().Store().QueryRecordsAtTimestamp(
                robot_replay::DataType::PointCloud3D, "/input/lidar/front_ground", ts
            );
            const auto echo_recs = app.Playback().Store().QueryRecordsAtTimestamp(
                robot_replay::DataType::PointCloud3D, "/echo/input/lidar/front_ground", ts
            );
            ExpectTrue(!orig_recs.empty() && !echo_recs.empty(),
                       "Both original and echoed lidar records should exist at same timestamp");
            if (!orig_recs.empty() && !echo_recs.empty()) {
                const auto* orig_pc = dynamic_cast<const robot_replay::PointCloudPayload*>(
                    orig_recs.front().payload.get()
                );
                const auto* echo_pc = dynamic_cast<const robot_replay::PointCloudPayload*>(
                    echo_recs.front().payload.get()
                );
                ExpectTrue(orig_pc != nullptr && echo_pc != nullptr &&
                               orig_pc->points.size() == echo_pc->points.size(),
                           "Echoed lidar point cloud size should exactly match original");
            }
        }
    }

    app.Playback().Stop();
    ExpectTrue(app.Playback().GetState().status == robot_replay::PlaybackStatus::Stopped,
               "Playback status should be Stopped after Stop()");
}

// 异步测试算法：用于验证早期输出缓存、虚拟时钟推进、Flush 尾部排空、Block 零丢帧背压、以及 IAlgoLogger 动态文本解析
class AsyncLifecycleTestAlgo final : public robot_replay::algo::IAlgoModule {
public:
    robot_replay::algo::AlgoCapabilities Capabilities() const override {
        robot_replay::algo::AlgoCapabilities caps;
        caps.name = "async_lifecycle_test_algo";
        caps.version = "1.0.0";
        caps.default_output_prefix = "/async_test";
        caps.subscriptions.push_back({robot_replay::algo::DataType::Pose3D, "*"});
        return caps;
    }

    bool Init(const robot_replay::algo::AlgoInitConfig& config,
              OutputCallback on_output,
              std::string& /*out_error*/) override {
        prefix_ = config.output_prefix.empty() ? "/async_test" : config.output_prefix;
        on_output_ = std::move(on_output);

        // 1. 建流前立即发出早期输出与日志，验证 AlgoRunner 不会静默丢弃
        robot_replay::algo::AlgoMessage early;
        early.topic = prefix_ + "/lifecycle";
        early.data_type = robot_replay::algo::DataType::Details;
        early.data_ts_ms = 500;
        early.arrival_ts_ms = 500;
        robot_replay::algo::Details d;
        d.entries.emplace_back("phase", "init_early");
        early.payload = std::move(d);
        on_output_(std::move(early));

        EmitLog(500, "1, 500 100 AsyncTest:30 [INFO] early init log");

        stop_worker_ = false;
        worker_ = std::thread([this]() { WorkerLoop(); });
        return true;
    }

    void OnInput(const robot_replay::algo::AlgoMessage& message) override {
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            queue_.push_back(message);
        }
        queue_cv_.notify_one();
    }

    void Flush() override {
        {
            std::unique_lock<std::mutex> lock(queue_mutex_);
            flush_cv_.wait(lock, [this]() { return queue_.empty() && active_jobs_ == 0; });
        }
        // 在 Flush 末尾输出尾部事件，验证客户端不会提前关闭流导致尾部结果丢失
        const int64_t ts = VirtualClock() ? VirtualClock()->NowMs() : 0;
        robot_replay::algo::AlgoMessage tail;
        tail.topic = prefix_ + "/lifecycle";
        tail.data_type = robot_replay::algo::DataType::Details;
        tail.data_ts_ms = ts;
        tail.arrival_ts_ms = ts;
        robot_replay::algo::Details d;
        d.entries.emplace_back("phase", "flush_tail");
        d.entries.emplace_back("virtual_clock_ms", std::to_string(ts));
        tail.payload = std::move(d);
        if (on_output_) {
            on_output_(std::move(tail));
        }
    }

    void Shutdown() override {
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            stop_worker_ = true;
        }
        queue_cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
        on_output_ = nullptr;
    }

private:
    void WorkerLoop() {
        while (true) {
            robot_replay::algo::AlgoMessage msg;
            {
                std::unique_lock<std::mutex> lock(queue_mutex_);
                queue_cv_.wait(lock, [this]() { return stop_worker_ || !queue_.empty(); });
                if (stop_worker_ && queue_.empty()) {
                    return;
                }
                msg = std::move(queue_.front());
                queue_.pop_front();
                ++active_jobs_;
            }

            // 模拟异步计算耗时
            std::this_thread::sleep_for(std::chrono::milliseconds(4));

            if (on_output_) {
                robot_replay::algo::AlgoMessage out = msg;
                out.topic = prefix_ + "/pose_out";
                on_output_(std::move(out));
            }
            if (msg.data_ts_ms == 3005) {
                // 通过注入 logger 完整回传多行原生 Perceptor 日志（含自定义 METRIC 行）
                EmitLog(0,
                        "10, 3005 77 TrackTask:88 [WARN] velocity spike detected\n"
                        "11, 3005 77 Scheduler:99 Dispatching RockPerceptorMessageType message=4\n"
                        "12, 3005 77 MetricTask:120 [ERROR] METRIC:score=98.5");
            }

            {
                std::lock_guard<std::mutex> lock(queue_mutex_);
                --active_jobs_;
            }
            flush_cv_.notify_all();
        }
    }

    std::string prefix_;
    OutputCallback on_output_;
    std::mutex queue_mutex_;
    std::condition_variable queue_cv_;
    std::condition_variable flush_cv_;
    std::deque<robot_replay::algo::AlgoMessage> queue_;
    int active_jobs_ = 0;
    bool stop_worker_ = false;
    std::thread worker_;
};

// 测试 4：P0 会话生命周期（早期输出不丢 + Flush 尾部排空 + Block 零丢帧背压 + 虚拟时钟 + IAlgoLogger 动态文本解析派生发布）
void TestLifecycleEarlyOutputFlushBackpressureAndLogger() {
    auto module = std::make_unique<AsyncLifecycleTestAlgo>();
    robot_replay::rpc::AlgoRunner runner(std::move(module));

    std::string err;
    ExpectTrue(runner.Start("127.0.0.1:0", err), "Async runner start should succeed: " + err);
    const std::string endpoint = "127.0.0.1:" + std::to_string(runner.BoundPort());

    std::mutex pub_mutex;
    std::vector<robot_replay::DataRecord> published;
    robot_replay::SimulationContext ctx(
        robot_replay::JsonValue::MakeObject(),
        [&pub_mutex, &published](robot_replay::DataRecord rec) {
            std::lock_guard<std::mutex> lock(pub_mutex);
            published.push_back(std::move(rec));
        }
    );

    auto log_parser = std::make_shared<robot_replay::PerceptorTextLogParser>(true);
    log_parser->AddLineDeriver(
        [](const robot_replay::DataRecord& parsed_log,
           const robot_replay::PerceptorLogLineMeta* meta,
           std::vector<robot_replay::DataRecord>& out_derived) {
            const auto* lp = dynamic_cast<const robot_replay::TextLogPayload*>(parsed_log.payload.get());
            if (lp == nullptr) {
                return;
            }
            const size_t pos = lp->content.find("METRIC:");
            if (pos == std::string::npos) {
                return;
            }
            auto det = std::make_shared<robot_replay::DetailsPayload>();
            det->entries.emplace_back("metric_raw", lp->content.substr(pos + 7));
            if (meta != nullptr) {
                det->entries.emplace_back("location", meta->location);
            }
            robot_replay::DataRecord derived;
            derived.topic = "/async_test/derived_metric";
            derived.data_type = robot_replay::DataType::Details;
            derived.data_ts_ms = parsed_log.data_ts_ms;
            derived.arrival_ts_ms = parsed_log.arrival_ts_ms;
            derived.payload = std::move(det);
            out_derived.push_back(std::move(derived));
        }
    );

    robot_replay::rpc::GrpcAlgoBridge bridge;
    robot_replay::rpc::GrpcAlgoBridgeOptions opts;
    opts.mode = robot_replay::rpc::ALGO_MODE_ATTACH;
    opts.endpoint = endpoint;
    opts.output_prefix = "/async_test";
    opts.log_topic = "/async_test/perceptor_log";
    opts.max_send_queue_size = 4;
    opts.overflow_policy = robot_replay::rpc::SendOverflowPolicy::Block;
    opts.init_session_timeout_ms = 10000;
    opts.stop_drain_timeout_ms = 5000;
    opts.stop_session_timeout_ms = 5000;
    opts.text_log_parser = log_parser;
    opts.auto_subscribe = true;

    ExpectTrue(bridge.Start(ctx, opts, err), "Async bridge Start should succeed: " + err);

    constexpr int BURST_COUNT = 20;
    for (int i = 0; i < BURST_COUNT; ++i) {
        ctx.DispatchInput(MakeSamplePose3D(3000 + i));
    }

    // 立即 Stop，验证 Block 背压 + Flush() 排空确保全部 20 帧 + 早期输出 + 尾部输出零丢失
    const auto stats_before_stop = bridge.GetStats();
    bridge.Stop();
    runner.Shutdown();

    ExpectTrue(stats_before_stop.dropped_count == 0,
               "Block backpressure mode must guarantee zero dropped frames");

    bool saw_early_details = false;
    bool saw_flush_tail = false;
    bool saw_early_info_log = false;
    bool saw_warn_log = false;
    bool saw_dispatch_log = false;
    bool saw_error_log = false;
    bool saw_derived_metric = false;
    int pose_out_count = 0;

    std::lock_guard<std::mutex> lock(pub_mutex);
    for (const auto& rec : published) {
        if (rec.topic == "/async_test/pose_out" && rec.data_type == robot_replay::DataType::Pose3D) {
            ++pose_out_count;
        } else if (rec.topic == "/async_test/lifecycle" &&
                   rec.data_type == robot_replay::DataType::Details) {
            const auto* det = dynamic_cast<const robot_replay::DetailsPayload*>(rec.payload.get());
            if (det != nullptr && !det->entries.empty()) {
                if (det->entries[0].second == "init_early") {
                    saw_early_details = true;
                } else if (det->entries[0].second == "flush_tail") {
                    saw_flush_tail = true;
                    ExpectTrue(det->entries.size() >= 2 &&
                                   det->entries[1].second == std::to_string(3000 + BURST_COUNT - 1),
                               "VirtualClock in Flush() should match latest input timestamp");
                }
            }
        } else if (rec.topic == "/async_test/perceptor_log" &&
                   rec.data_type == robot_replay::DataType::TextLog) {
            const auto* lp = dynamic_cast<const robot_replay::TextLogPayload*>(rec.payload.get());
            if (lp != nullptr) {
                if (lp->tag == "INFO" && lp->content.find("early init log") != std::string::npos) {
                    saw_early_info_log = true;
                } else if (lp->tag == "WARN" && rec.data_ts_ms == 3005) {
                    saw_warn_log = true;
                } else if (lp->tag == "DISPATCH" && rec.data_ts_ms == 3005) {
                    saw_dispatch_log = true;
                } else if (lp->tag == "ERROR" && lp->content.find("METRIC:score=98.5") != std::string::npos) {
                    saw_error_log = true;
                }
            }
        } else if (rec.topic == "/async_test/derived_metric" &&
                   rec.data_type == robot_replay::DataType::Details) {
            const auto* det = dynamic_cast<const robot_replay::DetailsPayload*>(rec.payload.get());
            if (det != nullptr && det->entries.size() >= 2 &&
                det->entries[0].second == "score=98.5" &&
                det->entries[1].second == "MetricTask:120") {
                saw_derived_metric = true;
            }
        }
    }

    ExpectTrue(saw_early_details, "Early Details emitted during Init() must be buffered & delivered");
    ExpectTrue(saw_early_info_log, "Early IAlgoLogger log emitted during Init() must be delivered");
    ExpectTrue(pose_out_count == BURST_COUNT,
               "All 20 async frames must arrive after Flush() (got " +
                   std::to_string(pose_out_count) + ")");
    ExpectTrue(saw_flush_tail, "Tail Details emitted during Flush() must be delivered before close");
    ExpectTrue(saw_warn_log, "Multi-line raw logger WARN line should be split & tagged");
    ExpectTrue(saw_dispatch_log, "Multi-line raw logger DISPATCH line should be split & tagged");
    ExpectTrue(saw_error_log, "Multi-line raw logger ERROR line should be split & tagged");
    ExpectTrue(saw_derived_metric, "Custom PerceptorTextLogParser LineDeriver should emit Details");
}

// 测试 5：SubprocessManager 环境变量注入、工作目录、stdout/stderr 捕获与异常退出监听
void TestSubprocessEnvCwdStderrAndCrashDetection() {
#if !defined(_WIN32)
    robot_replay::rpc::SubprocessManager proc;
    std::mutex mu;
    std::vector<std::string> stdout_lines;
    std::vector<std::string> stderr_lines;
    std::atomic<bool> exit_cb_called{false};
    int observed_exit_code = 0;
    int observed_sig = 0;

    robot_replay::rpc::SubprocessOptions opts;
    opts.executable_path = "/bin/sh";
    opts.args = {"-c", "pwd; echo ENV=$RR_TEST_ENV; echo err_diagnostic >&2; exit 7"};
    opts.working_directory = "/tmp";
    opts.env_vars["RR_TEST_ENV"] = "nezha_ok";
    opts.capture_output = true;
    opts.on_output = [&](bool is_stderr, const std::string& line) {
        std::lock_guard<std::mutex> lock(mu);
        if (is_stderr) {
            stderr_lines.push_back(line);
        } else {
            stdout_lines.push_back(line);
        }
    };
    opts.on_exit = [&](int code, int sig) {
        observed_exit_code = code;
        observed_sig = sig;
        exit_cb_called.store(true);
    };

    std::string err;
    ExpectTrue(proc.Start(opts, err), "SubprocessManager::Start(/bin/sh) should succeed: " + err);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!exit_cb_called.load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    proc.Stop();

    ExpectTrue(exit_cb_called.load(), "Unexpected subprocess exit should invoke on_exit callback");
    ExpectTrue(observed_exit_code == 7 && observed_sig == 0,
               "Subprocess exit code should be 7 (got " + std::to_string(observed_exit_code) + ")");

    std::lock_guard<std::mutex> lock(mu);
    const bool has_tmp_cwd = std::any_of(stdout_lines.begin(), stdout_lines.end(), [](const std::string& s) {
        return s == "/tmp" || s == "/private/tmp";
    });
    const bool has_env = std::any_of(stdout_lines.begin(), stdout_lines.end(), [](const std::string& s) {
        return s == "ENV=nezha_ok";
    });
    ExpectTrue(has_tmp_cwd, "Subprocess working directory should be /tmp");
    ExpectTrue(has_env, "Subprocess should receive injected RR_TEST_ENV=nezha_ok");
    ExpectTrue(proc.RecentStderrSummary().find("err_diagnostic") != std::string::npos,
               "Subprocess RecentStderrSummary should capture stderr line");
#endif
}

// 测试 6（按需启用）：当环境变量 TOF_DYNAMIC_OBSTACLE_SIM_BIN 指向真实独立编译的 tof_dynamic_obstacle_sim 时，
// 使用 SHARE_DIR 真实 Nezha 日志验证 libperceptor.a 独立进程 gRPC 全链路数据交换、虚拟时钟与 logger 回传。
void TestRealNezhaTofDynamicObstacleSimIfConfigured() {
    const char* sim_bin_env = std::getenv("TOF_DYNAMIC_OBSTACLE_SIM_BIN");
    if (sim_bin_env == nullptr || std::string(sim_bin_env).empty()) {
        return;
    }
    const std::string sim_bin(sim_bin_env);
    if (!std::filesystem::exists(sim_bin)) {
        std::cerr << "[FAIL] TOF_DYNAMIC_OBSTACLE_SIM_BIN does not exist: " << sim_bin << "\n";
        ++g_failed_checks;
        return;
    }

    const std::string log_dir =
        std::string(ROBOT_REPLAY_SOURCE_DIR) +
        "/SHARE_DIR/000218.20261123113518944_SIMU0123456789_2026112323PRI_Nezha_M_merged";
    if (!std::filesystem::exists(log_dir)) {
        return;
    }

    robot_replay::AppController app(robot_replay::DualBufferConfig{}, {});
    app.RegisterWorkspace(
        robot_replay::rpc::TofDynamicObstacleSimWorkspace::WORKSPACE_NAME,
        [sim_bin]() {
            return std::make_unique<robot_replay::rpc::TofDynamicObstacleSimWorkspace>(sim_bin);
        }
    );

    robot_replay::JsonValue switch_args = robot_replay::JsonValue::MakeObject();
    switch_args.SetField("name", robot_replay::rpc::TofDynamicObstacleSimWorkspace::WORKSPACE_NAME);
    const auto switch_res = app.ExecuteCommand("workspace.select", switch_args);
    ExpectTrue(switch_res.ok,
               "Selecting tof_dynamic_obstacle_sim should succeed: " + switch_res.error_message);

    ExpectTrue(app.Playback().SetDirectory(log_dir), "SetDirectory(Nezha log) should succeed");
    ExpectTrue(app.Playback().SetTargetSpeed("MAX"), "SetTargetSpeed(MAX) should succeed");
    ExpectTrue(app.Playback().Play(), "Play() should launch tof_dynamic_obstacle_sim and start");

    auto has_topic = [](const std::vector<std::string>& topics, const std::string& wanted) {
        return std::find(topics.begin(), topics.end(), wanted) != topics.end();
    };

    bool saw_algo_log = false;
    bool saw_algo_pose = false;
    bool saw_algo_occ = false;
    bool saw_algo_filtered = false;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        app.TickPlayback(50);
        const auto& store = app.Playback().Store();
        saw_algo_log = has_topic(store.ListTopicsByType(robot_replay::DataType::TextLog), "/algo/log");
        saw_algo_pose = has_topic(store.ListTopicsByType(robot_replay::DataType::Pose3D), "/algo/pose");
        saw_algo_occ = has_topic(
            store.ListTopicsByType(robot_replay::DataType::OccupancyMap3D),
            "/algo/occupancy_map_3d_point_counts"
        );
        saw_algo_filtered = has_topic(
            store.ListTopicsByType(robot_replay::DataType::PointCloud3D),
            "/algo/filtered_tof_point_cloud"
        );
        if (saw_algo_log && saw_algo_pose && saw_algo_occ && saw_algo_filtered) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    ExpectTrue(saw_algo_log, "Real Nezha sim should emit /algo/log via IAlgoLogger");
    ExpectTrue(saw_algo_pose, "Real Nezha sim should emit /algo/pose");
    ExpectTrue(saw_algo_occ, "Real Nezha sim should emit /algo/occupancy_map_3d_point_counts");
    ExpectTrue(saw_algo_filtered, "Real Nezha sim should emit /algo/filtered_tof_point_cloud");

    app.Playback().Stop();
}

}  // namespace

int main() {
    TestCodecAndEchoStaticLibRoundTrip();
    TestAttachModeTcpBridge();
    TestManagedSubprocessWithPlaybackController();
    TestLifecycleEarlyOutputFlushBackpressureAndLogger();
    TestSubprocessEnvCwdStderrAndCrashDetection();
    TestRealNezhaTofDynamicObstacleSimIfConfigured();

    if (g_failed_checks > 0) {
        std::cerr << "[grpc_echo_test] FAILED with " << g_failed_checks << " errors.\n";
        return 1;
    }

    std::cout << "[grpc_echo_test] All checks passed.\n";
    return 0;
}
