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
    ExpectTrue(total_emitted_records == stats.records_read,
               "all staged records should be emitted into TimelineStore once played to end");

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
    const auto pc_cmap_res = controller.ExecuteCommand("renderer.update", upd_pc_cmap);
    ExpectTrue(pc_cmap_res.ok &&
                   *pc_cmap_res.data.FindField("color_mode")->AsString() == "colormap" &&
                   *pc_cmap_res.data.FindField("color_channel")->AsString() == "intensity" &&
                   *pc_cmap_res.data.FindField("colormap")->AsString() == "viridis" &&
                   std::abs(*pc_cmap_res.data.FindField("min_value")->AsDouble() - 0.1) < 1e-4 &&
                   std::abs(*pc_cmap_res.data.FindField("max_value")->AsDouble() - 2.5) < 1e-4,
               "renderer.update on point cloud colormap settings should succeed");

    // 测试 Pose3D 与 Pose2D 样式（arrow / ray / robot）及半径参数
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

    robot_replay::JsonValue add_p2d = robot_replay::JsonValue::MakeObject();
    add_p2d.SetField("kind", "pose_2d");
    add_p2d.SetField("pose_style", "robot");
    add_p2d.SetField("length", 1.5);
    const auto add_p2d_res = controller.ExecuteCommand("renderer.add", add_p2d);
    ExpectTrue(add_p2d_res.ok &&
                   *add_p2d_res.data.FindField("pose_style")->AsString() == "robot",
               "renderer.add(pose_2d) with robot style should succeed");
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
                   grid_json.FindField("axis_x_color") == nullptr,
               "GridRendererConfig JSON must only contain Grid-specific fields");
    ExpectTrue(default_pc_res.data.FindField("point_size") != nullptr &&
                   default_pc_res.data.FindField("grid_resolution") == nullptr &&
                   default_pc_res.data.FindField("axes_style") == nullptr,
               "PointCloudRendererConfig JSON must not contain Grid or Axes fields");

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
        theme_args.SetField("theme", "system");
        ExpectTrue(c1.ExecuteCommand("ui.set_theme", theme_args).ok, "set_theme(system)");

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

        // 关闭该渲染器的 checkbox（enabled = false）并验证保存于渲染器自身
        robot_replay::JsonValue upd_pc = robot_replay::JsonValue::MakeObject();
        upd_pc.SetField("id", custom_renderer_id);
        upd_pc.SetField("enabled", false);
        upd_pc.SetField("expanded", false);
        ExpectTrue(c1.ExecuteCommand("renderer.update", upd_pc).ok, "update Saved Cloud");

        // 修改未保存提示偏好开关（默认应为 false，开启后持久化至 preferences.json）
        ExpectTrue(!c1.GetState().confirm_unsaved_workspace,
                   "confirm_unsaved_workspace should default to false");
        robot_replay::JsonValue prompt_args = robot_replay::JsonValue::MakeObject();
        prompt_args.SetField("enabled", true);
        ExpectTrue(c1.ExecuteCommand("ui.set_confirm_unsaved_workspace", prompt_args).ok,
                   "enable confirm_unsaved_workspace");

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

        ExpectTrue(st.theme == robot_replay::ThemeMode::System, "restored theme should be system");
        ExpectTrue(st.icon_style == robot_replay::IconStyle::Borderless,
                   "restored icon_style should be borderless");
        ExpectTrue(st.confirm_unsaved_workspace,
                   "restored confirm_unsaved_workspace preference should be true");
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
                       restored_pc->topic == "/lidar/saved",
                   "restored renderer order, enabled checkbox, expanded and topic should match");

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
    ExpectTrue(controller.Playback().Store().GetBounds().total_records == stats.records_read,
               "all records from cloud/pose/log must be emitted into TimelineStore");
    ExpectTrue(ticks <= 5,
               "budgeted MAX speed must finish 40s dataset within a few 100ms ticks (not 2 events/tick)");

    controller.ExecuteCommand("playback.stop");
    std::filesystem::remove_all(temp_dir, ec);
}

}  // namespace

int main() {
    TestSampleGenerationAndDualBufferOrdering();
    TestSpeedAndRendererManagementCommands();
    TestPreferencesAndWorkspacePersistence();
    TestWorkspaceConfigAndSimulationPipeline();
    TestMultiFileWatermarkAlignmentAndMaxSpeed();

    if (g_failed_checks > 0) {
        std::cerr << "m1_engine_test failed with " << g_failed_checks << " error(s).\n";
        return 1;
    }

    std::cout << "All m1_engine_test checks passed.\n";
    return 0;
}
