#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

#include <QClipboard>
#include <QGuiApplication>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <QtQml>

#include "app/app_view_model.h"
#include "core/state/app_controller.h"
#include "render/gl_viewport_item.h"

Q_IMPORT_QML_PLUGIN(RobotReplayPlugin)

namespace {

// 在可见的 QML 场景树（视觉子树 childItems）中按 objectName 查找控件（兼容 Repeater 动态生成的代理项）
QQuickItem* FindItemByObjectName(QQuickItem* root, const QString& name) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == name) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = FindItemByObjectName(child, name)) {
            return found;
        }
    }
    return nullptr;
}

// 在可见的 QML 场景树中按文字查找控件中心点（窗口坐标）
QPoint FindTextCenterInWindow(QQuickItem* root, const QString& target_text) {
    if (root == nullptr || !root->isVisible()) {
        return QPoint(-1, -1);
    }

    if (root->property("text").toString() == target_text) {
        const QPointF scene_pos = root->mapToScene(
            QPointF(root->width() * 0.5, root->height() * 0.5));
        return scene_pos.toPoint();
    }

    for (QQuickItem* child : root->childItems()) {
        const QPoint found = FindTextCenterInWindow(child, target_text);
        if (found.x() >= 0) {
            return found;
        }
    }

    return QPoint(-1, -1);
}

bool ClickText(QQuickWindow* window, const QString& label) {
    const QPoint pt = FindTextCenterInWindow(window->contentItem(), label);
    if (pt.x() < 0 || pt.y() < 0) {
        std::cerr << "[FAIL] Could not find visible UI label: " << label.toStdString() << "\n";
        return false;
    }

    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, pt);
    QTest::qWait(40);
    return true;
}

bool TriggerNativeMenuItem(QObject* root, const QString& object_name) {
    QObject* item = root->findChild<QObject*>(object_name);
    if (item == nullptr) {
        std::cerr << "[FAIL] Could not find native MenuItem: "
                  << object_name.toStdString() << "\n";
        return false;
    }

    const bool invoked = QMetaObject::invokeMethod(item, "triggered");
    QTest::qWait(30);
    return invoked;
}

}  // namespace

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);

    robot_replay::AppController controller;
    robot_replay::AppViewModel view_model(controller);

    qmlRegisterType<robot_replay::GlViewportItem>(
        "RobotReplay.Render", 1, 0, "GlViewport");
    qmlRegisterSingletonInstance(
        "RobotReplay.App", 1, 0, "AppViewModel", &view_model);

    QQmlApplicationEngine engine;
    engine.loadFromModule(QStringLiteral("RobotReplay"), QStringLiteral("Main"));

    if (engine.rootObjects().isEmpty()) {
        std::cerr << "[FAIL] Failed to load Main.qml\n";
        return 1;
    }

    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (window == nullptr) {
        std::cerr << "[FAIL] Root object is not a QQuickWindow\n";
        return 1;
    }

    window->show();
    QTest::qWait(50);

    // 1. 验证原生菜单 Preferences... 可以打开模态偏好设置窗口，且模态期间拦截主窗口点击
    if (!TriggerNativeMenuItem(window, QStringLiteral("menuPreferences")) ||
        !controller.GetState().settings_window_open) {
        std::cerr << "[FAIL] Native Preferences menu item did not open settings window\n";
        return 1;
    }

    auto* popup = window->findChild<QQuickItem*>(QStringLiteral("framePopupMenu"));
    if (popup == nullptr) {
        std::cerr << "[FAIL] Could not locate framePopupMenu\n";
        return 1;
    }

    // 模态窗口打开期间，点击主窗口内的 Frame 下拉框应被拦截，不能展开
    ClickText(window, QStringLiteral("map"));
    if (popup->isVisible()) {
        std::cerr << "[FAIL] Modal Preferences window should block main window clicks\n";
        return 1;
    }

    // 关闭模态偏好设置窗口，恢复主窗口交互
    robot_replay::JsonValue close_settings = robot_replay::JsonValue::MakeObject();
    close_settings.SetField("open", false);
    controller.ExecuteCommand("ui.set_settings_window_open", close_settings);
    QTest::qWait(40);

    // 2. 验证原生 View 菜单下 Displays / Debug 三选一二级菜单与 Main Status Bar 开关及其勾选态单向绑定
    if (!TriggerNativeMenuItem(window, QStringLiteral("menuDisplaysHide")) ||
        controller.GetState().left_panel_visible) {
        std::cerr << "[FAIL] Native View -> Displays -> Hide did not hide displays panel\n";
        return 1;
    }

    if (!TriggerNativeMenuItem(window, QStringLiteral("menuToggleStatusBar")) ||
        controller.GetState().status_bar_visible) {
        std::cerr << "[FAIL] Native View -> Main Status Bar did not toggle main status bar\n";
        return 1;
    }

    if (!TriggerNativeMenuItem(window, QStringLiteral("menuDebugSidebar")) ||
        !controller.GetState().debug_panel_visible) {
        std::cerr << "[FAIL] Native View -> Debug -> Sidebar did not show debug panel\n";
        return 1;
    }

    // 3. 验证通过 AI 命令修改状态后，原生二级菜单勾选标记依然保持同步
    robot_replay::JsonValue show_sidebar = robot_replay::JsonValue::MakeObject();
    show_sidebar.SetField("visible", true);
    controller.ExecuteCommand("ui.set_left_panel_visible", show_sidebar);
    QTest::qWait(30);

    QObject* displays_sidebar_item = window->findChild<QObject*>(QStringLiteral("menuDisplaysSidebar"));
    QObject* displays_hide_item = window->findChild<QObject*>(QStringLiteral("menuDisplaysHide"));
    if (displays_sidebar_item == nullptr || displays_hide_item == nullptr ||
        !displays_sidebar_item->property("checked").toBool() ||
        displays_hide_item->property("checked").toBool()) {
        std::cerr << "[FAIL] Native View -> Displays checked state lost sync with AppController\n";
        return 1;
    }

    // 4. 验证左侧边栏 Frame 下拉展开后与触发框严格左对齐，并可正常切换
    if (!ClickText(window, QStringLiteral("map"))) {
        return 1;
    }

    auto* dropdown = window->findChild<QQuickItem*>(QStringLiteral("frameDropdown"));
    if (dropdown == nullptr) {
        std::cerr << "[FAIL] Could not locate frameDropdown\n";
        return 1;
    }

    const qreal dropdown_x = dropdown->mapToScene(QPointF(0, 0)).x();
    const qreal popup_x = popup->mapToScene(QPointF(0, 0)).x();
    if (std::abs(dropdown_x - popup_x) > 0.5) {
        std::cerr << "[FAIL] Dropdown popup is not left-aligned with trigger ("
                  << "dropdown_x=" << dropdown_x << ", popup_x=" << popup_x << ")\n";
        return 1;
    }

    if (!ClickText(window, QStringLiteral("base_link"))) {
        return 1;
    }
    if (controller.GetState().viewport.coord_frame != robot_replay::CoordFrame::BaseLink) {
        std::cerr << "[FAIL] Frame dropdown did not switch to base_link\n";
        return 1;
    }
    if (popup->isVisible()) {
        std::cerr << "[FAIL] Single-select dropdown did not auto-close after selection\n";
        return 1;
    }

    // 5. 验证 Reset View 与统一工作区 Save Layout 联动逻辑（已移除独立 Save View 按钮）：
    // 默认视角时 Reset View 隐藏 -> 偏离后出现并标脏工作区 -> 点击 Reset View 复位并隐藏 ->
    // 再次偏离至 40 度后通过 File -> Save Layout 统一保存 -> 偏离至 65 度再点 Reset View 回到 40 度
    auto* reset_btn = window->findChild<QQuickItem*>(QStringLiteral("resetViewButton"));
    if (reset_btn == nullptr) {
        std::cerr << "[FAIL] Could not find resetViewButton inside viewport\n";
        return 1;
    }
    if (window->findChild<QQuickItem*>(QStringLiteral("saveViewButton")) != nullptr) {
        std::cerr << "[FAIL] saveViewButton should have been removed\n";
        return 1;
    }
    if (reset_btn->isVisible()) {
        std::cerr << "[FAIL] Reset View should be hidden at default camera view\n";
        return 1;
    }

    robot_replay::JsonValue cam_args = robot_replay::JsonValue::MakeObject();
    cam_args.SetField("yaw_deg", 25.0);
    controller.ExecuteCommand("viewport.set_camera", cam_args);
    QTest::qWait(40);

    if (!reset_btn->isVisible() || !controller.GetState().workspace_modified) {
        std::cerr << "[FAIL] Moving camera should show Reset View and mark workspace modified\n";
        return 1;
    }

    if (!ClickText(window, QStringLiteral("Reset View"))) {
        return 1;
    }
    if (controller.GetState().IsCameraModified() || reset_btn->isVisible()) {
        std::cerr << "[FAIL] Clicking Reset View did not restore default camera or hide button\n";
        return 1;
    }

    // 偏离至 40 度后执行 File -> Save Layout，将 40 度视角随工作区一并保存，Reset View 自动隐藏
    cam_args.SetField("yaw_deg", 40.0);
    controller.ExecuteCommand("viewport.set_camera", cam_args);
    QTest::qWait(40);
    if (!reset_btn->isVisible()) {
        std::cerr << "[FAIL] Reset View should reappear after moving camera again\n";
        return 1;
    }
    if (!TriggerNativeMenuItem(window, QStringLiteral("menuSaveLayout"))) {
        return 1;
    }
    if (controller.GetState().IsCameraModified() ||
        controller.GetState().workspace_modified ||
        std::abs(controller.GetState().default_camera.yaw_deg - 40.0) > 1e-4 ||
        reset_btn->isVisible()) {
        std::cerr << "[FAIL] Save Layout should save new camera view, clear dirty flag, and hide Reset View\n";
        return 1;
    }

    // 再次偏离至 65 度后点击 Reset View，应回到刚随工作区保存的 40 度新默认视角
    cam_args.SetField("yaw_deg", 65.0);
    controller.ExecuteCommand("viewport.set_camera", cam_args);
    QTest::qWait(40);
    if (!ClickText(window, QStringLiteral("Reset View"))) {
        return 1;
    }
    if (std::abs(controller.GetState().camera.yaw_deg - 40.0) > 1e-4 || reset_btn->isVisible()) {
        std::cerr << "[FAIL] Reset View should restore the newly saved 40-deg default view\n";
        return 1;
    }

    // 6. 验证 LAYERS 与 DEBUG 面板右上角自建关闭按钮行为与 View 菜单一致
    auto* left_panel = window->findChild<QQuickItem*>(QStringLiteral("leftPanel"));
    auto* debug_panel = window->findChild<QQuickItem*>(QStringLiteral("debugPanel"));
    if (left_panel == nullptr || debug_panel == nullptr) {
        std::cerr << "[FAIL] Could not find leftPanel or debugPanel\n";
        return 1;
    }

    auto* left_close = left_panel->findChild<QQuickItem*>(QStringLiteral("panelCloseButton"));
    auto* debug_close = debug_panel->findChild<QQuickItem*>(QStringLiteral("panelCloseButton"));
    if (left_close == nullptr || debug_close == nullptr) {
        std::cerr << "[FAIL] Could not find panelCloseButton inside panels\n";
        return 1;
    }

    const QPoint left_close_pt = left_close->mapToScene(
        QPointF(left_close->width() * 0.5, left_close->height() * 0.5)).toPoint();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, left_close_pt);
    QTest::qWait(40);
    if (controller.GetState().left_panel_visible) {
        std::cerr << "[FAIL] Clicking LAYERS close button did not hide left panel\n";
        return 1;
    }

    const QPoint debug_close_pt = debug_close->mapToScene(
        QPointF(debug_close->width() * 0.5, debug_close->height() * 0.5)).toPoint();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, debug_close_pt);
    QTest::qWait(40);
    if (controller.GetState().debug_panel_visible) {
        std::cerr << "[FAIL] Clicking DEBUG close button did not hide debug panel\n";
        return 1;
    }

    // 7. 验证速度控制器：垂直居中于播放控制区、最小档禁减号、最大档禁加号、Max 禁加减且取消后恢复原档位
    auto* playback_row = window->findChild<QQuickItem*>(QStringLiteral("playbackControlRow"));
    auto* speed_ctrl = window->findChild<QQuickItem*>(QStringLiteral("speedController"));
    auto* dec_btn = window->findChild<QQuickItem*>(QStringLiteral("speedDecButton"));
    auto* inc_btn = window->findChild<QQuickItem*>(QStringLiteral("speedIncButton"));
    auto* max_btn = window->findChild<QQuickItem*>(QStringLiteral("speedMaxButton"));
    if (playback_row == nullptr || speed_ctrl == nullptr ||
        dec_btn == nullptr || inc_btn == nullptr || max_btn == nullptr) {
        std::cerr << "[FAIL] Could not find speed controller or playback control row\n";
        return 1;
    }

    const qreal row_center_y = playback_row->mapToScene(QPointF(0, playback_row->height() * 0.5)).y();
    const qreal speed_top_y = speed_ctrl->mapToScene(QPointF(0, 0)).y();
    const qreal speed_bottom_y = speed_ctrl->mapToScene(QPointF(0, speed_ctrl->height())).y();
    const qreal speed_center_y = (speed_top_y + speed_bottom_y) * 0.5;
    if (std::abs(speed_center_y - row_center_y) > 1.5 ||
        speed_ctrl->height() <= dec_btn->height() ||
        speed_ctrl->height() > playback_row->height()) {
        std::cerr << "[FAIL] Speed controller (including 2-line speed readout) must be vertically centered in playbackControlRow "
                  << "(speed_h=" << speed_ctrl->height()
                  << ", row_h=" << playback_row->height()
                  << ", speed_cy=" << speed_center_y
                  << ", row_cy=" << row_center_y << ")\n";
        return 1;
    }

    auto click_item = [&](QQuickItem* item) {
        const QPoint pt = item->mapToScene(
            QPointF(item->width() * 0.5, item->height() * 0.5)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, pt);
        QTest::qWait(30);
    };

    // 默认 1x -> 一次减号降至 0.1x，减号应自动禁用
    click_item(dec_btn);
    if (controller.Playback().GetState().target_speed != "0.1x" ||
        dec_btn->property("enabledState").toBool()) {
        std::cerr << "[FAIL] Speed dec button should be disabled at minimum speed 0.1x\n";
        return 1;
    }

    // 从 0.1x 连续点 3 次加号升至 4x（0.1x -> 1x -> 2x -> 4x），点 Max 后加减号禁用；再点恢复 4x
    for (int i = 0; i < 3; ++i) {
        click_item(inc_btn);
    }
    if (controller.Playback().GetState().target_speed != "4x") {
        std::cerr << "[FAIL] Expected speed 4x before entering Max\n";
        return 1;
    }

    click_item(max_btn);
    if (controller.Playback().GetState().target_speed != "MAX" ||
        dec_btn->property("enabledState").toBool() ||
        inc_btn->property("enabledState").toBool()) {
        std::cerr << "[FAIL] Both +/- buttons must be disabled in MAX mode\n";
        return 1;
    }

    click_item(max_btn);
    if (controller.Playback().GetState().target_speed != "4x" ||
        !dec_btn->property("enabledState").toBool() ||
        !inc_btn->property("enabledState").toBool()) {
        std::cerr << "[FAIL] Exiting MAX should restore previous 4x speed and re-enable +/-\n";
        return 1;
    }

    // 从 4x 连续点 5 次加号升至最大档位 128x（8x -> 16x -> 32x -> 64x -> 128x），加号应自动禁用
    for (int i = 0; i < 5; ++i) {
        click_item(inc_btn);
    }
    if (controller.Playback().GetState().target_speed != "128x" ||
        inc_btn->property("enabledState").toBool()) {
        std::cerr << "[FAIL] Speed inc button should be disabled at maximum speed 128x\n";
        return 1;
    }

    // 8. 验证顶部日志目录历史下拉与单条删除按钮，以及工作区下拉存在且可用
    robot_replay::JsonValue d1 = robot_replay::JsonValue::MakeObject();
    d1.SetField("path", "/tmp/ui_dir_one");
    controller.ExecuteCommand("data.set_directory", d1);
    robot_replay::JsonValue d2 = robot_replay::JsonValue::MakeObject();
    d2.SetField("path", "/tmp/ui_dir_two");
    controller.ExecuteCommand("data.set_directory", d2);
    QTest::qWait(40);

    auto* log_dir_drop = window->findChild<QQuickItem*>(QStringLiteral("logDirDropdown"));
    auto* ws_drop = window->findChild<QQuickItem*>(QStringLiteral("workspaceDropdown"));
    if (log_dir_drop == nullptr || ws_drop == nullptr) {
        std::cerr << "[FAIL] Could not find logDirDropdown or workspaceDropdown\n";
        return 1;
    }

    click_item(log_dir_drop);
    if (!popup->isVisible()) {
        std::cerr << "[FAIL] Clicking logDirDropdown should open history popup\n";
        return 1;
    }

    auto* del_btn = FindItemByObjectName(popup, QStringLiteral("popupDeleteButton"));
    if (del_btn == nullptr || !del_btn->isVisible()) {
        std::cerr << "[FAIL] Expected visible popupDeleteButton inside log history popup\n";
        return 1;
    }

    click_item(del_btn);
    if (controller.GetState().recent_log_directories.size() != 1 ||
        controller.Playback().GetState().log_directory != "/tmp/ui_dir_one") {
        std::cerr << "[FAIL] Deleting active first history entry should switch to /tmp/ui_dir_one\n";
        return 1;
    }
    if (!popup->isVisible()) {
        std::cerr << "[FAIL] Deleting one of two history entries should keep dropdown open\n";
        return 1;
    }

    // 再删掉剩余的最后一条目录：历史下拉应自动收起且当前目录为空
    auto* last_del_btn = FindItemByObjectName(popup, QStringLiteral("popupDeleteButton"));
    if (last_del_btn == nullptr || !last_del_btn->isVisible()) {
        std::cerr << "[FAIL] Expected visible popupDeleteButton for final history entry\n";
        return 1;
    }
    click_item(last_del_btn);
    if (!controller.GetState().recent_log_directories.empty() ||
        !controller.Playback().GetState().log_directory.empty() ||
        popup->isVisible()) {
        std::cerr << "[FAIL] Deleting final history entry should collapse dropdown and clear path\n";
        return 1;
    }

    // 9. 验证点击渲染器标题行可直接切换折叠/展开（交互与 Camera 条目一致）
    robot_replay::JsonValue show_left = robot_replay::JsonValue::MakeObject();
    show_left.SetField("visible", true);
    controller.ExecuteCommand("ui.set_left_panel_visible", show_left);
    QTest::qWait(40);
    // 先关闭历史下拉，避免覆盖层拦截点击
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
    QTest::qWait(30);

    const bool grid_expanded_before = controller.GetState().renderers.front()->expanded;
    if (!ClickText(window, QStringLiteral("Grid"))) {
        return 1;
    }
    if (controller.GetState().renderers.front()->expanded == grid_expanded_before) {
        std::cerr << "[FAIL] Clicking renderer header title should toggle expanded state\n";
        return 1;
    }

    // 10. 验证 Debug 面板新增 UI 布局调试标签页：全选显示 Frame 叠加层，全不选清除叠加层
    robot_replay::JsonValue show_debug = robot_replay::JsonValue::MakeObject();
    show_debug.SetField("visible", true);
    controller.ExecuteCommand("ui.set_debug_panel_visible", show_debug);
    QTest::qWait(40);

    auto* ui_tab = window->findChild<QQuickItem*>(QStringLiteral("debugTabUi"));
    auto* ui_overlay = window->findChild<QQuickItem*>(QStringLiteral("uiDebugOverlay"));
    if (ui_tab == nullptr || ui_overlay == nullptr) {
        std::cerr << "[FAIL] Could not find debugTabUi or uiDebugOverlay\n";
        return 1;
    }
    click_item(ui_tab);

    auto* select_all_btn = window->findChild<QQuickItem*>(QStringLiteral("uiDebugSelectAll"));
    auto* deselect_all_btn = window->findChild<QQuickItem*>(QStringLiteral("uiDebugDeselectAll"));
    if (select_all_btn == nullptr || deselect_all_btn == nullptr) {
        std::cerr << "[FAIL] Could not find UI debug Select All / Deselect All buttons\n";
        return 1;
    }

    click_item(select_all_btn);
    if (!ui_overlay->isVisible() || ui_overlay->z() < 999 || ui_overlay->isEnabled()) {
        std::cerr << "[FAIL] UI debug overlay should be visible, top-most (z>=999), and strictly click-through (enabled=false)\n";
        return 1;
    }

    // 验证 Debug 边栏自身不在 UI 布局调试列表与线框中
    const QVariantList sel_order = window->property("uiDebugSelectionOrder").toList();
    for (const QVariant& item_id : sel_order) {
        const QString sid = item_id.toString();
        if (sid == QStringLiteral("probeDrawer") || sid == QStringLiteral("rightDockArea")) {
            std::cerr << "[FAIL] Debug panel itself must be excluded from UI layout debug specs\n";
            return 1;
        }
    }

    // 验证开启 UI Debug 覆盖层时，点击下拉列表仍可正常展开且弹出菜单及其条目均被置顶框出、绝不阻塞点击
    click_item(dropdown);
    QTest::qWait(40);
    if (!popup->isVisible()) {
        std::cerr << "[FAIL] UI debug overlay must not block opening frame dropdown\n";
        return 1;
    }
    bool found_popup_frame = false;
    bool found_popup_row_frame = false;
    const QVariantList popup_debug_frames = window->property("uiDebugFrames").toList();
    for (const QVariant& f_var : popup_debug_frames) {
        const QString eid = f_var.toMap().value(QStringLiteral("elemId")).toString();
        if (eid == QStringLiteral("sharedPopupMenu")) {
            found_popup_frame = true;
        } else if (eid == QStringLiteral("popup_row_0")) {
            found_popup_row_frame = true;
        }
    }
    if (!found_popup_frame || !found_popup_row_frame) {
        std::cerr << "[FAIL] Opened dropdown popup and its rows should be framed in uiDebugFrames\n";
        return 1;
    }
    if (!ClickText(window, QStringLiteral("map")) || popup->isVisible()) {
        std::cerr << "[FAIL] UI debug overlay must not block selecting an item inside opened popup\n";
        return 1;
    }

    // 验证打开独立模态窗口（Preferences / Configuration）时，各自的点击穿透 UiDebugOverlay 自动启用并采集框线
    if (!TriggerNativeMenuItem(window, QStringLiteral("menuPreferences"))) {
        return 1;
    }
    QTest::qWait(50);
    auto* settings_win = window->findChild<QQuickWindow*>(QStringLiteral("settingsWindow"));
    auto* settings_overlay = settings_win != nullptr
                                 ? FindItemByObjectName(settings_win->contentItem(),
                                                        QStringLiteral("settingsUiDebugOverlay"))
                                 : nullptr;
    if (settings_overlay == nullptr || !settings_overlay->isVisible() ||
        settings_overlay->isEnabled() || settings_overlay->z() < 999 ||
        settings_overlay->property("frames").toList().isEmpty()) {
        std::cerr << "[FAIL] SettingsWindow should show click-through UiDebugOverlay with frames when UI debug is active\n";
        return 1;
    }
    controller.ExecuteCommand("ui.set_settings_window_open", close_settings);
    QTest::qWait(40);

    // 验证 UI 调试器的 Show Labels 复选开关可独立隐藏/显示所有框上的角标
    auto* show_labels_toggle = window->findChild<QQuickItem*>(QStringLiteral("uiDebugShowLabels"));
    if (show_labels_toggle == nullptr || !window->property("uiDebugShowLabels").toBool()) {
        std::cerr << "[FAIL] Expected uiDebugShowLabels toggle checked by default\n";
        return 1;
    }
    click_item(show_labels_toggle);
    auto* first_badge = FindItemByObjectName(ui_overlay, QStringLiteral("uiDebugTagBadge"));
    if (window->property("uiDebugShowLabels").toBool() ||
        (first_badge != nullptr && first_badge->isVisible())) {
        std::cerr << "[FAIL] Unchecking Show Labels should hide frame tag badges\n";
        return 1;
    }
    click_item(show_labels_toggle);
    if (!window->property("uiDebugShowLabels").toBool()) {
        std::cerr << "[FAIL] Re-checking Show Labels should restore frame tag badges\n";
        return 1;
    }

    // 在 UI Debug 保持激活状态下测试 ConfigurationWindow 的独立 UiDebugOverlay，然后再 Deselect All
    auto* ws_cfg_btn_dbg = window->findChild<QQuickItem*>(QStringLiteral("workspaceConfigButton"));
    if (ws_cfg_btn_dbg == nullptr) {
        std::cerr << "[FAIL] Could not find workspaceConfigButton\n";
        return 1;
    }
    click_item(ws_cfg_btn_dbg);
    QTest::qWait(50);
    auto* config_win = window->findChild<QQuickWindow*>(QStringLiteral("configWindow"));
    auto* config_overlay = config_win != nullptr
                               ? FindItemByObjectName(config_win->contentItem(),
                                                      QStringLiteral("configUiDebugOverlay"))
                               : nullptr;
    if (config_overlay == nullptr || !config_overlay->isVisible() ||
        config_overlay->isEnabled() || config_overlay->z() < 999 ||
        config_overlay->property("frames").toList().isEmpty()) {
        std::cerr << "[FAIL] ConfigurationWindow should show click-through UiDebugOverlay with frames when UI debug is active\n";
        return 1;
    }
    robot_replay::JsonValue close_cfg_dbg = robot_replay::JsonValue::MakeObject();
    close_cfg_dbg.SetField("open", false);
    controller.ExecuteCommand("ui.set_config_window_open", close_cfg_dbg);
    QTest::qWait(40);

    click_item(deselect_all_btn);
    if (ui_overlay->isVisible()) {
        std::cerr << "[FAIL] Clicking Deselect All in UI debug tab should hide frame overlay\n";
        return 1;
    }

    // 11. 验证顶栏 Workspace 右侧 Configuration 按钮与独立模态参数配置窗口
    auto* ws_cfg_btn = window->findChild<QQuickItem*>(QStringLiteral("workspaceConfigButton"));
    if (ws_cfg_btn == nullptr) {
        std::cerr << "[FAIL] Could not find workspaceConfigButton\n";
        return 1;
    }
    click_item(ws_cfg_btn);
    if (!controller.GetState().config_window_open) {
        std::cerr << "[FAIL] Clicking workspaceConfigButton did not open Configuration modal window\n";
        return 1;
    }

    // 模态窗口打开期间，点击主窗口内的 Frame 下拉框应被拦截
    ClickText(window, QStringLiteral("base_link"));
    if (popup->isVisible()) {
        std::cerr << "[FAIL] Modal Configuration window should block main window clicks\n";
        return 1;
    }

    // 验证当前默认工作区配置分组模型包含 parser 分组（3 项 checkbox）与 simulation 分组（feed_mode + 条件显隐 sim_speed）
    const QVariantList cfg_groups = view_model.WorkspaceConfigGroups();
    bool found_parser_group = false;
    bool found_sim_group = false;
    for (const QVariant& g_var : cfg_groups) {
        const QVariantMap g = g_var.toMap();
        if (g.value(QStringLiteral("groupName")).toString() == QStringLiteral("parser") &&
            g.value(QStringLiteral("items")).toList().size() == 3) {
            found_parser_group = true;
        }
        if (g.value(QStringLiteral("groupName")).toString() == QStringLiteral("simulation")) {
            const QVariantList sim_items = g.value(QStringLiteral("items")).toList();
            if (sim_items.size() == 2 &&
                sim_items[0].toMap().value(QStringLiteral("widget")).toString() == QStringLiteral("dropdown") &&
                sim_items[0].toMap().value(QStringLiteral("visible")).toBool() &&
                !sim_items[1].toMap().value(QStringLiteral("visible")).toBool()) {
                found_sim_group = true;
            }
        }
    }
    if (!found_parser_group || !found_sim_group) {
        std::cerr << "[FAIL] Expected 'parser' and 'simulation' schema groups in workspaceConfigGroups\n";
        return 1;
    }

    // 验证状态栏右侧内存展示文本与 Debug 面板新增 Mem 标签页
    if (!view_model.StatusRightInfo().contains(QStringLiteral("Mem:"))) {
        std::cerr << "[FAIL] Status bar rightInfo should include memory usage text\n";
        return 1;
    }

    robot_replay::JsonValue close_cfg = robot_replay::JsonValue::MakeObject();
    close_cfg.SetField("open", false);
    controller.ExecuteCommand("ui.set_config_window_open", close_cfg);
    QTest::qWait(30);

    auto* mem_tab = window->findChild<QQuickItem*>(QStringLiteral("debugTabMemory"));
    auto* mem_view = window->findChild<QQuickItem*>(QStringLiteral("memoryDebugView"));
    if (mem_tab == nullptr || mem_view == nullptr) {
        std::cerr << "[FAIL] Could not find debugTabMemory or memoryDebugView\n";
        return 1;
    }
    click_item(mem_tab);
    if (!mem_view->isVisible()) {
        std::cerr << "[FAIL] Clicking Mem tab in Debug panel should show memoryDebugView\n";
        return 1;
    }

    // 12. 验证工作区未保存脏标记（左侧星号 + 加粗）、File 菜单 Save/Revert 与可选未保存确认弹窗
    if (!controller.GetState().workspace_modified ||
        ws_drop->property("currentValue").toString() != QStringLiteral("*default") ||
        !ws_drop->property("boldText").toBool()) {
        std::cerr << "[FAIL] Modified workspace must display '*default' in bold on workspaceDropdown\n";
        return 1;
    }

    QObject* save_layout_item = window->findChild<QObject*>(QStringLiteral("menuSaveLayout"));
    QObject* revert_layout_item = window->findChild<QObject*>(QStringLiteral("menuRevertLayout"));
    if (save_layout_item == nullptr || revert_layout_item == nullptr ||
        !save_layout_item->property("enabled").toBool() ||
        !revert_layout_item->property("enabled").toBool()) {
        std::cerr << "[FAIL] Save Layout and Revert Layout Changes menu items must be enabled when dirty\n";
        return 1;
    }

    // 触发 File -> Revert Layout Changes：星号与加粗应立刻消失，且菜单项自动禁用
    if (!TriggerNativeMenuItem(window, QStringLiteral("menuRevertLayout"))) {
        return 1;
    }
    if (controller.GetState().workspace_modified ||
        ws_drop->property("currentValue").toString() != QStringLiteral("default") ||
        ws_drop->property("boldText").toBool() ||
        save_layout_item->property("enabled").toBool()) {
        std::cerr << "[FAIL] Reverting layout should clear '*default', boldText, and disable menu items\n";
        return 1;
    }

    // 再次修改工作区配置，开启 Preferences 的 Unsaved Prompt，验证切工作区时弹出确认框
    robot_replay::JsonValue dirty_cfg = robot_replay::JsonValue::MakeObject();
    dirty_cfg.SetField("group", "parser");
    dirty_cfg.SetField("key", "PointCloudBinParser");
    dirty_cfg.SetField("value", false);
    controller.ExecuteCommand("workspace.set_config_bool", dirty_cfg);
    robot_replay::JsonValue enable_prompt = robot_replay::JsonValue::MakeObject();
    enable_prompt.SetField("enabled", true);
    controller.ExecuteCommand("ui.set_confirm_unsaved_workspace", enable_prompt);
    QTest::qWait(30);

    QMetaObject::invokeMethod(window, "requestWorkspaceSwitch", Q_ARG(QVariant, QStringLiteral("alt")));
    QTest::qWait(40);
    auto* unsaved_win = window->findChild<QQuickWindow*>(QStringLiteral("unsavedChangesWindow"));
    if (unsaved_win == nullptr || !unsaved_win->isVisible()) {
        std::cerr << "[FAIL] Switching workspace with Unsaved Prompt enabled should open native UnsavedChangesWindow\n";
        return 1;
    }

    // 系统窗口关闭按钮即等价于“取消”：触发关闭后窗口隐藏且保持在 default 工作区
    unsaved_win->close();
    QTest::qWait(40);
    if (unsaved_win->isVisible() || controller.GetState().active_workspace != "default") {
        std::cerr << "[FAIL] Closing UnsavedChangesWindow via close button should cancel and keep active workspace\n";
        return 1;
    }

    // 13. 验证 Robot Replay 菜单下的 About Robot Replay 模态小窗口（无边界图标、无内部按钮、仅保留关闭按钮）
    if (!TriggerNativeMenuItem(window, QStringLiteral("menuAbout"))) {
        return 1;
    }
    QTest::qWait(50);

    auto* about_win = window->findChild<QQuickWindow*>(QStringLiteral("aboutWindow"));
    if (about_win == nullptr || !about_win->isVisible()) {
        std::cerr << "[FAIL] Triggering menuAbout should open modal aboutWindow\n";
        return 1;
    }
    auto* about_icon = FindItemByObjectName(about_win->contentItem(), QStringLiteral("aboutAppIcon"));
    if (about_icon == nullptr || !about_icon->isVisible() ||
        about_icon->property("status").toInt() != 1) {
        std::cerr << "[FAIL] AboutWindow should display loaded borderless app icon (aboutAppIcon)\n";
        return 1;
    }
    // 确认关于窗口内部不包含任何按钮控件
    auto has_any_button = [](auto& self, QQuickItem* node) -> bool {
        if (node == nullptr) {
            return false;
        }
        if (QString::fromLatin1(node->metaObject()->className()).contains(QStringLiteral("AppButton"))) {
            return true;
        }
        for (QQuickItem* ch : node->childItems()) {
            if (self(self, ch)) {
                return true;
            }
        }
        return false;
    };
    if (has_any_button(has_any_button, about_win->contentItem())) {
        std::cerr << "[FAIL] AboutWindow should not contain any buttons\n";
        return 1;
    }

    // 关闭 About 窗口，确认隐藏干净
    about_win->close();
    QTest::qWait(40);
    if (about_win->isVisible()) {
        std::cerr << "[FAIL] Closing AboutWindow should hide it\n";
        return 1;
    }

    // 14. 验证 LogView 按回放进度刷日志、Follow 最小滚动与手动滚动锁定、自由滚动解耦、以及原大小写 Tag 胶囊
    {
        const std::filesystem::path log_test_dir =
            std::filesystem::temp_directory_path() / "robot_replay_ui_logview_test";
        std::error_code ec;
        std::filesystem::remove_all(log_test_dir, ec);
        std::filesystem::create_directories(log_test_dir, ec);

        // 构造一条超长首行日志（约 2400 字符），用于同时验证 10 行省略、单击整行拷贝与大型可滚动完整 Tooltip
        std::string long_line_0 = "10000|Info|nav|step_msg_0_";
        for (int rep = 0; rep < 90; ++rep) {
            long_line_0 += "long_payload_segment_012345_";
        }
        {
            std::ofstream log_out(log_test_dir / "runtime.log");
            // 无有效时间戳的异常行必须被丢弃
            log_out << "invalid_no_ts|ERROR|should_drop\n";
            for (int i = 0; i < 45; ++i) {
                const int64_t ts = 10000 + static_cast<int64_t>(i) * 100;
                if (i == 0) {
                    log_out << long_line_0 << "\n";
                } else if (i % 4 == 0) {
                    log_out << ts << "|Info|nav|step_msg_" << i << "\n";
                } else if (i % 4 == 1) {
                    log_out << ts << "|Warning|nav|step_msg_" << i << "\n";
                } else if (i % 4 == 2) {
                    log_out << ts << "|fatal|nav|step_msg_" << i << "\n";
                } else {
                    // 有合法时间戳但未命中任何 tag 规则：应保留且 tag 为空串
                    log_out << ts << "|plain untagged telemetry line " << i << "\n";
                }
            }
        }

        // 查找已有 LogView 渲染器（若无则新建）并确保启用及绑定 /input/system/log
        std::string log_renderer_id;
        for (const auto& r : controller.GetState().renderers) {
            if (r && r->Kind() == robot_replay::RendererKind::LogView) {
                log_renderer_id = r->id;
                break;
            }
        }
        if (log_renderer_id.empty()) {
            robot_replay::JsonValue add_log_r = robot_replay::JsonValue::MakeObject();
            add_log_r.SetField("kind", "log_view");
            add_log_r.SetField("name", "Test LogView");
            add_log_r.SetField("topic", "/input/system/log");
            const auto add_log_res = controller.ExecuteCommand("renderer.add", add_log_r);
            if (!add_log_res.ok || add_log_res.data.FindField("id") == nullptr) {
                std::cerr << "[FAIL] Failed to add LogView renderer for UI test\n";
                return 1;
            }
            log_renderer_id = *add_log_res.data.FindField("id")->AsString();
        } else {
            robot_replay::JsonValue upd_log_r = robot_replay::JsonValue::MakeObject();
            upd_log_r.SetField("id", log_renderer_id);
            upd_log_r.SetField("enabled", true);
            upd_log_r.SetField("topic", "/input/system/log");
            upd_log_r.SetField("tag_filter", "All");
            upd_log_r.SetField("rainbow_colors", true);
            upd_log_r.SetField("show_tag", true);
            upd_log_r.SetField("follow", true);
            controller.ExecuteCommand("renderer.update", upd_log_r);
        }

        // 切换至 Fixed Speed (MAX) 以便后台模拟全速跑完，专门验证 LogView 绝不随模拟进度提前刷出全部日志
        robot_replay::JsonValue fm = robot_replay::JsonValue::MakeObject();
        fm.SetField("group", "simulation");
        fm.SetField("key", "feed_mode");
        fm.SetField("value", "Fixed Speed");
        controller.ExecuteCommand("workspace.set_config_value", fm);
        robot_replay::JsonValue fspd = robot_replay::JsonValue::MakeObject();
        fspd.SetField("group", "simulation");
        fspd.SetField("key", "sim_speed");
        fspd.SetField("value", "MAX");
        controller.ExecuteCommand("workspace.set_config_value", fspd);

        robot_replay::JsonValue slow_play = robot_replay::JsonValue::MakeObject();
        slow_play.SetField("speed", "0.1x");
        controller.ExecuteCommand("playback.set_speed", slow_play);

        robot_replay::JsonValue set_dir = robot_replay::JsonValue::MakeObject();
        set_dir.SetField("path", log_test_dir.string());
        controller.ExecuteCommand("data.set_directory", set_dir);
        controller.ExecuteCommand("playback.play");

        for (int wait_i = 0; wait_i < 60 && !controller.Playback().GetState().loading_finished; ++wait_i) {
            controller.TickPlayback(10);
            QTest::qWait(10);
        }
        controller.ExecuteCommand("playback.pause");
        for (int sim_i = 0; sim_i < 10; ++sim_i) {
            controller.TickPlayback(50);
        }
        QTest::qWait(40);

        // 回放仍在起点附近，而后台模拟已经跑完全部 45 条日志 -> 窗口内日志数必须远小于 45 条
        const int initial_log_count = view_model.VisibleLogsModel().size();
        if (initial_log_count <= 0 || initial_log_count >= 45) {
            std::cerr << "[FAIL] LogView must follow playback progress, not loading/simulation frontier (count="
                      << initial_log_count << ")\n";
            return 1;
        }

        auto* log_panel = FindItemByObjectName(window->contentItem(), QStringLiteral("logPanel"));
        auto* log_list_view = log_panel != nullptr
                                  ? FindItemByObjectName(log_panel, QStringLiteral("logListView"))
                                  : nullptr;
        auto* scroll_lock = log_panel != nullptr
                                ? FindItemByObjectName(log_panel, QStringLiteral("logFollowScrollLock"))
                                : nullptr;
        auto* locate_btn = log_panel != nullptr
                               ? FindItemByObjectName(log_panel, QStringLiteral("logLocateButton"))
                               : nullptr;
        auto* rainbow_toggle = log_panel != nullptr
                                   ? FindItemByObjectName(log_panel, QStringLiteral("logRainbowColorsToggle"))
                                   : nullptr;
        if (log_panel == nullptr || log_list_view == nullptr || scroll_lock == nullptr ||
            locate_btn == nullptr || rainbow_toggle == nullptr) {
            std::cerr << "[FAIL] Could not locate logPanel toolbar controls (logLocateButton / logRainbowColorsToggle)\n";
            return 1;
        }

        // Follow=ON 时必须禁止手动滚动且禁用 Locate 按钮
        if (log_list_view->property("interactive").toBool() ||
            !scroll_lock->property("enabled").toBool() ||
            locate_btn->property("enabledState").toBool()) {
            std::cerr << "[FAIL] Follow=ON must lock scrolling and disable Locate button\n";
            return 1;
        }

        // 验证左侧胶囊显示整行匹配后的规范 tag（"INFO"）、保留完整原文、正文左边界与胶囊对齐（仅首行缩进、换行顶格）
        // 以及超长日志被限制在最多 10 行并带省略号
        auto* first_row_item = FindItemByObjectName(log_list_view, QStringLiteral("logRowItem"));
        auto* first_pill = FindItemByObjectName(log_list_view, QStringLiteral("logTagPill"));
        auto* first_pill_text = FindItemByObjectName(log_list_view, QStringLiteral("logTagPillText"));
        auto* first_row_text = FindItemByObjectName(log_list_view, QStringLiteral("logRowText"));
        const QString expected_long_line = QString::fromStdString(long_line_0);
        if (first_row_item == nullptr || first_pill == nullptr || first_pill_text == nullptr ||
            first_row_text == nullptr ||
            first_pill_text->property("text").toString() != QStringLiteral("INFO") ||
            first_row_text->property("plainLogText").toString() != expected_long_line ||
            first_row_text->property("maximumLineCount").toInt() != 10 ||
            !first_row_text->property("truncated").toBool() ||
            std::abs(first_row_text->x() - first_pill->x()) > 0.5) {
            std::cerr << "[FAIL] Long log row must show 'INFO' pill, clamp to 10 lines with ellipsis, and align flush left\n";
            return 1;
        }

        // 验证悬浮在超长日志行上时触发轻微高亮并弹出大型可滚动完整内容 Tooltip，移入 Tooltip 内部后不会消失，单击整行拷贝完整原文
        auto* log_tip_box = FindItemByObjectName(window->contentItem(), QStringLiteral("appTooltipBox"));
        auto* log_tip_text = FindItemByObjectName(window->contentItem(), QStringLiteral("appTooltipText"));
        auto* log_tip_scroll = FindItemByObjectName(window->contentItem(), QStringLiteral("appTooltipScrollView"));
        if (log_tip_box == nullptr || log_tip_text == nullptr || log_tip_scroll == nullptr) {
            std::cerr << "[FAIL] Could not locate appTooltipBox / appTooltipScrollView for log row test\n";
            return 1;
        }
        const QPoint row_center = first_row_item->mapToScene(
            QPointF(first_row_item->width() * 0.5, first_row_item->height() * 0.5)).toPoint();
        QTest::mouseMove(window, row_center);
        QTest::qWait(650);
        if (!first_row_item->property("isHovered").toBool() ||
            !log_tip_box->isVisible() ||
            log_tip_text->property("text").toString() != expected_long_line ||
            !log_tip_scroll->property("interactive").toBool() ||
            log_tip_scroll->property("contentHeight").toReal() <= log_tip_scroll->height()) {
            std::cerr << "[FAIL] Hovering over long log row must highlight row and show full scrollable tooltip\n";
            return 1;
        }

        // 鼠标移入可滚动 Tooltip 内部超过 220ms 宽限期，Tooltip 必须保持可见供用户滚轮阅读
        const QPoint tip_center = log_tip_box->mapToScene(
            QPointF(log_tip_box->width() * 0.5, log_tip_box->height() * 0.5)).toPoint();
        QTest::mouseMove(window, tip_center);
        QTest::qWait(320);
        if (!log_tip_box->isVisible()) {
            std::cerr << "[FAIL] Moving mouse into interactive scrollable log tooltip must keep it open\n";
            return 1;
        }

        // 单击日志行应将未截断的整行日志拷贝到系统剪贴板，并立刻在行旁弹出带普通色 copy 图标的 "Copied" 提示
        QGuiApplication::clipboard()->clear();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, row_center);
        QTest::qWait(40);
        auto* notice_icon = FindItemByObjectName(window->contentItem(), QStringLiteral("appTooltipNoticeIcon"));
        auto* notice_text = FindItemByObjectName(window->contentItem(), QStringLiteral("appTooltipNoticeText"));
        const QColor notice_icon_color = notice_icon != nullptr
                                             ? notice_icon->property("color").value<QColor>()
                                             : QColor();
        if (QGuiApplication::clipboard()->text() != expected_long_line ||
            !log_tip_box->isVisible() ||
            notice_icon == nullptr || !notice_icon->isVisible() ||
            std::abs(notice_icon_color.green() - notice_icon_color.red()) > 16 ||
            notice_text == nullptr || notice_text->property("text").toString() != QStringLiteral("Copied")) {
            std::cerr << "[FAIL] Clicking a log row must copy full line and pop up 'Copied' tooltip with neutral-colored copy icon\n";
            return 1;
        }
        QTest::mouseMove(window, QPoint(4, 4));
        QTest::qWait(1300);
        if (log_tip_box->isVisible()) {
            std::cerr << "[FAIL] Transient 'Copied' notice tooltip should auto-hide after timeout\n";
            return 1;
        }

        // 打开 Debug 停靠面板使右侧边栏上下等分（logListView 高度约 280px），确保 20 条定长环形缓冲日志能真实溢出并检验滚动规则
        TriggerNativeMenuItem(window, QStringLiteral("menuDebugSidebar"));
        QTest::qWait(40);

        // 向前推进到第 40 条日志（ts=14000），验证定长 20 条环形窗口只保留最后 20 条（21..40），且 Follow 将高亮行贴紧最底部
        robot_replay::JsonValue seek_40 = robot_replay::JsonValue::MakeObject();
        seek_40.SetField("timestamp_ms", static_cast<int64_t>(14000));
        controller.ExecuteCommand("playback.seek", seek_40);
        QTest::qWait(50);

        if (view_model.VisibleLogsModel().size() != 20) {
            std::cerr << "[FAIL] LogView circular buffer must cap visible logs at 20 (got "
                      << view_model.VisibleLogsModel().size() << ")\n";
            return 1;
        }
        const qreal origin_y_at_40 = log_list_view->property("originY").toReal();
        const qreal content_y_at_40 = log_list_view->property("contentY").toReal();
        const qreal content_h_at_40 = log_list_view->property("contentHeight").toReal();
        const qreal view_h = log_list_view->height();
        if (content_h_at_40 <= view_h || content_y_at_40 <= origin_y_at_40) {
            std::cerr << "[FAIL] Expected 20-row logListView to overflow and scroll down at row 40\n";
            return 1;
        }
        if (std::abs((content_y_at_40 + view_h) - (origin_y_at_40 + content_h_at_40)) > 4.0) {
            std::cerr << "[FAIL] Follow moving down should pin active last row flush to bottom edge\n";
            return 1;
        }

        // 往前回退 1 条日志（ts=13900，仍在当前 20 条环形窗口视野内）：已刷出日志不删，且滚动位置保持不动
        robot_replay::JsonValue seek_39 = robot_replay::JsonValue::MakeObject();
        seek_39.SetField("timestamp_ms", static_cast<int64_t>(13900));
        controller.ExecuteCommand("playback.seek", seek_39);
        QTest::qWait(40);
        if (view_model.VisibleLogsModel().size() != 20 ||
            std::abs(log_list_view->property("contentY").toReal() - content_y_at_40) > 1.0) {
            std::cerr << "[FAIL] Stepping back within 20-row ring viewport must keep logs and keep contentY unchanged\n";
            return 1;
        }

        // 往前回退到当前 20 条窗口的首条（i=21, ts=12100，超出视野上方）：应向上滚动使首条贴紧最顶部（contentY == originY）
        robot_replay::JsonValue seek_21 = robot_replay::JsonValue::MakeObject();
        seek_21.SetField("timestamp_ms", static_cast<int64_t>(12100));
        controller.ExecuteCommand("playback.seek", seek_21);
        QTest::qWait(40);
        const qreal origin_y_at_21 = log_list_view->property("originY").toReal();
        if (std::abs(log_list_view->property("contentY").toReal() - origin_y_at_21) > 1.5) {
            std::cerr << "[FAIL] Seeking above viewport in Follow=ON must pin active row flush to top (contentY=originY)\n";
            return 1;
        }

        // 关闭 Follow：恢复自由滚动，再向前跳转至第 41 条日志（ts=14100）也不得自动滚动
        robot_replay::JsonValue follow_off = robot_replay::JsonValue::MakeObject();
        follow_off.SetField("id", log_renderer_id);
        follow_off.SetField("follow", false);
        controller.ExecuteCommand("renderer.update", follow_off);
        QTest::qWait(40);
        if (!log_list_view->property("interactive").toBool() ||
            scroll_lock->property("enabled").toBool() ||
            !locate_btn->property("enabledState").toBool()) {
            std::cerr << "[FAIL] Follow=OFF must restore interactive free scrolling and enable Locate button\n";
            return 1;
        }
        robot_replay::JsonValue seek_41 = robot_replay::JsonValue::MakeObject();
        seek_41.SetField("timestamp_ms", static_cast<int64_t>(14100));
        controller.ExecuteCommand("playback.seek", seek_41);
        QTest::qWait(40);
        if (std::abs(log_list_view->property("contentY").toReal() -
                     log_list_view->property("originY").toReal()) > 1.5) {
            std::cerr << "[FAIL] Follow=OFF must never auto-scroll when new logs arrive\n";
            return 1;
        }

        // 非 Follow 模式下点击 Locate 按钮：立即将视野滚动定位至当前回放日志位置（不再停留在顶部）
        click_item(locate_btn);
        QTest::qWait(40);
        if (log_list_view->property("contentY").toReal() <=
            log_list_view->property("originY").toReal() + 10.0) {
            std::cerr << "[FAIL] Clicking Locate button in Follow=OFF mode must scroll to current active log\n";
            return 1;
        }

        // 滚回顶部后再重新打开 Follow（当前高亮行在视野下方 Below）：立刻向下滚动贴紧最底部
        log_list_view->setProperty("contentY", log_list_view->property("originY"));
        QTest::qWait(20);
        robot_replay::JsonValue follow_on = robot_replay::JsonValue::MakeObject();
        follow_on.SetField("id", log_renderer_id);
        follow_on.SetField("follow", true);
        controller.ExecuteCommand("renderer.update", follow_on);
        QTest::qWait(40);
        const qreal new_origin_y = log_list_view->property("originY").toReal();
        const qreal new_content_y = log_list_view->property("contentY").toReal();
        const qreal new_content_h = log_list_view->property("contentHeight").toReal();
        if (std::abs((new_content_y + view_h) - (new_origin_y + new_content_h)) > 4.0) {
            std::cerr << "[FAIL] Re-enabling Follow when active row is Below must snap active row to bottom\n";
            return 1;
        }

        // 验证 Tagged 与单 tag 过滤、精确时刻高亮、单步不受过滤影响以及切换 Show Tag 重定位高亮行
        // 当前时刻为 ts=14100（i=41, 41%4==1 -> WARN；Tagged 总数 32 > 20，环形窗口上限为 20；ERROR 总数 10 <= 20）
        robot_replay::JsonValue filter_tagged = robot_replay::JsonValue::MakeObject();
        filter_tagged.SetField("id", log_renderer_id);
        filter_tagged.SetField("tag_filter", "Tagged");
        controller.ExecuteCommand("renderer.update", filter_tagged);
        QTest::qWait(40);
        const QVariantList tagged_logs = view_model.VisibleLogsModel();
        if (tagged_logs.size() != 20) {
            std::cerr << "[FAIL] Expected 20 Tagged logs in fixed 20-row ring buffer (got "
                      << tagged_logs.size() << ")\n";
            return 1;
        }
        TriggerNativeMenuItem(window, QStringLiteral("menuDebugHide"));
        QTest::qWait(20);
        for (const QVariant& tv : tagged_logs) {
            if (tv.toMap().value(QStringLiteral("tag")).toString().isEmpty()) {
                std::cerr << "[FAIL] Tagged filter must exclude untagged log rows\n";
                return 1;
            }
        }

        // 切换到单 tag 过滤 "ERROR"（匹配 fatal，0..41 中 i%4==2 共 10 条）：
        // 因当前时刻 ts=14100 是 WARN 而非 ERROR，故过滤视图中不应有任何行高亮
        robot_replay::JsonValue filter_err = robot_replay::JsonValue::MakeObject();
        filter_err.SetField("id", log_renderer_id);
        filter_err.SetField("tag_filter", "ERROR");
        controller.ExecuteCommand("renderer.update", filter_err);
        QTest::qWait(40);

        const QVariantList err_logs = view_model.VisibleLogsModel();
        bool any_err_highlighted_at_warn_ts = false;
        for (const QVariant& item_v : err_logs) {
            const QVariantMap m = item_v.toMap();
            if (m.value(QStringLiteral("tag")).toString() != QStringLiteral("ERROR")) {
                std::cerr << "[FAIL] Tag Filter 'ERROR' returned non-ERROR log\n";
                return 1;
            }
            if (m.value(QStringLiteral("isCurrent")).toBool()) {
                any_err_highlighted_at_warn_ts = true;
            }
        }
        if (err_logs.size() != 10 || any_err_highlighted_at_warn_ts || !rainbow_toggle->isVisible()) {
            std::cerr << "[FAIL] Expected 10 ERROR logs, zero highlights at WARN ts, and Rainbow toggle visible in single-tag mode (count="
                      << err_logs.size() << ")\n";
            return 1;
        }

        // 单步后退两帧：14100 (WARN) -> 14000 (INFO, i=40) -> 13900 (untagged, i=39) -> 13800 (ERROR, i=38)
        robot_replay::JsonValue step_log_topic = robot_replay::JsonValue::MakeObject();
        step_log_topic.SetField("filter", "/input/system/log");
        controller.ExecuteCommand("playback.set_step_filter", step_log_topic);
        controller.ExecuteCommand("playback.step_prev");
        QTest::qWait(20);
        if (controller.Playback().GetState().current_ts_ms != 14000) {
            std::cerr << "[FAIL] StepPrev must step across full topic regardless of Tag Filter\n";
            return 1;
        }
        controller.ExecuteCommand("playback.step_prev");
        QTest::qWait(20);
        if (controller.Playback().GetState().current_ts_ms != 13900) {
            std::cerr << "[FAIL] StepPrev must step onto untagged log at 13900\n";
            return 1;
        }
        controller.ExecuteCommand("playback.step_prev");
        QTest::qWait(40);
        if (controller.Playback().GetState().current_ts_ms != 13800) {
            std::cerr << "[FAIL] StepPrev should reach ERROR log at 13800\n";
            return 1;
        }
        const QVariantList err_logs_at_13800 = view_model.VisibleLogsModel();
        if (err_logs_at_13800.isEmpty() ||
            !err_logs_at_13800.last().toMap().value(QStringLiteral("isCurrent")).toBool()) {
            std::cerr << "[FAIL] Expected exact-timestamp ERROR log at 13800 to be highlighted\n";
            return 1;
        }

        // 切回 "All" 并关闭 Show Tag：20 条定长环形缓冲立即恢复、隐藏所有胶囊且高亮行重新定位保持可见
        robot_replay::JsonValue back_all = robot_replay::JsonValue::MakeObject();
        back_all.SetField("id", log_renderer_id);
        back_all.SetField("tag_filter", "All");
        back_all.SetField("show_tag", false);
        back_all.SetField("rainbow_colors", false);
        controller.ExecuteCommand("renderer.update", back_all);
        QTest::qWait(40);
        if (view_model.VisibleLogsModel().size() != 20) {
            std::cerr << "[FAIL] Switching Tag Filter back to 'All' must restore full 20-row circular buffer\n";
            return 1;
        }
        auto* hidden_pill = FindItemByObjectName(log_list_view, QStringLiteral("logTagPill"));
        if (hidden_pill != nullptr && hidden_pill->isVisible()) {
            std::cerr << "[FAIL] Turning Show Tag off must hide capsule tag pills\n";
            return 1;
        }

        controller.ExecuteCommand("playback.stop");
        QTest::qWait(30);
        std::filesystem::remove_all(log_test_dir, ec);
    }

    // 15. 验证职责拆分后的 Tooltip（内容展开/基础按钮）与实时三段式状态栏、日志路径双区提示以及模态窗口 4 行底部状态栏
    {
        const QVariantMap catalog = view_model.TooltipsCatalog();
        if (catalog.isEmpty() ||
            !catalog.contains(QStringLiteral("topbar")) ||
            !catalog.contains(QStringLiteral("playback")) ||
            !catalog.contains(QStringLiteral("status")) ||
            !catalog.contains(QStringLiteral("preferences")) ||
            !catalog.contains(QStringLiteral("config"))) {
            std::cerr << "[FAIL] Expected tooltips.json catalog loaded into AppViewModel.tooltipsCatalog\n";
            return 1;
        }

        auto* tip_layer = FindItemByObjectName(window->contentItem(), QStringLiteral("appTooltipLayer"));
        auto* tip_box = FindItemByObjectName(window->contentItem(), QStringLiteral("appTooltipBox"));
        auto* tip_text = FindItemByObjectName(window->contentItem(), QStringLiteral("appTooltipText"));
        auto* status_hint_text = FindItemByObjectName(window->contentItem(), QStringLiteral("statusHintText"));
        auto* status_mid_section = FindItemByObjectName(window->contentItem(), QStringLiteral("statusMiddleSection"));
        if (tip_layer == nullptr || tip_box == nullptr || tip_text == nullptr ||
            status_hint_text == nullptr || status_mid_section == nullptr ||
            tip_layer->isEnabled() || tip_layer->z() < 900) {
            std::cerr << "[FAIL] Main window must mount click-through AppTooltipLayer and 3-zone status bar\n";
            return 1;
        }

        // 15.1 有旁白 Label 的组件（如 Frame 下拉框）不再配置冗余功能性 Tooltip
        auto* frame_drop_check = window->findChild<QQuickItem*>(QStringLiteral("frameDropdown"));
        if (frame_drop_check == nullptr || !frame_drop_check->property("tooltipText").toString().isEmpty()) {
            std::cerr << "[FAIL] Labeled controls like frameDropdown should not carry redundant functional tooltipText\n";
            return 1;
        }

        // 15.2 鼠标悬浮在顶部 Workspace Config 按钮上：0ms 立即在左下角状态栏显示操作提示，550ms 后弹出简洁功能 Tooltip
        auto* cfg_btn = window->findChild<QQuickItem*>(QStringLiteral("workspaceConfigButton"));
        if (cfg_btn == nullptr || cfg_btn->property("tooltipText").toString().isEmpty()) {
            std::cerr << "[FAIL] workspaceConfigButton should have non-empty config-driven tooltipText\n";
            return 1;
        }
        const QPoint cfg_pt = cfg_btn->mapToScene(
            QPointF(cfg_btn->width() * 0.5, cfg_btn->height() * 0.5)).toPoint();
        QTest::mouseMove(window, cfg_pt);
        QTest::qWait(30);
        if (status_hint_text->property("text").toString().isEmpty()) {
            std::cerr << "[FAIL] Left status bar should show real-time operation hint immediately on hover\n";
            return 1;
        }
        QTest::qWait(620);
        if (!tip_box->isVisible() ||
            tip_text->property("text").toString() != cfg_btn->property("tooltipText").toString()) {
            std::cerr << "[FAIL] Hovering over workspaceConfigButton should display tooltip after delay\n";
            return 1;
        }

        // 15.3 渲染器卡片标题栏仅在左下角状态栏显示左/右键操作提示，绝不弹出悬浮气泡
        auto* card_header = FindItemByObjectName(window->contentItem(), QStringLiteral("rendererCardHeader"));
        if (card_header == nullptr) {
            std::cerr << "[FAIL] Could not find rendererCardHeader for status hint test\n";
            return 1;
        }
        const QPoint card_pt = card_header->mapToScene(
            QPointF(card_header->width() * 0.5, card_header->height() * 0.5)).toPoint();
        QTest::mouseMove(window, card_pt);
        QTest::qWait(650);
        if (status_hint_text->property("text").toString().isEmpty() || tip_box->isVisible()) {
            std::cerr << "[FAIL] Renderer card header should show operation hint in status bar only (no floating tooltip)\n";
            return 1;
        }

        // 15.4 日志目录路径下拉框分两区提示：左侧路径区展示完整路径内容 Tooltip，右侧箭头区展示功能性 Tooltip
        auto* dir_drop = window->findChild<QQuickItem*>(QStringLiteral("logDirDropdown"));
        auto* dir_arrow_zone = window->findChild<QQuickItem*>(QStringLiteral("logDirArrowZone"));
        if (dir_drop == nullptr || dir_arrow_zone == nullptr || view_model.LogDirectory().isEmpty()) {
            std::cerr << "[FAIL] Expected logDirDropdown and logDirArrowZone with active log directory\n";
            return 1;
        }
        const QPoint dir_text_pt = dir_drop->mapToScene(
            QPointF(40.0, dir_drop->height() * 0.5)).toPoint();
        QTest::mouseMove(window, dir_text_pt);
        QTest::qWait(650);
        if (!tip_box->isVisible() ||
            tip_text->property("text").toString() != view_model.LogDirectory()) {
            std::cerr << "[FAIL] Hovering left text zone of logDirDropdown must show full log directory path tooltip\n";
            return 1;
        }
        const QPoint dir_arrow_pt = dir_arrow_zone->mapToScene(
            QPointF(dir_arrow_zone->width() * 0.5, dir_arrow_zone->height() * 0.5)).toPoint();
        QTest::mouseMove(window, dir_arrow_pt);
        QTest::qWait(650);
        if (!tip_box->isVisible() ||
            tip_text->property("text").toString() != QStringLiteral("Recent log directories")) {
            std::cerr << "[FAIL] Hovering right arrow zone of logDirDropdown must show functional tooltip\n";
            return 1;
        }

        // 移走鼠标后 Tooltip 与实时状态提示立即清空
        QTest::mouseMove(window, QPoint(4, 4));
        QTest::qWait(40);
        if (tip_box->isVisible() || !status_hint_text->property("text").toString().isEmpty()) {
            std::cerr << "[FAIL] Moving mouse away should hide tooltip and clear status bar hint\n";
            return 1;
        }

        // 15.5 验证偏好设置窗口与参数配置窗口已加宽，且底部 4 行实时状态栏在悬浮时 0ms 更新详细说明
        if (!TriggerNativeMenuItem(window, QStringLiteral("menuPreferences"))) {
            return 1;
        }
        QTest::qWait(50);
        auto* pref_win = window->findChild<QQuickWindow*>(QStringLiteral("settingsWindow"));
        auto* pref_status_text = pref_win != nullptr
                                     ? FindItemByObjectName(pref_win->contentItem(), QStringLiteral("settingsStatusText"))
                                     : nullptr;
        auto* pref_theme_row = pref_win != nullptr
                                   ? FindItemByObjectName(pref_win->contentItem(), QStringLiteral("settingsRowTheme"))
                                   : nullptr;
        if (pref_win == nullptr || pref_status_text == nullptr || pref_theme_row == nullptr ||
            pref_win->width() < 430 || pref_status_text->property("maximumLineCount").toInt() != 3) {
            std::cerr << "[FAIL] SettingsWindow must be widened and include a 3-line bottom status bar\n";
            return 1;
        }
        const QPoint theme_row_pt = pref_theme_row->mapToScene(
            QPointF(24.0, pref_theme_row->height() * 0.5)).toPoint();
        QTest::mouseMove(pref_win, theme_row_pt);
        QTest::qWait(30);
        if (!pref_status_text->property("text").toString().contains(QStringLiteral("appearance"))) {
            std::cerr << "[FAIL] Hovering Theme row in SettingsWindow must immediately update 4-line bottom status bar\n";
            return 1;
        }
        robot_replay::JsonValue close_pref = robot_replay::JsonValue::MakeObject();
        close_pref.SetField("open", false);
        controller.ExecuteCommand("ui.set_settings_window_open", close_pref);
        QTest::qWait(40);

        robot_replay::JsonValue open_cfg = robot_replay::JsonValue::MakeObject();
        open_cfg.SetField("open", true);
        controller.ExecuteCommand("ui.set_config_window_open", open_cfg);
        QTest::qWait(50);
        auto* cfg_modal = window->findChild<QQuickWindow*>(QStringLiteral("configWindow"));
        auto* cfg_status_text = cfg_modal != nullptr
                                    ? FindItemByObjectName(cfg_modal->contentItem(), QStringLiteral("configStatusText"))
                                    : nullptr;
        auto* cfg_feed_row = cfg_modal != nullptr
                                 ? FindItemByObjectName(cfg_modal->contentItem(), QStringLiteral("configItem_simulation_feed_mode"))
                                 : nullptr;
        if (cfg_modal == nullptr || cfg_status_text == nullptr || cfg_feed_row == nullptr ||
            cfg_modal->width() < 450 || cfg_status_text->property("maximumLineCount").toInt() != 3) {
            std::cerr << "[FAIL] ConfigurationWindow must be widened and include a 3-line bottom status bar\n";
            return 1;
        }
        const QPoint feed_row_pt = cfg_feed_row->mapToScene(
            QPointF(24.0, cfg_feed_row->height() * 0.5)).toPoint();
        QTest::mouseMove(cfg_modal, feed_row_pt);
        QTest::qWait(30);
        if (!cfg_status_text->property("text").toString().contains(QStringLiteral("Follow Playback"))) {
            std::cerr << "[FAIL] Hovering Feed Mode row in ConfigurationWindow must immediately update 4-line bottom status bar\n";
            return 1;
        }
        robot_replay::JsonValue close_cfg_end = robot_replay::JsonValue::MakeObject();
        close_cfg_end.SetField("open", false);
        controller.ExecuteCommand("ui.set_config_window_open", close_cfg_end);
        QTest::qWait(40);
    }

    // 16. 验证非等宽字体（状态栏右下角与速度控制器）、可停靠面板独立窗口弹出/关闭/从 View 恢复、以及视口正交/透视投影切换
    {
        // 16.1 状态栏右下角加载/内存信息与速度控制器所有文本均不得使用等宽字体
        auto* status_right_info = FindItemByObjectName(window->contentItem(), QStringLiteral("statusRightInfo"));
        auto* speed_ctrl_check = window->findChild<QQuickItem*>(QStringLiteral("speedController"));
        if (status_right_info == nullptr || speed_ctrl_check == nullptr) {
            std::cerr << "[FAIL] Could not locate statusRightInfo or speedController for font verification\n";
            return 1;
        }
        const QString status_right_font = status_right_info->property("font").value<QFont>().family();
        const QString status_hint_font =
            FindItemByObjectName(window->contentItem(), QStringLiteral("statusHintText"))
                ->property("font").value<QFont>().family();
        if (status_right_font != status_hint_font) {
            std::cerr << "[FAIL] Status bar rightInfo must use non-monospace UI font (got '"
                      << status_right_font.toStdString() << "', expected '"
                      << status_hint_font.toStdString() << "')\n";
            return 1;
        }
        auto* speed_field = speed_ctrl_check->property("speedFieldItem").value<QQuickItem*>();
        if (speed_field == nullptr || speed_field->property("monospace").toBool()) {
            std::cerr << "[FAIL] Speed controller value field must not use monospace font\n";
            return 1;
        }
        auto* speed_metrics_col = speed_ctrl_check->property("actualTextItem").value<QQuickItem*>();
        if (speed_metrics_col == nullptr) {
            std::cerr << "[FAIL] Speed controller actualTextItem missing\n";
            return 1;
        }
        for (QQuickItem* ch : speed_metrics_col->childItems()) {
            const QString f = ch->property("font").value<QFont>().family();
            if (f != status_hint_font) {
                std::cerr << "[FAIL] Speed controller metric text must use non-monospace UI font (got '"
                          << f.toStdString() << "')\n";
                return 1;
            }
        }

        // 16.2 统一可停靠组件 AppPanel（DISPLAYS / LOGS / DEBUG）：
        // - 弹出按钮位于关闭按钮左侧；弹出后窗口标题为 "Displays"，且 BASICS 行最右侧显示 inside 回归停靠按钮；
        // - 点击 inside 按钮可直接回到停靠边栏；关闭独立窗口后再从 View 菜单打开也会默认停靠回边栏
        robot_replay::JsonValue show_left_again = robot_replay::JsonValue::MakeObject();
        show_left_again.SetField("visible", true);
        controller.ExecuteCommand("ui.set_left_panel_visible", show_left_again);
        QTest::qWait(40);

        auto* lp = window->findChild<QQuickItem*>(QStringLiteral("leftPanel"));
        auto* lp_detach = lp != nullptr ? FindItemByObjectName(lp, QStringLiteral("panelDetachButton")) : nullptr;
        auto* lp_close = lp != nullptr ? FindItemByObjectName(lp, QStringLiteral("panelCloseButton")) : nullptr;
        auto* type_field = lp != nullptr ? FindItemByObjectName(lp, QStringLiteral("rendererTypeField")) : nullptr;
        if (lp == nullptr || lp_detach == nullptr || lp_close == nullptr ||
            !lp_detach->isVisible() || lp_detach->x() >= lp_close->x() ||
            lp->property("title").toString() != QStringLiteral("DISPLAYS")) {
            std::cerr << "[FAIL] Displays AppPanel must have title 'DISPLAYS' and detach button to the left of close button\n";
            return 1;
        }
        if (type_field == nullptr || !type_field->property("readOnly").toBool()) {
            std::cerr << "[FAIL] Every renderer card must have a read-only rendererTypeField as its first row\n";
            return 1;
        }

        click_item(lp_detach);
        QTest::qWait(60);

        auto* detached_layers_win = lp->property("detachedWindowItem").value<QQuickWindow*>();
        if (detached_layers_win == nullptr || !detached_layers_win->isVisible() ||
            lp->isVisible() ||
            detached_layers_win->title() != QStringLiteral("Displays") ||
            detached_layers_win->modality() != Qt::NonModal ||
            (detached_layers_win->flags() & Qt::WindowMinMaxButtonsHint) != Qt::WindowMinMaxButtonsHint ||
            (detached_layers_win->flags() & Qt::WindowCloseButtonHint) != Qt::WindowCloseButtonHint) {
            std::cerr << "[FAIL] Detaching DISPLAYS must hide docked panel and open non-modal system-title window 'Displays' with min/max/close\n";
            return 1;
        }

        // 验证独立 Displays 窗口带有 3 行状态栏且可通过 View -> Displays -> Status Bar 独立开关
        auto* displays_status_bar = FindItemByObjectName(
            detached_layers_win->contentItem(), QStringLiteral("detachedPanelStatusBar"));
        auto* displays_status_text = FindItemByObjectName(
            detached_layers_win->contentItem(), QStringLiteral("detachedPanelStatusText"));
        if (displays_status_bar == nullptr || !displays_status_bar->isVisible() ||
            displays_status_text == nullptr ||
            displays_status_text->property("maximumLineCount").toInt() != 3) {
            std::cerr << "[FAIL] Detached Displays window must include a visible 3-line bottom status bar\n";
            return 1;
        }
        if (!TriggerNativeMenuItem(window, QStringLiteral("menuDisplaysStatusBar")) ||
            displays_status_bar->isVisible()) {
            std::cerr << "[FAIL] Toggling View -> Displays -> Status Bar should hide detached window status bar\n";
            return 1;
        }
        if (!TriggerNativeMenuItem(window, QStringLiteral("menuDisplaysStatusBar")) ||
            !displays_status_bar->isVisible()) {
            std::cerr << "[FAIL] Re-toggling View -> Displays -> Status Bar should restore detached window status bar\n";
            return 1;
        }

        // 验证 View -> Displays 二级菜单统一命名为 Dock Window / Float Window，且不再显示窗口内 inside 按钮
        QObject* disp_dock_item = window->findChild<QObject*>(QStringLiteral("menuDisplaysSidebar"));
        QObject* disp_float_item = window->findChild<QObject*>(QStringLiteral("menuDisplaysWindow"));
        if (disp_dock_item == nullptr || disp_float_item == nullptr ||
            disp_dock_item->property("text").toString() != QStringLiteral("Dock Window") ||
            disp_float_item->property("text").toString() != QStringLiteral("Float Window")) {
            std::cerr << "[FAIL] View -> Displays submenu must use 'Dock Window' and 'Float Window'\n";
            return 1;
        }
        if (FindItemByObjectName(detached_layers_win->contentItem(), QStringLiteral("displaysDockInButton")) != nullptr) {
            std::cerr << "[FAIL] Detached Displays window must NOT contain removed inside button\n";
            return 1;
        }

        // 验证独立 Displays 窗口注册了原生系统标题栏右键菜单（Minimize / Maximize / Close / Dock Window），
        // 且触发 Dock Window 后应直接回归停靠状态
        const QStringList disp_tb_items = view_model.floatingWindowTitlebarMenuItems(detached_layers_win);
        if (disp_tb_items != QStringList{QStringLiteral("Minimize"),
                                         QStringLiteral("Maximize"),
                                         QStringLiteral("Close"),
                                         QStringLiteral("Dock Window")}) {
            std::cerr << "[FAIL] Detached Displays window must register native titlebar menu [Minimize, Maximize, Close, Dock Window]\n";
            return 1;
        }
        if (!view_model.triggerFloatingWindowTitlebarDock(detached_layers_win)) {
            std::cerr << "[FAIL] Triggering titlebar Dock Window on Displays failed\n";
            return 1;
        }
        QTest::qWait(50);
        if (detached_layers_win->isVisible() || !lp->isVisible() || lp->property("detached").toBool()) {
            std::cerr << "[FAIL] Triggering Dock Window from native titlebar menu must dock Displays back to sidebar\n";
            return 1;
        }

        // 再次弹出并直接关闭独立窗口：关闭后应隐藏面板并复位 detached，再从 View -> Displays -> Sidebar 打开应恢复停靠
        click_item(lp_detach);
        QTest::qWait(50);
        detached_layers_win->close();
        QTest::qWait(50);
        if (detached_layers_win->isVisible() || controller.GetState().left_panel_visible ||
            lp->property("detached").toBool()) {
            std::cerr << "[FAIL] Closing detached panel window should hide panel and reset detached flag\n";
            return 1;
        }

        if (!TriggerNativeMenuItem(window, QStringLiteral("menuDisplaysSidebar"))) {
            return 1;
        }
        QTest::qWait(40);
        if (!controller.GetState().left_panel_visible || !lp->isVisible() || detached_layers_win->isVisible()) {
            std::cerr << "[FAIL] Reopening closed detached panel from View -> Displays -> Sidebar must dock it back\n";
            return 1;
        }

        // 16.2.5 验证多 LogView 停靠等分、动态 View -> Logs - <name> 菜单、独立窗口标题 "Logs - <name>" 与 Window 菜单窗口列表
        {
            // 先确保第一个 LogView 启用，再新增第二个 LogView 并同时打开 Debug，三者在右侧停靠栏应上下 3 等分
            std::string first_log_id;
            for (const auto& r : controller.GetState().renderers) {
                if (r && r->Kind() == robot_replay::RendererKind::LogView) {
                    first_log_id = r->id;
                    break;
                }
            }
            robot_replay::JsonValue en_first = robot_replay::JsonValue::MakeObject();
            en_first.SetField("id", first_log_id);
            en_first.SetField("enabled", true);
            controller.ExecuteCommand("renderer.update", en_first);

            robot_replay::JsonValue add_log2 = robot_replay::JsonValue::MakeObject();
            add_log2.SetField("kind", "log_view");
            add_log2.SetField("name", "Planner Log");
            add_log2.SetField("topic", "/input/system/log");
            const auto add_log2_res = controller.ExecuteCommand("renderer.add", add_log2);
            if (!add_log2_res.ok) {
                std::cerr << "[FAIL] Adding second LogView renderer failed\n";
                return 1;
            }
            const std::string second_log_id = *add_log2_res.data.FindField("id")->AsString();
            TriggerNativeMenuItem(window, QStringLiteral("menuDebugSidebar"));
            QTest::qWait(60);

            auto* log_panel_1 = FindItemByObjectName(window->contentItem(), QStringLiteral("logPanel"));
            auto* log_panel_2 = FindItemByObjectName(
                window->contentItem(), QStringLiteral("logPanel_") + QString::fromStdString(second_log_id));
            auto* dbg_panel = window->findChild<QQuickItem*>(QStringLiteral("debugPanel"));
            if (log_panel_1 == nullptr || log_panel_2 == nullptr || dbg_panel == nullptr ||
                !log_panel_1->isVisible() || !log_panel_2->isVisible() || !dbg_panel->isVisible() ||
                dbg_panel->property("title").toString() != QStringLiteral("DEBUG") ||
                std::abs(log_panel_1->height() - log_panel_2->height()) > 3.0 ||
                std::abs(log_panel_2->height() - dbg_panel->height()) > 3.0) {
                std::cerr << "[FAIL] Two docked Logs + Debug must split right sidebar height equally (h1="
                          << (log_panel_1 ? log_panel_1->height() : -1) << ", h2="
                          << (log_panel_2 ? log_panel_2->height() : -1) << ", hDbg="
                          << (dbg_panel ? dbg_panel->height() : -1) << ")\n";
                return 1;
            }

            // 验证动态 View -> Logs - Planner Log 二级菜单存在，且选择 Window 后独立窗口标题为 "Logs - Planner Log"
            QObject* log2_menu = window->findChild<QObject*>(
                QStringLiteral("menuViewLog_") + QString::fromStdString(second_log_id));
            if (log2_menu == nullptr ||
                log2_menu->property("title").toString() != QStringLiteral("Logs - Planner Log")) {
                std::cerr << "[FAIL] Dynamic View submenu 'Logs - Planner Log' missing or wrong title\n";
                return 1;
            }

            if (!TriggerNativeMenuItem(
                    window, QStringLiteral("menuLogWindow_") + QString::fromStdString(second_log_id))) {
                return 1;
            }
            QTest::qWait(60);

            auto* log2_win = log_panel_2->property("detachedWindowItem").value<QQuickWindow*>();
            if (log2_win == nullptr || !log2_win->isVisible() ||
                log2_win->title() != QStringLiteral("Logs - Planner Log")) {
                std::cerr << "[FAIL] Detached second LogView window must be visible with title 'Logs - Planner Log'\n";
                return 1;
            }
            if (FindItemByObjectName(log2_win->contentItem(), QStringLiteral("logsDockInButton")) != nullptr) {
                std::cerr << "[FAIL] Detached Logs window must NOT contain removed inside button\n";
                return 1;
            }
            const QStringList log2_tb_items = view_model.floatingWindowTitlebarMenuItems(log2_win);
            if (log2_tb_items != QStringList{QStringLiteral("Minimize"),
                                             QStringLiteral("Maximize"),
                                             QStringLiteral("Close"),
                                             QStringLiteral("Dock Window")}) {
                std::cerr << "[FAIL] Detached Logs window must register native titlebar menu [Minimize, Maximize, Close, Dock Window]\n";
                return 1;
            }

            // 验证独立 Logs 窗口在开启底部 3 行状态栏时，高亮行严格位于状态栏之上（无遮挡），且仍遵循最小滚动距离规则
            auto* log2_status = FindItemByObjectName(log2_win->contentItem(), QStringLiteral("detachedPanelStatusBar"));
            auto* log2_list = FindItemByObjectName(log2_win->contentItem(), QStringLiteral("logListView"));
            if (log2_status == nullptr || log2_list == nullptr || !log2_status->isVisible()) {
                std::cerr << "[FAIL] Detached Logs window must expose visible 3-line status bar and logListView\n";
                return 1;
            }
            const double log2_list_bottom =
                log2_list->mapToScene(QPointF(0, log2_list->height())).y();
            const double log2_status_top = log2_status->mapToScene(QPointF(0, 0)).y();
            if (log2_list_bottom > log2_status_top + 0.5) {
                std::cerr << "[FAIL] Detached logListView bottom must stay strictly above 3-line status bar ("
                          << log2_list_bottom << " > " << log2_status_top << ")\n";
                return 1;
            }

            // 验证窗口内状态栏可由 View -> Logs - Planner Log -> Status Bar 独立切换且列表可视区同步扩展
            const double log2_height_with_sb = log2_list->height();
            if (!TriggerNativeMenuItem(
                    window, QStringLiteral("menuLogStatusBar_") + QString::fromStdString(second_log_id))) {
                return 1;
            }
            QTest::qWait(40);
            if (log2_status->isVisible() || log2_list->height() <= log2_height_with_sb + 40.0) {
                std::cerr << "[FAIL] Toggling Logs Status Bar off must hide it and expand logListView height\n";
                return 1;
            }
            if (!TriggerNativeMenuItem(
                    window, QStringLiteral("menuLogStatusBar_") + QString::fromStdString(second_log_id))) {
                return 1;
            }
            QTest::qWait(40);

            // 验证 Window 菜单包含核心窗口管理项、主窗口项与动态独立窗口项，且点击切换活动窗口时对勾正确同步
            QObject* win_min = window->findChild<QObject*>(QStringLiteral("menuWindowMinimize"));
            QObject* win_zoom = window->findChild<QObject*>(QStringLiteral("menuWindowZoom"));
            QObject* win_fs = window->findChild<QObject*>(QStringLiteral("menuWindowFullScreen"));
            QObject* win_bring = window->findChild<QObject*>(QStringLiteral("menuWindowBringAllToFront"));
            QObject* win_main_item = window->findChild<QObject*>(QStringLiteral("menuWindowItemMain"));
            QObject* win_log2_item = window->findChild<QObject*>(
                QStringLiteral("menuWindowItem_log_") + QString::fromStdString(second_log_id));
            if (win_min == nullptr || win_zoom == nullptr || win_fs == nullptr ||
                win_bring == nullptr || win_main_item == nullptr || win_log2_item == nullptr ||
                win_log2_item->property("text").toString() != QStringLiteral("Logs - Planner Log")) {
                std::cerr << "[FAIL] Window menu must list Minimize, Zoom, Full Screen, Bring All to Front, Robot Replay, and Logs - Planner Log\n";
                return 1;
            }

            TriggerNativeMenuItem(
                window, QStringLiteral("menuWindowItem_log_") + QString::fromStdString(second_log_id));
            QTest::qWait(40);
            if (!win_log2_item->property("checked").toBool() ||
                win_main_item->property("checked").toBool()) {
                std::cerr << "[FAIL] Selecting 'Logs - Planner Log' in Window menu must check it as active window\n";
                return 1;
            }

            TriggerNativeMenuItem(window, QStringLiteral("menuWindowItemMain"));
            QTest::qWait(40);
            if (!win_main_item->property("checked").toBool() ||
                win_log2_item->property("checked").toBool()) {
                std::cerr << "[FAIL] Selecting 'Robot Replay' in Window menu must check main window as active\n";
                return 1;
            }

            // 验证 Debug 浮动窗口同样具备系统标题栏右键菜单（Minimize / Maximize / Close / Dock Window）且无旧版 inside 按钮
            if (!TriggerNativeMenuItem(window, QStringLiteral("menuDebugWindow"))) {
                return 1;
            }
            QTest::qWait(50);
            auto* dbg_win = dbg_panel->property("detachedWindowItem").value<QQuickWindow*>();
            if (dbg_win == nullptr || !dbg_win->isVisible() ||
                FindItemByObjectName(dbg_win->contentItem(), QStringLiteral("debugDockInButton")) != nullptr ||
                view_model.floatingWindowTitlebarMenuItems(dbg_win) !=
                    QStringList{QStringLiteral("Minimize"),
                                QStringLiteral("Maximize"),
                                QStringLiteral("Close"),
                                QStringLiteral("Dock Window")}) {
                std::cerr << "[FAIL] Floating Debug window must register native titlebar menu and omit removed inside button\n";
                return 1;
            }
            if (!view_model.triggerFloatingWindowTitlebarDock(dbg_win)) {
                return 1;
            }
            QTest::qWait(50);
            if (dbg_win->isVisible() || !dbg_panel->isVisible()) {
                std::cerr << "[FAIL] Triggering Dock Window on floating Debug titlebar menu must re-dock Debug\n";
                return 1;
            }

            // 清理临时新增的第二个 LogView 并关闭 Debug/第一个 LogView 恢复干净状态
            robot_replay::JsonValue rm_log2 = robot_replay::JsonValue::MakeObject();
            rm_log2.SetField("id", second_log_id);
            controller.ExecuteCommand("renderer.remove", rm_log2);
            robot_replay::JsonValue dis_first = robot_replay::JsonValue::MakeObject();
            dis_first.SetField("id", first_log_id);
            dis_first.SetField("enabled", false);
            controller.ExecuteCommand("renderer.update", dis_first);
            TriggerNativeMenuItem(window, QStringLiteral("menuDebugHide"));
            QTest::qWait(40);
        }

        // 16.3 验证视口右上角等宽纵向排列的 Persp / Top / Side 按钮：
        // 切换浏览模式不触发 Reset View 也不标脏工作区；发生真实相机移动后 Reset View 显示在右下角
        controller.ExecuteCommand("workspace.save_layout");
        QTest::qWait(30);

        auto* persp_btn = window->findChild<QQuickItem*>(QStringLiteral("perspViewButton"));
        auto* top_btn = window->findChild<QQuickItem*>(QStringLiteral("topViewButton"));
        auto* side_btn = window->findChild<QQuickItem*>(QStringLiteral("sideViewButton"));
        auto* reset_view_btn = window->findChild<QQuickItem*>(QStringLiteral("resetViewButton"));
        if (persp_btn == nullptr || top_btn == nullptr || side_btn == nullptr || reset_view_btn == nullptr ||
            !persp_btn->isVisible() || !top_btn->isVisible() || !side_btn->isVisible()) {
            std::cerr << "[FAIL] Viewport must display visible Persp, Top, and Side projection buttons\n";
            return 1;
        }
        if (std::abs(persp_btn->width() - top_btn->width()) > 0.5 ||
            std::abs(top_btn->width() - side_btn->width()) > 0.5 ||
            top_btn->mapToScene(QPointF(0, 0)).y() <= persp_btn->mapToScene(QPointF(0, 0)).y() ||
            side_btn->mapToScene(QPointF(0, 0)).y() <= top_btn->mapToScene(QPointF(0, 0)).y()) {
            std::cerr << "[FAIL] Persp, Top, and Side buttons must have equal width and be stacked vertically top-to-bottom\n";
            return 1;
        }

        const double yaw_before = controller.GetState().camera.yaw_deg;
        const double pitch_before = controller.GetState().camera.pitch_deg;
        const double dist_before = controller.GetState().camera.distance;

        click_item(top_btn);
        if (controller.GetState().camera.view_mode != robot_replay::CameraViewMode::TopOrtho ||
            !top_btn->property("active").toBool() ||
            controller.GetState().workspace_modified ||
            reset_view_btn->isVisible() ||
            std::abs(controller.GetState().camera.yaw_deg - yaw_before) > 1e-4 ||
            std::abs(controller.GetState().camera.distance - dist_before) > 1e-4) {
            std::cerr << "[FAIL] Clicking Top must switch to top_ortho without marking modified or showing Reset View\n";
            return 1;
        }

        click_item(side_btn);
        if (controller.GetState().camera.view_mode != robot_replay::CameraViewMode::SideOrtho ||
            !side_btn->property("active").toBool() ||
            controller.GetState().workspace_modified ||
            reset_view_btn->isVisible() ||
            std::abs(controller.GetState().camera.yaw_deg - yaw_before) > 1e-4 ||
            std::abs(controller.GetState().camera.distance - dist_before) > 1e-4) {
            std::cerr << "[FAIL] Clicking Side must switch to side_ortho without marking modified or showing Reset View\n";
            return 1;
        }

        // 真实移动相机后，Reset View 应显示在视口右下角（明显低于右上角的 Side 按钮）
        robot_replay::JsonValue move_cam = robot_replay::JsonValue::MakeObject();
        move_cam.SetField("yaw_deg", yaw_before + 18.0);
        controller.ExecuteCommand("viewport.set_camera", move_cam);
        QTest::qWait(30);
        if (!reset_view_btn->isVisible() ||
            reset_view_btn->mapToScene(QPointF(0, 0)).y() <= side_btn->mapToScene(QPointF(0, 0)).y() + 100.0) {
            std::cerr << "[FAIL] Reset View button must appear in bottom-right corner after camera movement\n";
            return 1;
        }

        click_item(persp_btn);
        if (controller.GetState().camera.view_mode != robot_replay::CameraViewMode::Perspective ||
            !persp_btn->property("active").toBool() ||
            std::abs(controller.GetState().camera.pitch_deg - pitch_before) > 1e-4) {
            std::cerr << "[FAIL] Clicking Persp button must restore perspective projection and original pitch\n";
            return 1;
        }

        // 16.4 验证 Tooltip 圆角矩形样式
        auto* tip_box_radius = FindItemByObjectName(window->contentItem(), QStringLiteral("appTooltipBox"));
        if (tip_box_radius == nullptr || tip_box_radius->property("radius").toReal() < 5.0) {
            std::cerr << "[FAIL] Tooltip box must use a rounded rectangle (radius >= 5)\n";
            return 1;
        }
    }

    // 17. 验证 Robot Replay 菜单下的简洁 About / Quit 菜单项存在，且关闭主窗口时直接触发应用退出（Qt.quit）
    QObject* menu_about = window->findChild<QObject*>(QStringLiteral("menuAbout"));
    QObject* menu_quit = window->findChild<QObject*>(QStringLiteral("menuQuit"));
    if (menu_about == nullptr || menu_quit == nullptr ||
        menu_about->property("text").toString() != QStringLiteral("About") ||
        menu_quit->property("text").toString() != QStringLiteral("Quit")) {
        std::cerr << "[FAIL] Robot Replay menu should have concise 'About' and 'Quit' items\n";
        return 1;
    }

    robot_replay::JsonValue disable_prompt = robot_replay::JsonValue::MakeObject();
    disable_prompt.SetField("enabled", false);
    controller.ExecuteCommand("ui.set_confirm_unsaved_workspace", disable_prompt);
    QTest::qWait(20);

    bool quit_emitted = false;
    QObject::connect(&view_model, &robot_replay::AppViewModel::applicationExitRequested, &app, [&quit_emitted]() {
        quit_emitted = true;
    });
    window->close();
    QTest::qWait(40);
    if (!quit_emitted) {
        std::cerr << "[FAIL] Closing main window must immediately trigger applicationExitRequested\n";
        return 1;
    }

    std::cout << "All ui_menu_test checks passed.\n";
    return 0;
}
