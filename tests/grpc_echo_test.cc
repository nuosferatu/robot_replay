#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "algo/echo_algo.h"
#include "core/model/data_types.h"
#include "core/state/app_controller.h"
#include "rpc/algo_message_codec.h"
#include "rpc/algo_runner.h"
#include "rpc/grpc_algo_bridge.h"
#include "rpc/grpc_echo_workspace.h"
#include "rpc/record_codec.h"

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
    robot_replay::SinglePath sp;
    sp.points.push_back(robot_replay::PathPoint{0.0, 0.0, 0.0, 1.0, 0.0, 0.0});
    sp.points.push_back(robot_replay::PathPoint{1.0, 2.0, 0.5, 0.0, 1.0, 0.0});
    payload->paths.push_back(std::move(sp));

    robot_replay::DataRecord rec;
    rec.topic = "/input/path/global";
    rec.data_type = robot_replay::DataType::Path;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

robot_replay::DataRecord MakeSampleMarkerArray(int64_t ts_ms) {
    auto payload = std::make_shared<robot_replay::MarkerArrayPayload>();
    payload->markers.push_back(robot_replay::MarkerRect2D{1.0, 2.0, 3.0, 4.0, 0.5});
    payload->markers.push_back(robot_replay::MarkerCircle2D{0.5, -0.5, 1.2});
    payload->markers.push_back(robot_replay::MarkerLine2D{0.0, 0.0, 1.0, 2.0});
    payload->markers.push_back(robot_replay::MarkerArrow2D{1.0, 1.0, 2.0, 3.0});
    payload->markers.push_back(robot_replay::MarkerText2D{0.0, 1.0, 0.3, 0.2, "hello2d"});
    payload->markers.push_back(robot_replay::MarkerTriangle2D{0.0, 0.0, 1.0, 0.0, 0.0, 1.0});
    payload->markers.push_back(
        robot_replay::MarkerPolygon2D{{{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}}}
    );
    payload->markers.push_back(robot_replay::MarkerSphere3D{1.0, 2.0, 3.0, 0.4});
    payload->markers.push_back(
        robot_replay::MarkerCube3D{1.0, 2.0, 3.0, 0.5, 0.6, 0.7, 0.1, 0.2, 0.3}
    );
    payload->markers.push_back(robot_replay::MarkerCone3D{0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.3});
    payload->markers.push_back(robot_replay::MarkerCylinder3D{0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.2});
    payload->markers.push_back(robot_replay::MarkerLine3D{0.0, 0.0, 0.0, 1.0, 2.0, 3.0});
    payload->markers.push_back(robot_replay::MarkerArrow3D{0.0, 0.0, 0.0, 3.0, 2.0, 1.0});
    payload->markers.push_back(robot_replay::MarkerText3D{1.0, 2.0, 3.0, 0.5, "hello3d"});
    payload->markers.push_back(
        robot_replay::MarkerPolygon3D{{{0.0, 0.0, 0.0}, {1.0, 0.0, 0.5}, {0.0, 1.0, 1.0}}}
    );

    robot_replay::DataRecord rec;
    rec.topic = "/input/markers/all";
    rec.data_type = robot_replay::DataType::MarkerArray;
    rec.data_ts_ms = ts_ms;
    rec.arrival_ts_ms = ts_ms;
    rec.payload = std::move(payload);
    return rec;
}

// 测试 1：验证全部 12 种平台数据类型（含 15 种 Marker 图元）的双向编解码与 Echo 静态库无损往返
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
        MakeSampleMarkerArray(1110)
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

    ExpectTrue(outputs.size() == inputs.size(), "EchoAlgo should emit all 12 records");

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

    const auto* markers =
        dynamic_cast<const robot_replay::MarkerArrayPayload*>(decoded_all[11].payload.get());
    ExpectTrue(markers != nullptr && markers->markers.size() == 15,
               "MarkerArray payload with all 15 primitive variants should round-trip");
    if (markers != nullptr && markers->markers.size() == 15) {
        const auto* text3d = std::get_if<robot_replay::MarkerText3D>(&markers->markers[13]);
        ExpectTrue(text3d != nullptr && text3d->text == "hello3d",
                   "MarkerText3D variant should round-trip");
        const auto* poly3d = std::get_if<robot_replay::MarkerPolygon3D>(&markers->markers[14]);
        ExpectTrue(poly3d != nullptr && poly3d->vertices.size() == 3,
                   "MarkerPolygon3D variant should round-trip");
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

}  // namespace

int main() {
    TestCodecAndEchoStaticLibRoundTrip();
    TestAttachModeTcpBridge();
    TestManagedSubprocessWithPlaybackController();

    if (g_failed_checks > 0) {
        std::cerr << "[grpc_echo_test] FAILED with " << g_failed_checks << " errors.\n";
        return 1;
    }

    std::cout << "[grpc_echo_test] All checks passed.\n";
    return 0;
}
