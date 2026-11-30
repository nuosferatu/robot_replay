#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "core/model/data_types.h"
#include "core/parsers/builtin_parsers.h"
#include "core/selection/scene_picker.h"
#include "core/state/app_controller.h"
#include "core/state/renderer_config.h"
#include "core/storage/config_store.h"
#include "core/workspace/tof_dynamic_obstacle_workspace.h"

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

template <typename T>
void AppendLe(std::vector<uint8_t>& buf, T value) {
    const size_t offset = buf.size();
    buf.resize(offset + sizeof(T));
    std::memcpy(buf.data() + offset, &value, sizeof(T));
}

struct SyntheticTofPoint {
    int16_t x_mm = 0;
    int16_t y_mm = 0;
    int16_t z_mm = 0;
    uint16_t amplitude = 100;
    uint8_t row = 0;
    uint8_t col = 0;
    float confidence = 1.0f;
};

void AppendBin10ToFWithExpose(std::vector<uint8_t>& buf,
                              uint32_t ts_ms,
                              uint8_t tof_id,
                              uint8_t data_type,
                              uint32_t expose_time,
                              const std::vector<SyntheticTofPoint>& pts) {
    AppendLe<uint32_t>(buf, 0xFADC0132U);  // Bin10Type_ToFWithExpose
    AppendLe<uint32_t>(buf, ts_ms);
    // robotPos (16 bytes) + odoPos (16 bytes) + yawSpeed (4 bytes) = 36 bytes
    for (int i = 0; i < 36; ++i) {
        buf.push_back(0);
    }
    const uint32_t bits =
        static_cast<uint32_t>(data_type & 0x0FU) | (static_cast<uint32_t>(tof_id & 0x0FU) << 4);
    AppendLe<uint32_t>(buf, bits);
    AppendLe<uint32_t>(buf, expose_time);
    AppendLe<int32_t>(buf, static_cast<int32_t>(pts.size()));
    for (const auto& pt : pts) {
        AppendLe<int16_t>(buf, pt.x_mm);
        AppendLe<int16_t>(buf, pt.y_mm);
        AppendLe<int16_t>(buf, pt.z_mm);
        AppendLe<uint16_t>(buf, pt.amplitude);
        buf.push_back(pt.row);
        buf.push_back(pt.col);
        AppendLe<float>(buf, pt.confidence);
    }
}

void AppendBin10OptionalFlags(std::vector<uint8_t>& buf,
                              uint32_t ts_ms,
                              const std::vector<uint8_t>& flags) {
    AppendLe<uint32_t>(buf, 0x01DC0132U);  // Bin10Type_OptionalItem
    AppendLe<uint32_t>(buf, ts_ms);
    AppendLe<uint16_t>(buf, 0);
    AppendLe<uint16_t>(buf, 0);
    AppendLe<uint32_t>(buf, static_cast<uint32_t>(flags.size()));
    buf.insert(buf.end(), flags.begin(), flags.end());
}

void TestMultiTofDataTypeAndRendererConfig() {
    using namespace robot_replay;

    // 1. 验证 MultiTofPointsPayload 为非 POD 的 C++20 类型，且仅允许 Pose3D 位姿同步
    static_assert(!std::is_trivial_v<MultiTofPointsPayload>,
                  "MultiTofPointsPayload must not be trivial POD");
    static_assert(!std::is_standard_layout_v<MultiTofPointsPayload>,
                  "MultiTofPointsPayload must not be standard-layout POD");

    DataType parsed_type = DataType::Unknown;
    ExpectTrue(TryParseDataType("multi_tof_points", parsed_type) &&
                   parsed_type == DataType::MultiTofPoints,
               "TryParseDataType should parse multi_tof_points");
    ExpectTrue(DataTypeToString(DataType::MultiTofPoints) == "multi_tof_points",
               "DataTypeToString should format MultiTofPoints");

    const auto sync_types = ListSupportedSyncPoseTypes(DataType::MultiTofPoints);
    ExpectTrue(sync_types.size() == 1 && sync_types[0] == DataType::Pose3D,
               "MultiTofPoints must support ONLY Pose3D sync");
    ExpectTrue(IsSyncCompatible(DataType::MultiTofPoints, DataType::Pose3D),
               "MultiTofPoints must be compatible with Pose3D");
    ExpectTrue(!IsSyncCompatible(DataType::MultiTofPoints, DataType::Pose2D),
               "MultiTofPoints must NOT be compatible with Pose2D");

    // 2. 验证专用渲染器配置：三个 tof_id 独立选色 + 仅接受 pose_3d 同步 + JSON 往返
    RendererKind parsed_kind = RendererKind::PointCloud;
    ExpectTrue(TryParseRendererKind("multi_tof_points", parsed_kind) &&
                   parsed_kind == RendererKind::MultiTofPoints,
               "TryParseRendererKind should parse multi_tof_points");
    ExpectTrue(ExpectedDataTypeForRenderer(RendererKind::MultiTofPoints) ==
                   DataType::MultiTofPoints,
               "ExpectedDataTypeForRenderer should map MultiTofPoints");

    auto cfg = std::dynamic_pointer_cast<MultiTofPointsRendererConfig>(
        CreateDefaultRendererConfig(RendererKind::MultiTofPoints));
    ExpectTrue(cfg != nullptr, "CreateDefaultRendererConfig should return MultiTofPointsRendererConfig");
    ExpectTrue(cfg->top_color != cfg->rear_color &&
                   cfg->rear_color != cfg->bottom_color &&
                   cfg->top_color != cfg->bottom_color,
               "Default colors for the 3 tof_id sub-clouds must be distinct");

    std::string err;
    JsonValue bad_sync = JsonValue::MakeObject();
    bad_sync.SetField("sync_pose_type", "pose_2d");
    ExpectTrue(!cfg->ApplyPatch(bad_sync, err),
               "MultiTofPointsRendererConfig must reject pose_2d sync");

    JsonValue good_patch = JsonValue::MakeObject();
    good_patch.SetField("topic", "/input/tof/multi_points");
    good_patch.SetField("sync_pose_type", "pose_3d");
    good_patch.SetField("sync_pose_topic", "/input/localization/slam_pose_3d");
    good_patch.SetField("top_color", "red");
    good_patch.SetField("rear_color", "blue");
    good_patch.SetField("bottom_color", "purple");
    good_patch.SetField("point_size", 5.0);
    ExpectTrue(cfg->ApplyPatch(good_patch, err),
               "MultiTofPointsRendererConfig should accept valid pose_3d sync and 3 colors");

    const JsonValue serialized = cfg->ToJson();
    auto restored = std::dynamic_pointer_cast<MultiTofPointsRendererConfig>(
        DeserializeRendererConfig(serialized));
    ExpectTrue(restored != nullptr, "DeserializeRendererConfig should restore MultiTofPoints");
    ExpectTrue(restored->top_color == "red" &&
                   restored->rear_color == "blue" &&
                   restored->bottom_color == "purple",
               "Three independent tof colors must round-trip through JSON");
    ExpectTrue(restored->sync_pose_type == "pose_3d" &&
                   restored->sync_pose_topic == "/input/localization/slam_pose_3d",
               "Pose3D sync binding must round-trip through JSON");

    // 3. 验证 ScenePicker 支持 MultiTofPoints 对象级与元素级框选（含 Pose3D 同步变换与 tof_id 溯源）
    WorldSnapshot snap;
    snap.valid = true;
    snap.timestamp_ms = 2000;
    snap.has_resolved_sync_poses = true;

    auto payload = std::make_shared<MultiTofPointsPayload>();
    TofSubCloud top_sub;
    top_sub.sensor_id = TofSensorId::Top;
    top_sub.points.push_back(TofPoint3D{1.0f, 0.0f, 0.2f, 120, 0, 0, 0.9f, 0});
    payload->SubCloud(TofSensorId::Top) = top_sub;

    TofSubCloud bottom_sub;
    bottom_sub.sensor_id = TofSensorId::Bottom;
    bottom_sub.points.push_back(TofPoint3D{0.0f, 1.0f, 0.1f, 80, 1, 2, 0.8f, 0});
    payload->SubCloud(TofSensorId::Bottom) = bottom_sub;

    TopicSlice mt_slice;
    mt_slice.topic = "/input/tof/multi_points";
    mt_slice.data_type = DataType::MultiTofPoints;
    mt_slice.matched_ts_ms = 2000;
    mt_slice.records_at_ts.push_back(
        {"/input/tof/multi_points", DataType::MultiTofPoints, 2000, 2000, payload});
    snap.topics[{DataType::MultiTofPoints, "/input/tof/multi_points"}] = mt_slice;

    auto pose3d = std::make_shared<Pose3DPayload>(Pose3DPayload::FromPositionYaw(1.0, 2.0, 0.5, 0.0));
    snap.sync_poses_by_ts[{DataType::Pose3D, "/input/localization/slam_pose_3d", 2000}] =
        {"/input/localization/slam_pose_3d", DataType::Pose3D, 2000, 2000, pose3d};

    cfg->id = "renderer_mt";
    cfg->name = "Multi ToF";
    cfg->enabled = true;

    CameraState cam;
    cam.target_x = 1.5;
    cam.target_y = 2.5;
    cam.target_z = 0.6;
    cam.distance = 8.0;

    ScreenSelectionBox full_ndc;
    full_ndc.x0 = -1.0;
    full_ndc.y0 = -1.0;
    full_ndc.x1 = 1.0;
    full_ndc.y1 = 1.0;
    full_ndc.viewport_width = 800.0;
    full_ndc.viewport_height = 600.0;
    full_ndc.use_ndc = true;

    SelectionOptions obj_opts;
    obj_opts.granularity = SelectionGranularity::Object;
    const auto obj_res = ExecuteBoxSelection(snap, {cfg}, CoordFrame::Map, cam, full_ndc, obj_opts);
    ExpectTrue(obj_res.total_matched_count == 1 && obj_res.items.size() == 1,
               "Object-level pick should match 1 MultiTofPoints object");
    ExpectTrue(obj_res.items[0].id.entity_kind == PickableEntityKind::MultiTofPointsObject,
               "Picked entity kind should be MultiTofPointsObject");

    SelectionOptions elem_opts;
    elem_opts.granularity = SelectionGranularity::Element;
    const auto elem_res = ExecuteBoxSelection(snap, {cfg}, CoordFrame::Map, cam, full_ndc, elem_opts);
    ExpectTrue(elem_res.total_matched_count == 2 && elem_res.items.size() == 2,
               "Element-level pick should match 2 points across tof_id=0 and tof_id=2");
    ExpectNear(elem_res.items[0].details.FindField("x")->AsDouble().value_or(0.0),
               2.0, 1e-4, "Synced top point X should equal 1.0 + 1.0");
    ExpectTrue(elem_res.items[0].details.FindField("tof_id")->AsInt().value_or(-1) == 0,
               "First picked point should record tof_id=0");
    ExpectTrue(elem_res.items[1].details.FindField("tof_id")->AsInt().value_or(-1) == 2,
               "Second picked point should record tof_id=2");
}

void TestSyntheticParsersAndWorkspaceSplit() {
    using namespace robot_replay;

    const std::filesystem::path tmp_dir =
        std::filesystem::temp_directory_path() / "robot_replay_nezha_synthetic_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir, ec);

    // 1. 写入含 3 个 tof_id（0=top, 1=rear, 2=bottom）及 optional flags 的合成 NAV_binId10.log
    {
        std::vector<uint8_t> bin;
        AppendBin10ToFWithExpose(bin, 10000, 0, 4, 50, {{1000, -500, 250, 120, 1, 2, 0.9f}});
        AppendBin10OptionalFlags(bin, 10000, {7});
        AppendBin10ToFWithExpose(bin, 10000, 1, 4, 60, {{-2000, 3000, 500, 90, 3, 4, 0.8f}});
        AppendBin10ToFWithExpose(bin, 10000, 2, 3, 70, {{500, 200, -100, 150, 5, 6, 0.7f}});
        AppendBin10ToFWithExpose(bin, 10100, 0, 4, 50, {{1100, -400, 300, 110, 0, 0, 0.95f}});

        std::ofstream out(tmp_dir / "NAV_binId10.log", std::ios::binary);
        out.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
    }

    // 2. 写入标准秒级格式与旧格式兼容的 PERCEPTOR_slamPose3D.log（10.000 秒 -> 10000 ms）
    {
        std::ofstream out(tmp_dir / "PERCEPTOR_slamPose3D.log");
        out << "10.000 slamPose3D 1.25 -0.50 0.30 0.0 0.0 0.0 2.0\n";  // 非单位四元数，应自动归一化
        out << "10.100 slamPose3D 2.00 0.00 0.35 0.0 0.0 0.70710678 0.70710678\n";
    }

    // 3. 写入覆盖 7 类标签的 PERCEPTOR_normal.log
    {
        std::ofstream out(tmp_dir / "PERCEPTOR_normal.log");
        out << "2026/11/23 11:32:34 10000 PERCEPTOR P1234\n";
        out << "0, 10000 T1234 dispatch:269 [info]  Dispatching RockPerceptorMessageType message: 1\n";
        out << "1, 10010 T1234 response:910 [info]  Broadcasting message type: 228\n";
        out << "2, 10020 T1234 main:10 [fatal]  Fatal crash\n";
        out << "3, 10030 T1234 main:11 [err]  Some error\n";
        out << "4, 10040 T1234 main:12 [warn]  Some warning\n";
        out << "5, 10050 T1234 main:13 [info]  Normal info\n";
        out << "6, 10060 T1234 main:14 [debug]  Verbose debug\n";
    }

    // 直接测试 PerceptorLogParser 的全部标签分类
    {
        PerceptorLogParser parser;
        const auto log_path = tmp_dir / "PERCEPTOR_normal.log";
        ExpectTrue(parser.CanParse(log_path) && parser.Open(log_path),
                   "PerceptorLogParser should open synthetic PERCEPTOR_normal.log");
        std::vector<DataRecord> recs;
        while (parser.ReadNextBatch(16, recs)) {
        }
        parser.Close();
        ExpectTrue(recs.size() == 7, "PerceptorLogParser should parse 7 valid header lines");
        const std::array<const char*, 7> expected_tags = {
            "DISPATCH", "RESPONSE", "FATAL", "ERROR", "WARN", "INFO", "DEBUG"
        };
        for (size_t i = 0; i < 7 && i < recs.size(); ++i) {
            const auto* txt = dynamic_cast<const TextLogPayload*>(recs[i].payload.get());
            ExpectTrue(txt != nullptr && txt->tag == expected_tags[i],
                       std::string("PerceptorLogParser tag mismatch at index ") + std::to_string(i));
        }
    }

    // 通过 AppController 切换到 tof_dynamic_obstacle 工作区并完整回放，校验 /input 与三个 /sim/tof/* 点云 topic
    {
        AppController controller;
        const auto& avail = controller.GetState().available_workspaces;
        ExpectTrue(std::find(avail.begin(), avail.end(), "tof_dynamic_obstacle") != avail.end(),
                   "tof_dynamic_obstacle workspace must be registered and discoverable");

        JsonValue ws_args = JsonValue::MakeObject();
        ws_args.SetField("name", "tof_dynamic_obstacle");
        ExpectTrue(controller.ExecuteCommand("workspace.select", ws_args).ok,
                   "workspace.select(tof_dynamic_obstacle) should succeed");
        ExpectTrue(controller.GetState().active_workspace == "tof_dynamic_obstacle",
                   "Active workspace should be tof_dynamic_obstacle");

        // 校验默认布局中含 MultiTofPoints 专用渲染器
        bool has_multi_tof_renderer = false;
        for (const auto& r : controller.GetState().renderers) {
            if (r && r->Kind() == RendererKind::MultiTofPoints) {
                has_multi_tof_renderer = true;
                break;
            }
        }
        ExpectTrue(has_multi_tof_renderer,
                   "tof_dynamic_obstacle default layout should include MultiTofPoints renderer");

        JsonValue dir_args = JsonValue::MakeObject();
        dir_args.SetField("path", tmp_dir.string());
        ExpectTrue(controller.ExecuteCommand("data.set_directory", dir_args).ok,
                   "data.set_directory should succeed");
        JsonValue speed_args = JsonValue::MakeObject();
        speed_args.SetField("speed", "MAX");
        ExpectTrue(controller.ExecuteCommand("playback.set_speed", speed_args).ok,
                   "playback.set_speed(MAX) should succeed");
        ExpectTrue(controller.ExecuteCommand("playback.play").ok, "playback.play should succeed");

        for (int iter = 0; iter < 100; ++iter) {
            controller.Playback().Tick(50);
            if (controller.Playback().GetState().loading_finished &&
                controller.Playback().GetState().staging_queue_records == 0 &&
                controller.Playback().GetState().status == PlaybackStatus::Paused) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        const auto snap_10000 = controller.Playback().Store().BuildSnapshot(10000);
        const auto* multi_slice =
            snap_10000.FindTopic(DataType::MultiTofPoints, "/input/tof/multi_points");
        ExpectTrue(multi_slice != nullptr && multi_slice->LatestRecord() != nullptr,
                   "Default /input/tof/multi_points must remain present in tof_dynamic_obstacle");
        if (multi_slice != nullptr && multi_slice->LatestRecord() != nullptr) {
            const auto* multi_payload =
                dynamic_cast<const MultiTofPointsPayload*>(multi_slice->LatestRecord()->payload.get());
            ExpectTrue(multi_payload != nullptr &&
                           multi_payload->SubCloud(TofSensorId::Top).has_value() &&
                           multi_payload->SubCloud(TofSensorId::Rear).has_value() &&
                           multi_payload->SubCloud(TofSensorId::Bottom).has_value(),
                       "t=10000 MultiTofPoints should aggregate all 3 tof_id sub-clouds");
            if (multi_payload != nullptr && multi_payload->SubCloud(TofSensorId::Top).has_value() &&
                !multi_payload->SubCloud(TofSensorId::Top)->points.empty()) {
                ExpectTrue(multi_payload->SubCloud(TofSensorId::Top)->points[0].flag == 7,
                           "Optional flag byte should be decoded onto tof_id=0 point");
            }
        }

        // 校验按传感器 tof_id 拆分发布到三个 PointCloud3D topic
        const auto* top_slice =
            snap_10000.FindTopic(DataType::PointCloud3D, TofDynamicObstacleWorkspace::TOPIC_TOP);
        const auto* rear_slice =
            snap_10000.FindTopic(DataType::PointCloud3D, TofDynamicObstacleWorkspace::TOPIC_REAR);
        const auto* bottom_slice =
            snap_10000.FindTopic(DataType::PointCloud3D, TofDynamicObstacleWorkspace::TOPIC_BOTTOM);
        ExpectTrue(top_slice != nullptr && top_slice->LatestRecord() != nullptr,
                   "tof_dynamic_obstacle must publish tof_id=0 to /sim/tof/top (PointCloud3D)");
        ExpectTrue(rear_slice != nullptr && rear_slice->LatestRecord() != nullptr,
                   "tof_dynamic_obstacle must publish tof_id=1 to /sim/tof/rear (PointCloud3D)");
        ExpectTrue(bottom_slice != nullptr && bottom_slice->LatestRecord() != nullptr,
                   "tof_dynamic_obstacle must publish tof_id=2 to /sim/tof/bottom (PointCloud3D)");

        if (top_slice && top_slice->LatestRecord() && rear_slice && rear_slice->LatestRecord() &&
            bottom_slice && bottom_slice->LatestRecord()) {
            const auto* top_pc =
                dynamic_cast<const PointCloudPayload*>(top_slice->LatestRecord()->payload.get());
            const auto* rear_pc =
                dynamic_cast<const PointCloudPayload*>(rear_slice->LatestRecord()->payload.get());
            const auto* bottom_pc =
                dynamic_cast<const PointCloudPayload*>(bottom_slice->LatestRecord()->payload.get());
            ExpectTrue(top_pc != nullptr && top_pc->points.size() == 1, "top PointCloud has 1 point");
            ExpectTrue(rear_pc != nullptr && rear_pc->points.size() == 1, "rear PointCloud has 1 point");
            ExpectTrue(bottom_pc != nullptr && bottom_pc->points.size() == 1, "bottom PointCloud has 1 point");
            if (top_pc && !top_pc->points.empty() && rear_pc && !rear_pc->points.empty() &&
                bottom_pc && !bottom_pc->points.empty()) {
                ExpectNear(top_pc->points[0].x, 1.0, 1e-5, "top point x=1.0m");
                ExpectNear(top_pc->points[0].intensity, 0.9, 1e-5, "top point confidence->intensity");
                ExpectNear(rear_pc->points[0].x, -2.0, 1e-5, "rear point x=-2.0m");
                ExpectNear(bottom_pc->points[0].z, -0.1, 1e-5, "bottom point z=-0.1m");
            }
        }

        // 校验 Pose3D 归一化与同步绑定
        const auto* pose_rec =
            snap_10000.FindSyncedPose(DataType::Pose3D, "/input/localization/slam_pose_3d", 10000);
        ExpectTrue(pose_rec != nullptr && pose_rec->payload != nullptr,
                   "Synced Pose3D should be resolved for MultiTofPoints at t=10000");
        if (pose_rec != nullptr && pose_rec->payload != nullptr) {
            const auto* pose_payload = dynamic_cast<const Pose3DPayload*>(pose_rec->payload.get());
            ExpectTrue(pose_payload != nullptr, "Synced payload should be Pose3DPayload");
            if (pose_payload != nullptr) {
                ExpectNear(pose_payload->x, 1.25, 1e-6, "slamPose3D x");
                ExpectNear(pose_payload->qw, 1.0, 1e-6, "slamPose3D quaternion must be normalized");
            }
        }

        controller.ExecuteCommand("playback.stop");
    }

    std::filesystem::remove_all(tmp_dir, ec);
}

void TestRealNezhaMergedLogDirectory() {
    using namespace robot_replay;

    const std::filesystem::path log_dir =
        std::filesystem::path(ROBOT_REPLAY_SOURCE_DIR) /
        "COPY_LOG_HERE/000218.20261123113518944_SIMU0123456789_2026112323PRI_Nezha_M_merged";
    if (!std::filesystem::exists(log_dir)) {
        std::cout << "[SKIP] Real log directory not found: " << log_dir << "\n";
        return;
    }

    // 1. 直接验证 NAV_binId10.log -> MultiTofPointsParser
    {
        MultiTofPointsParser parser;
        const auto bin10_path = log_dir / "NAV_binId10.log";
        ExpectTrue(parser.CanParse(bin10_path) && parser.Open(bin10_path),
                   "MultiTofPointsParser should open real NAV_binId10.log");
        size_t frame_count = 0;
        size_t top_frames = 0;
        size_t rear_frames = 0;
        size_t bottom_frames = 0;
        int64_t first_ts = 0;
        int64_t last_ts = 0;
        std::vector<DataRecord> batch;
        while (parser.ReadNextBatch(256, batch)) {
            for (const auto& rec : batch) {
                if (frame_count == 0) {
                    first_ts = rec.data_ts_ms;
                }
                last_ts = rec.data_ts_ms;
                const auto* mt = dynamic_cast<const MultiTofPointsPayload*>(rec.payload.get());
                ExpectTrue(mt != nullptr, "Real NAV_binId10 record must carry MultiTofPointsPayload");
                if (mt != nullptr) {
                    if (mt->SubCloud(TofSensorId::Top).has_value()) {
                        ++top_frames;
                    }
                    if (mt->SubCloud(TofSensorId::Rear).has_value()) {
                        ++rear_frames;
                    }
                    if (mt->SubCloud(TofSensorId::Bottom).has_value()) {
                        ++bottom_frames;
                    }
                }
                ++frame_count;
            }
            batch.clear();
        }
        parser.Close();
        std::cout << "[INFO] NAV_binId10.log parsed: frames=" << frame_count
                  << " (top=" << top_frames << ", rear=" << rear_frames
                  << ", bottom=" << bottom_frames << "), ts=[" << first_ts << ", " << last_ts
                  << "]\n";
        ExpectTrue(frame_count == 1507, "Real NAV_binId10.log should yield 1507 MultiTofPoints frames");
        ExpectTrue(top_frames == 1507, "Real NAV_binId10.log should have 1507 top sub-clouds");
        ExpectTrue(rear_frames == 1506, "Real NAV_binId10.log should have 1506 rear sub-clouds");
        ExpectTrue(bottom_frames == 0, "Real NAV_binId10.log has 0 bottom sub-clouds");
        ExpectTrue(first_ts == 41559523 && last_ts == 41718226,
                   "Real NAV_binId10.log timestamp range should match [41559523, 41718226]");
    }

    // 2. 直接验证 PERCEPTOR_slamPose3D.log -> SlamPose3DParser
    {
        SlamPose3DParser parser;
        const auto pose_path = log_dir / "PERCEPTOR_slamPose3D.log";
        ExpectTrue(parser.CanParse(pose_path) && parser.Open(pose_path),
                   "SlamPose3DParser should open real PERCEPTOR_slamPose3D.log");
        size_t count = 0;
        int64_t first_ts = 0;
        int64_t last_ts = 0;
        double last_x = 0.0;
        std::vector<DataRecord> batch;
        while (parser.ReadNextBatch(512, batch)) {
            for (const auto& rec : batch) {
                if (count == 0) {
                    first_ts = rec.data_ts_ms;
                }
                last_ts = rec.data_ts_ms;
                const auto* p = dynamic_cast<const Pose3DPayload*>(rec.payload.get());
                ExpectTrue(p != nullptr, "Real PERCEPTOR_slamPose3D record must carry Pose3DPayload");
                if (p != nullptr) {
                    const double norm =
                        std::sqrt(p->qx * p->qx + p->qy * p->qy + p->qz * p->qz + p->qw * p->qw);
                    ExpectNear(norm, 1.0, 1e-4, "Real Pose3D quaternion must be unit length");
                    last_x = p->x;
                }
                ++count;
            }
            batch.clear();
        }
        parser.Close();
        std::cout << "[INFO] PERCEPTOR_slamPose3D.log parsed: records=" << count
                  << ", ts=[" << first_ts << ", " << last_ts << "], last_x=" << last_x << "\n";
        ExpectTrue(count == 7586, "Real PERCEPTOR_slamPose3D.log should yield 7586 Pose3D records");
        ExpectTrue(first_ts == 41559436 && last_ts == 41718523,
                   "Real PERCEPTOR_slamPose3D.log timestamp range should match [41559436, 41718523]");
        ExpectNear(last_x, 2.464144, 1e-5, "Real PERCEPTOR_slamPose3D.log last x position");
    }

    // 3. 直接验证 PERCEPTOR_normal.log -> PerceptorLogParser
    {
        PerceptorLogParser parser;
        const auto log_path = log_dir / "PERCEPTOR_normal.log";
        ExpectTrue(parser.CanParse(log_path) && parser.Open(log_path),
                   "PerceptorLogParser should open real PERCEPTOR_normal.log");
        size_t count = 0;
        std::map<std::string, size_t> tag_counts;
        int64_t first_ts = 0;
        int64_t last_ts = 0;
        std::vector<DataRecord> batch;
        while (parser.ReadNextBatch(2048, batch)) {
            for (const auto& rec : batch) {
                if (count == 0) {
                    first_ts = rec.data_ts_ms;
                }
                last_ts = rec.data_ts_ms;
                const auto* txt = dynamic_cast<const TextLogPayload*>(rec.payload.get());
                ExpectTrue(txt != nullptr && !txt->content.empty(),
                           "Real PERCEPTOR_normal record must carry non-empty TextLogPayload");
                if (txt != nullptr) {
                    ++tag_counts[txt->tag];
                }
                ++count;
            }
            batch.clear();
        }
        parser.Close();
        std::cout << "[INFO] PERCEPTOR_normal.log parsed: records=" << count
                  << ", ts=[" << first_ts << ", " << last_ts << "]"
                  << ", DISPATCH=" << tag_counts["DISPATCH"]
                  << ", RESPONSE=" << tag_counts["RESPONSE"]
                  << ", WARN=" << tag_counts["WARN"]
                  << ", INFO=" << tag_counts["INFO"]
                  << ", DEBUG=" << tag_counts["DEBUG"] << "\n";
        ExpectTrue(count == 132310, "Real PERCEPTOR_normal.log should yield 132310 TextLog records");
        ExpectTrue(tag_counts["DISPATCH"] == 24833, "DISPATCH tag count should match 24833");
        ExpectTrue(tag_counts["RESPONSE"] == 758, "RESPONSE tag count should match 758");
        ExpectTrue(tag_counts["WARN"] == 7577, "WARN tag count should match 7577");
        ExpectTrue(tag_counts["DEBUG"] == 90663, "DEBUG tag count should match 90663");
        ExpectTrue(first_ts == 41554644 && last_ts == 41718523,
                   "Real PERCEPTOR_normal.log timestamp range should match [41554644, 41718523]");
    }

    // 4. 端到端验证：使用 tof_dynamic_obstacle 工作区加载真实日志目录并校验同步与拆分发布
    {
        AppController controller;
        JsonValue ws_args = JsonValue::MakeObject();
        ws_args.SetField("name", "tof_dynamic_obstacle");
        ExpectTrue(controller.ExecuteCommand("workspace.select", ws_args).ok,
                   "Select tof_dynamic_obstacle for real log replay");

        // 仅聚焦待测三个解析器以加快端到端回放验证（仍验证完整加载与分发流水线）
        JsonValue dir_args = JsonValue::MakeObject();
        dir_args.SetField("path", log_dir.string());
        ExpectTrue(controller.ExecuteCommand("data.set_directory", dir_args).ok,
                   "Set real Nezha log directory");
        JsonValue speed_args = JsonValue::MakeObject();
        speed_args.SetField("speed", "MAX");
        ExpectTrue(controller.ExecuteCommand("playback.set_speed", speed_args).ok,
                   "Set playback speed MAX");
        ExpectTrue(controller.ExecuteCommand("playback.play").ok,
                   "Start playback on real Nezha log directory");

        // 推进至加载并回放过首批 MultiTofPoints + SlamPose3D（t >= 41560500）
        for (int iter = 0; iter < 400; ++iter) {
            controller.Playback().Tick(50);
            if (controller.Playback().GetState().max_played_ts_ms >= 41560500) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        const auto snap = controller.Playback().Store().BuildSnapshot(41559630);
        const auto* mt_slice = snap.FindTopic(DataType::MultiTofPoints, "/input/tof/multi_points");
        const auto* pose_slice =
            snap.FindTopic(DataType::Pose3D, "/input/localization/slam_pose_3d");
        const auto* top_slice =
            snap.FindTopic(DataType::PointCloud3D, TofDynamicObstacleWorkspace::TOPIC_TOP);
        const auto* rear_slice =
            snap.FindTopic(DataType::PointCloud3D, TofDynamicObstacleWorkspace::TOPIC_REAR);

        ExpectTrue(mt_slice != nullptr && mt_slice->LatestRecord() != nullptr,
                   "Real replay snapshot at 41559630 should have /input/tof/multi_points");
        ExpectTrue(pose_slice != nullptr && pose_slice->LatestRecord() != nullptr,
                   "Real replay snapshot at 41559630 should have /input/localization/slam_pose_3d");
        ExpectTrue(top_slice != nullptr && top_slice->LatestRecord() != nullptr,
                   "Real replay snapshot at 41559630 should have /sim/tof/top");
        ExpectTrue(rear_slice != nullptr && rear_slice->LatestRecord() != nullptr,
                   "Real replay snapshot at 41559630 should have /sim/tof/rear");

        if (top_slice && top_slice->LatestRecord() && rear_slice && rear_slice->LatestRecord()) {
            const auto* top_pc =
                dynamic_cast<const PointCloudPayload*>(top_slice->LatestRecord()->payload.get());
            const auto* rear_pc =
                dynamic_cast<const PointCloudPayload*>(rear_slice->LatestRecord()->payload.get());
            ExpectTrue(top_pc != nullptr && top_pc->points.size() == 1500,
                       "Real /sim/tof/top should have 1500 points at 41559630");
            ExpectTrue(rear_pc != nullptr && rear_pc->points.size() == 1500,
                       "Real /sim/tof/rear should have 1500 points at 41559630");
        }

        const auto* synced_pose =
            snap.FindSyncedPose(DataType::Pose3D, "/input/localization/slam_pose_3d", 41559630);
        ExpectTrue(synced_pose != nullptr && synced_pose->data_ts_ms <= 41559630,
                   "Real MultiTofPoints at 41559630 should resolve synced Pose3D <= 41559630");

        const auto logs = controller.Playback().Store().QueryLogsUpTo(
            "/input/perceptor/log", 41559630, 50);
        ExpectTrue(!logs.empty(),
                   "Real replay should populate /input/perceptor/log TextLog entries");

        controller.ExecuteCommand("playback.stop");
    }
}

}  // namespace

int main() {
    TestMultiTofDataTypeAndRendererConfig();
    TestSyntheticParsersAndWorkspaceSplit();
    TestRealNezhaMergedLogDirectory();

    if (g_failed_checks != 0) {
        std::cerr << "nezha_tof_workspace_test FAILED (" << g_failed_checks << " failed checks)\n";
        return 1;
    }

    std::cout << "nezha_tof_workspace_test PASSED\n";
    return 0;
}
