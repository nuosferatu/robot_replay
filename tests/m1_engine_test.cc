#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>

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

void WaitUntilLoadingFinished(robot_replay::AppController& controller) {
    for (int i = 0; i < 200; ++i) {
        controller.TickPlayback(20);
        if (controller.Playback().GetState().loading_finished) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void TestSampleGenerationAndDualBufferOrdering() {
    const auto temp_dir =
        std::filesystem::temp_directory_path() / "robot_replay_m1_engine_test_data";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);

    // 1. 生成包含点云二进制、位姿文本、分发/混合日志且带局部乱序的模拟数据集
    const bool generated = robot_replay::GenerateSampleLogDirectory(temp_dir, 40, 10000);
    ExpectTrue(generated, "GenerateSampleLogDirectory should succeed");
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

    // 3. 点击 Play 启动异步双 Buffer 加载，并验证乱序帧被成功重排
    ExpectTrue(controller.ExecuteCommand("playback.play").ok, "playback.play should succeed");
    WaitUntilLoadingFinished(controller);

    const auto stats = controller.Playback().GetBufferStats();
    ExpectTrue(stats.finished, "dual buffer loader should finish");
    ExpectTrue(stats.files_opened == 3, "all 3 sample files should be opened");
    ExpectTrue(stats.out_of_order_fixed > 0,
               "dual buffer should detect and reorder injected local out-of-order frames");
    ExpectTrue(stats.records_committed == stats.records_read,
               "all read records should be committed into TimelineStore");

    // 4. 验证毫秒精度下同毫秒多条日志被完整保留进同一个快照切片
    const auto bounds = controller.Playback().Store().GetBounds();
    ExpectTrue(bounds.has_data, "store should have data after loading");
    const auto first_snap = controller.Playback().Store().BuildSnapshot(bounds.start_ts_ms);
    ExpectTrue(first_snap.valid, "first snapshot should be valid");
    const auto* log_slice = first_snap.FindTopic("/system/log");
    ExpectTrue(log_slice != nullptr && log_slice->records_at_ts.size() >= 2,
               "multiple log entries at the same millisecond should be preserved together");

    // 5. 验证按类型单步与任意 Seek 的快照 100% 一致性
    controller.ExecuteCommand("playback.pause");
    robot_replay::JsonValue filter_args = robot_replay::JsonValue::MakeObject();
    filter_args.SetField("filter", "/lidar/front_ground");
    controller.ExecuteCommand("playback.set_step_filter", filter_args);

    const int64_t ts_before = controller.Playback().GetState().current_ts_ms;
    ExpectTrue(controller.ExecuteCommand("playback.step_next").ok,
               "step_next on pointcloud topic should succeed");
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

    // 6. 验证点云-位姿同步类型兼容性查询
    const auto compat = controller.Playback().Store().ListCompatibleSyncTopics(
        robot_replay::DataType::PointCloud3D);
    ExpectTrue(compat.size() == 1 && compat[0] == "/localization/pose",
               "PointCloud3D should discover compatible Pose topic");

    // 7. 验证 Decay 过期时间窗口过滤
    robot_replay::JsonValue decay_args = robot_replay::JsonValue::MakeObject();
    decay_args.SetField("topic", "/lidar/front_ground");
    decay_args.SetField("decay_ms", 20);
    controller.ExecuteCommand("channel.set_decay", decay_args);
    const auto decayed_snap =
        controller.Playback().Store().BuildSnapshot(bounds.start_ts_ms + 50);
    const auto* decayed_cloud = decayed_snap.FindTopic("/lidar/front_ground");
    ExpectTrue(decayed_cloud != nullptr && decayed_cloud->expired_by_decay,
               "pointcloud slice beyond 20ms decay window should be marked expired");

    // 8. 验证 Stop 彻底清缓存，二次播放行为与首次完全一致
    ExpectTrue(controller.ExecuteCommand("playback.stop").ok, "playback.stop should succeed");
    ExpectTrue(!controller.Playback().GetState().has_data,
               "Stop must clear has_data state");
    ExpectTrue(controller.Playback().Store().GetBounds().total_records == 0,
               "Stop must completely clear TimelineStore cache");

    ExpectTrue(controller.ExecuteCommand("playback.play").ok,
               "re-playing after Stop should succeed cleanly");
    WaitUntilLoadingFinished(controller);
    ExpectTrue(controller.Playback().Store().GetBounds().total_records == bounds.total_records,
               "second Play after Stop must load the exact same record count");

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
    upd_axes.SetField("axes_style", "custom");
    upd_axes.SetField("axis_x_color", "amber");
    ExpectTrue(controller.ExecuteCommand("renderer.update", upd_axes).ok,
               "renderer.update on custom axes style should succeed");

    // 测试默认新增点云渲染器时：名称自动采用最小未占用括号编号（Point Cloud(1)）且 topic/sync 默认 None
    robot_replay::JsonValue default_pc_args = robot_replay::JsonValue::MakeObject();
    default_pc_args.SetField("kind", "point_cloud");
    const auto default_pc_res = controller.ExecuteCommand("renderer.add", default_pc_args);
    ExpectTrue(default_pc_res.ok, "renderer.add(point_cloud) with defaults should succeed");
    const std::string default_pc_id = *default_pc_res.data.FindField("id")->AsString();
    ExpectTrue(controller.GetState().renderers.back().name == "Point Cloud(1)",
               "second point_cloud should be named Point Cloud(1)");
    ExpectTrue(controller.GetState().renderers.back().topic.empty(),
               "new point_cloud renderer topic must default to empty (None)");
    ExpectTrue(controller.GetState().renderers.back().sync_pose_type.empty(),
               "new point_cloud renderer sync_pose_type must default to empty (None)");
    ExpectTrue(controller.GetState().renderers.back().sync_pose_topic.empty(),
               "new point_cloud renderer sync_pose_topic must default to empty (None)");

    // 再新增一个点云 -> Point Cloud(2)；删除 Point Cloud(1) 后再新增，应重新补齐占回 Point Cloud(1)
    const auto pc2_res = controller.ExecuteCommand("renderer.add", default_pc_args);
    ExpectTrue(pc2_res.ok && controller.GetState().renderers.back().name == "Point Cloud(2)",
               "third point_cloud should be named Point Cloud(2)");
    const std::string pc2_id = *pc2_res.data.FindField("id")->AsString();

    robot_replay::JsonValue rm_pc1 = robot_replay::JsonValue::MakeObject();
    rm_pc1.SetField("id", default_pc_id);
    ExpectTrue(controller.ExecuteCommand("renderer.remove", rm_pc1).ok, "remove Point Cloud(1)");

    const auto pc1_reused_res = controller.ExecuteCommand("renderer.add", default_pc_args);
    ExpectTrue(pc1_reused_res.ok && controller.GetState().renderers.back().name == "Point Cloud(1)",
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
    ExpectTrue(controller.GetState().renderers.back().id == dup1_id,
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
    ExpectTrue(controller.GetState().renderers.back().id == dup2_id,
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
    ExpectTrue(controller.GetState().renderers.back().id == dup1_id,
               "dup1 should now be at the bottom after moving dup2 up");

    robot_replay::JsonValue mv_down = robot_replay::JsonValue::MakeObject();
    mv_down.SetField("id", dup2_id);
    mv_down.SetField("direction", "down");
    ExpectTrue(controller.ExecuteCommand("renderer.move", mv_down).ok, "moving dup2 back down");
    ExpectTrue(controller.GetState().renderers.back().id == dup2_id,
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
    upd_args.SetField("sync_pose_topic", "/localization/pose");
    ExpectTrue(controller.ExecuteCommand("renderer.update", upd_args).ok,
               "renderer.update should succeed");

    for (const std::string& rid :
         {dup2_id, dup1_id, cloud_id, pc1_reused_id, pc2_id, axes_id, grid_id}) {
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
        ExpectTrue(c1.GetState().IsCameraModified(),
                   "moving camera away from workspace default should mark IsCameraModified");
        ExpectTrue(c1.ExecuteCommand("viewport.save_default_camera").ok, "save_default_camera");
        ExpectTrue(!c1.GetState().IsCameraModified(),
                   "saving current view as default must clear IsCameraModified");

        // 再临时偏移一次相机且不点击 Save View，验证未保存的临时视角不会污染工作区默认视角
        robot_replay::JsonValue temp_cam = robot_replay::JsonValue::MakeObject();
        temp_cam.SetField("yaw_deg", 88.0);
        ExpectTrue(c1.ExecuteCommand("viewport.set_camera", temp_cam).ok, "temp set_camera");
        ExpectTrue(c1.GetState().IsCameraModified(), "temp camera move should mark modified");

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

        expected_renderer_count = c1.GetState().renderers.size();
    }

    // 2. 二次启动：验证 preferences.json 与 workspaces/default.json 完整恢复且未预加载数据
    {
        robot_replay::AppController c2(robot_replay::DualBufferConfig{}, config_dir);
        const auto& st = c2.GetState();

        ExpectTrue(st.theme == robot_replay::ThemeMode::Light, "restored theme should be light");
        ExpectTrue(st.icon_style == robot_replay::IconStyle::Borderless,
                   "restored icon_style should be borderless");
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
        ExpectTrue(!st.renderers.empty() && st.renderers.back().name == "Saved Cloud" &&
                       !st.renderers.back().enabled && !st.renderers.back().expanded &&
                       st.renderers.back().topic == "/lidar/saved",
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

}  // namespace

int main() {
    TestSampleGenerationAndDualBufferOrdering();
    TestSpeedAndRendererManagementCommands();
    TestPreferencesAndWorkspacePersistence();

    if (g_failed_checks > 0) {
        std::cerr << "m1_engine_test failed with " << g_failed_checks << " error(s).\n";
        return 1;
    }

    std::cout << "All m1_engine_test checks passed.\n";
    return 0;
}
