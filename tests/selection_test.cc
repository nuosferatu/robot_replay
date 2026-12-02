#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/selection/scene_picker.h"
#include "core/state/app_controller.h"

namespace {

using namespace robot_replay;

bool Expect(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        return false;
    }
    return true;
}

// 辅助将世界坐标投影到 OpenGL NDC，便于测试精准构造框选矩形
bool ProjectToNdc(const CoreMat4f& vp,
                  const PickVec3f& p,
                  double& out_nx,
                  double& out_ny) {
    const float cx = vp.At(0, 0) * p.x + vp.At(0, 1) * p.y + vp.At(0, 2) * p.z + vp.At(0, 3);
    const float cy = vp.At(1, 0) * p.x + vp.At(1, 1) * p.y + vp.At(1, 2) * p.z + vp.At(1, 3);
    const float cw = vp.At(3, 0) * p.x + vp.At(3, 1) * p.y + vp.At(3, 2) * p.z + vp.At(3, 3);
    if (cw <= 1e-6f) {
        return false;
    }
    out_nx = static_cast<double>(cx / cw);
    out_ny = static_cast<double>(cy / cw);
    return true;
}

bool TestObjectAndElementGranularity() {
    WorldSnapshot snap;
    snap.valid = true;
    snap.timestamp_ms = 1000;

    // 1. 3D 点云（3 个在视口内，第 4 个位于 x=12 在视口外不应被选中）
    auto cloud = std::make_shared<PointCloudPayload>();
    cloud->points = {
        {0.0f, 0.0f, 0.2f, 0.25f},
        {2.0f, 0.0f, 0.2f, 0.75f},
        {4.0f, 0.0f, 0.2f, 1.00f},
        {12.0f, 0.0f, 0.2f, 0.50f}
    };
    TopicSlice pc_slice;
    pc_slice.topic = "/lidar";
    pc_slice.data_type = DataType::PointCloud3D;
    pc_slice.matched_ts_ms = 1000;
    pc_slice.records_at_ts.push_back({"/lidar", DataType::PointCloud3D, 1000, 1000, cloud});
    snap.topics[{DataType::PointCloud3D, "/lidar"}] = pc_slice;

    // 2. 3D 机器人位姿（robot 样式：圆柱机身 + 箭头）
    auto pose3d = std::make_shared<Pose3DPayload>(Pose3DPayload::FromPositionYaw(0.0, 3.0, 0.0, 0.0));
    TopicSlice p3_slice;
    p3_slice.topic = "/pose3d";
    p3_slice.data_type = DataType::Pose3D;
    p3_slice.matched_ts_ms = 1000;
    p3_slice.records_at_ts.push_back({"/pose3d", DataType::Pose3D, 1000, 1000, pose3d});
    snap.topics[{DataType::Pose3D, "/pose3d"}] = p3_slice;

    // 3. 2D 机器人位姿（robot 样式：圆形机身 + 箭头）
    auto pose2d = std::make_shared<Pose2DPayload>();
    pose2d->x = 0.0;
    pose2d->y = -3.0;
    pose2d->yaw_rad = 0.0;
    TopicSlice p2_slice;
    p2_slice.topic = "/pose2d";
    p2_slice.data_type = DataType::Pose2D;
    p2_slice.matched_ts_ms = 1000;
    p2_slice.records_at_ts.push_back({"/pose2d", DataType::Pose2D, 1000, 1000, pose2d});
    snap.topics[{DataType::Pose2D, "/pose2d"}] = p2_slice;

    auto pc_cfg = std::make_shared<PointCloudRendererConfig>();
    pc_cfg->id = "renderer_pc";
    pc_cfg->name = "LiDAR";
    pc_cfg->topic = "/lidar";

    auto p3_cfg = std::make_shared<Pose3DRendererConfig>();
    p3_cfg->id = "renderer_p3";
    p3_cfg->name = "Robot 3D";
    p3_cfg->topic = "/pose3d";
    p3_cfg->pose_style = "robot";
    p3_cfg->robot_radius = 0.4f;
    p3_cfg->robot_height = 0.6f;
    p3_cfg->length = 2.0f;

    auto p2_cfg = std::make_shared<Pose2DRendererConfig>();
    p2_cfg->id = "renderer_p2";
    p2_cfg->name = "Robot 2D";
    p2_cfg->topic = "/pose2d";
    p2_cfg->pose_style = "robot";
    p2_cfg->robot_radius = 0.4f;
    p2_cfg->length = 2.0f;

    std::vector<RendererConfigPtr> renderers = {pc_cfg, p3_cfg, p2_cfg};

    CameraState cam;
    cam.view_mode = CameraViewMode::TopOrtho;
    cam.yaw_deg = 0.0;
    cam.distance = 14.0;
    cam.target_x = 1.0;
    cam.target_y = 0.0;
    cam.target_z = 0.0;

    // 全屏 NDC 框选：对象级应返回 3 个完整消息级对象
    ScreenSelectionBox full_box;
    full_box.use_ndc = true;
    full_box.x0 = -1.0;
    full_box.y0 = -1.0;
    full_box.x1 = 1.0;
    full_box.y1 = 1.0;
    full_box.viewport_width = 1000.0;
    full_box.viewport_height = 800.0;

    SelectionOptions obj_opts;
    obj_opts.granularity = SelectionGranularity::Object;
    obj_opts.containment = SelectionContainment::Intersect;
    obj_opts.occlusion = SelectionOcclusion::PassThrough;

    const auto obj_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, obj_opts);
    if (!Expect(obj_res.total_matched_count == 3 && obj_res.items.size() == 3,
                "Object-level full box must select 3 complete message objects (PointCloud + Pose3D + Pose2D)")) {
        return false;
    }

    // 元素级全屏框选：3 个点 + Pose3D(圆柱机身 + 箭头) + Pose2D(圆形机身 + 箭头) = 7 个元素
    SelectionOptions elem_opts = obj_opts;
    elem_opts.granularity = SelectionGranularity::Element;
    const auto elem_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, elem_opts);
    if (!Expect(elem_res.total_matched_count == 7 && elem_res.items.size() == 7,
                "Element-level full box must select 7 distinct elements (3 points + 2 Pose3D parts + 2 Pose2D parts)")) {
        return false;
    }

    bool saw_cyl = false;
    bool saw_circle = false;
    int arrow_count = 0;
    int point_count = 0;
    for (const auto& it : elem_res.items) {
        if (it.id.entity_kind == PickableEntityKind::RobotCylinder) {
            saw_cyl = true;
            if (!Expect(it.id.renderer_id == "renderer_p3" && it.id.topic == "/pose3d",
                        "RobotCylinder must carry exact renderer/topic provenance")) {
                return false;
            }
        } else if (it.id.entity_kind == PickableEntityKind::RobotCircle) {
            saw_circle = true;
            if (!Expect(it.id.renderer_id == "renderer_p2" && it.id.topic == "/pose2d",
                        "RobotCircle must carry exact renderer/topic provenance")) {
                return false;
            }
        } else if (it.id.entity_kind == PickableEntityKind::Arrow) {
            ++arrow_count;
        } else if (it.id.entity_kind == PickableEntityKind::Point) {
            ++point_count;
            if (!Expect(it.id.element_index >= 0 && it.id.element_index < 3 &&
                            it.id.renderer_id == "renderer_pc" && it.id.topic == "/lidar",
                        "Point element must trace back to point index, renderer_id, and topic")) {
                return false;
            }
        }
    }
    if (!Expect(saw_cyl && saw_circle && arrow_count == 2 && point_count == 3,
                "Element-level kinds must separate RobotCylinder, RobotCircle, Arrows, and Points")) {
        return false;
    }

    // 仅框选 Pose3D 机器人箭头尖端 (x ≈ 1.8, y = 3.0)：元素级应仅命中 Arrow，而不命中 RobotCylinder
    const CoreMat4f vp = ComputeCoreViewProjectionMatrix(cam, 1000.0f, 800.0f);
    double tip_nx = 0.0;
    double tip_ny = 0.0;
    if (!Expect(ProjectToNdc(vp, {1.8f, 3.0f, 0.3f}, tip_nx, tip_ny), "Project arrow tip")) {
        return false;
    }
    ScreenSelectionBox tip_box;
    tip_box.use_ndc = true;
    tip_box.x0 = tip_nx - 0.04;
    tip_box.x1 = tip_nx + 0.04;
    tip_box.y0 = tip_ny - 0.04;
    tip_box.y1 = tip_ny + 0.04;
    tip_box.viewport_width = 1000.0;
    tip_box.viewport_height = 800.0;

    const auto tip_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, tip_box, elem_opts);
    if (!Expect(tip_res.items.size() == 1 &&
                    tip_res.items[0].id.entity_kind == PickableEntityKind::Arrow &&
                    tip_res.items[0].id.renderer_id == "renderer_p3",
                "Box over Pose3D arrow tip only must select Arrow element without selecting RobotCylinder")) {
        return false;
    }

    return true;
}

bool TestContainmentIntersectVsContain() {
    WorldSnapshot snap;
    snap.valid = true;
    snap.timestamp_ms = 2000;

    auto pose2d = std::make_shared<Pose2DPayload>();
    pose2d->x = 0.0;
    pose2d->y = 0.0;
    pose2d->yaw_rad = 0.0;
    TopicSlice slice;
    slice.topic = "/p2";
    slice.data_type = DataType::Pose2D;
    slice.matched_ts_ms = 2000;
    slice.records_at_ts.push_back({"/p2", DataType::Pose2D, 2000, 2000, pose2d});
    snap.topics[{DataType::Pose2D, "/p2"}] = slice;

    auto cfg = std::make_shared<Pose2DRendererConfig>();
    cfg->id = "r_p2";
    cfg->name = "Big Disc";
    cfg->topic = "/p2";
    cfg->pose_style = "robot";
    cfg->robot_radius = 2.0f;
    cfg->length = 3.0f;
    std::vector<RendererConfigPtr> renderers = {cfg};

    CameraState cam;
    cam.view_mode = CameraViewMode::TopOrtho;
    cam.yaw_deg = 0.0;
    cam.distance = 12.0;

    const CoreMat4f vp = ComputeCoreViewProjectionMatrix(cam, 800.0f, 800.0f);
    double cx = 0.0;
    double cy = 0.0;
    ProjectToNdc(vp, {-1.0f, 0.0f, 0.015f}, cx, cy);

    // 位于圆形机身内部的小选框（所有圆周顶点均在框外，仅三角面穿过小框）
    ScreenSelectionBox tiny_inside_box;
    tiny_inside_box.use_ndc = true;
    tiny_inside_box.x0 = cx - 0.02;
    tiny_inside_box.x1 = cx + 0.02;
    tiny_inside_box.y0 = cy - 0.02;
    tiny_inside_box.y1 = cy + 0.02;
    tiny_inside_box.viewport_width = 800.0;
    tiny_inside_box.viewport_height = 800.0;

    SelectionOptions intersect_opts;
    intersect_opts.granularity = SelectionGranularity::Element;
    intersect_opts.containment = SelectionContainment::Intersect;
    intersect_opts.occlusion = SelectionOcclusion::PassThrough;

    const auto inter_res =
        ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, tiny_inside_box, intersect_opts);
    if (!Expect(inter_res.items.size() == 1 &&
                    inter_res.items[0].id.entity_kind == PickableEntityKind::RobotCircle,
                "Tiny box inside large disc must still hit RobotCircle under Intersect via polygon clipping")) {
        return false;
    }

    SelectionOptions contain_opts = intersect_opts;
    contain_opts.containment = SelectionContainment::Contain;
    const auto contain_res =
        ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, tiny_inside_box, contain_opts);
    if (!Expect(contain_res.items.empty(),
                "Tiny box partially covering disc must NOT select it under Contain")) {
        return false;
    }

    return true;
}

bool TestOcclusionPassThroughVsVisibleOnly() {
    WorldSnapshot snap;
    snap.valid = true;
    snap.timestamp_ms = 3000;

    // 侧视正交相机沿 +X 看向原点（yaw=0 -> eye 在 (+500, 0, 0)）
    // 前方大型 3D 圆柱机器人位于 x = +2.0，完全遮挡位于 x = -2.0 的小型 Pose3D 与点云点
    auto front_pose = std::make_shared<Pose3DPayload>(Pose3DPayload::FromPositionYaw(2.0, 0.0, 0.0, 0.0));
    auto back_pose = std::make_shared<Pose3DPayload>(Pose3DPayload::FromPositionYaw(-2.0, 0.0, 0.5, 0.0));

    auto back_cloud = std::make_shared<PointCloudPayload>();
    back_cloud->points = {
        {-2.0f, 0.0f, 0.5f, 1.0f},  // 被前方大圆柱完全遮挡
        {-2.0f, 3.0f, 0.5f, 1.0f}   // 在大圆柱旁侧，清晰可见
    };

    TopicSlice sf;
    sf.topic = "/front";
    sf.data_type = DataType::Pose3D;
    sf.matched_ts_ms = 3000;
    sf.records_at_ts.push_back({"/front", DataType::Pose3D, 3000, 3000, front_pose});
    snap.topics[{DataType::Pose3D, "/front"}] = sf;

    TopicSlice sb;
    sb.topic = "/back";
    sb.data_type = DataType::Pose3D;
    sb.matched_ts_ms = 3000;
    sb.records_at_ts.push_back({"/back", DataType::Pose3D, 3000, 3000, back_pose});
    snap.topics[{DataType::Pose3D, "/back"}] = sb;

    TopicSlice sc;
    sc.topic = "/pts";
    sc.data_type = DataType::PointCloud3D;
    sc.matched_ts_ms = 3000;
    sc.records_at_ts.push_back({"/pts", DataType::PointCloud3D, 3000, 3000, back_cloud});
    snap.topics[{DataType::PointCloud3D, "/pts"}] = sc;

    auto front_cfg = std::make_shared<Pose3DRendererConfig>();
    front_cfg->id = "r_front";
    front_cfg->name = "Front Blocker";
    front_cfg->topic = "/front";
    front_cfg->pose_style = "robot";
    front_cfg->robot_radius = 1.5f;
    front_cfg->robot_height = 2.0f;
    front_cfg->length = 0.5f;

    auto back_cfg = std::make_shared<Pose3DRendererConfig>();
    back_cfg->id = "r_back";
    back_cfg->name = "Back Hidden";
    back_cfg->topic = "/back";
    back_cfg->pose_style = "ray";
    back_cfg->origin_radius = 0.15f;
    back_cfg->length = 0.3f;

    auto pts_cfg = std::make_shared<PointCloudRendererConfig>();
    pts_cfg->id = "r_pts";
    pts_cfg->name = "Points";
    pts_cfg->topic = "/pts";

    std::vector<RendererConfigPtr> renderers = {front_cfg, back_cfg, pts_cfg};

    CameraState cam;
    cam.view_mode = CameraViewMode::SideOrtho;
    cam.yaw_deg = 0.0;
    cam.distance = 12.0;
    cam.target_x = 0.0;
    cam.target_y = 0.0;
    cam.target_z = 0.8;

    ScreenSelectionBox full_box;
    full_box.use_ndc = true;
    full_box.x0 = -1.0;
    full_box.y0 = -1.0;
    full_box.x1 = 1.0;
    full_box.y1 = 1.0;
    full_box.viewport_width = 800.0;
    full_box.viewport_height = 800.0;

    SelectionOptions through_opts;
    through_opts.granularity = SelectionGranularity::Element;
    through_opts.containment = SelectionContainment::Intersect;
    through_opts.occlusion = SelectionOcclusion::PassThrough;

    const auto through_res =
        ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, through_opts);
    // Front(Cylinder + Arrow) + Back(Ray) + 2 points = 5 elements
    if (!Expect(through_res.total_matched_count == 5,
                "PassThrough must select all 5 elements including occluded back ray and occluded point")) {
        return false;
    }

    SelectionOptions vis_opts = through_opts;
    vis_opts.occlusion = SelectionOcclusion::VisibleOnly;
    const auto vis_res =
        ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, vis_opts);

    bool has_back_ray = false;
    bool has_occluded_pt = false;
    bool has_visible_pt = false;
    bool has_front_cyl = false;
    for (const auto& item : vis_res.items) {
        if (item.id.renderer_id == "r_back") {
            has_back_ray = true;
        }
        if (item.id.renderer_id == "r_front" &&
            item.id.entity_kind == PickableEntityKind::RobotCylinder) {
            has_front_cyl = true;
        }
        if (item.id.renderer_id == "r_pts") {
            if (item.id.element_index == 0) {
                has_occluded_pt = true;
            } else if (item.id.element_index == 1) {
                has_visible_pt = true;
            }
        }
    }

    if (!Expect(has_front_cyl && has_visible_pt && !has_back_ray && !has_occluded_pt,
                "VisibleOnly must keep front cylinder and side point while excluding occluded back ray and point")) {
        return false;
    }
    return true;
}

bool TestControllerPlaybackGatingFrozenGhostAndAiApi() {
    namespace fs = std::filesystem;
    const fs::path tmp_dir = fs::temp_directory_path() / "robot_replay_selection_test";
    const fs::path log_dir = tmp_dir / "logs";
    const fs::path cfg_dir = tmp_dir / "cfg";
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(log_dir, ec);

    // 写入多帧位姿日志（timestamp_ms frame_id x y z yaw_rad），便于测试回放暂停、框选冻结与继续播放
    {
        std::ofstream out(log_dir / "pose.txt");
        out << "# timestamp_ms frame_id x y z yaw_rad\n";
        out << "1700000000000 1 0.0 0.0 0.0 0.0\n";
        out << "1700000000100 2 5.0 0.0 0.0 0.0\n";
        out << "1700000000200 3 10.0 0.0 0.0 0.0\n";
    }

    AppController controller(DualBufferConfig{}, cfg_dir);

    // 1. 默认处于 Play 模式且默认选择粒度为 Element
    if (!Expect(!controller.GetState().selection.tool_active &&
                    controller.GetState().selection.options.granularity == SelectionGranularity::Element,
                "default mode must be Play (tool_active=false) with Element granularity")) {
        return false;
    }

    // 2. 加载日志并播放 -> 播放中直接调用 box_select 应拒绝；切换到 Select 模式应自动暂停并打开 Selection Panel
    {
        JsonValue args = JsonValue::MakeObject();
        args.SetField("path", log_dir.string());
        if (!Expect(controller.ExecuteCommand("data.set_directory", args).ok, "set log directory")) {
            return false;
        }
        if (!Expect(controller.ExecuteCommand("playback.play").ok, "start playback")) {
            return false;
        }
        // 等待后台异步加载首帧并推进一次时钟
        for (int i = 0; i < 80 && !controller.Playback().GetCurrentSnapshot().valid; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            controller.TickPlayback(20);
        }

        JsonValue playing_box = JsonValue::MakeObject();
        playing_box.SetField("ndc_x_min", -1.0);
        playing_box.SetField("ndc_y_min", -1.0);
        playing_box.SetField("ndc_x_max", 1.0);
        playing_box.SetField("ndc_y_max", 1.0);
        if (!Expect(!controller.ExecuteCommand("selection.box_select", playing_box).ok,
                    "selection.box_select must fail while Playing")) {
            return false;
        }

        // 点击 Select 进入选择模式：自动暂停播放，且若 Selection Panel 未打开则自动打开
        JsonValue active_args = JsonValue::MakeObject();
        active_args.SetField("active", true);
        if (!Expect(controller.ExecuteCommand("selection.set_tool_active", active_args).ok &&
                        controller.Playback().GetState().status == PlaybackStatus::Paused &&
                        controller.GetState().selection.tool_active &&
                        controller.GetState().selection_panel_visible,
                    "entering Select mode while Playing must pause playback and open Selection Panel")) {
            return false;
        }

        // 点击 Play 回到播放模式：保持暂停状态与 Selection Panel 显隐现状，仅关闭选择模式
        active_args.SetField("active", false);
        if (!Expect(controller.ExecuteCommand("selection.set_tool_active", active_args).ok &&
                        controller.Playback().GetState().status == PlaybackStatus::Paused &&
                        !controller.GetState().selection.tool_active &&
                        controller.GetState().selection_panel_visible,
                    "returning to Play mode must keep playback paused and Selection Panel open")) {
            return false;
        }

        // 再次进入选择模式后关闭 Selection 窗口：视口必须自动切回 Play 模式
        active_args.SetField("active", true);
        if (!Expect(controller.ExecuteCommand("selection.set_tool_active", active_args).ok &&
                        controller.GetState().selection.tool_active &&
                        controller.GetState().selection_panel_visible,
                    "re-entering Select mode must activate tool and keep panel visible")) {
            return false;
        }
        JsonValue hide_panel = JsonValue::MakeObject();
        hide_panel.SetField("visible", false);
        if (!Expect(controller.ExecuteCommand("ui.set_selection_panel_visible", hide_panel).ok &&
                        !controller.GetState().selection_panel_visible &&
                        !controller.GetState().selection.tool_active,
                    "closing Selection Panel while in Select mode must switch viewport back to Play mode")) {
            return false;
        }
    }

    // 3. 重新进入选择模式、修改选项、执行全屏框选并通过 selection.state 探针验证
    if (!Expect(controller.Playback().GetCurrentSnapshot().valid, "snapshot must be valid after pause")) {
        return false;
    }
    {
        JsonValue active_args = JsonValue::MakeObject();
        active_args.SetField("active", true);
        if (!Expect(controller.ExecuteCommand("selection.set_tool_active", active_args).ok,
                    "selection.set_tool_active(true) must succeed while Paused")) {
            return false;
        }

        JsonValue opt_args = JsonValue::MakeObject();
        opt_args.SetField("granularity", "object");
        opt_args.SetField("containment", "intersect");
        opt_args.SetField("occlusion", "pass_through");
        opt_args.SetField("highlight_style", "outline");
        if (!Expect(controller.ExecuteCommand("selection.set_options", opt_args).ok,
                    "selection.set_options must succeed")) {
            return false;
        }

        JsonValue box_args = JsonValue::MakeObject();
        box_args.SetField("ndc_x_min", -1.0);
        box_args.SetField("ndc_y_min", -1.0);
        box_args.SetField("ndc_x_max", 1.0);
        box_args.SetField("ndc_y_max", 1.0);
        const auto box_res = controller.ExecuteCommand("selection.box_select", box_args);
        if (!Expect(box_res.ok && controller.GetState().selection.items.size() == 1,
                    "selection.box_select while paused must select the Pose 3D object")) {
            return false;
        }
    }

    const int64_t frozen_ts = controller.GetState().selection.captured_snapshot_ts_ms;
    const size_t frozen_tris = controller.GetState().selection.highlight_snapshot.triangles.size();
    const std::string item_key = controller.GetState().selection.items[0].id.key;
    if (!Expect(frozen_tris > 0, "Selected pose must freeze non-empty triangle geometry for ghost outline")) {
        return false;
    }

    // 4. 展开只读卡片 + 查询 AI-Native selection.state 探针
    {
        JsonValue exp_args = JsonValue::MakeObject();
        exp_args.SetField("key", item_key);
        exp_args.SetField("expanded", true);
        if (!Expect(controller.ExecuteCommand("selection.set_item_expanded", exp_args).ok &&
                        controller.GetState().selection.items[0].expanded,
                    "selection.set_item_expanded must toggle expanded state")) {
            return false;
        }

        const auto probe = controller.QueryProbe("selection.state");
        if (!Expect(probe.ok && probe.data.FindField("items") != nullptr &&
                        probe.data.FindField("items")->AsArray()->size() == 1,
                    "selection.state probe must expose full selected items JSON")) {
            return false;
        }
    }

    // 5. 恢复播放：框选工具自动退出，但选中信息与残影高亮几何保持冻结不刷新！
    if (!Expect(controller.ExecuteCommand("playback.play").ok, "resume playback")) {
        return false;
    }
    controller.TickPlayback(150);
    if (!Expect(!controller.GetState().selection.tool_active,
                "Resuming playback must automatically disable box-select tool")) {
        return false;
    }
    if (!Expect(controller.GetState().selection.items.size() == 1 &&
                    controller.GetState().selection.captured_snapshot_ts_ms == frozen_ts &&
                    controller.GetState().selection.highlight_snapshot.triangles.size() == frozen_tris,
                "Resuming playback must preserve frozen selection items and ghost outline geometry")) {
        return false;
    }

    // 6. 清空选择 + 验证 Selection Panel 可见性持久化
    if (!Expect(controller.ExecuteCommand("selection.clear").ok &&
                    !controller.GetState().selection.HasSelection(),
                "selection.clear must remove selection and ghost geometry")) {
        return false;
    }
    {
        JsonValue vis_args = JsonValue::MakeObject();
        vis_args.SetField("visible", true);
        if (!Expect(controller.ExecuteCommand("ui.set_selection_panel_visible", vis_args).ok &&
                        controller.GetState().selection_panel_visible,
                    "ui.set_selection_panel_visible(true) must update AppState")) {
            return false;
        }
        if (!Expect(controller.ExecuteCommand("workspace.save_layout").ok, "save layout")) {
            return false;
        }
    }
    controller.Playback().Stop();

    AppController reloaded(DualBufferConfig{}, cfg_dir);
    if (!Expect(reloaded.GetState().selection_panel_visible,
                "selection_panel_visible must persist across workspace layout reload")) {
        return false;
    }

    fs::remove_all(tmp_dir, ec);
    return true;
}

bool TestSyncPoseRemainsBoundDuringDecayInBoxSelection() {
    TimelineStore store;
    auto cloud = std::make_shared<PointCloudPayload>();
    cloud->points.push_back({0.0f, 0.0f, 0.0f, 1.0f});

    auto pose_1000 = std::make_shared<Pose3DPayload>(Pose3DPayload::FromPositionYaw(0.0, 0.0, 0.0, 0.0));
    auto pose_1050 = std::make_shared<Pose3DPayload>(Pose3DPayload::FromPositionYaw(50.0, 0.0, 0.0, 0.0));

    store.AppendRecord({"/lidar", DataType::PointCloud3D, 1000, 1000, cloud});
    store.AppendRecord({"/pose", DataType::Pose3D, 1000, 1000, pose_1000});
    store.AppendRecord({"/pose", DataType::Pose3D, 1050, 1050, pose_1050});

    // t=1050 时点云处于 100ms Decay 内未更新，位姿已前进到 x=50；框选原点区域应仍命中停留在 x=0 的点云
    const WorldSnapshot snap = store.BuildSnapshot(1050);

    auto pc_cfg = std::make_shared<PointCloudRendererConfig>();
    pc_cfg->id = "r_pc_decay";
    pc_cfg->name = "Cloud Decay";
    pc_cfg->topic = "/lidar";
    pc_cfg->decay_ms = 100;
    pc_cfg->sync_pose_type = "pose_3d";
    pc_cfg->sync_pose_topic = "/pose";
    std::vector<RendererConfigPtr> renderers = {pc_cfg};

    CameraState cam;
    cam.view_mode = CameraViewMode::TopOrtho;
    cam.distance = 8.0;
    cam.fov_deg = 45.0;
    cam.target_x = 0.0;
    cam.target_y = 0.0;
    cam.target_z = 0.0;

    ScreenSelectionBox box;
    box.x0 = -0.5;
    box.y0 = -0.5;
    box.x1 = 0.5;
    box.y1 = 0.5;
    box.viewport_width = 800.0;
    box.viewport_height = 600.0;
    box.use_ndc = true;

    SelectionOptions opts;
    opts.granularity = SelectionGranularity::Element;
    opts.containment = SelectionContainment::Intersect;
    opts.occlusion = SelectionOcclusion::PassThrough;

    const auto res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, box, opts);
    if (!Expect(res.total_matched_count == 1 && res.items.size() == 1,
                "Box selection during decay must pick point at synced historical pose (x=0), not latest pose (x=50)")) {
        return false;
    }
    const auto* x_field = res.items[0].details.FindField("x");
    if (!Expect(x_field != nullptr && x_field->AsDouble().has_value() &&
                    std::abs(*x_field->AsDouble() - 0.0) < 1e-4,
                "Selected decaying point world X must remain 0.0 (from t=1000 pose)")) {
        return false;
    }
    return true;
}

bool TestPathSelectionWaypointsAndSegments() {
    WorldSnapshot snap;
    snap.valid = true;
    snap.timestamp_ms = 5000;

    auto path_payload = std::make_shared<PathPayload>();
    SinglePath sp0;
    sp0.points = {
        {0.0, 0.0, 0.0, 1.0, 0.0, 0.0},
        {4.0, 0.0, 0.0, 0.0, 1.0, 0.0},
        {4.0, 4.0, 0.0, 0.0, 1.0, 0.0}
    };
    SinglePath sp1;
    sp1.points = {
        {-3.0, -2.0, 0.0, 0.0, 0.0, 0.0},
        {-1.0, -2.0, 0.0, 0.0, 0.0, 0.0}
    };
    path_payload->paths = {sp0, sp1};

    TopicSlice path_slice;
    path_slice.topic = "/plan/path";
    path_slice.data_type = DataType::Path;
    path_slice.matched_ts_ms = 5000;
    path_slice.records_at_ts.push_back({"/plan/path", DataType::Path, 5000, 5000, path_payload});
    snap.topics[{DataType::Path, "/plan/path"}] = path_slice;

    auto path_cfg = std::make_shared<PathRendererConfig>();
    path_cfg->id = "renderer_path";
    path_cfg->name = "Global Path";
    path_cfg->topic = "/plan/path";
    path_cfg->line_width = 0.08f;
    path_cfg->show_orientation = false;
    std::vector<RendererConfigPtr> renderers = {path_cfg};

    CameraState cam;
    cam.view_mode = CameraViewMode::TopOrtho;
    cam.yaw_deg = 0.0;
    cam.distance = 16.0;
    cam.target_x = 1.0;
    cam.target_y = 1.0;
    cam.target_z = 0.0;

    ScreenSelectionBox full_box;
    full_box.use_ndc = true;
    full_box.x0 = -1.0;
    full_box.y0 = -1.0;
    full_box.x1 = 1.0;
    full_box.y1 = 1.0;
    full_box.viewport_width = 1000.0;
    full_box.viewport_height = 800.0;

    // 1. Object 粒度：返回 1 个完整 PathObject
    SelectionOptions obj_opts;
    obj_opts.granularity = SelectionGranularity::Object;
    obj_opts.containment = SelectionContainment::Intersect;
    obj_opts.occlusion = SelectionOcclusion::PassThrough;
    const auto obj_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, obj_opts);
    if (!Expect(obj_res.total_matched_count == 1 && obj_res.items.size() == 1 &&
                    obj_res.items[0].id.entity_kind == PickableEntityKind::PathObject &&
                    obj_res.items[0].id.renderer_kind == RendererKind::Path,
                "Path object-level full box must select 1 PathObject")) {
        return false;
    }

    // 2. Element 粒度全选：5 个路径航点 (PathPoint) + 3 条折线段 (PathSegment) = 8 个元素
    SelectionOptions elem_opts = obj_opts;
    elem_opts.granularity = SelectionGranularity::Element;
    const auto elem_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, elem_opts);
    int pt_count = 0;
    int seg_count = 0;
    for (const auto& item : elem_res.items) {
        if (item.id.entity_kind == PickableEntityKind::PathPoint) {
            ++pt_count;
        } else if (item.id.entity_kind == PickableEntityKind::PathSegment) {
            ++seg_count;
        }
    }
    if (!Expect(elem_res.total_matched_count == 8 && pt_count == 5 && seg_count == 3,
                "Path element-level full box must select 5 PathPoints and 3 PathSegments")) {
        return false;
    }

    // 3. 仅框选第一条折线段中点 (2.0, 0.0, 0.0)：应只命中 PathSegment，不命中任何 PathPoint
    const CoreMat4f vp = ComputeCoreViewProjectionMatrix(cam, 1000.0f, 800.0f);
    double mid_nx = 0.0;
    double mid_ny = 0.0;
    if (!Expect(ProjectToNdc(vp, {2.0f, 0.0f, 0.0f}, mid_nx, mid_ny), "Project path segment midpoint")) {
        return false;
    }
    ScreenSelectionBox mid_box;
    mid_box.use_ndc = true;
    mid_box.x0 = mid_nx - 0.03;
    mid_box.x1 = mid_nx + 0.03;
    mid_box.y0 = mid_ny - 0.03;
    mid_box.y1 = mid_ny + 0.03;
    mid_box.viewport_width = 1000.0;
    mid_box.viewport_height = 800.0;

    const auto mid_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, mid_box, elem_opts);
    if (!Expect(mid_res.items.size() == 1 &&
                    mid_res.items[0].id.entity_kind == PickableEntityKind::PathSegment &&
                    mid_res.items[0].id.element_index == 0,
                "Tight box over segment midpoint must select only PathSegment #0")) {
        return false;
    }

    // 4. 在 Contain 模式下仅框选单个航点 (4.0, 4.0, 0.0)：应只命中该 PathPoint，不命中相邻折线段
    double wp_nx = 0.0;
    double wp_ny = 0.0;
    if (!Expect(ProjectToNdc(vp, {4.0f, 4.0f, 0.0f}, wp_nx, wp_ny), "Project path waypoint")) {
        return false;
    }
    ScreenSelectionBox wp_box;
    wp_box.use_ndc = true;
    wp_box.x0 = wp_nx - 0.03;
    wp_box.x1 = wp_nx + 0.03;
    wp_box.y0 = wp_ny - 0.03;
    wp_box.y1 = wp_ny + 0.03;
    wp_box.viewport_width = 1000.0;
    wp_box.viewport_height = 800.0;

    SelectionOptions contain_opts = elem_opts;
    contain_opts.containment = SelectionContainment::Contain;
    const auto wp_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, wp_box, contain_opts);
    if (!Expect(wp_res.items.size() == 1 &&
                    wp_res.items[0].id.entity_kind == PickableEntityKind::PathPoint &&
                    wp_res.items[0].id.element_index == 2,
                "Contain box around waypoint (4,4,0) must select only PathPoint #2 without adjacent segment")) {
        return false;
    }

    // 5. VisibleOnly 模式下粗路径管段不应误遮挡自身航点
    SelectionOptions vis_opts = contain_opts;
    vis_opts.occlusion = SelectionOcclusion::VisibleOnly;
    path_cfg->line_width = 0.24f;
    const auto vis_wp_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, wp_box, vis_opts);
    if (!Expect(vis_wp_res.items.size() == 1 &&
                    vis_wp_res.items[0].id.entity_kind == PickableEntityKind::PathPoint,
                "VisibleOnly mode must not allow thick Path tube to self-occlude its own PathPoint")) {
        return false;
    }

    // 6. 开启 show_orientation 后，仅框选航点朝向箭头尖端也应命中对应 PathPoint
    path_cfg->line_width = 0.04f;
    path_cfg->show_orientation = true;
    path_cfg->arrow_length = 1.0f;
    double tip_nx = 0.0;
    double tip_ny = 0.0;
    // 航点 #2 在 (4,4,0)，方向 (0,1,0)，箭头尖端位于 (4,5,0)
    if (!Expect(ProjectToNdc(vp, {4.0f, 4.9f, 0.0f}, tip_nx, tip_ny), "Project path orientation arrow tip")) {
        return false;
    }
    ScreenSelectionBox tip_box;
    tip_box.use_ndc = true;
    tip_box.x0 = tip_nx - 0.03;
    tip_box.x1 = tip_nx + 0.03;
    tip_box.y0 = tip_ny - 0.03;
    tip_box.y1 = tip_ny + 0.03;
    tip_box.viewport_width = 1000.0;
    tip_box.viewport_height = 800.0;

    const auto orient_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, tip_box, elem_opts);
    if (!Expect(orient_res.items.size() == 1 &&
                    orient_res.items[0].id.entity_kind == PickableEntityKind::PathPoint &&
                    orient_res.items[0].id.element_index == 2,
                "Box over Path orientation arrow tip must select corresponding PathPoint #2")) {
        return false;
    }

    return true;
}

bool TestMarkerArrayAll15PrimitivesSelection() {
    WorldSnapshot snap;
    snap.valid = true;
    snap.timestamp_ms = 6000;

    // 将 15 种 2D/3D Marker 按 5x3 网格（间距 4m）互不重叠摆放，逐一验证全选与单独精确拾取
    auto payload = std::make_shared<MarkerArrayPayload>();
    struct MarkerProbe {
        PickableEntityKind kind;
        PickVec3f probe_pt;
        const char* name;
    };
    std::vector<MarkerProbe> probes;

    // Row 0 (y = -4): 5 个 2D 图元
    payload->markers.push_back(MarkerRect2D{-8.0, -4.0, 1.2, 0.8, 0.25});
    probes.push_back({PickableEntityKind::MarkerRect2D, {-8.0f, -4.0f, 0.008f}, "MarkerRect2D"});

    payload->markers.push_back(MarkerCircle2D{-4.0, -4.0, 0.6});
    probes.push_back({PickableEntityKind::MarkerCircle2D, {-4.0f, -4.0f, 0.008f}, "MarkerCircle2D"});

    payload->markers.push_back(MarkerLine2D{-0.6, -4.0, 0.6, -4.0});
    probes.push_back({PickableEntityKind::MarkerLine2D, {0.0f, -4.0f, 0.010f}, "MarkerLine2D"});

    payload->markers.push_back(MarkerArrow2D{3.4, -4.0, 4.6, -4.0});
    probes.push_back({PickableEntityKind::MarkerArrow2D, {4.0f, -4.0f, 0.011f}, "MarkerArrow2D"});

    payload->markers.push_back(MarkerText2D{7.5, -4.2, 0.5, 0.0, "TXT2D"});
    probes.push_back({PickableEntityKind::MarkerText2D, {8.0f, -4.0f, 0.012f}, "MarkerText2D"});

    // Row 1 (y = 0): 剩余 2 个 2D 图元 + 前 3 个 3D 图元
    payload->markers.push_back(MarkerTriangle2D{-8.5, -0.5, -7.5, -0.5, -8.0, 0.6});
    probes.push_back({PickableEntityKind::MarkerTriangle2D, {-8.0f, 0.0f, 0.008f}, "MarkerTriangle2D"});

    MarkerPolygon2D poly2d;
    poly2d.vertices = {{-4.6, -0.5}, {-3.4, -0.5}, {-3.2, 0.3}, {-4.0, 0.7}, {-4.7, 0.2}};
    payload->markers.push_back(poly2d);
    probes.push_back({PickableEntityKind::MarkerPolygon2D, {-4.0f, 0.0f, 0.008f}, "MarkerPolygon2D"});

    payload->markers.push_back(MarkerSphere3D{0.0, 0.0, 0.6, 0.5});
    probes.push_back({PickableEntityKind::MarkerSphere3D, {0.0f, 0.0f, 0.6f}, "MarkerSphere3D"});

    payload->markers.push_back(MarkerCube3D{4.0, 0.0, 0.6, 1.0, 1.0, 1.0, 0.1, 0.2, 0.3});
    probes.push_back({PickableEntityKind::MarkerCube3D, {4.0f, 0.0f, 0.6f}, "MarkerCube3D"});

    payload->markers.push_back(MarkerCone3D{8.0, 0.0, 0.0, 8.0, 0.0, 1.2, 0.5});
    probes.push_back({PickableEntityKind::MarkerCone3D, {8.0f, 0.0f, 0.4f}, "MarkerCone3D"});

    // Row 2 (y = 4): 剩余 5 个 3D 图元
    payload->markers.push_back(MarkerCylinder3D{-8.0, 4.0, 0.0, -8.0, 4.0, 1.2, 0.45});
    probes.push_back({PickableEntityKind::MarkerCylinder3D, {-8.0f, 4.0f, 0.6f}, "MarkerCylinder3D"});

    payload->markers.push_back(MarkerLine3D{-4.6, 4.0, 0.5, -3.4, 4.0, 0.9});
    probes.push_back({PickableEntityKind::MarkerLine3D, {-4.0f, 4.0f, 0.7f}, "MarkerLine3D"});

    payload->markers.push_back(MarkerArrow3D{-0.6, 4.0, 0.5, 0.6, 4.0, 0.9});
    probes.push_back({PickableEntityKind::MarkerArrow3D, {0.0f, 4.0f, 0.7f}, "MarkerArrow3D"});

    payload->markers.push_back(MarkerText3D{3.5, 3.8, 0.6, 0.5, "TXT3D"});
    probes.push_back({PickableEntityKind::MarkerText3D, {4.0f, 4.0f, 0.6f}, "MarkerText3D"});

    MarkerPolygon3D poly3d;
    poly3d.vertices = {
        {7.4, 3.5, 0.4}, {8.6, 3.5, 0.5}, {8.5, 4.6, 0.8}, {7.5, 4.5, 0.7}
    };
    payload->markers.push_back(poly3d);
    probes.push_back({PickableEntityKind::MarkerPolygon3D, {8.0f, 4.0f, 0.6f}, "MarkerPolygon3D"});

    TopicSlice slice;
    slice.topic = "/markers/all";
    slice.data_type = DataType::MarkerArray;
    slice.matched_ts_ms = 6000;
    slice.records_at_ts.push_back({"/markers/all", DataType::MarkerArray, 6000, 6000, payload});
    snap.topics[{DataType::MarkerArray, "/markers/all"}] = slice;

    auto marker_cfg = std::make_shared<MarkerArrayRendererConfig>();
    marker_cfg->id = "renderer_markers";
    marker_cfg->name = "Debug Markers";
    marker_cfg->topic = "/markers/all";
    marker_cfg->alpha = 0.85f;
    marker_cfg->line_width = 0.06f;
    std::vector<RendererConfigPtr> renderers = {marker_cfg};

    CameraState cam;
    cam.view_mode = CameraViewMode::TopOrtho;
    cam.yaw_deg = 0.0;
    cam.distance = 26.0;
    cam.target_x = 0.0;
    cam.target_y = 0.0;
    cam.target_z = 0.0;

    ScreenSelectionBox full_box;
    full_box.use_ndc = true;
    full_box.x0 = -1.0;
    full_box.y0 = -1.0;
    full_box.x1 = 1.0;
    full_box.y1 = 1.0;
    full_box.viewport_width = 1200.0;
    full_box.viewport_height = 900.0;

    const CoreMat4f vp = ComputeCoreViewProjectionMatrix(cam, 1200.0f, 900.0f);

    for (const std::string& mode : {std::string("fill"), std::string("wireframe")}) {
        marker_cfg->render_mode = mode;

        // 1. Object 粒度：合并为 1 个 MarkerArrayObject
        SelectionOptions obj_opts;
        obj_opts.granularity = SelectionGranularity::Object;
        obj_opts.containment = SelectionContainment::Intersect;
        obj_opts.occlusion = SelectionOcclusion::PassThrough;
        const auto obj_res =
            ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, obj_opts);
        if (!Expect(obj_res.total_matched_count == 1 && obj_res.items.size() == 1 &&
                        obj_res.items[0].id.entity_kind == PickableEntityKind::MarkerArrayObject,
                    "MarkerArray object-level (" + mode + ") must select 1 MarkerArrayObject")) {
            return false;
        }

        // 2. Element 粒度全选：精确命中 15 个不同图元
        SelectionOptions elem_opts = obj_opts;
        elem_opts.granularity = SelectionGranularity::Element;
        const auto elem_res =
            ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, elem_opts);
        if (!Expect(elem_res.total_matched_count == 15 && elem_res.items.size() == 15,
                    "MarkerArray element-level (" + mode + ") full box must select all 15 markers")) {
            return false;
        }

        // 3. 逐个用紧凑选框单独选择 15 个 Marker，确认互相隔离且 entity_kind / element_index 精确匹配
        for (size_t i = 0; i < probes.size(); ++i) {
            double nx = 0.0;
            double ny = 0.0;
            if (!Expect(ProjectToNdc(vp, probes[i].probe_pt, nx, ny),
                        std::string("Project probe ") + probes[i].name)) {
                return false;
            }
            ScreenSelectionBox tight;
            tight.use_ndc = true;
            tight.x0 = nx - 0.06;
            tight.x1 = nx + 0.06;
            tight.y0 = ny - 0.06;
            tight.y1 = ny + 0.06;
            tight.viewport_width = 1200.0;
            tight.viewport_height = 900.0;

            const auto single_res =
                ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, tight, elem_opts);
            if (!Expect(single_res.items.size() == 1 &&
                            single_res.items[0].id.entity_kind == probes[i].kind &&
                            single_res.items[0].id.element_index == static_cast<int64_t>(i),
                        std::string("Tight box (") + mode + ") must uniquely select " +
                            probes[i].name + " #" + std::to_string(i))) {
                return false;
            }
        }
    }

    return true;
}

bool TestMarkerArrayAndPathOcclusionAndSyncPose() {
    TimelineStore store;

    // 同步位姿：平移到 (10, 0, 0)
    auto pose = std::make_shared<Pose3DPayload>(Pose3DPayload::FromPositionYaw(10.0, 0.0, 0.0, 0.0));
    store.AppendRecord({"/pose", DataType::Pose3D, 1000, 1000, pose});

    // 前景大立方体（x=0, y=0, z=2.0，遮挡下方 z=0 的目标）与背景小球（x=0, y=0, z=0.0）
    auto front_markers = std::make_shared<MarkerArrayPayload>();
    front_markers->markers.push_back(MarkerCube3D{0.0, 0.0, 2.0, 2.0, 2.0, 0.5, 0.0, 0.0, 0.0});
    store.AppendRecord({"/front", DataType::MarkerArray, 1000, 1000, front_markers});

    auto back_path = std::make_shared<PathPayload>();
    SinglePath sp;
    sp.points = {
        {-0.3, 0.0, 0.0, 0.0, 0.0, 0.0},
        {0.3, 0.0, 0.0, 0.0, 0.0, 0.0}
    };
    back_path->paths.push_back(sp);
    store.AppendRecord({"/back_path", DataType::Path, 1000, 1000, back_path});

    const WorldSnapshot snap = store.BuildSnapshot(1000);

    auto front_cfg = std::make_shared<MarkerArrayRendererConfig>();
    front_cfg->id = "r_front";
    front_cfg->name = "Front Cube";
    front_cfg->topic = "/front";
    front_cfg->render_mode = "fill";
    front_cfg->alpha = 1.0f;
    front_cfg->sync_pose_type = "pose_3d";
    front_cfg->sync_pose_topic = "/pose";

    auto back_cfg = std::make_shared<PathRendererConfig>();
    back_cfg->id = "r_back";
    back_cfg->name = "Back Path";
    back_cfg->topic = "/back_path";
    back_cfg->sync_pose_type = "pose_3d";
    back_cfg->sync_pose_topic = "/pose";

    std::vector<RendererConfigPtr> renderers = {front_cfg, back_cfg};

    CameraState cam;
    cam.view_mode = CameraViewMode::TopOrtho;
    cam.yaw_deg = 0.0;
    cam.distance = 10.0;
    cam.target_x = 10.0;
    cam.target_y = 0.0;
    cam.target_z = 0.0;

    ScreenSelectionBox box;
    box.use_ndc = true;
    box.x0 = -0.4;
    box.x1 = 0.4;
    box.y0 = -0.4;
    box.y1 = 0.4;
    box.viewport_width = 800.0;
    box.viewport_height = 800.0;

    // 1. 不透明前景立方体 (alpha=1.0) 在 VisibleOnly 下应遮挡后方同步到 x=10 的路径
    SelectionOptions vis_opts;
    vis_opts.granularity = SelectionGranularity::Element;
    vis_opts.containment = SelectionContainment::Intersect;
    vis_opts.occlusion = SelectionOcclusion::VisibleOnly;

    const auto opaque_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, box, vis_opts);
    if (!Expect(opaque_res.items.size() == 1 &&
                    opaque_res.items[0].id.entity_kind == PickableEntityKind::MarkerCube3D,
                "Opaque MarkerCube3D (alpha=1.0) synced at x=10 must occlude Back Path beneath it")) {
        return false;
    }

    // 2. 半透明前景立方体 (alpha=0.5) 不写入深度缓冲，VisibleOnly 下可同时选中后方路径（1 立方体 + 2 航点 + 1 折线段 = 4）
    front_cfg->alpha = 0.5f;
    const auto translucent_res =
        ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, box, vis_opts);
    if (!Expect(translucent_res.items.size() == 4,
                "Translucent MarkerCube3D (alpha=0.5) must not occlude Back Path beneath it")) {
        return false;
    }

    return true;
}

bool TestOccupancyMap3DSelectionAndP1RendererConfigs() {
    // 1. 校验 OccupancyMap3D / Path / MarkerArray 新增 P1 渲染器配置序列化与校验
    auto occ_cfg = std::make_shared<OccupancyMap3DRendererConfig>();
    occ_cfg->id = "renderer_occ_1";
    occ_cfg->name = "OccMap3D";
    occ_cfg->topic = "/algo/occ_3d";
    occ_cfg->enabled = true;

    std::string err;
    JsonValue bad_patch = JsonValue::MakeObject();
    bad_patch.SetField("color_mode", "invalid_mode");
    if (!Expect(!occ_cfg->ApplyPatch(bad_patch, err),
                "OccupancyMap3DRendererConfig must reject invalid color_mode")) {
        return false;
    }

    JsonValue good_patch = JsonValue::MakeObject();
    good_patch.SetField("color_mode", "value");
    good_patch.SetField("colormap", "viridis");
    good_patch.SetField("voxel_scale", 0.85);
    good_patch.SetField("alpha", 0.75);
    good_patch.SetField("render_mode", "fill");
    if (!Expect(occ_cfg->ApplyPatch(good_patch, err),
                "OccupancyMap3DRendererConfig valid patch must succeed")) {
        return false;
    }

    auto round_tripped = DeserializeRendererConfig(occ_cfg->ToJson());
    const auto* occ_rt = dynamic_cast<const OccupancyMap3DRendererConfig*>(round_tripped.get());
    if (!Expect(occ_rt != nullptr && occ_rt->color_mode == "value" &&
                    occ_rt->colormap == "viridis" && std::abs(occ_rt->voxel_scale - 0.85f) < 1e-4f,
                "OccupancyMap3DRendererConfig must round-trip via JSON")) {
        return false;
    }

    auto path_cfg = std::make_shared<PathRendererConfig>();
    JsonValue path_patch = JsonValue::MakeObject();
    path_patch.SetField("color_mode", "uniform");
    if (!Expect(path_cfg->ApplyPatch(path_patch, err) && path_cfg->color_mode == "uniform",
                "PathRendererConfig color_mode patch must succeed")) {
        return false;
    }

    auto marker_cfg = std::make_shared<MarkerArrayRendererConfig>();
    JsonValue marker_patch = JsonValue::MakeObject();
    marker_patch.SetField("color_mode", "uniform");
    if (!Expect(marker_cfg->ApplyPatch(marker_patch, err) && marker_cfg->color_mode == "uniform",
                "MarkerArrayRendererConfig color_mode patch must succeed")) {
        return false;
    }

    // 2. 校验 OccupancyMap3D 对象级与体素元素级框选拾取
    auto occ_payload = std::make_shared<OccupancyMap3DPayload>();
    occ_payload->voxel_size_x = 0.2f;
    occ_payload->voxel_size_y = 0.2f;
    occ_payload->voxel_size_z = 0.2f;
    occ_payload->voxels.push_back(Voxel3D{0.0f, 0.0f, 0.1f, 0.9f, 2U, ColorRGBA{1.0f, 0.2f, 0.2f, 1.0f}});
    occ_payload->voxels.push_back(Voxel3D{0.5f, 0.0f, 0.1f, 0.7f, 1U, std::nullopt});
    occ_payload->voxels.push_back(Voxel3D{-0.5f, 0.0f, 0.1f, 0.8f, 0U, std::nullopt});

    WorldSnapshot snap;
    snap.valid = true;
    snap.timestamp_ms = 7000;
    TopicSlice slice;
    slice.data_type = DataType::OccupancyMap3D;
    slice.topic = "/algo/occ_3d";
    slice.matched_ts_ms = 7000;
    slice.records_at_ts.push_back(
        {"/algo/occ_3d", DataType::OccupancyMap3D, 7000, 7000, occ_payload, "map"});
    snap.topics[{DataType::OccupancyMap3D, "/algo/occ_3d"}] = slice;

    std::vector<RendererConfigPtr> renderers = {occ_cfg};
    CameraState cam;
    cam.target_x = 0.0f;
    cam.target_y = 0.0f;
    cam.target_z = 0.0f;
    cam.distance = 8.0f;
    cam.yaw_deg = 0.0f;
    cam.pitch_deg = 89.0f;
    cam.fov_deg = 45.0f;

    ScreenSelectionBox full_box;
    full_box.use_ndc = true;
    full_box.x0 = -1.0;
    full_box.y0 = -1.0;
    full_box.x1 = 1.0;
    full_box.y1 = 1.0;
    full_box.viewport_width = 1200.0;
    full_box.viewport_height = 900.0;
    SelectionOptions obj_opts;
    obj_opts.granularity = SelectionGranularity::Object;
    const auto obj_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, obj_opts);
    if (!Expect(obj_res.items.size() == 1 &&
                    obj_res.items[0].id.entity_kind == PickableEntityKind::OccupancyGridObject,
                "OccupancyMap3D object-level selection must return 1 OccupancyGridObject")) {
        return false;
    }

    SelectionOptions elem_opts;
    elem_opts.granularity = SelectionGranularity::Element;
    const auto elem_res = ExecuteBoxSelection(snap, renderers, CoordFrame::Map, cam, full_box, elem_opts);
    if (!Expect(elem_res.items.size() == 3 &&
                    elem_res.items[0].id.entity_kind == PickableEntityKind::OccupancyCell,
                "OccupancyMap3D element-level selection must return all 3 OccupancyCell voxels")) {
        return false;
    }

    return true;
}

}  // namespace

int main() {
    if (!TestObjectAndElementGranularity()) {
        return 1;
    }
    if (!TestContainmentIntersectVsContain()) {
        return 1;
    }
    if (!TestOcclusionPassThroughVsVisibleOnly()) {
        return 1;
    }
    if (!TestControllerPlaybackGatingFrozenGhostAndAiApi()) {
        return 1;
    }
    if (!TestSyncPoseRemainsBoundDuringDecayInBoxSelection()) {
        return 1;
    }
    if (!TestPathSelectionWaypointsAndSegments()) {
        return 1;
    }
    if (!TestMarkerArrayAll15PrimitivesSelection()) {
        return 1;
    }
    if (!TestMarkerArrayAndPathOcclusionAndSyncPose()) {
        return 1;
    }
    if (!TestOccupancyMap3DSelectionAndP1RendererConfigs()) {
        return 1;
    }

    std::cout << "All selection_test checks passed.\n";
    return 0;
}
