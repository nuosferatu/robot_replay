#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "core/parsers/builtin_parsers.h"
#include "core/state/app_controller.h"

namespace {

int g_failed_checks = 0;

void ExpectTrue(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "[FAIL] " << message << "\n";
        ++g_failed_checks;
    }
}

// 仅限单元测试内部使用的临时数据集构造器（含点云、位姿、同毫秒多条日志与局部相邻帧乱序），
// 生产代码不承载任何模拟数据生成逻辑。
bool CreateTestFixtureDirectory(const std::filesystem::path& target_dir,
                                int frame_count,
                                int64_t start_ts_ms) {
    struct CloudHeader {
        int64_t data_ts_ms = 0;
        uint64_t frame_id = 0;
        uint32_t point_count = 0;
        uint32_t reserved = 0;
    };
    struct CloudFrame {
        CloudHeader header;
        std::vector<robot_replay::Point3f> points;
    };
    struct PoseRow {
        int64_t ts_ms = 0;
        uint64_t frame_id = 0;
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        double yaw = 0.0;
    };
    struct LogRow {
        int64_t ts_ms = 0;
        std::string tag;
        std::string source;
        std::string message;
    };

    std::error_code ec;
    std::filesystem::create_directories(target_dir, ec);
    if (ec) {
        return false;
    }

    std::vector<CloudFrame> clouds;
    std::vector<PoseRow> poses;
    std::vector<LogRow> logs;

    for (int i = 0; i < frame_count; ++i) {
        const int64_t ts_ms = start_ts_ms + static_cast<int64_t>(i) * 100;
        CloudFrame frame;
        frame.header.data_ts_ms = ts_ms;
        frame.header.frame_id = static_cast<uint64_t>(i + 1);
        frame.points.push_back({1.5f + static_cast<float>(i) * 0.02f, 0.2f, 0.05f, 0.8f});
        frame.points.push_back({2.0f, -0.3f, 0.04f, 0.6f});
        frame.header.point_count = static_cast<uint32_t>(frame.points.size());
        clouds.push_back(std::move(frame));
        logs.push_back({ts_ms, "DISPATCH", "lidar_driver.cc:142", "dispatch cloud frame=" + std::to_string(i + 1)});
    }

    for (int i = 0; i < frame_count * 2; ++i) {
        const int64_t ts_ms = start_ts_ms + static_cast<int64_t>(i) * 50;
        poses.push_back({ts_ms, static_cast<uint64_t>(i + 1), static_cast<double>(i) * 0.1, 0.0, 0.0, 0.05});
        logs.push_back({ts_ms, "DISPATCH", "localization_node.cc:88", "dispatch pose frame=" + std::to_string(i + 1)});
        if (i % 5 == 0) {
            logs.push_back({ts_ms, "DEBUG", "planner_core.cc:214", "horizon check ok"});
        }
    }

    auto shuffle_local = [](auto& items) {
        for (size_t i = 3; i + 2 < items.size(); i += 7) {
            std::swap(items[i], items[i + 2]);
        }
    };
    shuffle_local(clouds);
    shuffle_local(poses);
    shuffle_local(logs);

    {
        std::ofstream out(target_dir / "pointcloud.bin", std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        out.write(reinterpret_cast<const char*>(&robot_replay::POINTCLOUD_BIN_MAGIC),
                  sizeof(robot_replay::POINTCLOUD_BIN_MAGIC));
        out.write(reinterpret_cast<const char*>(&robot_replay::POINTCLOUD_BIN_VERSION),
                  sizeof(robot_replay::POINTCLOUD_BIN_VERSION));
        for (const auto& f : clouds) {
            out.write(reinterpret_cast<const char*>(&f.header), sizeof(f.header));
            out.write(reinterpret_cast<const char*>(f.points.data()),
                      static_cast<std::streamsize>(f.points.size() * sizeof(robot_replay::Point3f)));
        }
    }

    {
        std::ofstream out(target_dir / "pose.txt", std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        out << "# timestamp_ms frame_id x y z yaw_rad\n";
        for (const auto& p : poses) {
            out << p.ts_ms << ' ' << p.frame_id << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.yaw << '\n';
        }
    }

    {
        std::ofstream out(target_dir / "runtime.log", std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        out << "# timestamp_ms|LEVEL|source|message\n";
        for (const auto& l : logs) {
            out << l.ts_ms << '|' << l.tag << '|' << l.source << '|' << l.message << '\n';
        }
    }
    return true;
}

void WaitUntilLoadingFinished(robot_replay::AppController& controller) {
    for (int i = 0; i < 200; ++i) {
        controller.TickPlayback(20);
        if (controller.Playback().GetState().loading_finished) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void WaitUntilFullyEmitted(robot_replay::AppController& controller) {
    for (int i = 0; i < 400; ++i) {
        controller.TickPlayback(50);
        if (controller.Playback().GetState().loading_finished &&
            controller.Playback().StagingQueue().Empty()) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

void TestSampleGenerationAndDualBufferOrdering() {
    const auto temp_dir =
        std::filesystem::temp_directory_path() / "robot_replay_m1_engine_test_data";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);

    // 1. 生成包含点云二进制、位姿文本、分发/混合日志且带局部乱序的模拟数据集
    const bool generated = CreateTestFixtureDirectory(temp_dir, 40, 10000);
    ExpectTrue(generated, "CreateTestFixtureDirectory should succeed");
    ExpectTrue(std::filesystem::exists(temp_dir / "pointcloud.bin"), "pointcloud.bin created");
    ExpectTrue(std::filesystem::exists(temp_dir / "pose.txt"), "pose.txt created");
    ExpectTrue(std::filesystem::exists(temp_dir / "runtime.log"), "runtime.log created");

    // 2. 选定目录后在点击 Play 前绝不预加载
    robot_replay::DualBufferConfig fast_cfg;
    fast_cfg.front_window_capacity = 32;
    fast_cfg.flush_ratio = 0.8;
    fast_cfg.throttle_delay_ms = 0;

    robot_replay::AppController controller(fast_cfg);
    robot_replay::JsonValue dir_args = robot_replay::JsonValue::MakeObject();
    dir_args.SetField("path", temp_dir.string());
    ExpectTrue(controller.ExecuteCommand("data.set_directory", dir_args).ok,
               "data.set_directory should succeed");
    ExpectTrue(!controller.Playback().GetState().has_data,
               "selecting directory must NOT preload data before Play");
    ExpectTrue(controller.Playback().Store().GetBounds().total_records == 0,
               "store must remain empty before Play");

    // 3. 点击 Play 启动异步全速双 Buffer 加载，验证阶段一重排进入待分发队列，且暂停时闸门不会提前倾倒全部数据
    ExpectTrue(controller.ExecuteCommand("playback.play").ok, "playback.play should succeed");
    controller.TickPlayback(20);
    controller.ExecuteCommand("playback.pause");
    WaitUntilLoadingFinished(controller);

    const auto stats = controller.Playback().GetBufferStats();
    ExpectTrue(stats.finished, "dual buffer loader should finish at full speed even when paused");
    ExpectTrue(stats.files_opened == 3, "all 3 sample files should be opened");
    ExpectTrue(stats.out_of_order_fixed > 0,
               "dual buffer should detect and reorder injected local out-of-order frames");
    ExpectTrue(stats.records_committed == stats.records_read,
               "all read records should be committed into staging queue");
    ExpectTrue(controller.Playback().StagingQueue().Size() > 0,
               "in Follow Playback mode while paused, undispatched records must stay in staging queue");

    // 4. 验证毫秒精度下同毫秒多条日志被完整保留进同一个快照切片
    const auto bounds = controller.Playback().Store().GetBounds();
    ExpectTrue(bounds.has_data, "store should have initial frame after loading");
    const auto first_snap = controller.Playback().Store().BuildSnapshot(bounds.start_ts_ms);
    ExpectTrue(first_snap.valid, "first snapshot should be valid");
    const auto* log_slice = first_snap.FindTopic(robot_replay::DataType::TextLog, "/input/system/log");
    ExpectTrue(log_slice != nullptr && log_slice->records_at_ts.size() >= 2,
               "multiple log entries at the same millisecond should be preserved together");

    // 5. 验证按类型单步（在跟随回放模式下推进分发闸门）与任意 Seek 的快照 100% 一致性
    robot_replay::JsonValue filter_args = robot_replay::JsonValue::MakeObject();
    filter_args.SetField("filter", "/input/lidar/front_ground");
    controller.ExecuteCommand("playback.set_step_filter", filter_args);

    const int64_t ts_before = controller.Playback().GetState().current_ts_ms;
    ExpectTrue(controller.ExecuteCommand("playback.step_next").ok,
               "step_next on pointcloud topic should advance dispatch gate and succeed");
    const int64_t ts_after_step = controller.Playback().GetState().current_ts_ms;
    ExpectTrue(ts_after_step > ts_before, "step_next should advance cursor timestamp");

    const std::string snap_json_first =
        controller.Playback().GetCurrentSnapshot().ToJson().ToJsonString();

    // 往回单步后再 Seek 回去，结果必须完全一致
    ExpectTrue(controller.ExecuteCommand("playback.step_prev").ok, "step_prev should succeed");
    robot_replay::JsonValue seek_args = robot_replay::JsonValue::MakeObject();
    seek_args.SetField("timestamp_ms", ts_after_step);
    ExpectTrue(controller.ExecuteCommand("playback.seek", seek_args).ok, "seek should succeed");
    const std::string snap_json_second =
        controller.Playback().GetCurrentSnapshot().ToJson().ToJsonString();
    ExpectTrue(snap_json_first == snap_json_second,
               "revisiting the same timestamp must yield identical snapshot");

    // 切至 MAX 极速播完全部待分发队列以检验完整加载总量与二次播放一致性
    robot_replay::JsonValue max_speed = robot_replay::JsonValue::MakeObject();
    max_speed.SetField("speed", "MAX");
    controller.ExecuteCommand("playback.set_speed", max_speed);
    controller.ExecuteCommand("playback.play");
    WaitUntilFullyEmitted(controller);
    const int64_t total_emitted_records = controller.Playback().Store().GetBounds().total_records;
    int64_t input_emitted_records = 0;
    for (const auto& td : controller.Playback().Store().ListTopics()) {
        if (td.topic.rfind("/input/", 0) == 0) {
            input_emitted_records += td.record_count;
        }
    }
    ExpectTrue(input_emitted_records == stats.records_read &&
                   total_emitted_records >= stats.records_read,
               "all staged /input/* records should be emitted into TimelineStore once played to end");

    // 6. 验证点云-位姿同步类型兼容性查询
    const auto compat = controller.Playback().Store().ListCompatibleSyncTopics(
        robot_replay::DataType::PointCloud3D);
    ExpectTrue(compat.size() == 1 && compat[0] == "/input/localization/pose",
               "PointCloud3D should discover compatible Pose topic");

    // 7. 验证 Decay 过期时间窗口过滤
    robot_replay::JsonValue decay_args = robot_replay::JsonValue::MakeObject();
    decay_args.SetField("topic", "/input/lidar/front_ground");
    decay_args.SetField("decay_ms", 20);
    controller.ExecuteCommand("channel.set_decay", decay_args);
    const auto decayed_snap =
        controller.Playback().Store().BuildSnapshot(bounds.start_ts_ms + 50);
    const auto* decayed_cloud =
        decayed_snap.FindTopic(robot_replay::DataType::PointCloud3D, "/input/lidar/front_ground");
    ExpectTrue(decayed_cloud != nullptr && decayed_cloud->expired_by_decay,
               "pointcloud slice beyond 20ms decay window should be marked expired");

    // 7.5 验证不同数据类型使用相同 Topic 名时，在 TimelineStore 与 WorldSnapshot 中互不冲突
    {
        robot_replay::TimelineStore multi_store;
        robot_replay::DataRecord rec2d;
        rec2d.topic = "POS_SHARED";
        rec2d.data_type = robot_replay::DataType::Pose2D;
        rec2d.data_ts_ms = 1000;
        rec2d.arrival_ts_ms = 1000;
        auto p2d = std::make_shared<robot_replay::Pose2DPayload>();
        p2d->x = 1.5;
        rec2d.payload = p2d;

        robot_replay::DataRecord rec3d;
        rec3d.topic = "POS_SHARED";
        rec3d.data_type = robot_replay::DataType::Pose3D;
        rec3d.data_ts_ms = 1000;
        rec3d.arrival_ts_ms = 1000;
        rec3d.payload = std::make_shared<robot_replay::Pose3DPayload>(
            robot_replay::Pose3DPayload::FromPositionYaw(3.5, 0.0, 2.0, 0.5)
        );

        multi_store.AppendSortedBatch({rec2d, rec3d}, 1000);
        multi_store.SetTopicDecayWindow(robot_replay::DataType::Pose2D, "POS_SHARED", 20);

        const auto snap_same_name = multi_store.BuildSnapshot(1050);
        const auto* s2d = snap_same_name.FindTopic(robot_replay::DataType::Pose2D, "POS_SHARED");
        const auto* s3d = snap_same_name.FindTopic(robot_replay::DataType::Pose3D, "POS_SHARED");
        ExpectTrue(s2d != nullptr && s2d->expired_by_decay,
                   "Pose2D track on shared topic name should expire independently");
        ExpectTrue(s3d != nullptr && !s3d->expired_by_decay && s3d->LatestRecord() != nullptr,
                   "Pose3D track on same topic name must remain valid and unaffected");

        // 7b. 验证渲染器独立 Decay 窗口评估（严格向左回看过去 [t - decay, t]；decay=0 必须同毫秒精确匹配）
        const auto snap_before = multi_store.BuildSnapshot(950);
        ExpectTrue(snap_before.FindTopic(robot_replay::DataType::Pose3D, "POS_SHARED") == nullptr,
                   "snapshot at 950ms must NEVER match future 1000ms record on the right side");
        ExpectTrue(!s3d->IsExpiredAt(1000, 0),
                   "decay_ms == 0 must show when timestamp matches exactly (1000 == 1000)");
        ExpectTrue(s3d->IsExpiredAt(1001, 0),
                   "decay_ms == 0 must hide when 1ms later (1001 - 1000 == 1 > 0)");
        ExpectTrue(s3d->IsExpiredAt(999, 100),
                   "future slice (matched_ts=1000 > query_ts=999) must never be shown even within 100ms");
        ExpectTrue(!s3d->IsExpiredAt(1100, 100),
                   "renderer decay_ms == 100 must remain valid at exact past boundary (1100 - 1000 == 100)");
        ExpectTrue(s3d->IsExpiredAt(1101, 100),
                   "renderer decay_ms == 100 must expire when age is 101ms");
        ExpectTrue(!s3d->IsExpiredAt(snap_same_name.timestamp_ms, 50),
                   "renderer decay_ms == 50 must remain valid at exact boundary (1050 - 1000 == 50)");
        ExpectTrue(s3d->IsExpiredAt(snap_same_name.timestamp_ms, 49),
                   "renderer decay_ms == 49 must expire when age is 50ms");
        ExpectTrue(s2d->IsExpiredAt(snap_same_name.timestamp_ms, 100),
                   "topic-level expired_by_decay flag must still take effect");
    }

    // 8. 验证 Stop 彻底清缓存，二次播放行为与首次完全一致
    ExpectTrue(controller.ExecuteCommand("playback.stop").ok, "playback.stop should succeed");
    ExpectTrue(!controller.Playback().GetState().has_data,
               "Stop must clear has_data state");
    ExpectTrue(controller.Playback().Store().GetBounds().total_records == 0,
               "Stop must completely clear TimelineStore cache");

    ExpectTrue(controller.ExecuteCommand("playback.play").ok,
               "re-playing after Stop should succeed cleanly");
    WaitUntilFullyEmitted(controller);
    ExpectTrue(controller.Playback().Store().GetBounds().total_records == total_emitted_records,
               "second Play after Stop must emit the exact same record count");

    controller.ExecuteCommand("playback.stop");
    std::filesystem::remove_all(temp_dir, ec);
}

void TestSpeedAndRendererManagementCommands() {
    robot_replay::AppController controller;

    // 测试速度档位切换（含 MAX 极速模式与非法字符串拦截）
    robot_replay::JsonValue speed_args = robot_replay::JsonValue::MakeObject();
    speed_args.SetField("speed", "4x");
    ExpectTrue(controller.ExecuteCommand("playback.set_speed", speed_args).ok,
               "set_speed(4x) should succeed");
    ExpectTrue(controller.Playback().GetState().target_speed == "4x",
               "target_speed should be 4x");

    speed_args.SetField("speed", "MAX");
    ExpectTrue(controller.ExecuteCommand("playback.set_speed", speed_args).ok,
               "set_speed(MAX) should succeed");
    ExpectTrue(controller.Playback().GetState().target_speed == "MAX",
               "target_speed should be MAX");

    speed_args.SetField("speed", "invalid");
    ExpectTrue(!controller.ExecuteCommand("playback.set_speed", speed_args).ok,
               "invalid speed label should fail");

    // 测试同 Topic 多渲染器添加、Grid/Axes 新类型、唯一 SyncPoseType 校验与属性更新
    const size_t initial_count = controller.GetState().renderers.size();
    ExpectTrue(initial_count == 5,
               "should initialize 5 default renderers (Grid, Axes, PointCloud, Pose, Log)");

    // 测试添加自定义 Grid 渲染器并修改分辨率/大格参数
    robot_replay::JsonValue add_grid = robot_replay::JsonValue::MakeObject();
    add_grid.SetField("kind", "grid");
    add_grid.SetField("name", "Fine Grid");
    const auto grid_res = controller.ExecuteCommand("renderer.add", add_grid);
    ExpectTrue(grid_res.ok, "renderer.add(grid) should succeed");
    const std::string grid_id = *grid_res.data.FindField("id")->AsString();

    robot_replay::JsonValue upd_grid = robot_replay::JsonValue::MakeObject();
    upd_grid.SetField("id", grid_id);
    upd_grid.SetField("grid_resolution", 0.5);
    upd_grid.SetField("grid_subdivisions", 4);
    upd_grid.SetField("grid_major_cells", 12);
    upd_grid.SetField("color_name", "cyan");
    ExpectTrue(controller.ExecuteCommand("renderer.update", upd_grid).ok,
               "renderer.update on grid attributes should succeed");

    // 测试添加 Axes 渲染器并配置逐轴自定义配色
    robot_replay::JsonValue add_axes = robot_replay::JsonValue::MakeObject();
    add_axes.SetField("kind", "axes");
    const auto axes_res = controller.ExecuteCommand("renderer.add", add_axes);
    ExpectTrue(axes_res.ok, "renderer.add(axes) should succeed");
    const std::string axes_id = *axes_res.data.FindField("id")->AsString();

    robot_replay::JsonValue upd_axes = robot_replay::JsonValue::MakeObject();
    upd_axes.SetField("id", axes_id);
    upd_axes.SetField("shape_style", "arrow");
    upd_axes.SetField("axes_style", "custom");
    upd_axes.SetField("axis_x_color", "amber");
    upd_axes.SetField("line_radius", 0.05);
    upd_axes.SetField("head_ratio", 0.3);
    upd_axes.SetField("head_radius", 0.12);
    const auto upd_axes_res = controller.ExecuteCommand("renderer.update", upd_axes);
    ExpectTrue(upd_axes_res.ok &&
                   *upd_axes_res.data.FindField("shape_style")->AsString() == "arrow" &&
                   std::abs(*upd_axes_res.data.FindField("head_ratio")->AsDouble() - 0.3) < 1e-4 &&
                   std::abs(*upd_axes_res.data.FindField("head_radius")->AsDouble() - 0.12) < 1e-4 &&
                   std::abs(*upd_axes_res.data.FindField("line_radius")->AsDouble() - 0.05) < 1e-4,
               "renderer.update on arrow axes style and radii should succeed");

    // 测试 PointCloud 纯色/色彩映射模式与范围更新
    const std::string default_cloud_id = controller.GetState().renderers[2]->id;
    robot_replay::JsonValue upd_pc_cmap = robot_replay::JsonValue::MakeObject();
    upd_pc_cmap.SetField("id", default_cloud_id);
    upd_pc_cmap.SetField("color_mode", "colormap");
    upd_pc_cmap.SetField("color_channel", "intensity");
    upd_pc_cmap.SetField("colormap", "viridis");
    upd_pc_cmap.SetField("min_value", 0.1);
    upd_pc_cmap.SetField("max_value", 2.5);
    upd_pc_cmap.SetField("decay_ms", 250);
    const auto pc_cmap_res = controller.ExecuteCommand("renderer.update", upd_pc_cmap);
    ExpectTrue(pc_cmap_res.ok &&
                   *pc_cmap_res.data.FindField("color_mode")->AsString() == "colormap" &&
                   *pc_cmap_res.data.FindField("color_channel")->AsString() == "intensity" &&
                   *pc_cmap_res.data.FindField("colormap")->AsString() == "viridis" &&
                   std::abs(*pc_cmap_res.data.FindField("min_value")->AsDouble() - 0.1) < 1e-4 &&
                   std::abs(*pc_cmap_res.data.FindField("max_value")->AsDouble() - 2.5) < 1e-4 &&
                   *pc_cmap_res.data.FindField("decay_ms")->AsInt() == 250,
               "renderer.update on point cloud colormap and decay_ms settings should succeed");

    // 验证负数 decay_ms 自动归零（0 表示仅同毫秒精确匹配）
    robot_replay::JsonValue upd_pc_neg_decay = robot_replay::JsonValue::MakeObject();
    upd_pc_neg_decay.SetField("id", default_cloud_id);
    upd_pc_neg_decay.SetField("decay_ms", -50);
    const auto pc_neg_res = controller.ExecuteCommand("renderer.update", upd_pc_neg_decay);
    ExpectTrue(pc_neg_res.ok && *pc_neg_res.data.FindField("decay_ms")->AsInt() == 0,
               "negative decay_ms should clamp to 0 (exact millisecond match)");

    // 测试 Pose3D 与 Pose2D 样式（arrow / ray / robot）及圆柱/圆形机器人与箭头参数
    const std::string default_pose3d_id = controller.GetState().renderers[3]->id;
    robot_replay::JsonValue upd_p3d = robot_replay::JsonValue::MakeObject();
    upd_p3d.SetField("id", default_pose3d_id);
    upd_p3d.SetField("pose_style", "ray");
    upd_p3d.SetField("length", 2.0);
    upd_p3d.SetField("line_radius", 0.05);
    upd_p3d.SetField("origin_radius", 0.18);
    const auto p3d_res = controller.ExecuteCommand("renderer.update", upd_p3d);
    ExpectTrue(p3d_res.ok &&
                   *p3d_res.data.FindField("pose_style")->AsString() == "ray" &&
                   std::abs(*p3d_res.data.FindField("length")->AsDouble() - 2.0) < 1e-4 &&
                   std::abs(*p3d_res.data.FindField("origin_radius")->AsDouble() - 0.18) < 1e-4,
               "renderer.update on Pose3D ray style should succeed");

    robot_replay::JsonValue upd_p3d_robot = robot_replay::JsonValue::MakeObject();
    upd_p3d_robot.SetField("id", default_pose3d_id);
    upd_p3d_robot.SetField("pose_style", "robot");
    upd_p3d_robot.SetField("robot_color", "cyan");
    upd_p3d_robot.SetField("robot_radius", 0.45);
    upd_p3d_robot.SetField("robot_height", 0.8);
    upd_p3d_robot.SetField("color_name", "red");
    upd_p3d_robot.SetField("length", 1.4);
    upd_p3d_robot.SetField("line_radius", 0.04);
    upd_p3d_robot.SetField("head_ratio", 0.3);
    upd_p3d_robot.SetField("head_radius", 0.14);
    upd_p3d_robot.SetField("decay_ms", 400);
    const auto p3d_robot_res = controller.ExecuteCommand("renderer.update", upd_p3d_robot);
    ExpectTrue(p3d_robot_res.ok &&
                   *p3d_robot_res.data.FindField("pose_style")->AsString() == "robot" &&
                   *p3d_robot_res.data.FindField("robot_color")->AsString() == "cyan" &&
                   std::abs(*p3d_robot_res.data.FindField("robot_radius")->AsDouble() - 0.45) < 1e-4 &&
                   std::abs(*p3d_robot_res.data.FindField("robot_height")->AsDouble() - 0.8) < 1e-4 &&
                   *p3d_robot_res.data.FindField("color_name")->AsString() == "red" &&
                   std::abs(*p3d_robot_res.data.FindField("head_ratio")->AsDouble() - 0.3) < 1e-4 &&
                   std::abs(*p3d_robot_res.data.FindField("head_radius")->AsDouble() - 0.14) < 1e-4 &&
                   *p3d_robot_res.data.FindField("decay_ms")->AsInt() == 400,
               "renderer.update on Pose3D robot cylinder, arrow, and decay_ms parameters should succeed");

    robot_replay::JsonValue add_p2d = robot_replay::JsonValue::MakeObject();
    add_p2d.SetField("kind", "pose_2d");
    add_p2d.SetField("pose_style", "robot");
    add_p2d.SetField("robot_color", "green");
    add_p2d.SetField("robot_radius", 0.4);
    add_p2d.SetField("color_name", "amber");
    add_p2d.SetField("length", 1.5);
    add_p2d.SetField("line_radius", 0.05);
    add_p2d.SetField("head_ratio", 0.28);
    add_p2d.SetField("head_radius", 0.15);
    add_p2d.SetField("decay_ms", 150);
    const auto add_p2d_res = controller.ExecuteCommand("renderer.add", add_p2d);
    ExpectTrue(add_p2d_res.ok &&
                   *add_p2d_res.data.FindField("pose_style")->AsString() == "robot" &&
                   *add_p2d_res.data.FindField("robot_color")->AsString() == "green" &&
                   std::abs(*add_p2d_res.data.FindField("robot_radius")->AsDouble() - 0.4) < 1e-4 &&
                   add_p2d_res.data.FindField("robot_height") == nullptr &&
                   *add_p2d_res.data.FindField("color_name")->AsString() == "amber" &&
                   std::abs(*add_p2d_res.data.FindField("head_ratio")->AsDouble() - 0.28) < 1e-4 &&
                   std::abs(*add_p2d_res.data.FindField("head_radius")->AsDouble() - 0.15) < 1e-4 &&
                   *add_p2d_res.data.FindField("decay_ms")->AsInt() == 150,
               "renderer.add(pose_2d) with robot circle, arrow, and decay_ms parameters should succeed without height");
    const std::string p2d_id = *add_p2d_res.data.FindField("id")->AsString();
    robot_replay::JsonValue rm_p2d = robot_replay::JsonValue::MakeObject();
    rm_p2d.SetField("id", p2d_id);
    ExpectTrue(controller.ExecuteCommand("renderer.remove", rm_p2d).ok, "remove temp pose_2d");

    // 测试默认新增点云渲染器时：名称自动采用最小未占用括号编号（Point Cloud(1)）且 topic/sync 默认 None
    robot_replay::JsonValue default_pc_args = robot_replay::JsonValue::MakeObject();
    default_pc_args.SetField("kind", "point_cloud");
    const auto default_pc_res = controller.ExecuteCommand("renderer.add", default_pc_args);
    ExpectTrue(default_pc_res.ok, "renderer.add(point_cloud) with defaults should succeed");
    const std::string default_pc_id = *default_pc_res.data.FindField("id")->AsString();
    const auto* default_pc_cfg =
        dynamic_cast<const robot_replay::PointCloudRendererConfig*>(
            controller.GetState().renderers.back().get());
    ExpectTrue(default_pc_cfg != nullptr && default_pc_cfg->name == "Point Cloud(1)",
               "second point_cloud should be PointCloudRendererConfig named Point Cloud(1)");
    ExpectTrue(default_pc_cfg != nullptr && default_pc_cfg->topic.empty(),
               "new point_cloud renderer topic must default to empty (None)");
    ExpectTrue(default_pc_cfg != nullptr && default_pc_cfg->sync_pose_type.empty(),
               "new point_cloud renderer sync_pose_type must default to empty (None)");
    ExpectTrue(default_pc_cfg != nullptr && default_pc_cfg->sync_pose_topic.empty(),
               "new point_cloud renderer sync_pose_topic must default to empty (None)");

    // 验证不同渲染器派生配置类的 JSON 序列化严格隔离，不含其他渲染器的冗余字段
    const auto grid_json = controller.GetState().renderers.front()->ToJson();
    ExpectTrue(grid_json.FindField("grid_resolution") != nullptr &&
                   grid_json.FindField("topic") == nullptr &&
                   grid_json.FindField("decay_ms") == nullptr &&
                   grid_json.FindField("axis_x_color") == nullptr,
               "GridRendererConfig JSON must only contain Grid-specific fields");
    ExpectTrue(default_pc_res.data.FindField("point_size") != nullptr &&
                   default_pc_res.data.FindField("decay_ms") != nullptr &&
                   *default_pc_res.data.FindField("decay_ms")->AsInt() == 100 &&
                   default_pc_res.data.FindField("grid_resolution") == nullptr &&
                   default_pc_res.data.FindField("axes_style") == nullptr,
               "PointCloudRendererConfig JSON must default decay_ms to 100 and not contain Grid or Axes fields");

    // 再新增一个点云 -> Point Cloud(2)；删除 Point Cloud(1) 后再新增，应重新补齐占回 Point Cloud(1)
    const auto pc2_res = controller.ExecuteCommand("renderer.add", default_pc_args);
    ExpectTrue(pc2_res.ok && controller.GetState().renderers.back()->name == "Point Cloud(2)",
               "third point_cloud should be named Point Cloud(2)");
    const std::string pc2_id = *pc2_res.data.FindField("id")->AsString();

    robot_replay::JsonValue rm_pc1 = robot_replay::JsonValue::MakeObject();
    rm_pc1.SetField("id", default_pc_id);
    ExpectTrue(controller.ExecuteCommand("renderer.remove", rm_pc1).ok, "remove Point Cloud(1)");

    const auto pc1_reused_res = controller.ExecuteCommand("renderer.add", default_pc_args);
    ExpectTrue(pc1_reused_res.ok && controller.GetState().renderers.back()->name == "Point Cloud(1)",
               "adding after removing (1) must reuse smallest free index Point Cloud(1)");
    const std::string pc1_reused_id = *pc1_reused_res.data.FindField("id")->AsString();

    // 测试点云渲染器严格校验 sync_pose_type + 手动预设自定义 sync_pose_topic
    robot_replay::JsonValue add_args = robot_replay::JsonValue::MakeObject();
    add_args.SetField("kind", "point_cloud");
    add_args.SetField("name", "Point Cloud Extra");
    add_args.SetField("topic", "/custom/lidar_top");
    add_args.SetField("sync_pose_type", "pose_2d");
    add_args.SetField("sync_pose_topic", "POS1");
    add_args.SetField("color_name", "green");
    const auto add_res = controller.ExecuteCommand("renderer.add", add_args);
    ExpectTrue(add_res.ok, "renderer.add(point_cloud) with custom topic & POS1 should succeed");

    const std::string cloud_id = *add_res.data.FindField("id")->AsString();

    // 测试 Duplicate：完全复制属性、按最小未占用 (1)/(2) 命名且默认追加在列表最底部
    robot_replay::JsonValue dup_args = robot_replay::JsonValue::MakeObject();
    dup_args.SetField("id", cloud_id);
    const auto dup1_res = controller.ExecuteCommand("renderer.duplicate", dup_args);
    ExpectTrue(dup1_res.ok, "renderer.duplicate (first copy) should succeed");
    const std::string dup1_id = *dup1_res.data.FindField("id")->AsString();
    ExpectTrue(*dup1_res.data.FindField("name")->AsString() == "Point Cloud Extra(1)",
               "first duplicate name should have (1) suffix");
    ExpectTrue(controller.GetState().renderers.back()->id == dup1_id,
               "duplicated renderer must be appended at the bottom");
    ExpectTrue(*dup1_res.data.FindField("topic")->AsString() == "/custom/lidar_top" &&
                   *dup1_res.data.FindField("sync_pose_topic")->AsString() == "POS1" &&
                   *dup1_res.data.FindField("color_name")->AsString() == "green",
               "duplicate must copy all renderer properties");

    const auto dup2_res = controller.ExecuteCommand("renderer.duplicate", dup_args);
    ExpectTrue(dup2_res.ok, "renderer.duplicate (second copy) should succeed");
    const std::string dup2_id = *dup2_res.data.FindField("id")->AsString();
    ExpectTrue(*dup2_res.data.FindField("name")->AsString() == "Point Cloud Extra(2)",
               "second duplicate name should increment suffix to (2)");
    ExpectTrue(controller.GetState().renderers.back()->id == dup2_id,
               "second duplicate must also be appended at the bottom");

    // 测试渲染器上移与下移（以及到达最顶/最底时的越界保护）
    robot_replay::JsonValue mv_down_bottom = robot_replay::JsonValue::MakeObject();
    mv_down_bottom.SetField("id", dup2_id);
    mv_down_bottom.SetField("direction", "down");
    ExpectTrue(!controller.ExecuteCommand("renderer.move", mv_down_bottom).ok,
               "moving bottom renderer down must fail");

    robot_replay::JsonValue mv_up = robot_replay::JsonValue::MakeObject();
    mv_up.SetField("id", dup2_id);
    mv_up.SetField("direction", "up");
    ExpectTrue(controller.ExecuteCommand("renderer.move", mv_up).ok, "moving bottom renderer up");
    ExpectTrue(controller.GetState().renderers.back()->id == dup1_id,
               "dup1 should now be at the bottom after moving dup2 up");

    robot_replay::JsonValue mv_down = robot_replay::JsonValue::MakeObject();
    mv_down.SetField("id", dup2_id);
    mv_down.SetField("direction", "down");
    ExpectTrue(controller.ExecuteCommand("renderer.move", mv_down).ok, "moving dup2 back down");
    ExpectTrue(controller.GetState().renderers.back()->id == dup2_id,
               "dup2 should return to the bottom after moving back down");

    // 非法 sync_pose_type 必须被严格拦截
    robot_replay::JsonValue bad_sync_type = robot_replay::JsonValue::MakeObject();
    bad_sync_type.SetField("id", cloud_id);
    bad_sync_type.SetField("sync_pose_type", "text_log");
    ExpectTrue(!controller.ExecuteCommand("renderer.update", bad_sync_type).ok,
               "unsupported sync_pose_type must be rejected");

    robot_replay::JsonValue upd_args = robot_replay::JsonValue::MakeObject();
    upd_args.SetField("id", cloud_id);
    upd_args.SetField("name", "Front Ground Alt");
    upd_args.SetField("sync_pose_type", "pose_3d");
    upd_args.SetField("sync_pose_topic", "/input/localization/pose");
    ExpectTrue(controller.ExecuteCommand("renderer.update", upd_args).ok,
               "renderer.update should succeed");

    // 测试 LogView 渲染器专属属性（tag_filter / rainbow_colors / show_tag / follow）更新与切 Topic 自动复位过滤器
    robot_replay::JsonValue add_log = robot_replay::JsonValue::MakeObject();
    add_log.SetField("kind", "log_view");
    add_log.SetField("topic", "/input/system/log");
    const auto log_res = controller.ExecuteCommand("renderer.add", add_log);
    ExpectTrue(log_res.ok, "renderer.add(log_view) should succeed");
    const std::string log_id = *log_res.data.FindField("id")->AsString();
    ExpectTrue(*log_res.data.FindField("tag_filter")->AsString() == "All" &&
                   *log_res.data.FindField("rainbow_colors")->AsBool() &&
                   *log_res.data.FindField("show_tag")->AsBool() &&
                   *log_res.data.FindField("follow")->AsBool(),
               "LogViewRendererConfig options should default to All + true");

    robot_replay::JsonValue upd_log = robot_replay::JsonValue::MakeObject();
    upd_log.SetField("id", log_id);
    upd_log.SetField("tag_filter", "WARN");
    upd_log.SetField("rainbow_colors", false);
    upd_log.SetField("show_tag", false);
    upd_log.SetField("follow", false);
    const auto upd_log_res = controller.ExecuteCommand("renderer.update", upd_log);
    ExpectTrue(upd_log_res.ok &&
                   *upd_log_res.data.FindField("tag_filter")->AsString() == "WARN" &&
                   !*upd_log_res.data.FindField("rainbow_colors")->AsBool() &&
                   !*upd_log_res.data.FindField("show_tag")->AsBool() &&
                   !*upd_log_res.data.FindField("follow")->AsBool(),
               "LogViewRendererConfig options should update cleanly");

    // 切换 LogView 的 Topic 时，tag_filter 必须自动重置为 "All"
    robot_replay::JsonValue switch_log_topic = robot_replay::JsonValue::MakeObject();
    switch_log_topic.SetField("id", log_id);
    switch_log_topic.SetField("topic", "/sim/custom_log");
    const auto sw_res = controller.ExecuteCommand("renderer.update", switch_log_topic);
    ExpectTrue(sw_res.ok && *sw_res.data.FindField("tag_filter")->AsString() == "All",
               "switching LogView topic must reset tag_filter to 'All'");

    // 验证 TimelineStore 按 Tagged 与单 tag 倒排索引零拷贝共享同一份 TextLogPayload 载荷指针（含无标签日志与乱序插入）
    {
        robot_replay::TimelineStore tag_store;
        auto make_log = [](int64_t ts, const std::string& tag, const std::string& content) {
            robot_replay::DataRecord r;
            r.topic = "/input/system/log";
            r.data_type = robot_replay::DataType::TextLog;
            r.data_ts_ms = ts;
            r.arrival_ts_ms = ts;
            auto p = std::make_shared<robot_replay::TextLogPayload>();
            p->tag = tag;
            p->content = content;
            r.payload = std::move(p);
            return r;
        };
        tag_store.AppendRecord(make_log(100, "INFO", "100|INFO|a"));
        tag_store.AppendRecord(make_log(150, "", "150|plain untagged line"));
        tag_store.AppendRecord(make_log(300, "WARN", "300|WARN|c"));
        tag_store.AppendRecord(make_log(200, "WARN", "200|Warning|b"));  // 乱序中间插入

        const auto all_logs = tag_store.QueryLogsUpTo("/input/system/log", 300, 100, "All");
        const auto tagged_logs = tag_store.QueryLogsUpTo("/input/system/log", 300, 100, "Tagged");
        const auto warn_logs = tag_store.QueryLogsUpTo("/input/system/log", 300, 100, "WARN");
        const auto tags_at_160 = tag_store.ListLogTagsUpTo("/input/system/log", 160);
        const auto tags_at_300 = tag_store.ListLogTagsUpTo("/input/system/log", 300);

        ExpectTrue(all_logs.size() == 4 && tagged_logs.size() == 3 && warn_logs.size() == 2 &&
                       warn_logs[0].data_ts_ms == 200 && warn_logs[1].data_ts_ms == 300 &&
                       warn_logs[0].payload.get() == all_logs[2].payload.get() &&
                       warn_logs[1].payload.get() == all_logs[3].payload.get() &&
                       tagged_logs[0].payload.get() == all_logs[0].payload.get(),
                   "Tagged and per-tag indices must exclude untagged logs and share exact zero-copy payload pointers");
        ExpectTrue(tags_at_160.size() == 1 && tags_at_160[0] == "INFO" && tags_at_300.size() == 2,
                   "ListLogTagsUpTo must only expose non-empty tags seen up to the requested timestamp");
    }

    for (const std::string& rid :
         {log_id, dup2_id, dup1_id, cloud_id, pc1_reused_id, pc2_id, axes_id, grid_id}) {
        robot_replay::JsonValue rm_args = robot_replay::JsonValue::MakeObject();
        rm_args.SetField("id", rid);
        ExpectTrue(controller.ExecuteCommand("renderer.remove", rm_args).ok,
                   "renderer.remove should succeed");
    }
    ExpectTrue(controller.GetState().renderers.size() == initial_count,
               "renderer count should return to initial size");
}

void TestPreferencesAndWorkspacePersistence() {
    const auto config_dir =
        std::filesystem::temp_directory_path() / "robot_replay_m1_config_persist_test";
    std::error_code ec;
    std::filesystem::remove_all(config_dir, ec);

    std::string custom_renderer_id;
    size_t expected_renderer_count = 0;

    // 1. 首次运行：修改偏好记忆项与工作区可视化状态并自动落盘
    {
        robot_replay::AppController c1(robot_replay::DualBufferConfig{}, config_dir);

        robot_replay::JsonValue theme_args = robot_replay::JsonValue::MakeObject();
        theme_args.SetField("theme", "light");
        ExpectTrue(c1.ExecuteCommand("ui.set_theme", theme_args).ok, "set_theme(light)");

        robot_replay::JsonValue icon_args = robot_replay::JsonValue::MakeObject();
        icon_args.SetField("style", "borderless");
        ExpectTrue(c1.ExecuteCommand("ui.set_icon_style", icon_args).ok, "set_icon_style(borderless)");

        // 在 8x 常规档位下切入 MAX 极速模式，验证重启后同时记住 MAX 与关闭 MAX 后的恢复档位 8x
        robot_replay::JsonValue speed_args = robot_replay::JsonValue::MakeObject();
        speed_args.SetField("speed", "8x");
        ExpectTrue(c1.ExecuteCommand("playback.set_speed", speed_args).ok, "set_speed(8x)");
        speed_args.SetField("speed", "MAX");
        ExpectTrue(c1.ExecuteCommand("playback.set_speed", speed_args).ok, "set_speed(MAX)");

        robot_replay::JsonValue dir_a = robot_replay::JsonValue::MakeObject();
        dir_a.SetField("path", "/tmp/sim_run_a");
        ExpectTrue(c1.ExecuteCommand("data.set_directory", dir_a).ok, "set_directory(run_a)");

        robot_replay::JsonValue dir_b = robot_replay::JsonValue::MakeObject();
        dir_b.SetField("path", "/tmp/sim_run_b");
        ExpectTrue(c1.ExecuteCommand("data.set_directory", dir_b).ok, "set_directory(run_b)");

        // 此时历史为 [run_b, run_a]，当前选中 run_b；删掉当前选中项 run_b，应自动切回下面的 run_a
        ExpectTrue(c1.ExecuteCommand("data.remove_recent_directory", dir_b).ok,
                   "remove_recent_directory(current run_b)");
        ExpectTrue(c1.Playback().GetState().log_directory == "/tmp/sim_run_a",
                   "removing current directory must switch active directory to the next item below");

        robot_replay::JsonValue frame_args = robot_replay::JsonValue::MakeObject();
        frame_args.SetField("frame", "base_link");
        ExpectTrue(c1.ExecuteCommand("viewport.set_coord_frame", frame_args).ok,
                   "set_coord_frame(base_link)");

        robot_replay::JsonValue widths_args = robot_replay::JsonValue::MakeObject();
        widths_args.SetField("left_width", 312);
        widths_args.SetField("right_width", 428);
        ExpectTrue(c1.ExecuteCommand("ui.set_panel_widths", widths_args).ok, "set_panel_widths");

        robot_replay::JsonValue cam_exp_args = robot_replay::JsonValue::MakeObject();
        cam_exp_args.SetField("expanded", true);
        ExpectTrue(c1.ExecuteCommand("ui.set_camera_expanded", cam_exp_args).ok,
                   "set_camera_expanded(true)");

        robot_replay::JsonValue cam_args = robot_replay::JsonValue::MakeObject();
        cam_args.SetField("yaw_deg", 22.5);
        cam_args.SetField("pitch_deg", 35.0);
        cam_args.SetField("distance", 18.0);
        ExpectTrue(c1.ExecuteCommand("viewport.set_camera", cam_args).ok, "set_camera");
        ExpectTrue(c1.GetState().IsCameraModified() && c1.GetState().workspace_modified,
                   "moving camera away from workspace default should mark both camera and workspace modified");

        robot_replay::JsonValue add_pc = robot_replay::JsonValue::MakeObject();
        add_pc.SetField("kind", "point_cloud");
        add_pc.SetField("name", "Saved Cloud");
        add_pc.SetField("topic", "/lidar/saved");
        const auto add_res = c1.ExecuteCommand("renderer.add", add_pc);
        ExpectTrue(add_res.ok, "add Saved Cloud");
        custom_renderer_id = *add_res.data.FindField("id")->AsString();

        // 关闭该渲染器的 checkbox（enabled = false）并设置独立 decay_ms，验证随布局持久化
        robot_replay::JsonValue upd_pc = robot_replay::JsonValue::MakeObject();
        upd_pc.SetField("id", custom_renderer_id);
        upd_pc.SetField("enabled", false);
        upd_pc.SetField("expanded", false);
        upd_pc.SetField("decay_ms", 350);
        ExpectTrue(c1.ExecuteCommand("renderer.update", upd_pc).ok, "update Saved Cloud");

        // 修改未保存提示偏好开关（默认应为 false，开启后持久化至 preferences.json）
        ExpectTrue(!c1.GetState().confirm_unsaved_workspace,
                   "confirm_unsaved_workspace should default to false");
        robot_replay::JsonValue prompt_args = robot_replay::JsonValue::MakeObject();
        prompt_args.SetField("enabled", true);
        ExpectTrue(c1.ExecuteCommand("ui.set_confirm_unsaved_workspace", prompt_args).ok,
                   "enable confirm_unsaved_workspace");

        // 修改非等宽与等宽字体偏好及其字号，验证可持久化至 preferences.json
        robot_replay::JsonValue ui_font_args = robot_replay::JsonValue::MakeObject();
        ui_font_args.SetField("font", "ibm_plex_sans_sc");
        ExpectTrue(c1.ExecuteCommand("ui.set_ui_font", ui_font_args).ok, "set ui_font");
        robot_replay::JsonValue mono_font_args = robot_replay::JsonValue::MakeObject();
        mono_font_args.SetField("font", "sarasa_mono_sc");
        ExpectTrue(c1.ExecuteCommand("ui.set_mono_font", mono_font_args).ok, "set mono_font");

        robot_replay::JsonValue ui_font_size_args = robot_replay::JsonValue::MakeObject();
        ui_font_size_args.SetField("size", 15);
        ExpectTrue(c1.ExecuteCommand("ui.set_ui_font_size", ui_font_size_args).ok,
                   "set ui_font_size");
        robot_replay::JsonValue mono_font_size_args = robot_replay::JsonValue::MakeObject();
        mono_font_size_args.SetField("size", 14);
        ExpectTrue(c1.ExecuteCommand("ui.set_mono_font_size", mono_font_size_args).ok,
                   "set mono_font_size");

        robot_replay::JsonValue bad_size_low = robot_replay::JsonValue::MakeObject();
        bad_size_low.SetField("size", 4);
        ExpectTrue(!c1.ExecuteCommand("ui.set_ui_font_size", bad_size_low).ok,
                   "ui.set_ui_font_size should reject < 8");
        robot_replay::JsonValue bad_size_high = robot_replay::JsonValue::MakeObject();
        bad_size_high.SetField("size", 100);
        ExpectTrue(!c1.ExecuteCommand("ui.set_mono_font_size", bad_size_high).ok,
                   "ui.set_mono_font_size should reject > 24");

        // 此时工作区存在未保存布局与视角修改，显式执行 workspace.save_layout 后一并落盘并清除脏标记
        ExpectTrue(c1.GetState().workspace_modified,
                   "layout and camera edits should mark workspace_modified before Save Layout");
        ExpectTrue(c1.ExecuteCommand("workspace.save_layout").ok, "workspace.save_layout");
        ExpectTrue(!c1.GetState().workspace_modified && !c1.GetState().IsCameraModified(),
                   "workspace.save_layout must save current camera and clear modified flags");

        // 再临时偏移一次相机且不执行 Save Layout，验证未保存的临时视角会标脏但不会污染已落盘的工作区视角
        robot_replay::JsonValue temp_cam = robot_replay::JsonValue::MakeObject();
        temp_cam.SetField("yaw_deg", 88.0);
        ExpectTrue(c1.ExecuteCommand("viewport.set_camera", temp_cam).ok, "temp set_camera");
        ExpectTrue(c1.GetState().IsCameraModified() && c1.GetState().workspace_modified,
                   "temp camera move should mark camera and workspace modified");
        ExpectTrue(c1.ExecuteCommand("viewport.reset_camera").ok, "reset temp camera");
        ExpectTrue(!c1.GetState().IsCameraModified() && !c1.GetState().workspace_modified,
                   "resetting camera back to saved view should clear both flags");

        // 验证改完又改回原值时脏标记自动消失，且未保存的临时改动可通过 workspace.revert_layout 撤销
        robot_replay::JsonValue tmp_frame = robot_replay::JsonValue::MakeObject();
        tmp_frame.SetField("frame", "map");
        ExpectTrue(c1.ExecuteCommand("viewport.set_coord_frame", tmp_frame).ok, "temp frame -> map");
        ExpectTrue(c1.GetState().workspace_modified, "changing frame should mark modified");
        tmp_frame.SetField("frame", "base_link");
        ExpectTrue(c1.ExecuteCommand("viewport.set_coord_frame", tmp_frame).ok, "restore frame -> base_link");
        ExpectTrue(!c1.GetState().workspace_modified,
                   "restoring exact baseline value must automatically clear workspace_modified");

        tmp_frame.SetField("frame", "map");
        c1.ExecuteCommand("viewport.set_coord_frame", tmp_frame);
        ExpectTrue(c1.GetState().workspace_modified, "modified before revert");
        ExpectTrue(c1.ExecuteCommand("workspace.revert_layout").ok, "workspace.revert_layout");
        ExpectTrue(!c1.GetState().workspace_modified &&
                       c1.GetState().viewport.coord_frame == robot_replay::CoordFrame::BaseLink,
                   "workspace.revert_layout must restore saved baseline");

        expected_renderer_count = c1.GetState().renderers.size();
    }

    // 2. 二次启动：验证 preferences.json 与 workspaces/default/layout.json 完整恢复且未预加载数据
    {
        robot_replay::AppController c2(robot_replay::DualBufferConfig{}, config_dir);
        const auto& st = c2.GetState();

        ExpectTrue(st.theme == robot_replay::ThemeMode::Light, "restored theme should be light");
        ExpectTrue(st.icon_style == robot_replay::IconStyle::Borderless,
                   "restored icon_style should be borderless");
        ExpectTrue(st.confirm_unsaved_workspace,
                   "restored confirm_unsaved_workspace preference should be true");
        ExpectTrue(st.ui_font == "ibm_plex_sans_sc",
                   "restored ui_font preference should be ibm_plex_sans_sc");
        ExpectTrue(st.mono_font == "sarasa_mono_sc",
                   "restored mono_font preference should be sarasa_mono_sc");
        ExpectTrue(st.ui_font_size == 15,
                   "restored ui_font_size preference should be 15");
        ExpectTrue(st.mono_font_size == 14,
                   "restored mono_font_size preference should be 14");
        ExpectTrue(c2.Playback().GetState().target_speed == "MAX",
                   "restored speed should remain MAX");
        ExpectTrue(c2.Playback().GetState().last_normal_speed == "8x",
                   "restored last_normal_speed should remember 8x before MAX");
        ExpectTrue(c2.Playback().GetState().log_directory == "/tmp/sim_run_a",
                   "restored log_directory should be /tmp/sim_run_a");
        ExpectTrue(!c2.Playback().GetState().has_data,
                   "restored log_directory must NOT preload data on startup");
        ExpectTrue(st.recent_log_directories.size() == 1 &&
                       st.recent_log_directories[0] == "/tmp/sim_run_a",
                   "recent_log_directories should only contain non-deleted path");

        // 删掉最后一项历史目录后，当前目录与历史列表均应清空
        robot_replay::JsonValue dir_last = robot_replay::JsonValue::MakeObject();
        dir_last.SetField("path", "/tmp/sim_run_a");
        ExpectTrue(c2.ExecuteCommand("data.remove_recent_directory", dir_last).ok,
                   "remove last recent directory");
        ExpectTrue(c2.Playback().GetState().log_directory.empty() &&
                       c2.GetState().recent_log_directories.empty(),
                   "removing final directory must clear both log_directory and recent list");

        ExpectTrue(st.viewport.coord_frame == robot_replay::CoordFrame::BaseLink,
                   "restored coord_frame should be base_link");
        ExpectTrue(st.left_panel_width == 312 && st.right_panel_width == 428,
                   "restored panel widths should match saved values");
        ExpectTrue(st.camera_expanded, "restored camera_expanded should be true");
        ExpectTrue(st.camera.yaw_deg == 22.5 && st.camera.distance == 18.0 &&
                       st.default_camera.yaw_deg == 22.5 && !st.IsCameraModified(),
                   "restored camera must match saved default view rather than unsaved temp move");

        // 临时旋转后再执行 reset_camera，应精准回到工作区保存的默认视角 22.5 而非出厂默认 -45
        robot_replay::JsonValue drift_cam = robot_replay::JsonValue::MakeObject();
        drift_cam.SetField("yaw_deg", 70.0);
        ExpectTrue(c2.ExecuteCommand("viewport.set_camera", drift_cam).ok, "drift camera");
        ExpectTrue(c2.GetState().IsCameraModified(), "drifted camera should be marked modified");
        ExpectTrue(c2.ExecuteCommand("viewport.reset_camera").ok, "reset to saved workspace view");
        ExpectTrue(c2.GetState().camera.yaw_deg == 22.5 && !c2.GetState().IsCameraModified(),
                   "reset_camera must restore workspace saved default view");
        ExpectTrue(st.renderers.size() == expected_renderer_count,
                   "restored renderer count should match");
        const auto* restored_pc = st.renderers.empty()
                                      ? nullptr
                                      : dynamic_cast<const robot_replay::PointCloudRendererConfig*>(
                                            st.renderers.back().get());
        ExpectTrue(restored_pc != nullptr && restored_pc->name == "Saved Cloud" &&
                       !restored_pc->enabled && !restored_pc->expanded &&
                       restored_pc->topic == "/lidar/saved" &&
                       restored_pc->decay_ms == 350,
                   "restored renderer order, enabled checkbox, expanded, topic and decay_ms should match");

        // 3. 验证切换至新工作区后再切回 default，各自状态严格隔离
        robot_replay::JsonValue ws_alt = robot_replay::JsonValue::MakeObject();
        ws_alt.SetField("name", "alt");
        ExpectTrue(c2.ExecuteCommand("workspace.select", ws_alt).ok, "select workspace alt");
        ExpectTrue(c2.GetState().active_workspace == "alt", "active_workspace should be alt");
        ExpectTrue(c2.GetState().left_panel_width == robot_replay::DEFAULT_LEFT_PANEL_WIDTH,
                   "new workspace should start with default panel width");

        robot_replay::JsonValue ws_def = robot_replay::JsonValue::MakeObject();
        ws_def.SetField("name", "default");
        ExpectTrue(c2.ExecuteCommand("workspace.select", ws_def).ok, "switch back to default");
        ExpectTrue(c2.GetState().left_panel_width == 312,
                   "switching back to default must restore saved panel width");
    }

    std::filesystem::remove_all(config_dir, ec);
}

void TestWorkspaceConfigAndSimulationPipeline() {
    const auto data_dir =
        std::filesystem::temp_directory_path() / "robot_replay_ws_sim_test_data";
    const auto config_dir =
        std::filesystem::temp_directory_path() / "robot_replay_ws_sim_test_cfg";
    std::error_code ec;
    std::filesystem::remove_all(data_dir, ec);
    std::filesystem::remove_all(config_dir, ec);

    ExpectTrue(CreateTestFixtureDirectory(data_dir, 20, 20000),
               "CreateTestFixtureDirectory for workspace test");

    robot_replay::DualBufferConfig fast_cfg;
    fast_cfg.front_window_capacity = 32;
    fast_cfg.flush_ratio = 0.8;
    fast_cfg.throttle_delay_ms = 0;

    // 1. 验证在 default 工作区禁用 PointCloudBinParser 后，不会打开/解析 pointcloud.bin，且落盘独立 config.json
    {
        robot_replay::AppController c1(fast_cfg, config_dir);
        ExpectTrue(std::filesystem::exists(config_dir / "workspaces" / "default" / "layout.json"),
                   "layout.json should be stored separately");
        ExpectTrue(std::filesystem::exists(config_dir / "workspaces" / "default" / "config.json"),
                   "config.json should be stored separately");

        robot_replay::JsonValue cfg_args = robot_replay::JsonValue::MakeObject();
        cfg_args.SetField("group", "parser");
        cfg_args.SetField("key", "PointCloudBinParser");
        cfg_args.SetField("value", false);
        ExpectTrue(c1.ExecuteCommand("workspace.set_config_bool", cfg_args).ok,
                   "disable PointCloudBinParser in default workspace");
        ExpectTrue(c1.GetState().workspace_modified,
                   "modifying config.json must also mark workspace_modified");

        // 测试撤销后再修改并显式保存，验证 config.json 也受 Save / Revert 统一管控
        ExpectTrue(c1.ExecuteCommand("workspace.revert_layout").ok, "revert config.json edit");
        ExpectTrue(robot_replay::IsParserEnabledInConfig(
                       c1.GetState().workspace_config, "PointCloudBinParser") &&
                       !c1.GetState().workspace_modified,
                   "revert_layout must also revert unsaved config.json changes");

        ExpectTrue(c1.ExecuteCommand("workspace.set_config_bool", cfg_args).ok,
                   "disable PointCloudBinParser again");
        ExpectTrue(c1.ExecuteCommand("workspace.save_layout").ok,
                   "save both layout.json and config.json");
        ExpectTrue(!c1.GetState().workspace_modified,
                   "save_layout must clear dirty flag after saving config.json");

        robot_replay::JsonValue dir_args = robot_replay::JsonValue::MakeObject();
        dir_args.SetField("path", data_dir.string());
        c1.ExecuteCommand("data.set_directory", dir_args);
        robot_replay::JsonValue max_spd = robot_replay::JsonValue::MakeObject();
        max_spd.SetField("speed", "MAX");
        c1.ExecuteCommand("playback.set_speed", max_spd);
        ExpectTrue(c1.ExecuteCommand("playback.play").ok, "play with PointCloudBinParser disabled");
        WaitUntilFullyEmitted(c1);

        const auto stats = c1.Playback().GetBufferStats();
        ExpectTrue(stats.files_opened == 2,
                   "only 2 files should be opened when PointCloudBinParser is disabled");
        ExpectTrue(c1.Playback().Store().ListTopicsByType(robot_replay::DataType::PointCloud3D).empty(),
                   "disabled PointCloudBinParser must produce zero PointCloud3D records");
        ExpectTrue(!c1.Playback().Store().ListTopicsByType(robot_replay::DataType::Pose3D).empty(),
                   "enabled PoseTextParser should still load Pose3D records");
        c1.ExecuteCommand("playback.stop");
    }

    // 2. 验证重启后独立 config.json 恢复、独立固定模拟速度模式（暂停回放不阻断模拟推进）、
    //    C++ 仿真实例二次发布不回流、以及共用 payload 指针去重内存统计
    {
        robot_replay::AppController c2(fast_cfg, config_dir);
        ExpectTrue(!robot_replay::IsParserEnabledInConfig(
                       c2.GetState().workspace_config, "PointCloudBinParser"),
                   "PointCloudBinParser disabled state should persist across restart");

        int received_inputs = 0;
        class RepublishTestWorkspace : public robot_replay::ISimulationWorkspace {
        public:
            explicit RepublishTestWorkspace(int* counter) : counter_(counter) {}
            std::string Name() const override { return "sim_repub"; }
            void OnStart(robot_replay::SimulationContext& ctx) override {
                ctx.Subscribe(
                    robot_replay::DataType::Pose3D,
                    "/input/localization/pose",
                    [this, &ctx](const robot_replay::DataRecord& rec) {
                        ++(*counter_);
                        // 零拷贝转发原始载荷（验证去重内存统计）+ 构造新的 Pose2D 派生数据发布到快照中心
                        ctx.Publish(rec.data_type, "/sim/pose3d_copy", rec.data_ts_ms, rec.payload);
                        if (const auto* p3 = dynamic_cast<const robot_replay::Pose3DPayload*>(rec.payload.get())) {
                            auto p2 = std::make_shared<robot_replay::Pose2DPayload>();
                            p2->x = p3->x;
                            p2->y = p3->y;
                            ctx.Publish(robot_replay::DataType::Pose2D, "/sim/pose2d", rec.data_ts_ms, p2);
                        }
                    }
                );
                // 订阅全部输入以验证二次发布的 /sim/* 不会回流触发输入回调
                ctx.SubscribeAll([this](const robot_replay::DataRecord& rec) {
                    if (rec.topic.rfind("/sim/", 0) == 0) {
                        *counter_ = -99999;
                    }
                });
            }

        private:
            int* counter_ = nullptr;
        };

        c2.Workspaces().Register("sim_repub", [&received_inputs]() {
            return std::make_unique<RepublishTestWorkspace>(&received_inputs);
        });

        robot_replay::JsonValue ws_args = robot_replay::JsonValue::MakeObject();
        ws_args.SetField("name", "sim_repub");
        ExpectTrue(c2.ExecuteCommand("workspace.select", ws_args).ok, "select sim_repub workspace");

        // 新工作区应拥有独立的默认 config.json（PointCloudBinParser 默认仍为 true，Feed Mode 默认 Follow Playback）
        ExpectTrue(robot_replay::IsParserEnabledInConfig(
                       c2.GetState().workspace_config, "PointCloudBinParser"),
                   "sim_repub workspace must have its own independent parser config");
        ExpectTrue(robot_replay::GetFeedModeFromConfig(c2.GetState().workspace_config) ==
                       robot_replay::FEED_MODE_FOLLOW_PLAYBACK,
                   "default feed_mode should be Follow Playback");

        // 校验 Schema 拦截非法下拉选项，并切换为 Fixed Speed (2x)
        robot_replay::JsonValue bad_mode = robot_replay::JsonValue::MakeObject();
        bad_mode.SetField("group", "simulation");
        bad_mode.SetField("key", "feed_mode");
        bad_mode.SetField("value", "InvalidMode");
        ExpectTrue(!c2.ExecuteCommand("workspace.set_config_value", bad_mode).ok,
                   "invalid dropdown option must be rejected by WorkspaceConfigSchema");

        robot_replay::JsonValue fixed_mode = robot_replay::JsonValue::MakeObject();
        fixed_mode.SetField("group", "simulation");
        fixed_mode.SetField("key", "feed_mode");
        fixed_mode.SetField("value", robot_replay::FEED_MODE_FIXED_SPEED);
        ExpectTrue(c2.ExecuteCommand("workspace.set_config_value", fixed_mode).ok,
                   "set feed_mode to Fixed Speed");

        robot_replay::JsonValue fixed_spd = robot_replay::JsonValue::MakeObject();
        fixed_spd.SetField("group", "simulation");
        fixed_spd.SetField("key", "sim_speed");
        fixed_spd.SetField("value", "2x");
        ExpectTrue(c2.ExecuteCommand("workspace.set_config_value", fixed_spd).ok,
                   "set sim_speed to 2x");

        robot_replay::JsonValue dir_args = robot_replay::JsonValue::MakeObject();
        dir_args.SetField("path", data_dir.string());
        c2.ExecuteCommand("data.set_directory", dir_args);
        ExpectTrue(c2.ExecuteCommand("playback.play").ok, "play sim_repub in Fixed Speed mode");
        WaitUntilLoadingFinished(c2);

        // 暂停回放后继续 Tick：验证固定模拟速率模式下，暂停回放不会阻断后台模拟与快照生成
        c2.ExecuteCommand("playback.pause");
        const int64_t paused_play_ts = c2.Playback().GetState().current_ts_ms;
        const int64_t sim_before_ticks = c2.Playback().GetState().sim_cursor_ts_ms;
        for (int t = 0; t < 30; ++t) {
            c2.TickPlayback(50);  // 2x 速率下 30*50ms = 3000ms 模拟时间，足以推进完 2000ms 测试数据
        }
        ExpectTrue(c2.Playback().GetState().current_ts_ms == paused_play_ts,
                   "pausing playback must keep playback cursor frozen");
        ExpectTrue(c2.Playback().GetState().max_viewed_ts_ms == paused_play_ts,
                   "background Fixed Speed simulation must NOT advance max_viewed_ts_ms ahead of playback");
        ExpectTrue(c2.Playback().GetState().sim_cursor_ts_ms > sim_before_ticks,
                   "Fixed Speed mode must continue advancing simulation gate even when playback is paused");
        ExpectTrue(received_inputs == 40,
                   "sim_repub should receive all 40 Pose3D inputs without secondary republish loop");

        // 向前跳转再向后回退：验证 max_viewed_ts_ms 随回放前进推进、往回看时不缩减
        const int64_t mid_seek_ts = paused_play_ts + 500;
        robot_replay::JsonValue seek_fwd = robot_replay::JsonValue::MakeObject();
        seek_fwd.SetField("timestamp_ms", mid_seek_ts);
        ExpectTrue(c2.ExecuteCommand("playback.seek", seek_fwd).ok, "seek forward to mid_seek_ts");
        ExpectTrue(c2.Playback().GetState().max_viewed_ts_ms == mid_seek_ts,
                   "seeking forward should advance max_viewed_ts_ms to playback position");

        robot_replay::JsonValue seek_back = robot_replay::JsonValue::MakeObject();
        seek_back.SetField("timestamp_ms", paused_play_ts);
        ExpectTrue(c2.ExecuteCommand("playback.seek", seek_back).ok, "seek backward to paused_play_ts");
        ExpectTrue(c2.Playback().GetState().current_ts_ms == paused_play_ts &&
                       c2.Playback().GetState().max_viewed_ts_ms == mid_seek_ts,
                   "seeking backward should move current_ts_ms back without erasing max_viewed_ts_ms");

        const auto bounds = c2.Playback().Store().GetBounds();
        const auto snap = c2.Playback().Store().BuildSnapshot(bounds.start_ts_ms);
        ExpectTrue(snap.FindTopic(robot_replay::DataType::Pose3D, "/input/localization/pose") != nullptr,
                   "raw /input/localization/pose should exist in snapshot");
        ExpectTrue(snap.FindTopic(robot_replay::DataType::Pose3D, "/sim/pose3d_copy") != nullptr,
                   "republished /sim/pose3d_copy should exist in snapshot");
        ExpectTrue(snap.FindTopic(robot_replay::DataType::Pose2D, "/sim/pose2d") != nullptr,
                   "derived /sim/pose2d should exist in snapshot");

        // 验证去重内存统计探针：零拷贝共享 payload 只计一次物理字节数
        const auto mem_stats = c2.Playback().GetMemoryStats();
        ExpectTrue(mem_stats.total_payload_refs > mem_stats.unique_payload_count &&
                       mem_stats.unique_payload_count > 0 &&
                       mem_stats.deduplicated_payload_bytes < mem_stats.snapshot_store.payload_bytes,
                   "deduplicated memory stats must detect zero-copy shared payloads without double counting");
        ExpectTrue(c2.QueryProbe("storage.memory_stats").ok,
                   "storage.memory_stats probe should succeed");
        c2.ExecuteCommand("playback.stop");
    }

    // 3. 验证首帧引导不会触发巨额瞬时速度飙升，且当实际速度超过 1000.0x 时保留原浮点值并显示无穷符号 ∞
    {
        const std::filesystem::path spike_dir =
            std::filesystem::temp_directory_path() / "robot_replay_speed_cap_test";
        std::filesystem::remove_all(spike_dir, ec);
        std::filesystem::create_directories(spike_dir, ec);

        {
            // 构造跨度 600 秒（600000ms）的大时间戳日志：起点 1700000000000ms，
            // 尾部预留若干条记录以便在达到 300ms 统计窗口时仍处于播放中，验证 >1000.0x 显示 ∞
            std::ofstream log_out(spike_dir / "runtime.log");
            log_out << "1700000000000|INFO|sys|start\n";
            log_out << "1700000000100|INFO|sys|step1\n";
            log_out << "1700000600000|INFO|sys|jump_far\n";
            log_out << "1700001200000|INFO|sys|jump_far_2\n";
            log_out << "1700001800000|INFO|sys|jump_far_3\n";
            log_out << "1700002400000|INFO|sys|jump_far_4\n";
            log_out << "1700003000000|INFO|sys|end_tail\n";
        }

        robot_replay::AppController c3(fast_cfg);
        robot_replay::JsonValue dir_args = robot_replay::JsonValue::MakeObject();
        dir_args.SetField("path", spike_dir.string());
        c3.ExecuteCommand("data.set_directory", dir_args);

        // 先用 1x 正常播放，验证大 Unix 起点时间戳的首帧不会造成瞬时速度飙升
        robot_replay::JsonValue s1x = robot_replay::JsonValue::MakeObject();
        s1x.SetField("speed", "1x");
        c3.ExecuteCommand("playback.set_speed", s1x);
        ExpectTrue(c3.ExecuteCommand("playback.play").ok, "play spike_dir at 1x");
        WaitUntilLoadingFinished(c3);
        for (int i = 0; i < 8; ++i) {
            c3.TickPlayback(50);
        }
        ExpectTrue(c3.Playback().GetState().actual_speed < 5.0 &&
                       c3.Playback().GetState().actual_speed_text != "\xE2\x88\x9E",
                   "first frame with large epoch timestamp must not spike actual_speed at 1x");
        c3.ExecuteCommand("playback.stop");

        // 先以 1x 启动并等待加载完成，再切到 2000x 速度跨过 600000ms 数据时间（300ms 墙钟窗口 -> 2000.0x > 1000.0x）：
        // 底层 actual_speed 浮点数保持原值 > 1000.0，但给速度控制器的字符串显示为 "∞"
        c3.ExecuteCommand("playback.set_speed", s1x);
        ExpectTrue(c3.ExecuteCommand("playback.play").ok, "play spike_dir before switching to high speed");
        WaitUntilLoadingFinished(c3);
        robot_replay::JsonValue s2000x = robot_replay::JsonValue::MakeObject();
        s2000x.SetField("speed", "2000x");
        c3.ExecuteCommand("playback.set_speed", s2000x);
        c3.TickPlayback(300);  // 跨过 600000ms（仍远未到达 3000000ms 末尾）并触发 300ms 统计窗口刷新
        ExpectTrue(c3.Playback().GetState().actual_speed > 1000.0,
                   "raw actual_speed float must remain unclamped (>1000.0)");
        ExpectTrue(c3.Playback().GetState().actual_speed_text == "\xE2\x88\x9E",
                   "actual_speed_text must display infinity symbol when exceeding 1000.0x");
        ExpectTrue(c3.Playback().GetState().actual_sim_speed > 1000.0 &&
                       c3.Playback().GetState().actual_sim_speed_text == "\xE2\x88\x9E",
                   "actual_sim_speed_text must also display infinity symbol when exceeding 1000.0x");

        c3.ExecuteCommand("playback.stop");
        std::filesystem::remove_all(spike_dir, ec);
    }

    std::filesystem::remove_all(data_dir, ec);
    std::filesystem::remove_all(config_dir, ec);
}

void TestMultiFileWatermarkAlignmentAndMaxSpeed() {
    const auto temp_dir =
        std::filesystem::temp_directory_path() / "robot_replay_alignment_max_speed_test";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);

    // 构造极度不均衡的多文件频率（400 帧 10Hz 点云 vs 800 帧 20Hz 位姿 vs ~1500 条日志，跨越 40 秒）
    const bool generated = CreateTestFixtureDirectory(temp_dir, 400, 1700000000000LL);
    ExpectTrue(generated, "CreateTestFixtureDirectory(400) should succeed");

    robot_replay::DualBufferConfig cfg;
    cfg.front_window_capacity = 128;
    cfg.flush_ratio = 0.8;
    cfg.read_batch_per_file = 32;
    cfg.throttle_delay_ms = 0;

    robot_replay::AppController controller(cfg);
    robot_replay::JsonValue dir_args = robot_replay::JsonValue::MakeObject();
    dir_args.SetField("path", temp_dir.string());
    ExpectTrue(controller.ExecuteCommand("data.set_directory", dir_args).ok,
               "data.set_directory for alignment test should succeed");

    robot_replay::JsonValue max_args = robot_replay::JsonValue::MakeObject();
    max_args.SetField("speed", "MAX");
    ExpectTrue(controller.ExecuteCommand("playback.set_speed", max_args).ok,
               "set_speed(MAX) for alignment test should succeed");

    ExpectTrue(controller.ExecuteCommand("playback.play").ok,
               "playback.play for alignment test should succeed");
    WaitUntilLoadingFinished(controller);

    // 在 FollowPlayback + MAX 模式下按 100ms 周期推进，应在极少 Tick 内以远超 100x 的速率播完且 PENDING QUEUE 清零
    int ticks = 0;
    while (ticks < 20 && controller.Playback().GetState().status == robot_replay::PlaybackStatus::Playing) {
        controller.TickPlayback(100);
        ++ticks;
    }

    const auto& pb = controller.Playback().GetState();
    const auto stats = controller.Playback().GetBufferStats();
    ExpectTrue(pb.loading_finished, "imbalanced multi-file dataset should finish loading");
    ExpectTrue(pb.staging_queue_records == 0 && controller.Playback().StagingQueue().Empty(),
               "PENDING QUEUE must be completely drained with zero stranded text logs");
    int64_t input_records_emitted = 0;
    for (const auto& td : controller.Playback().Store().ListTopics()) {
        if (td.topic.rfind("/input/", 0) == 0) {
            input_records_emitted += td.record_count;
        }
    }
    ExpectTrue(input_records_emitted == stats.records_read,
               "all /input/* records from cloud/pose/log must be emitted into TimelineStore");
    ExpectTrue(ticks <= 5,
               "budgeted MAX speed must finish 40s dataset within a few 100ms ticks (not 2 events/tick)");

    controller.ExecuteCommand("playback.stop");
    std::filesystem::remove_all(temp_dir, ec);
}

void TestDetailsAndImagesParsersDecayAndRuntimeState() {
    const auto temp_dir = std::filesystem::temp_directory_path() / "robot_replay_details_images_test";
    const auto cfg_dir = std::filesystem::temp_directory_path() / "robot_replay_details_images_cfg";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::remove_all(cfg_dir, ec);
    std::filesystem::create_directories(temp_dir / "cam_front", ec);
    std::filesystem::create_directories(temp_dir / "cam_stereo", ec);

    // 1. 写入多 Topic、变长 key-value 的 details.txt
    {
        std::ofstream out(temp_dir / "details.txt");
        out << "# timestamp_ms|topic|k=v...\n";
        out << "5000|/input/details/camera_params|fx=615.4|intrinsics=fx=615.4, fy=615.2\n";
        out << "5000|/input/details/vehicle_state|mode=CRUISING|speed=0.75|battery=95%\n";
        out << "5200|/input/details/vehicle_state|mode=TURNING|speed=0.60\n";
    }

    // 2. 写入单目图片目录 cam_front（含 1 个不合规干扰文件）
    {
        std::ofstream(temp_dir / "cam_front" / "5000_front.png") << "fake_png_1";
        std::ofstream(temp_dir / "cam_front" / "5200_front.png") << "fake_png_2";
        std::ofstream(temp_dir / "cam_front" / "ignored.txt") << "not_an_image";
        std::ofstream(temp_dir / "cam_front" / "badname.png") << "missing_ts";
    }

    // 3. 写入双目图片目录 cam_stereo（5000 成对、5200 缺右图、5400 缺左图 + 干扰文件）
    {
        std::ofstream(temp_dir / "cam_stereo" / "5000_left.png") << "L0";
        std::ofstream(temp_dir / "cam_stereo" / "5000_right.png") << "R0";
        std::ofstream(temp_dir / "cam_stereo" / "5200_left.png") << "L1";
        std::ofstream(temp_dir / "cam_stereo" / "5400_right.png") << "R2";
        std::ofstream(temp_dir / "cam_stereo" / "junk.png") << "junk";
    }

    robot_replay::DualBufferConfig fast_cfg;
    fast_cfg.front_window_capacity = 32;
    fast_cfg.flush_ratio = 0.8;
    fast_cfg.throttle_delay_ms = 0;

    robot_replay::AppController controller(fast_cfg, cfg_dir);

    // 验证 Details / Images 统一 Decay 默认值为 100ms，修改它们不触发 workspace_modified
    ExpectTrue(controller.GetState().details_decay_ms == 100 &&
                   controller.GetState().images_decay_ms == 100,
               "Details and Images runtime decay must default to 100ms");
    ExpectTrue(!controller.GetState().workspace_modified,
               "fresh workspace must start clean");

    robot_replay::JsonValue dec_args = robot_replay::JsonValue::MakeObject();
    dec_args.SetField("decay_ms", 250);
    ExpectTrue(controller.ExecuteCommand("details.set_decay_ms", dec_args).ok,
               "details.set_decay_ms should succeed");
    ExpectTrue(controller.ExecuteCommand("images.set_decay_ms", dec_args).ok,
               "images.set_decay_ms should succeed");
    ExpectTrue(controller.GetState().details_decay_ms == 250 &&
                   controller.GetState().images_decay_ms == 250,
               "details_decay_ms and images_decay_ms should update to 250ms");
    ExpectTrue(controller.GetState().workspace_modified,
               "changing Details/Images decay must mark workspace_modified for persistence");

    // 复位回 100ms 测试标准 Decay 语义
    dec_args.SetField("decay_ms", 100);
    controller.ExecuteCommand("details.set_decay_ms", dec_args);
    controller.ExecuteCommand("images.set_decay_ms", dec_args);
    ExpectTrue(!controller.GetState().workspace_modified,
               "restoring Details/Images decay back to saved baseline should clear workspace_modified");

    // 验证 Logs 窗口内部选项（tag_filter / rainbow_colors / show_tag / follow / panel_mode）随 LogView 渲染器一起持久化
    std::string log_renderer_id;
    for (const auto& r : controller.GetState().renderers) {
        if (r && r->Kind() == robot_replay::RendererKind::LogView) {
            log_renderer_id = r->id;
            break;
        }
    }
    ExpectTrue(!log_renderer_id.empty(), "default workspace should include a LogView renderer");
    robot_replay::JsonValue log_upd = robot_replay::JsonValue::MakeObject();
    log_upd.SetField("id", log_renderer_id);
    log_upd.SetField("tag_filter", "ERROR");
    log_upd.SetField("rainbow_colors", false);
    log_upd.SetField("show_tag", false);
    log_upd.SetField("follow", false);
    log_upd.SetField("panel_mode", "float");
    ExpectTrue(controller.ExecuteCommand("renderer.update", log_upd).ok,
               "updating LogView panel settings should succeed");
    ExpectTrue(controller.GetState().workspace_modified,
               "modifying LogView panel attributes must mark workspace_modified");

    // 验证新增 Details 与 Images 渲染器并持久化布局（同时验证 layout.json 完整保存 LogView 面板属性与 Details/Images decay）
    robot_replay::JsonValue add_det = robot_replay::JsonValue::MakeObject();
    add_det.SetField("kind", "details");
    add_det.SetField("topic", "/input/details/vehicle_state");
    const auto det_res = controller.ExecuteCommand("renderer.add", add_det);
    ExpectTrue(det_res.ok, "renderer.add(details) should succeed");

    robot_replay::JsonValue add_img = robot_replay::JsonValue::MakeObject();
    add_img.SetField("kind", "images");
    add_img.SetField("topic", "/input/camera/stereo");
    const auto img_res = controller.ExecuteCommand("renderer.add", add_img);
    ExpectTrue(img_res.ok, "renderer.add(images) should succeed");
    ExpectTrue(controller.GetState().workspace_modified,
               "adding Details/Images renderers in Displays must mark workspace_modified");
    ExpectTrue(controller.ExecuteCommand("workspace.save_layout").ok, "save_layout should succeed");

    // 读取落盘 layout.json 校验 LogView 面板属性与 Details/Images decay 均已完整写入
    {
        std::ifstream in(cfg_dir / "workspaces" / "default" / "layout.json");
        std::string layout_text((std::istreambuf_iterator<char>(in)),
                                std::istreambuf_iterator<char>());
        ExpectTrue(layout_text.find("tag_filter") != std::string::npos &&
                       layout_text.find("rainbow_colors") != std::string::npos &&
                       layout_text.find("show_tag") != std::string::npos &&
                       layout_text.find("\"follow\"") != std::string::npos &&
                       layout_text.find("panel_mode") != std::string::npos &&
                       layout_text.find("details_decay_ms") != std::string::npos &&
                       layout_text.find("images_decay_ms") != std::string::npos,
                   "layout.json must persist LogView panel settings and Details/Images decay");
    }

    // 加载测试目录并播放，验证 3 个新解析器、双目缺图不丢弃以及 100ms Decay 语义
    robot_replay::JsonValue dir_args = robot_replay::JsonValue::MakeObject();
    dir_args.SetField("path", temp_dir.string());
    ExpectTrue(controller.ExecuteCommand("data.set_directory", dir_args).ok,
               "data.set_directory for details/images fixture");
    robot_replay::JsonValue max_args = robot_replay::JsonValue::MakeObject();
    max_args.SetField("speed", "MAX");
    controller.ExecuteCommand("playback.set_speed", max_args);
    ExpectTrue(controller.ExecuteCommand("playback.play").ok, "play details/images fixture");
    WaitUntilFullyEmitted(controller);

    const auto& store = controller.Playback().Store();
    const auto detail_topics = store.ListTopicsByType(robot_replay::DataType::Details);
    const auto image_topics = store.ListTopicsByType(robot_replay::DataType::Images);
    ExpectTrue(detail_topics.size() == 2,
               "DetailsTextParser should produce 2 distinct Details topics");
    ExpectTrue(image_topics.size() == 2,
               "MonoImageDirParser + StereoImageDirParser should produce 2 distinct Images topics");

    // 验证 t=5000 的变长 key-value、含 '=' 的值解析、单目 1 图与双目 2 图
    const auto snap_5000 = store.BuildSnapshot(5000);
    const auto* cam_slice = snap_5000.FindTopic(robot_replay::DataType::Details, "/input/details/camera_params");
    ExpectTrue(cam_slice != nullptr && !cam_slice->IsExpiredAt(5000, 100),
               "camera_params slice should exist at t=5000");
    if (cam_slice && cam_slice->LatestRecord()) {
        const auto* dp = dynamic_cast<const robot_replay::DetailsPayload*>(
            cam_slice->LatestRecord()->payload.get());
        ExpectTrue(dp != nullptr && dp->entries.size() == 2 &&
                       dp->entries[1].first == "intrinsics" &&
                       dp->entries[1].second == "fx=615.4, fy=615.2",
                   "DetailsTextParser must preserve '=' inside values and field ordering");
    }

    // 验证最新 Decay 语义（100ms）：5050ms 可见（差 50ms <= 100ms），5110ms 消失（差 110ms > 100ms）
    const auto snap_5050 = store.BuildSnapshot(5050);
    const auto* veh_5050 = snap_5050.FindTopic(robot_replay::DataType::Details, "/input/details/vehicle_state");
    ExpectTrue(veh_5050 != nullptr && !veh_5050->IsExpiredAt(5050, 100),
               "50ms after data timestamp must remain visible under 100ms decay");

    const auto snap_5110 = store.BuildSnapshot(5110);
    const auto* veh_5110 = snap_5110.FindTopic(robot_replay::DataType::Details, "/input/details/vehicle_state");
    ExpectTrue(veh_5110 != nullptr && veh_5110->IsExpiredAt(5110, 100),
               "110ms after data timestamp must expire under 100ms decay");

    // 验证单目每帧 1 张图，双目 5000=2 张图、5200=仅 left、5400=仅 right（缺单侧不丢弃）
    const auto* front_5000 = snap_5000.FindTopic(robot_replay::DataType::Images, "/input/camera/front");
    ExpectTrue(front_5000 != nullptr && front_5000->LatestRecord() != nullptr,
               "MonoImageDirParser should emit /input/camera/front at t=5000");
    if (front_5000 && front_5000->LatestRecord()) {
        const auto* ip = dynamic_cast<const robot_replay::ImagesPayload*>(
            front_5000->LatestRecord()->payload.get());
        ExpectTrue(ip != nullptr && ip->items.size() == 1 && ip->items[0].first == "front" &&
                       ip->items[0].second.find("5000_front.png") != std::string::npos,
                   "MonoImageDirParser must store single image path by key='front'");
    }

    const auto* stereo_5000 = snap_5000.FindTopic(robot_replay::DataType::Images, "/input/camera/stereo");
    ExpectTrue(stereo_5000 != nullptr && stereo_5000->LatestRecord() != nullptr,
               "StereoImageDirParser should emit paired stereo frame at t=5000");
    if (stereo_5000 && stereo_5000->LatestRecord()) {
        const auto* ip = dynamic_cast<const robot_replay::ImagesPayload*>(
            stereo_5000->LatestRecord()->payload.get());
        ExpectTrue(ip != nullptr && ip->items.size() == 2 &&
                       ip->items[0].first == "left" && ip->items[1].first == "right",
                   "StereoImageDirParser must pair left+right images at matching timestamp");
    }

    const auto snap_5200 = store.BuildSnapshot(5200);
    const auto* stereo_5200 = snap_5200.FindTopic(robot_replay::DataType::Images, "/input/camera/stereo");
    ExpectTrue(stereo_5200 != nullptr && stereo_5200->LatestRecord() != nullptr,
               "StereoImageDirParser must NOT drop left-only frame at t=5200");
    if (stereo_5200 && stereo_5200->LatestRecord()) {
        const auto* ip = dynamic_cast<const robot_replay::ImagesPayload*>(
            stereo_5200->LatestRecord()->payload.get());
        ExpectTrue(ip != nullptr && ip->items.size() == 1 && ip->items[0].first == "left",
                   "left-only stereo frame must retain single 'left' entry");
    }

    const auto snap_5400 = store.BuildSnapshot(5400);
    const auto* stereo_5400 = snap_5400.FindTopic(robot_replay::DataType::Images, "/input/camera/stereo");
    ExpectTrue(stereo_5400 != nullptr && stereo_5400->LatestRecord() != nullptr,
               "StereoImageDirParser must NOT drop right-only frame at t=5400");
    if (stereo_5400 && stereo_5400->LatestRecord()) {
        const auto* ip = dynamic_cast<const robot_replay::ImagesPayload*>(
            stereo_5400->LatestRecord()->payload.get());
        ExpectTrue(ip != nullptr && ip->items.size() == 1 && ip->items[0].first == "right",
                   "right-only stereo frame must retain single 'right' entry");
    }

    controller.ExecuteCommand("playback.stop");
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::remove_all(cfg_dir, ec);
}

void TestPathMarkerArrayWorkspaceAndSyncPoseDecay() {
    const std::filesystem::path temp_dir =
        std::filesystem::temp_directory_path() / "robot_replay_path_marker_test";
    const std::filesystem::path cfg_dir =
        std::filesystem::temp_directory_path() / "robot_replay_path_marker_cfg";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::remove_all(cfg_dir, ec);
    std::filesystem::create_directories(temp_dir, ec);

    // 1. 准备测试 pose.txt（4 帧）与 markers.txt（覆盖全部 15 种 2D/3D 图元 + 同时间戳聚合 + 多行文本）
    {
        std::ofstream pf(temp_dir / "pose.txt");
        pf << "# timestamp_ms frame_id x y z yaw_rad\n";
        pf << "6000 1 0.0 0.0 0.0 0.0\n";
        pf << "6050 2 1.0 0.0 0.0 0.5\n";
        pf << "6100 3 2.0 0.5 0.1 1.0\n";
        pf << "6150 4 3.0 1.2 0.2 1.5707963\n";
    }
    {
        std::ofstream mf(temp_dir / "markers.txt");
        mf << "# markers test file\n";
        mf << "6000 rect_2d 1.0 2.0 3.0 4.0 0.5\n";
        mf << "6000 circle_2d -1.0 -2.0 0.8\n";
        mf << "6000 line_2d 0.0 0.0 2.0 1.0\n";
        mf << "6000 arrow_2d 0.0 1.0 1.5 2.5\n";
        mf << "6000 text_2d 1.0 1.0 0.4 0.0 Line1\\nLine2 2D\n";
        mf << "6000 triangle_2d 0 0 1 0 0.5 1\n";
        mf << "6000 polygon_2d 0 0 2 0 2 2 1 1 0 2\n";
        mf << "6100 sphere_3d 4.0 5.0 1.0 0.5\n";
        mf << "6000 sphere_3d 0.0 0.0 1.0 0.6\n";
        mf << "6000 cube_3d 1 2 3 0.5 0.6 0.7 0.1 0.2 0.3\n";
        mf << "6000 cone_3d 0 0 0 0 0 1 0.4\n";
        mf << "6000 cylinder_3d 1 0 0 1 0 2 0.3\n";
        mf << "6000 line_3d 0 0 0 1 1 1\n";
        mf << "6000 arrow_3d 0 0 0 0 2 1\n";
        mf << "6000 text_3d 0 0 2 0.5 TopLine\\nBottomLeft3D\n";
        mf << "6000 polygon_3d 0 0 0 1 0 0 1 1 1 0 1 1\n";
    }

    // 2. 验证 Path & MarkerArray 渲染器命令、默认 100ms Decay、参数更新与非法值拦截
    robot_replay::AppController controller(robot_replay::DualBufferConfig{}, cfg_dir);

    robot_replay::JsonValue add_path = robot_replay::JsonValue::MakeObject();
    add_path.SetField("kind", "path");
    const auto path_add_res = controller.ExecuteCommand("renderer.add", add_path);
    ExpectTrue(path_add_res.ok, "renderer.add(path) should succeed");
    const std::string path_id = *path_add_res.data.FindField("id")->AsString();
    ExpectTrue(*path_add_res.data.FindField("decay_ms")->AsInt() == 100,
               "Path renderer decay_ms must default to 100");
    ExpectTrue(path_add_res.data.FindField("sync_pose_type")->AsString()->empty(),
               "Path renderer sync_pose_type must default to empty (None)");

    robot_replay::JsonValue upd_path = robot_replay::JsonValue::MakeObject();
    upd_path.SetField("id", path_id);
    upd_path.SetField("topic", "/sim/path/trajectory");
    upd_path.SetField("line_width", 0.08);
    upd_path.SetField("show_orientation", true);
    upd_path.SetField("arrow_length", 0.6);
    upd_path.SetField("arrow_line_radius", 0.02);
    upd_path.SetField("arrow_head_ratio", 0.35);
    upd_path.SetField("arrow_head_radius", 0.06);
    upd_path.SetField("sync_pose_type", "pose_3d");
    upd_path.SetField("sync_pose_topic", "/input/localization/pose");
    const auto path_upd_res = controller.ExecuteCommand("renderer.update", upd_path);
    ExpectTrue(path_upd_res.ok && *path_upd_res.data.FindField("show_orientation")->AsBool() &&
                   std::abs(*path_upd_res.data.FindField("line_width")->AsDouble() - 0.08) < 1e-4,
               "Path renderer update should persist orientation & line width params");

    robot_replay::JsonValue add_ma = robot_replay::JsonValue::MakeObject();
    add_ma.SetField("kind", "marker_array");
    const auto ma_add_res = controller.ExecuteCommand("renderer.add", add_ma);
    ExpectTrue(ma_add_res.ok, "renderer.add(marker_array) should succeed");
    const std::string ma_id = *ma_add_res.data.FindField("id")->AsString();
    ExpectTrue(*ma_add_res.data.FindField("decay_ms")->AsInt() == 100,
               "MarkerArray renderer decay_ms must default to 100");
    ExpectTrue(*ma_add_res.data.FindField("render_mode")->AsString() == "fill",
               "MarkerArray render_mode must default to fill");

    robot_replay::JsonValue bad_ma = robot_replay::JsonValue::MakeObject();
    bad_ma.SetField("id", ma_id);
    bad_ma.SetField("render_mode", "invalid_mode");
    ExpectTrue(!controller.ExecuteCommand("renderer.update", bad_ma).ok,
               "MarkerArray renderer must reject invalid render_mode");

    robot_replay::JsonValue upd_ma = robot_replay::JsonValue::MakeObject();
    upd_ma.SetField("id", ma_id);
    upd_ma.SetField("topic", "/input/markers/all");
    upd_ma.SetField("color_name", "amber");
    upd_ma.SetField("alpha", 0.5);
    upd_ma.SetField("render_mode", "wireframe");
    upd_ma.SetField("line_width", 0.05);
    const auto ma_upd_res = controller.ExecuteCommand("renderer.update", upd_ma);
    ExpectTrue(ma_upd_res.ok && *ma_upd_res.data.FindField("render_mode")->AsString() == "wireframe" &&
                   std::abs(*ma_upd_res.data.FindField("alpha")->AsDouble() - 0.5) < 1e-4,
               "MarkerArray renderer update should persist render_mode & alpha");

    // 3. 运行 DefaultWorkspace 回放：校验 Pose->完整 Path 打包 & MarkerArray 解析聚合 + 按类型分流
    robot_replay::JsonValue dir_args = robot_replay::JsonValue::MakeObject();
    dir_args.SetField("path", temp_dir.string());
    ExpectTrue(controller.ExecuteCommand("data.set_directory", dir_args).ok,
               "data.set_directory for path/marker test should succeed");
    ExpectTrue(controller.ExecuteCommand("playback.play").ok,
               "playback.play for path/marker test should succeed");

    for (int i = 0; i < 120; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        controller.TickPlayback(50);
        if (controller.Playback().GetState().loading_finished &&
            controller.Playback().GetState().max_played_ts_ms >= 6150) {
            break;
        }
    }

    const auto& store = controller.Playback().Store();

    // 校验 /input/markers/all 在 t=6000 聚合了全部 15 种图元（含多行文本解码）
    const auto snap_6000 = store.BuildSnapshot(6000);
    const auto* all_markers_6000 =
        snap_6000.FindTopic(robot_replay::DataType::MarkerArray, "/input/markers/all");
    ExpectTrue(all_markers_6000 != nullptr && all_markers_6000->LatestRecord() != nullptr,
               "MarkerArrayTextParser must aggregate same-timestamp markers into /input/markers/all");
    if (all_markers_6000 && all_markers_6000->LatestRecord()) {
        const auto* ma = dynamic_cast<const robot_replay::MarkerArrayPayload*>(
            all_markers_6000->LatestRecord()->payload.get());
        ExpectTrue(ma != nullptr && ma->markers.size() == 15,
                   "t=6000 /input/markers/all must contain all 15 primitive markers");
        bool checked_text2d = false;
        bool checked_text3d = false;
        if (ma != nullptr) {
            for (const auto& prim : ma->markers) {
                if (const auto* t2 = std::get_if<robot_replay::MarkerText2D>(&prim)) {
                    checked_text2d = (t2->text == "Line1\nLine2 2D");
                } else if (const auto* t3 = std::get_if<robot_replay::MarkerText3D>(&prim)) {
                    checked_text3d = (t3->text == "TopLine\nBottomLeft3D");
                }
            }
        }
        ExpectTrue(checked_text2d && checked_text3d,
                   "MarkerArrayTextParser must decode escaped \\n multiline text for 2D & 3D text");
    }

    // 校验 DefaultWorkspace 按图元类型拆分发布到 15 个独立 /sim/markers/<type> Topic
    const std::vector<std::string> expected_types = {
        "rect_2d", "circle_2d", "line_2d", "arrow_2d", "text_2d", "triangle_2d", "polygon_2d",
        "sphere_3d", "cube_3d", "cone_3d", "cylinder_3d", "line_3d", "arrow_3d", "text_3d", "polygon_3d"
    };
    for (const auto& type_name : expected_types) {
        const auto* split_slice =
            snap_6000.FindTopic(robot_replay::DataType::MarkerArray, "/sim/markers/" + type_name);
        ExpectTrue(split_slice != nullptr && split_slice->LatestRecord() != nullptr,
                   "DefaultWorkspace must split marker type into /sim/markers/" + type_name);
        if (split_slice && split_slice->LatestRecord()) {
            const auto* ma = dynamic_cast<const robot_replay::MarkerArrayPayload*>(
                split_slice->LatestRecord()->payload.get());
            ExpectTrue(ma != nullptr && ma->markers.size() == 1 &&
                           robot_replay::MarkerPrimitiveTypeName(ma->markers[0]) == type_name,
                       "split topic /sim/markers/" + type_name + " must contain matching primitive");
        }
    }

    // 校验 DefaultWorkspace 将 Pose3D 打包为非增量完整 Path（t=6150 单帧内包含全部 4 个航点及朝向）
    const auto snap_6150 = store.BuildSnapshot(6150);
    const auto* path_slice =
        snap_6150.FindTopic(robot_replay::DataType::Path, "/sim/path/trajectory");
    ExpectTrue(path_slice != nullptr && path_slice->LatestRecord() != nullptr,
               "DefaultWorkspace must publish packed Path to /sim/path/trajectory");
    if (path_slice && path_slice->LatestRecord()) {
        const auto* path_payload = dynamic_cast<const robot_replay::PathPayload*>(
            path_slice->LatestRecord()->payload.get());
        ExpectTrue(path_payload != nullptr && path_payload->paths.size() == 1 &&
                       path_payload->paths[0].points.size() == 4,
                   "t=6150 Path frame must store complete 4-point trajectory in a single payload");
        if (path_payload && !path_payload->paths.empty() &&
            path_payload->paths[0].points.size() == 4) {
            const auto& last_pt = path_payload->paths[0].points.back();
            // yaw = pi/2 => forward dir ≈ (0, 1, 0)
            ExpectTrue(std::abs(last_pt.x - 3.0) < 1e-4 && std::abs(last_pt.y - 1.2) < 1e-4 &&
                           std::abs(last_pt.dir_x) < 1e-3 && std::abs(last_pt.dir_y - 1.0) < 1e-3,
                       "PathPoint must store 3D position and XYZ heading vector");
        }
    }

    // 校验单帧 PathPayload 支持存储多条完整路径
    {
        robot_replay::PathPayload multi;
        robot_replay::SinglePath p1;
        p1.points.push_back({0, 0, 0, 1, 0, 0});
        p1.points.push_back({1, 0, 0, 1, 0, 0});
        robot_replay::SinglePath p2;
        p2.points.push_back({0, 2, 0, 0, 1, 0});
        p2.points.push_back({0, 3, 0, 0, 1, 0});
        multi.paths.push_back(p1);
        multi.paths.push_back(p2);
        const auto summary = multi.SummaryToJson();
        ExpectTrue(*summary.FindField("path_count")->AsInt() == 2 &&
                       *summary.FindField("total_points")->AsInt() == 4,
                   "PathPayload must support multiple complete paths in one frame");
    }

    // 4. 核心回归测试：Decay 期间位姿更新但数据未更新时，同步位姿必须锁定在数据自身时间戳对应的历史位姿
    {
        robot_replay::TimelineStore decay_store;
        auto cloud_1000 = std::make_shared<robot_replay::PointCloudPayload>();
        cloud_1000->points.push_back({1.0f, 0.0f, 0.0f, 1.0f});
        auto cloud_1200 = std::make_shared<robot_replay::PointCloudPayload>();
        cloud_1200->points.push_back({2.0f, 0.0f, 0.0f, 1.0f});

        auto pose_1000 = std::make_shared<robot_replay::Pose3DPayload>(
            robot_replay::Pose3DPayload::FromPositionYaw(1.0, 0.0, 0.0, 0.0));
        auto pose_1050 = std::make_shared<robot_replay::Pose3DPayload>(
            robot_replay::Pose3DPayload::FromPositionYaw(5.0, 0.0, 0.0, 0.0));
        auto pose_1200 = std::make_shared<robot_replay::Pose3DPayload>(
            robot_replay::Pose3DPayload::FromPositionYaw(9.0, 0.0, 0.0, 0.0));

        decay_store.AppendRecord({"/lidar", robot_replay::DataType::PointCloud3D, 1000, 1000, cloud_1000});
        decay_store.AppendRecord({"/lidar", robot_replay::DataType::PointCloud3D, 1200, 1200, cloud_1200});
        decay_store.AppendRecord({"/pose", robot_replay::DataType::Pose3D, 1000, 1000, pose_1000});
        decay_store.AppendRecord({"/pose", robot_replay::DataType::Pose3D, 1050, 1050, pose_1050});
        decay_store.AppendRecord({"/pose", robot_replay::DataType::Pose3D, 1200, 1200, pose_1200});

        // 在 t=1050 时：点云仍停留在 matched_ts=1000（处于 100ms Decay 内），位姿已更新至 t=1050 (x=5.0)
        const auto snap_1050 = decay_store.BuildSnapshot(1050);
        const auto* latest_pose_1050 = snap_1050.FindTopic(robot_replay::DataType::Pose3D, "/pose");
        ExpectTrue(latest_pose_1050 != nullptr && latest_pose_1050->matched_ts_ms == 1050,
                   "Latest pose slice at t=1050 must be at 1050ms");

        const auto* cloud_slice_1050 =
            snap_1050.FindTopic(robot_replay::DataType::PointCloud3D, "/lidar");
        ExpectTrue(cloud_slice_1050 != nullptr && cloud_slice_1050->matched_ts_ms == 1000 &&
                       !cloud_slice_1050->IsExpiredAt(1050, 100),
                   "PointCloud at t=1050 must still be active within 100ms decay");

        const auto* synced_for_cloud =
            snap_1050.FindSyncedPose(robot_replay::DataType::Pose3D, "/pose", 1000);
        ExpectTrue(synced_for_cloud != nullptr && synced_for_cloud->data_ts_ms == 1000,
                   "During decay at t=1050, cloud(1000) must stay synced with pose(1000), not pose(1050)");
        if (synced_for_cloud != nullptr) {
            const auto* p = dynamic_cast<const robot_replay::Pose3DPayload*>(synced_for_cloud->payload.get());
            ExpectTrue(p != nullptr && std::abs(p->x - 1.0) < 1e-6,
                       "Synced pose during decay must preserve x=1.0 from t=1000");
        }

        // 到 t=1200 点云更新后，同步位姿应切换到 pose(1200) (x=9.0)
        const auto snap_1200 = decay_store.BuildSnapshot(1200);
        const auto* synced_1200 =
            snap_1200.FindSyncedPose(robot_replay::DataType::Pose3D, "/pose", 1200);
        ExpectTrue(synced_1200 != nullptr && synced_1200->data_ts_ms == 1200,
                   "Updated cloud(1200) must sync with pose(1200)");

        // 随机倒退回 t=1050 时结果必须与正向播放 100% 一致
        const auto snap_1050_again = decay_store.BuildSnapshot(1050);
        const auto* synced_again =
            snap_1050_again.FindSyncedPose(robot_replay::DataType::Pose3D, "/pose", 1000);
        ExpectTrue(synced_again != nullptr && synced_again->data_ts_ms == 1000,
                   "Backward seek to t=1050 must deterministically resolve pose(1000)");

        // 若数据时间戳早于任何位姿时间戳，绝不能错误同步到未来位姿
        robot_replay::TimelineStore future_pose_store;
        future_pose_store.AppendRecord({"/lidar", robot_replay::DataType::PointCloud3D, 900, 900, cloud_1000});
        future_pose_store.AppendRecord({"/pose", robot_replay::DataType::Pose3D, 950, 950, pose_1050});
        const auto snap_950 = future_pose_store.BuildSnapshot(950);
        ExpectTrue(snap_950.FindSyncedPose(robot_replay::DataType::Pose3D, "/pose", 900) == nullptr,
                   "Older data frame(900) must NOT sync to future pose(950)");
    }

    controller.ExecuteCommand("playback.stop");
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::remove_all(cfg_dir, ec);
}

void TestTrackTimestampIndexingAndPixelProjection() {
    using robot_replay::DataRecord;
    using robot_replay::DataType;
    using robot_replay::OrderedStagingQueue;
    using robot_replay::Pose3DPayload;
    using robot_replay::TimelineStore;

    TimelineStore store;
    OrderedStagingQueue queue;

    auto make_pose_rec = [](const std::string& topic, int64_t ts) {
        auto payload = std::make_shared<Pose3DPayload>();
        payload->x = static_cast<double>(ts) * 0.001;
        return DataRecord{topic, DataType::Pose3D, ts, ts, payload};
    };

    // 1) 待分发队列：推送含同毫秒多条与少量乱序记录，验证严格升序去重索引
    queue.PushSortedBatch(
        {
            make_pose_rec("/pose", 1000),
            make_pose_rec("/pose", 1000),
            make_pose_rec("/pose", 1500),
            make_pose_rec("/pose", 2000),
        },
        2000
    );
    queue.PushSortedBatch({make_pose_rec("/pose", 1250)}, 2000);

    const auto staged_ts = queue.ListUniqueTimestamps(DataType::Pose3D, "/pose");
    ExpectTrue(staged_ts.size() == 4 && staged_ts[0] == 1000 && staged_ts[1] == 1250 &&
                   staged_ts[2] == 1500 && staged_ts[3] == 2000,
               "OrderedStagingQueue must maintain strictly ascending deduplicated timestamps per topic");

    // 2) 弹出 <= 1250 进入 TimelineStore，验证两级仓库各自索引与联合像素投影保持完整连续
    auto popped = queue.PopUpTo(1250);
    store.AppendSortedBatch(std::move(popped), 1250);

    const auto store_ts = store.ListUniqueTimestamps(DataType::Pose3D, "/pose");
    const auto remain_ts = queue.ListUniqueTimestamps(DataType::Pose3D, "/pose");
    ExpectTrue(store_ts.size() == 2 && store_ts[0] == 1000 && store_ts[1] == 1250,
               "TimelineStore must index emitted unique timestamps");
    ExpectTrue(remain_ts.size() == 2 && remain_ts[0] == 1500 && remain_ts[1] == 2000,
               "OrderedStagingQueue must decrement and pop consumed timestamps cleanly");

    std::vector<uint8_t> combined_px(101, 0);
    store.MarkOccupiedPixels(DataType::Pose3D, "/pose", 1000, 2000, 101, combined_px);
    queue.MarkOccupiedPixels(DataType::Pose3D, "/pose", 1000, 2000, 101, combined_px);
    ExpectTrue(combined_px[0] == 1 && combined_px[25] == 1 && combined_px[50] == 1 &&
                   combined_px[100] == 1 && combined_px[10] == 0 && combined_px[75] == 0,
               "Combined TimelineStore + StagingQueue pixel projection must match loaded timestamps");

    // 3) 高密度分支（unique_timestamps.size() > 2 * pixel_bins）必须与稀疏逐点投影结果完全一致
    TimelineStore dense_store;
    for (int64_t ts = 0; ts <= 200; ++ts) {
        if (ts >= 80 && ts <= 120) {
            continue;  // 留出中段空洞以校验二分投影不会误报空像素
        }
        dense_store.AppendRecord(make_pose_rec("/dense", ts));
    }
    std::vector<uint8_t> dense_px(21, 0);
    dense_store.MarkOccupiedPixels(DataType::Pose3D, "/dense", 0, 200, 21, dense_px);
    ExpectTrue(dense_px[0] == 1 && dense_px[7] == 1 && dense_px[9] == 0 && dense_px[10] == 0 &&
                   dense_px[11] == 0 && dense_px[13] == 1 && dense_px[20] == 1,
               "Dense binary-search pixel projection must preserve gaps and endpoints accurately");

    // 4) 单时间戳（span == 0）必须安全投影到像素 0 而不除零
    std::vector<uint8_t> single_px(10, 0);
    store.MarkOccupiedPixels(DataType::Pose3D, "/pose", 1000, 1000, 10, single_px);
    ExpectTrue(single_px[0] == 1 && single_px[1] == 0,
               "Zero-span projection must map to pixel 0 without division by zero");

    // 5) 局部缩放窗口投影不能将窗口外时间戳堆积到首尾像素，且精确查找/明细查询必须覆盖 Store 与 StagingQueue
    std::vector<uint8_t> zoomed_px(51, 0);
    store.MarkOccupiedPixels(DataType::Pose3D, "/pose", 1200, 1700, 51, zoomed_px);
    queue.MarkOccupiedPixels(DataType::Pose3D, "/pose", 1200, 1700, 51, zoomed_px);
    ExpectTrue(zoomed_px[0] == 0 && zoomed_px[5] == 1 && zoomed_px[30] == 1 && zoomed_px[50] == 0,
               "Zoomed sub-range projection must exclude out-of-range timestamps without edge piling");

    const auto nearest_store = store.FindNearestTimestamp(DataType::Pose3D, "/pose", 1240, 1200, 1300);
    const auto nearest_queue = queue.FindNearestTimestamp(DataType::Pose3D, "/pose", 1520, 1450, 1600);
    ExpectTrue(nearest_store.has_value() && *nearest_store == 1250,
               "TimelineStore::FindNearestTimestamp must find closest in-range timestamp");
    ExpectTrue(nearest_queue.has_value() && *nearest_queue == 1500,
               "OrderedStagingQueue::FindNearestTimestamp must find closest in-range timestamp");

    const auto store_recs = store.QueryRecordsAtTimestamp(DataType::Pose3D, "/pose", 1000);
    const auto queue_recs = queue.QueryRecordsAtTimestamp(DataType::Pose3D, "/pose", 1500);
    ExpectTrue(store_recs.size() == 2 && queue_recs.size() == 1,
               "QueryRecordsAtTimestamp must return all records at exact millisecond in both stores");

    queue.Clear();
    ExpectTrue(queue.ListUniqueTimestamps(DataType::Pose3D, "/pose").empty(),
               "OrderedStagingQueue::Clear must clear per-topic timestamp indices");
}

void TestAsyncLoadModeAdaptiveAndPersistence() {
    using robot_replay::AppController;
    using robot_replay::AsyncLoadMode;
    using robot_replay::DualBufferConfig;
    using robot_replay::JsonValue;

    std::error_code ec;
    const auto temp_dir =
        std::filesystem::temp_directory_path(ec) / "robot_replay_adaptive_load_test";
    const auto cfg_dir =
        std::filesystem::temp_directory_path(ec) / "robot_replay_adaptive_load_cfg";
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::remove_all(cfg_dir, ec);
    std::filesystem::create_directories(temp_dir, ec);
    std::filesystem::create_directories(cfg_dir, ec);

    // 构造 30 秒跨度（t = 10000 .. 40000，每 100ms 一帧，共 301 条）的双文件日志
    {
        std::ofstream pose_out(temp_dir / "pose.txt");
        std::ofstream log_out(temp_dir / "runtime.log");
        for (int i = 0; i <= 300; ++i) {
            const int64_t ts = 10000 + static_cast<int64_t>(i) * 100;
            pose_out << ts << " " << i << " " << (i * 0.05) << " 0.0 0.0 0.0\n";
            log_out << ts << "|INFO|nav|adaptive_line_" << i << "\n";
        }
    }

    // 1) 验证默认模式、参数校验与 preferences.json 持久化恢复
    {
        AppController c1(DualBufferConfig{}, cfg_dir);
        ExpectTrue(c1.GetState().async_load_mode == AsyncLoadMode::FullSpeed,
                   "Default async_load_mode must be FullSpeed");

        JsonValue bad = JsonValue::MakeObject();
        bad.SetField("mode", "invalid_mode");
        ExpectTrue(!c1.ExecuteCommand("ui.set_async_load_mode", bad).ok,
                   "Invalid async_load_mode must be rejected");

        JsonValue set_adaptive = JsonValue::MakeObject();
        set_adaptive.SetField("mode", "adaptive");
        ExpectTrue(c1.ExecuteCommand("ui.set_async_load_mode", set_adaptive).ok,
                   "Setting async_load_mode to adaptive must succeed");
        ExpectTrue(c1.GetState().async_load_mode == AsyncLoadMode::Adaptive &&
                       c1.Playback().GetAsyncLoadMode() == AsyncLoadMode::Adaptive,
                   "AppState and PlaybackController must reflect Adaptive mode");
    }

    // 新实例应自动从 preferences.json 恢复 Adaptive 模式
    {
        AppController c2(DualBufferConfig{}, cfg_dir);
        ExpectTrue(c2.GetState().async_load_mode == AsyncLoadMode::Adaptive &&
                       c2.Playback().GetAsyncLoadMode() == AsyncLoadMode::Adaptive,
                   "Adaptive async_load_mode must persist across restarts via preferences.json");

        JsonValue dir_args = JsonValue::MakeObject();
        dir_args.SetField("path", temp_dir.string());
        ExpectTrue(c2.ExecuteCommand("data.set_directory", dir_args).ok,
                   "Setting log directory must succeed");

        JsonValue speed_1x = JsonValue::MakeObject();
        speed_1x.SetField("speed", "1x");
        ExpectTrue(c2.ExecuteCommand("playback.set_speed", speed_1x).ok,
                   "Setting 1x speed must succeed");

        // 2) 自适应模式下以 1x 启动：应仅预加载约 4s 前瞻窗口并自动进入休眠（够用就不加载）
        ExpectTrue(c2.ExecuteCommand("playback.play").ok, "Play in adaptive mode must succeed");
        bool paused_midway = false;
        for (int i = 0; i < 60; ++i) {
            c2.TickPlayback(20);
            if (c2.Playback().GetState().has_data && c2.Playback().GetState().loading_paused) {
                paused_midway = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        const auto pb_initial = c2.Playback().GetState();
        ExpectTrue(paused_midway && pb_initial.has_data && !pb_initial.loading_finished,
                   "Adaptive loader at 1x must pause once initial buffer window is sufficient");
        ExpectTrue(pb_initial.loaded_end_ts_ms >= 13000 && pb_initial.loaded_end_ts_ms < 25000,
                   "Adaptive loader initial loaded range should stay bounded around lookahead window");

        // 3) 继续推进回放 4 秒：剩余缓冲低于低水位后应自动唤醒再加载一批（不够用就加载一些）
        const int64_t loaded_before_advance = pb_initial.loaded_end_ts_ms;
        for (int i = 0; i < 40; ++i) {
            c2.TickPlayback(100);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const auto pb_after_advance = c2.Playback().GetState();
        ExpectTrue(pb_after_advance.loaded_end_ts_ms > loaded_before_advance,
                   "Advancing playback must wake adaptive loader to fetch more data on demand");

        // 4) 运行中即时切换为 FullSpeed：应立即唤醒休眠中的加载器并全速读完整个 30 秒日志
        JsonValue set_full = JsonValue::MakeObject();
        set_full.SetField("mode", "full_speed");
        ExpectTrue(c2.ExecuteCommand("ui.set_async_load_mode", set_full).ok,
                   "Live switching to full_speed must succeed");
        for (int i = 0; i < 80 && !c2.Playback().GetState().loading_finished; ++i) {
            c2.TickPlayback(10);
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        ExpectTrue(c2.Playback().GetState().loading_finished &&
                       c2.Playback().GetState().loaded_end_ts_ms == 40000,
                   "Switching to full_speed must wake adaptive loader and load full 30s log");
        c2.ExecuteCommand("playback.stop");

        // 5) FixedSpeed 仿真比回放快（回放暂停、仿真 8x）：自适应加载应以更快的仿真前沿为准持续按需推进
        JsonValue set_adaptive_again = JsonValue::MakeObject();
        set_adaptive_again.SetField("mode", "adaptive");
        ExpectTrue(c2.ExecuteCommand("ui.set_async_load_mode", set_adaptive_again).ok,
                   "Switching back to adaptive must succeed");
        JsonValue set_fixed_mode = JsonValue::MakeObject();
        set_fixed_mode.SetField("group", "simulation");
        set_fixed_mode.SetField("key", "feed_mode");
        set_fixed_mode.SetField("value", "Fixed Speed");
        ExpectTrue(c2.ExecuteCommand("workspace.set_config_value", set_fixed_mode).ok,
                   "Setting simulation feed_mode to Fixed Speed must succeed");
        JsonValue set_sim_4x = JsonValue::MakeObject();
        set_sim_4x.SetField("group", "simulation");
        set_sim_4x.SetField("key", "sim_speed");
        set_sim_4x.SetField("value", "4x");
        ExpectTrue(c2.ExecuteCommand("workspace.set_config_value", set_sim_4x).ok,
                   "Setting simulation sim_speed to 4x must succeed");

        ExpectTrue(c2.ExecuteCommand("playback.play").ok, "Play in fixed_speed adaptive mode must succeed");
        for (int i = 0; i < 30 && !c2.Playback().GetState().has_data; ++i) {
            c2.TickPlayback(10);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        // 暂停回放，仅让独立仿真以 4x 推进
        ExpectTrue(c2.ExecuteCommand("playback.pause").ok, "Pause playback while simulation runs");
        const int64_t loaded_at_pause = c2.Playback().GetState().loaded_end_ts_ms;
        for (int i = 0; i < 60; ++i) {
            c2.TickPlayback(100);  // 6s wall * 4x = 24s sim advance
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const auto pb_sim_driven = c2.Playback().GetState();
        ExpectTrue(pb_sim_driven.sim_cursor_ts_ms > pb_sim_driven.current_ts_ms + 5000 &&
                       pb_sim_driven.loaded_end_ts_ms > loaded_at_pause,
                   "In FixedSpeed mode while playback is paused, adaptive loading must follow faster simulation");

        // 停止时若后台处于休眠态，也必须立即无死锁退出
        ExpectTrue(c2.ExecuteCommand("playback.stop").ok, "Stop during adaptive mode must exit cleanly");
    }

    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::remove_all(cfg_dir, ec);
}

void TestFullGlobalAndWorkspaceMemoryPersistence() {
    const auto cfg_dir =
        std::filesystem::temp_directory_path() / "robot_replay_full_memory_test_cfg";
    std::error_code ec;
    std::filesystem::remove_all(cfg_dir, ec);

    std::string log_id_default;
    {
        robot_replay::AppController c1(robot_replay::DualBufferConfig{}, cfg_dir);

        // 1. 全局记忆：全部偏好设置 + 历史日志目录（首条即当前选中）+ 播放常规档位与极速模式
        {
            robot_replay::JsonValue a = robot_replay::JsonValue::MakeObject();
            a.SetField("theme", "light");
            ExpectTrue(c1.ExecuteCommand("ui.set_theme", a).ok, "mem: set light theme");
            a = robot_replay::JsonValue::MakeObject();
            a.SetField("style", "borderless");
            ExpectTrue(c1.ExecuteCommand("ui.set_icon_style", a).ok, "mem: set borderless icon");
            a = robot_replay::JsonValue::MakeObject();
            a.SetField("enabled", true);
            ExpectTrue(c1.ExecuteCommand("ui.set_confirm_unsaved_workspace", a).ok,
                       "mem: enable unsaved prompt");
            a = robot_replay::JsonValue::MakeObject();
            a.SetField("mode", "adaptive");
            ExpectTrue(c1.ExecuteCommand("ui.set_async_load_mode", a).ok,
                       "mem: set adaptive async load");

            a = robot_replay::JsonValue::MakeObject();
            a.SetField("path", "/logs/run_first");
            ExpectTrue(c1.ExecuteCommand("data.set_directory", a).ok, "mem: set dir 1");
            a.SetField("path", "/logs/run_second");
            ExpectTrue(c1.ExecuteCommand("data.set_directory", a).ok, "mem: set dir 2");

            a = robot_replay::JsonValue::MakeObject();
            a.SetField("speed", "16x");
            ExpectTrue(c1.ExecuteCommand("playback.set_speed", a).ok, "mem: set normal speed 16x");
            a.SetField("speed", "MAX");
            ExpectTrue(c1.ExecuteCommand("playback.set_speed", a).ok, "mem: enter MAX mode");
        }

        // 校验 preferences.json 落盘格式：仅以 recent_log_directories[0] 表示当前选中，使用 normal_speed + max_speed_mode
        {
            std::ifstream in(cfg_dir / "preferences.json");
            const std::string prefs_text((std::istreambuf_iterator<char>(in)),
                                         std::istreambuf_iterator<char>());
            const auto parsed = robot_replay::JsonValue::Parse(prefs_text);
            ExpectTrue(parsed.has_value() && parsed->IsObject(), "mem: preferences.json valid");
            ExpectTrue(parsed->FindField("last_log_directory") == nullptr,
                       "mem: preferences.json should store current dir as recent_log_directories[0] without redundant last_log_directory");
            ExpectTrue(*parsed->FindField("normal_speed")->AsString() == "16x" &&
                           *parsed->FindField("max_speed_mode")->AsBool(),
                       "mem: preferences.json must store normal_speed and max_speed_mode");
            const auto* dirs = parsed->FindField("recent_log_directories")->AsArray();
            ExpectTrue(dirs != nullptr && dirs->size() == 2 &&
                           *(*dirs)[0].AsString() == "/logs/run_second" &&
                           *(*dirs)[1].AsString() == "/logs/run_first",
                       "mem: recent_log_directories[0] must be currently selected log directory");
        }

        // 2. 配置 default 工作区的完整布局与参数（含面板 dock/float、状态栏、边栏顺序/权重、LogView 面板、Details/Images、Selection、Tracks、Camera、Config）
        for (const auto& r : c1.GetState().renderers) {
            if (r && r->Kind() == robot_replay::RendererKind::LogView) {
                log_id_default = r->id;
                break;
            }
        }
        ExpectTrue(!log_id_default.empty(), "mem: default has LogView");

        {
            // 临时切换到俯视正交与 Select 模式，验证这两项视口模式绝不记忆
            robot_replay::JsonValue vm = robot_replay::JsonValue::MakeObject();
            vm.SetField("view_mode", "top_ortho");
            c1.ExecuteCommand("viewport.set_view_mode", vm);

            robot_replay::JsonValue sel_tool = robot_replay::JsonValue::MakeObject();
            sel_tool.SetField("active", true);
            c1.ExecuteCommand("selection.set_tool_active", sel_tool);

            robot_replay::JsonValue sel_opt = robot_replay::JsonValue::MakeObject();
            sel_opt.SetField("granularity", "object");
            sel_opt.SetField("containment", "contain");
            sel_opt.SetField("occlusion", "visible_only");
            sel_opt.SetField("highlight_style", "bounding_box");
            ExpectTrue(c1.ExecuteCommand("selection.set_options", sel_opt).ok,
                       "mem: set selection options");

            robot_replay::JsonValue det_d = robot_replay::JsonValue::MakeObject();
            det_d.SetField("decay_ms", 420);
            c1.ExecuteCommand("details.set_decay_ms", det_d);
            robot_replay::JsonValue img_d = robot_replay::JsonValue::MakeObject();
            img_d.SetField("decay_ms", 850);
            c1.ExecuteCommand("images.set_decay_ms", img_d);

            robot_replay::JsonValue log_upd = robot_replay::JsonValue::MakeObject();
            log_upd.SetField("id", log_id_default);
            log_upd.SetField("name", "Custom Runtime Log");
            log_upd.SetField("enabled", true);
            log_upd.SetField("tag_filter", "Tagged");
            log_upd.SetField("rainbow_colors", false);
            log_upd.SetField("show_tag", false);
            log_upd.SetField("follow", false);
            log_upd.SetField("panel_mode", "float");
            ExpectTrue(c1.ExecuteCommand("renderer.update", log_upd).ok,
                       "mem: update LogView renderer & panel props");

            robot_replay::JsonValue dock_a = robot_replay::JsonValue::MakeObject();
            dock_a.SetField("panel", "details");
            dock_a.SetField("mode", "float");
            ExpectTrue(c1.ExecuteCommand("ui.set_panel_dock_mode", dock_a).ok,
                       "mem: float details panel");

            robot_replay::JsonValue dbg_vis = robot_replay::JsonValue::MakeObject();
            dbg_vis.SetField("visible", true);
            c1.ExecuteCommand("ui.set_debug_panel_visible", dbg_vis);

            robot_replay::JsonValue tracks_open = robot_replay::JsonValue::MakeObject();
            tracks_open.SetField("open", true);
            c1.ExecuteCommand("ui.set_tracks_window_open", tracks_open);
            robot_replay::JsonValue tracks_grp = robot_replay::JsonValue::MakeObject();
            tracks_grp.SetField("group_by", "data_type");
            ExpectTrue(c1.ExecuteCommand("ui.set_tracks_group_by", tracks_grp).ok,
                       "mem: set tracks group_by");

            // 自定义左右边栏面板顺序与高度分配比例
            robot_replay::JsonValue left_sb = robot_replay::JsonValue::MakeObject();
            left_sb.SetField("side", "left");
            robot_replay::JsonValue left_order = robot_replay::JsonValue::MakeArray();
            left_order.PushBack("selection");
            left_order.PushBack("displays");
            left_sb.SetField("panels", std::move(left_order));
            robot_replay::JsonValue left_w = robot_replay::JsonValue::MakeObject();
            left_w.SetField("selection", 0.35);
            left_w.SetField("displays", 0.65);
            left_sb.SetField("weights", std::move(left_w));
            ExpectTrue(c1.ExecuteCommand("ui.set_sidebar_layout", left_sb).ok,
                       "mem: set left sidebar order & weights");

            robot_replay::JsonValue right_sb = robot_replay::JsonValue::MakeObject();
            right_sb.SetField("side", "right");
            robot_replay::JsonValue right_order = robot_replay::JsonValue::MakeArray();
            right_order.PushBack("debug");
            right_order.PushBack("images");
            right_order.PushBack("details");
            right_order.PushBack("logs");
            right_sb.SetField("panels", std::move(right_order));
            robot_replay::JsonValue right_w = robot_replay::JsonValue::MakeObject();
            right_w.SetField("debug", 0.25);
            right_w.SetField("images", 0.45);
            right_w.SetField("details", 0.15);
            right_w.SetField("logs", 0.15);
            right_sb.SetField("weights", std::move(right_w));
            ExpectTrue(c1.ExecuteCommand("ui.set_sidebar_layout", right_sb).ok,
                       "mem: set right sidebar order & weights");

            robot_replay::JsonValue cfg_val = robot_replay::JsonValue::MakeObject();
            cfg_val.SetField("group", "simulation");
            cfg_val.SetField("key", "feed_mode");
            cfg_val.SetField("value", robot_replay::FEED_MODE_FIXED_SPEED);
            ExpectTrue(c1.ExecuteCommand("workspace.set_config_value", cfg_val).ok,
                       "mem: set default feed_mode");

            ExpectTrue(c1.ExecuteCommand("workspace.save_layout").ok,
                       "mem: save default workspace layout & config");
        }

        // 3. 切到 tof_dynamic_obstacle 配置另一套独立布局并保存
        {
            robot_replay::JsonValue sel_ws = robot_replay::JsonValue::MakeObject();
            sel_ws.SetField("name", "tof_dynamic_obstacle");
            ExpectTrue(c1.ExecuteCommand("workspace.select", sel_ws).ok,
                       "mem: switch to tof_dynamic_obstacle");
            ExpectTrue(c1.GetState().camera.view_mode == robot_replay::CameraViewMode::Perspective &&
                           !c1.GetState().selection.tool_active,
                       "mem: switching workspace must reset to perspective & play mode");

            robot_replay::JsonValue dock_disp = robot_replay::JsonValue::MakeObject();
            dock_disp.SetField("panel", "displays");
            dock_disp.SetField("mode", "float");
            c1.ExecuteCommand("ui.set_panel_dock_mode", dock_disp);
            ExpectTrue(c1.ExecuteCommand("workspace.save_layout").ok,
                       "mem: save tof_dynamic_obstacle layout");
        }
    }

    // 4. 模拟另一台电脑拉取代码后首次冷启动：完整复原全局记忆与每个工作区独立状态
    {
        robot_replay::AppController c2(robot_replay::DualBufferConfig{}, cfg_dir);
        const auto& st = c2.GetState();

        // 全局记忆校验
        ExpectTrue(st.theme == robot_replay::ThemeMode::Light &&
                       st.icon_style == robot_replay::IconStyle::Borderless &&
                       st.confirm_unsaved_workspace &&
                       st.async_load_mode == robot_replay::AsyncLoadMode::Adaptive &&
                       st.active_workspace == "tof_dynamic_obstacle",
                   "mem reload: all preferences and last_workspace restored");
        ExpectTrue(c2.Playback().GetState().log_directory == "/logs/run_second" &&
                       st.recent_log_directories.size() == 2 &&
                       st.recent_log_directories[0] == "/logs/run_second",
                   "mem reload: log history & current selection restored from index 0");
        ExpectTrue(c2.Playback().GetState().target_speed == "MAX" &&
                       c2.Playback().GetState().last_normal_speed == "16x",
                   "mem reload: normal_speed and max_speed_mode restored");

        // tof_dynamic_obstacle 工作区独立状态校验
        ExpectTrue(st.displays_panel.mode == robot_replay::PanelDockMode::Float &&
                       st.camera.view_mode == robot_replay::CameraViewMode::Perspective &&
                       !st.selection.tool_active,
                   "mem reload: tof_dynamic_obstacle independent panel state restored");

        // 切回 default，校验其完整工作区记忆
        robot_replay::JsonValue back_def = robot_replay::JsonValue::MakeObject();
        back_def.SetField("name", "default");
        ExpectTrue(c2.ExecuteCommand("workspace.select", back_def).ok,
                   "mem reload: switch back to default");

        const auto& def_st = c2.GetState();
        ExpectTrue(def_st.selection_panel_visible &&
                       def_st.debug_panel_visible &&
                       def_st.tracks_window_open &&
                       def_st.tracks_group_by == "data_type" &&
                       def_st.details_decay_ms == 420 &&
                       def_st.images_decay_ms == 850 &&
                       def_st.details_panel.mode == robot_replay::PanelDockMode::Float &&
                       def_st.selection.options.granularity == robot_replay::SelectionGranularity::Object &&
                       def_st.selection.options.containment == robot_replay::SelectionContainment::Contain &&
                       def_st.selection.options.occlusion == robot_replay::SelectionOcclusion::VisibleOnly &&
                       def_st.selection.options.highlight_style == robot_replay::SelectionHighlightStyle::BoundingBox &&
                       def_st.camera.view_mode == robot_replay::CameraViewMode::Perspective &&
                       !def_st.selection.tool_active,
                   "mem reload: default workspace panels, decay, tracks, selection options restored and viewport stays persp/play");

        ExpectTrue(def_st.left_sidebar.panels.size() == 2 &&
                       def_st.left_sidebar.panels[0].id == "selection" &&
                       std::abs(def_st.left_sidebar.panels[0].weight - 0.35) < 1e-4 &&
                       def_st.left_sidebar.panels[1].id == "displays" &&
                       std::abs(def_st.left_sidebar.panels[1].weight - 0.65) < 1e-4,
                   "mem reload: left sidebar order and height weights restored");

        ExpectTrue(def_st.right_sidebar.panels.size() == 4 &&
                       def_st.right_sidebar.panels[0].id == "debug" &&
                       std::abs(def_st.right_sidebar.panels[0].weight - 0.25) < 1e-4 &&
                       def_st.right_sidebar.panels[1].id == "images" &&
                       std::abs(def_st.right_sidebar.panels[1].weight - 0.45) < 1e-4 &&
                       def_st.right_sidebar.panels[2].id == "details" &&
                       def_st.right_sidebar.panels[3].id == "logs",
                   "mem reload: right sidebar order and height weights restored");

        const robot_replay::LogViewRendererConfig* restored_log = nullptr;
        for (const auto& r : def_st.renderers) {
            if (const auto* lv = dynamic_cast<const robot_replay::LogViewRendererConfig*>(r.get());
                lv && lv->id == log_id_default) {
                restored_log = lv;
                break;
            }
        }
        ExpectTrue(restored_log != nullptr &&
                       restored_log->name == "Custom Runtime Log" &&
                       restored_log->enabled &&
                       restored_log->tag_filter == "Tagged" &&
                       !restored_log->rainbow_colors &&
                       !restored_log->show_tag &&
                       !restored_log->follow &&
                       restored_log->panel_mode == "float",
                   "mem reload: LogView renderer & its Logs panel settings/mode restored");

        ExpectTrue(robot_replay::GetFeedModeFromConfig(def_st.workspace_config) ==
                       robot_replay::FEED_MODE_FIXED_SPEED,
                   "mem reload: default workspace config.json restored");
    }

    std::filesystem::remove_all(cfg_dir, ec);
}

}  // namespace

int main() {
    TestSampleGenerationAndDualBufferOrdering();
    TestSpeedAndRendererManagementCommands();
    TestPreferencesAndWorkspacePersistence();
    TestWorkspaceConfigAndSimulationPipeline();
    TestMultiFileWatermarkAlignmentAndMaxSpeed();
    TestDetailsAndImagesParsersDecayAndRuntimeState();
    TestPathMarkerArrayWorkspaceAndSyncPoseDecay();
    TestTrackTimestampIndexingAndPixelProjection();
    TestAsyncLoadModeAdaptiveAndPersistence();
    TestFullGlobalAndWorkspaceMemoryPersistence();

    if (g_failed_checks > 0) {
        std::cerr << "m1_engine_test failed with " << g_failed_checks << " error(s).\n";
        return 1;
    }

    std::cout << "All m1_engine_test checks passed.\n";
    return 0;
}
