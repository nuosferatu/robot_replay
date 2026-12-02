#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>

#include "core/api/json_value.h"
#include "core/state/app_controller.h"
#include "core/storage/config_store.h"
#include "core/storage/path_utf8.h"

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

void TestCommandAndProbeDiscovery() {
    robot_replay::AppController controller;

    const auto cmd_probe = controller.QueryProbe("system.list_commands");
    ExpectTrue(cmd_probe.ok, "system.list_commands probe should succeed");
    const auto* commands = cmd_probe.data.FindField("commands");
    ExpectTrue(commands != nullptr && commands->IsArray(), "commands field should be array");
    ExpectTrue(commands->AsArray()->size() >= 7, "at least 7 built-in commands should be registered");

    const auto probe_list = controller.QueryProbe("system.list_probes");
    ExpectTrue(probe_list.ok, "system.list_probes probe should succeed");
    const auto* probes = probe_list.data.FindField("probes");
    ExpectTrue(probes != nullptr && probes->IsArray(), "probes field should be array");
    ExpectTrue(probes->AsArray()->size() >= 4, "at least 4 built-in probes should be registered");
}

void TestViewportCommandsAndStateClamping() {
    robot_replay::AppController controller;

    int notify_count = 0;
    const uint64_t listener_id = controller.AddStateListener(
        [&notify_count](const robot_replay::AppState& /*state*/) {
            ++notify_count;
        }
    );

    // 通过统一命令接口关闭参考网格
    robot_replay::JsonValue grid_args = robot_replay::JsonValue::MakeObject();
    grid_args.SetField("visible", false);
    const auto grid_res = controller.ExecuteCommand("viewport.set_grid_visible", grid_args);
    ExpectTrue(grid_res.ok, "viewport.set_grid_visible should succeed");
    ExpectTrue(!controller.GetState().viewport.show_grid, "show_grid should now be false");

    // 切换显示坐标系为 base_link
    robot_replay::JsonValue frame_args = robot_replay::JsonValue::MakeObject();
    frame_args.SetField("frame", "base_link");
    const auto frame_res = controller.ExecuteCommand("viewport.set_coord_frame", frame_args);
    ExpectTrue(frame_res.ok, "viewport.set_coord_frame(base_link) should succeed");
    ExpectTrue(
        controller.GetState().viewport.coord_frame == robot_replay::CoordFrame::BaseLink,
        "coord_frame should be BaseLink"
    );

    // 非法坐标系名称应安全失败，且不污染现有状态
    robot_replay::JsonValue bad_frame = robot_replay::JsonValue::MakeObject();
    bad_frame.SetField("frame", "odom_invalid");
    const auto bad_res = controller.ExecuteCommand("viewport.set_coord_frame", bad_frame);
    ExpectTrue(!bad_res.ok, "invalid coordinate frame should fail");

    // 验证相机俯仰角与距离的上下界钳位保护
    robot_replay::JsonValue cam_args = robot_replay::JsonValue::MakeObject();
    cam_args.SetField("yaw_deg", 120.5);
    cam_args.SetField("pitch_deg", 150.0);
    cam_args.SetField("distance", 0.01);
    const auto cam_res = controller.ExecuteCommand("viewport.set_camera", cam_args);
    ExpectTrue(cam_res.ok, "viewport.set_camera should succeed");
    ExpectNear(controller.GetState().camera.yaw_deg, 120.5, 1e-6, "yaw_deg updated");
    ExpectNear(
        controller.GetState().camera.pitch_deg,
        robot_replay::MAX_CAMERA_PITCH_DEG,
        1e-6,
        "pitch_deg clamped to max"
    );
    ExpectNear(
        controller.GetState().camera.distance,
        robot_replay::MIN_CAMERA_DISTANCE,
        1e-6,
        "distance clamped to min"
    );

    // 验证重置相机命令
    const auto reset_res = controller.ExecuteCommand("viewport.reset_camera");
    ExpectTrue(reset_res.ok, "viewport.reset_camera should succeed");
    ExpectNear(
        controller.GetState().camera.distance,
        robot_replay::DEFAULT_CAMERA_DISTANCE,
        1e-6,
        "distance reset to default"
    );

    ExpectTrue(notify_count == 5,
               "listener should be notified once per command execution (including failed trace)");

    // 验证投影视图模式切换（perspective / top_ortho / side_ortho）不触发视角修改或工作区标脏，且共享相机参数
    ExpectTrue(controller.ExecuteCommand("workspace.save_layout").ok, "save clean baseline before view mode test");
    robot_replay::JsonValue view_args = robot_replay::JsonValue::MakeObject();
    view_args.SetField("view_mode", "top_ortho");
    ExpectTrue(controller.ExecuteCommand("viewport.set_view_mode", view_args).ok,
               "viewport.set_view_mode(top_ortho) should succeed");
    ExpectTrue(controller.GetState().camera.view_mode == robot_replay::CameraViewMode::TopOrtho,
               "camera view_mode should be TopOrtho");
    ExpectTrue(!controller.GetState().IsCameraModified() && !controller.GetState().workspace_modified,
               "switching to top_ortho must NOT mark camera or workspace modified");
    ExpectNear(controller.GetState().camera.yaw_deg, robot_replay::DEFAULT_CAMERA_YAW_DEG, 1e-6,
               "switching to top_ortho must preserve yaw_deg");
    ExpectNear(controller.GetState().camera.pitch_deg, robot_replay::DEFAULT_CAMERA_PITCH_DEG, 1e-6,
               "switching to top_ortho must preserve pitch_deg");

    view_args.SetField("view_mode", "side_ortho");
    ExpectTrue(controller.ExecuteCommand("viewport.set_view_mode", view_args).ok,
               "viewport.set_view_mode(side_ortho) should succeed");
    ExpectTrue(controller.GetState().camera.view_mode == robot_replay::CameraViewMode::SideOrtho,
               "camera view_mode should be SideOrtho");
    ExpectTrue(!controller.GetState().IsCameraModified() && !controller.GetState().workspace_modified,
               "switching to side_ortho must NOT mark camera or workspace modified");

    view_args.SetField("view_mode", "invalid_mode");
    ExpectTrue(!controller.ExecuteCommand("viewport.set_view_mode", view_args).ok,
               "invalid view_mode must be rejected");

    // 在正交视图下发生真实旋转/缩放才触发视角修改；reset_camera 恢复相机位置并保留当前浏览模式
    robot_replay::JsonValue ortho_rot = robot_replay::JsonValue::MakeObject();
    ortho_rot.SetField("yaw_deg", 15.0);
    ExpectTrue(controller.ExecuteCommand("viewport.set_camera", ortho_rot).ok, "rotate in side_ortho");
    ExpectTrue(controller.GetState().IsCameraModified() && controller.GetState().workspace_modified,
               "rotating camera in side_ortho must mark camera and workspace modified");

    ExpectTrue(controller.ExecuteCommand("viewport.reset_camera").ok,
               "reset_camera should restore default camera position");
    ExpectTrue(!controller.GetState().IsCameraModified() &&
                   controller.GetState().camera.view_mode == robot_replay::CameraViewMode::SideOrtho,
               "reset_camera should clear camera modified while keeping current browsing view_mode");

    controller.RemoveStateListener(listener_id);
}

void TestStateProbeJsonSerialization() {
    robot_replay::AppController controller;

    const auto probe = controller.QueryProbe("app.state");
    ExpectTrue(probe.ok, "app.state probe should succeed");

    const std::string json_text = probe.ToJson().ToJsonString(true, 2);
    ExpectTrue(json_text.find("\"ok\": true") != std::string::npos, "JSON contains ok: true");
    ExpectTrue(json_text.find("\"coord_frame\": \"map\"") != std::string::npos,
               "JSON contains coord_frame: map");
    ExpectTrue(json_text.find("\"show_grid\": true") != std::string::npos,
               "JSON contains show_grid: true");
}

void TestTraceObservability() {
    robot_replay::TraceBuffer ring(3);
    ring.Record("storage", "push", "batch 1");
    ring.Record("storage", "push", "batch 2");
    ring.Record("playback", "step", "step 1");
    ring.Record("storage", "watermark", "advanced");

    ExpectTrue(ring.Size() == 3, "TraceBuffer should enforce ring capacity");

    const auto storage_only = ring.GetRecent(10, "storage");
    ExpectTrue(storage_only.size() == 2, "Category filter should return only matching events");
    ExpectTrue(storage_only.back().event == "watermark", "Newest matching event should be last");

    robot_replay::AppController controller;
    controller.ExecuteCommand("viewport.reset_camera");

    const auto trace_probe = controller.QueryProbe("system.trace_events");
    ExpectTrue(trace_probe.ok, "system.trace_events probe should succeed");

    const auto* events = trace_probe.data.FindField("events");
    ExpectTrue(events != nullptr && events->IsArray() && events->AsArray()->size() >= 2,
               "Trace probe should record startup and executed commands");

    controller.ExecuteCommand("system.clear_trace");
    ExpectTrue(controller.Trace().Size() == 0, "system.clear_trace should clear trace ring");
}

void TestThemeAndUiLayoutCommands() {
    robot_replay::AppController controller;

    // 默认应为暗色主题，Debug 栏与设置窗默认关闭
    ExpectTrue(controller.GetState().theme == robot_replay::ThemeMode::Dark,
               "default theme should be Dark");
    ExpectTrue(!controller.GetState().debug_panel_visible,
               "debug panel should be hidden by default");
    ExpectTrue(!controller.GetState().settings_window_open,
               "settings window should be closed by default");

    // 切换到亮色主题，检查全局与视口主题同步更新
    robot_replay::JsonValue theme_args = robot_replay::JsonValue::MakeObject();
    theme_args.SetField("theme", "light");
    const auto light_res = controller.ExecuteCommand("ui.set_theme", theme_args);
    ExpectTrue(light_res.ok, "ui.set_theme(light) should succeed");
    ExpectTrue(controller.GetState().theme == robot_replay::ThemeMode::Light,
               "app theme should switch to Light");
    ExpectTrue(controller.GetState().viewport.theme == robot_replay::ThemeMode::Light,
               "viewport theme should stay in sync with Light");

    // 切换回暗色主题，检查全局与视口主题同步更新
    theme_args.SetField("theme", "dark");
    const auto dark_res = controller.ExecuteCommand("ui.set_theme", theme_args);
    ExpectTrue(dark_res.ok, "ui.set_theme(dark) should succeed");
    ExpectTrue(controller.GetState().theme == robot_replay::ThemeMode::Dark,
               "app theme should switch back to Dark");
    ExpectTrue(controller.GetState().viewport.theme == robot_replay::ThemeMode::Dark,
               "viewport theme should stay in sync with Dark");

    // 已移除跟随系统主题模式，system 与其他非法主题名称均应安全拦截
    theme_args.SetField("theme", "system");
    const auto sys_res = controller.ExecuteCommand("ui.set_theme", theme_args);
    ExpectTrue(!sys_res.ok, "removed 'system' theme mode should fail");

    robot_replay::JsonValue bad_theme = robot_replay::JsonValue::MakeObject();
    bad_theme.SetField("theme", "solarized");
    const auto bad_res = controller.ExecuteCommand("ui.set_theme", bad_theme);
    ExpectTrue(!bad_res.ok, "invalid theme name should fail");

    // 验证应用图标风格切换命令与非法参数拦截
    ExpectTrue(controller.GetState().icon_style == robot_replay::IconStyle::Rounded,
               "default icon style should be Rounded");

    robot_replay::JsonValue icon_args = robot_replay::JsonValue::MakeObject();
    icon_args.SetField("style", "borderless");
    ExpectTrue(controller.ExecuteCommand("ui.set_icon_style", icon_args).ok,
               "ui.set_icon_style(borderless) should succeed");
    ExpectTrue(controller.GetState().icon_style == robot_replay::IconStyle::Borderless,
               "icon style should switch to Borderless");

    robot_replay::JsonValue bad_icon = robot_replay::JsonValue::MakeObject();
    bad_icon.SetField("style", "circle");
    ExpectTrue(!controller.ExecuteCommand("ui.set_icon_style", bad_icon).ok,
               "invalid icon style should fail");

    // 验证 Debug 栏与设置窗口的开关命令（状态栏已改为永久默认开启，不再提供开关命令）
    robot_replay::JsonValue show_args = robot_replay::JsonValue::MakeObject();
    show_args.SetField("visible", true);
    ExpectTrue(controller.ExecuteCommand("ui.set_debug_panel_visible", show_args).ok,
               "ui.set_debug_panel_visible(true) should succeed");
    ExpectTrue(controller.GetState().debug_panel_visible, "debug panel should now be visible");

    robot_replay::JsonValue open_args = robot_replay::JsonValue::MakeObject();
    open_args.SetField("open", true);
    ExpectTrue(controller.ExecuteCommand("ui.set_settings_window_open", open_args).ok,
               "ui.set_settings_window_open(true) should succeed");
    ExpectTrue(controller.GetState().settings_window_open, "settings window should now be open");
}

void TestUtf8PathAndChineseWorkspacePersistence() {
    const std::string utf8_dir_name = "robot_replay_utf8_\xE6\xB5\x8B\xE8\xAF\x95";  // "测试"
    const std::string utf8_ws_name = "\xE5\xB7\xA5\xE4\xBD\x9C\xE5\x8C\xBA_A";       // "工作区_A"

    const std::filesystem::path temp_root =
        std::filesystem::temp_directory_path() / robot_replay::PathFromUtf8(utf8_dir_name);
    std::error_code ec;
    std::filesystem::remove_all(temp_root, ec);

    const std::string roundtrip_root = robot_replay::PathToUtf8(temp_root);
    ExpectTrue(robot_replay::PathFromUtf8(roundtrip_root) == temp_root,
               "UTF-8 path round-trip must preserve non-ASCII directory names");

    robot_replay::ConfigStore store(temp_root);
    robot_replay::WorkspaceConfig ws;
    ws.name = utf8_ws_name;
    ExpectTrue(store.SaveWorkspace(ws), "SaveWorkspace should support UTF-8 non-ASCII names");

    const auto listed = store.ListWorkspaces();
    ExpectTrue(std::find(listed.begin(), listed.end(), utf8_ws_name) != listed.end(),
               "ListWorkspaces should return UTF-8 non-ASCII workspace name intact");

    robot_replay::WorkspaceConfig loaded;
    ExpectTrue(store.LoadWorkspace(utf8_ws_name, loaded),
               "LoadWorkspace should reload UTF-8 non-ASCII workspace");
    ExpectTrue(loaded.name == utf8_ws_name, "reloaded workspace name must match UTF-8 original");

    std::filesystem::remove_all(temp_root, ec);
}

void TestLayoutDensityCommandAndPersistence() {
    const std::filesystem::path temp_root =
        std::filesystem::temp_directory_path() / "robot_replay_layout_density_test";
    std::error_code ec;
    std::filesystem::remove_all(temp_root, ec);

    {
        robot_replay::AppController controller(robot_replay::DualBufferConfig{}, temp_root);
        ExpectTrue(controller.GetState().layout_density == robot_replay::LayoutDensity::Compact,
                   "default layout_density should be Compact");
        ExpectTrue(!controller.GetState().workspace_modified,
                   "clean controller must not be workspace_modified");

        robot_replay::JsonValue bad_args = robot_replay::JsonValue::MakeObject();
        bad_args.SetField("density", "giant");
        ExpectTrue(!controller.ExecuteCommand("ui.set_layout_density", bad_args).ok,
                   "invalid layout_density must be rejected");

        robot_replay::JsonValue comfortable_args = robot_replay::JsonValue::MakeObject();
        comfortable_args.SetField("density", "comfortable");
        const auto res = controller.ExecuteCommand("ui.set_layout_density", comfortable_args);
        ExpectTrue(res.ok, "ui.set_layout_density(comfortable) should succeed");
        ExpectTrue(controller.GetState().layout_density == robot_replay::LayoutDensity::Comfortable,
                   "layout_density should switch to Comfortable");
        ExpectTrue(!controller.GetState().workspace_modified,
                   "changing global layout_density must NOT mark workspace layout dirty");
    }

    {
        robot_replay::AppController reloaded(robot_replay::DualBufferConfig{}, temp_root);
        ExpectTrue(reloaded.GetState().layout_density == robot_replay::LayoutDensity::Comfortable,
                   "layout_density=comfortable must persist across restart via preferences.json");
    }

    std::filesystem::remove_all(temp_root, ec);
}

void TestUiScaleCommandAndPersistence() {
    const std::filesystem::path temp_root =
        std::filesystem::temp_directory_path() / "robot_replay_ui_scale_test";
    std::error_code ec;
    std::filesystem::remove_all(temp_root, ec);

    {
        robot_replay::AppController controller(robot_replay::DualBufferConfig{}, temp_root);
        ExpectTrue(controller.GetState().ui_scale == robot_replay::UiScale::Scale100,
                   "default ui_scale should be Scale100");
        ExpectTrue(!controller.GetState().workspace_modified,
                   "clean controller must not be workspace_modified");

        robot_replay::JsonValue bad_args = robot_replay::JsonValue::MakeObject();
        bad_args.SetField("scale", "200%");
        ExpectTrue(!controller.ExecuteCommand("ui.set_ui_scale", bad_args).ok,
                   "invalid ui_scale must be rejected");

        robot_replay::JsonValue scale_125 = robot_replay::JsonValue::MakeObject();
        scale_125.SetField("scale", "125%");
        const auto res_125 = controller.ExecuteCommand("ui.set_ui_scale", scale_125);
        ExpectTrue(res_125.ok, "ui.set_ui_scale(125%) should succeed");
        ExpectTrue(controller.GetState().ui_scale == robot_replay::UiScale::Scale125,
                   "ui_scale should switch to Scale125");
        ExpectTrue(!controller.GetState().workspace_modified,
                   "changing global ui_scale must NOT mark workspace layout dirty");

        robot_replay::JsonValue scale_150 = robot_replay::JsonValue::MakeObject();
        scale_150.SetField("scale", "150%");
        const auto res_150 = controller.ExecuteCommand("ui.set_ui_scale", scale_150);
        ExpectTrue(res_150.ok, "ui.set_ui_scale(150%) should succeed");
        ExpectTrue(controller.GetState().ui_scale == robot_replay::UiScale::Scale150,
                   "ui_scale should switch to Scale150");
    }

    {
        robot_replay::AppController reloaded(robot_replay::DualBufferConfig{}, temp_root);
        ExpectTrue(reloaded.GetState().ui_scale == robot_replay::UiScale::Scale150,
                   "ui_scale=150% must persist across restart via preferences.json");
    }

    std::filesystem::remove_all(temp_root, ec);
}

void TestLanguageCommandAndPersistence() {
    const std::filesystem::path temp_root =
        std::filesystem::temp_directory_path() / "robot_replay_language_test";
    std::error_code ec;
    std::filesystem::remove_all(temp_root, ec);

    {
        robot_replay::AppController controller(robot_replay::DualBufferConfig{}, temp_root);
        ExpectTrue(controller.GetState().language == robot_replay::UiLanguage::En,
                   "default language should be En");
        ExpectTrue(!controller.GetState().workspace_modified,
                   "clean controller must not be workspace_modified");

        robot_replay::JsonValue bad_args = robot_replay::JsonValue::MakeObject();
        bad_args.SetField("language", "fr_FR");
        ExpectTrue(!controller.ExecuteCommand("ui.set_language", bad_args).ok,
                   "invalid language must be rejected");

        robot_replay::JsonValue zh_args = robot_replay::JsonValue::MakeObject();
        zh_args.SetField("language", "zh_CN");
        const auto res = controller.ExecuteCommand("ui.set_language", zh_args);
        ExpectTrue(res.ok, "ui.set_language(zh_CN) should succeed");
        ExpectTrue(controller.GetState().language == robot_replay::UiLanguage::ZhCn,
                   "language should switch to ZhCn");
        ExpectTrue(!controller.GetState().workspace_modified,
                   "changing global language must NOT mark workspace layout dirty");
    }

    {
        robot_replay::AppController reloaded(robot_replay::DualBufferConfig{}, temp_root);
        ExpectTrue(reloaded.GetState().language == robot_replay::UiLanguage::ZhCn,
                   "language=zh_CN must persist across restart via preferences.json");
    }

    std::filesystem::remove_all(temp_root, ec);
}

}  // namespace

int main() {
    TestCommandAndProbeDiscovery();
    TestViewportCommandsAndStateClamping();
    TestStateProbeJsonSerialization();
    TestTraceObservability();
    TestThemeAndUiLayoutCommands();
    TestUtf8PathAndChineseWorkspacePersistence();
    TestLayoutDensityCommandAndPersistence();
    TestUiScaleCommandAndPersistence();
    TestLanguageCommandAndPersistence();

    if (g_failed_checks > 0) {
        std::cerr << "Tests failed with " << g_failed_checks << " error(s).\n";
        return 1;
    }

    std::cout << "All core_api_test checks passed.\n";
    return 0;
}
