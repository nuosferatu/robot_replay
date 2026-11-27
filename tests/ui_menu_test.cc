#include <cmath>
#include <iostream>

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

    // 2. 验证原生 View 菜单下三项开关及其勾选态单向绑定
    if (!TriggerNativeMenuItem(window, QStringLiteral("menuToggleSidebar")) ||
        controller.GetState().left_panel_visible) {
        std::cerr << "[FAIL] Native View -> Left Sidebar did not toggle left panel\n";
        return 1;
    }

    if (!TriggerNativeMenuItem(window, QStringLiteral("menuToggleStatusBar")) ||
        controller.GetState().status_bar_visible) {
        std::cerr << "[FAIL] Native View -> Status Bar did not toggle status bar\n";
        return 1;
    }

    if (!TriggerNativeMenuItem(window, QStringLiteral("menuToggleDebugPanel")) ||
        !controller.GetState().debug_panel_visible) {
        std::cerr << "[FAIL] Native View -> Debug & Probe Panel did not toggle debug panel\n";
        return 1;
    }

    // 3. 验证通过 AI 命令修改状态后，原生菜单勾选标记依然保持同步
    robot_replay::JsonValue show_sidebar = robot_replay::JsonValue::MakeObject();
    show_sidebar.SetField("visible", true);
    controller.ExecuteCommand("ui.set_left_panel_visible", show_sidebar);
    QTest::qWait(30);

    QObject* sidebar_item = window->findChild<QObject*>(QStringLiteral("menuToggleSidebar"));
    if (sidebar_item == nullptr || !sidebar_item->property("checked").toBool()) {
        std::cerr << "[FAIL] Native menu checked state lost sync with AppController\n";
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

    // 5. 验证 Save View 与 Reset View 联动逻辑：
    // 默认视角时均隐藏 -> 偏离后同时出现 -> 点击 Reset View 复位并双双隐藏 ->
    // 再次偏离后点击 Save View 保存为新默认视角并双双隐藏 -> 偏离后再点 Reset View 回到新默认视角
    auto* save_btn = window->findChild<QQuickItem*>(QStringLiteral("saveViewButton"));
    auto* reset_btn = window->findChild<QQuickItem*>(QStringLiteral("resetViewButton"));
    if (save_btn == nullptr || reset_btn == nullptr) {
        std::cerr << "[FAIL] Could not find saveViewButton or resetViewButton inside viewport\n";
        return 1;
    }
    if (save_btn->isVisible() || reset_btn->isVisible()) {
        std::cerr << "[FAIL] Save View and Reset View should be hidden at default camera view\n";
        return 1;
    }

    robot_replay::JsonValue cam_args = robot_replay::JsonValue::MakeObject();
    cam_args.SetField("yaw_deg", 25.0);
    controller.ExecuteCommand("viewport.set_camera", cam_args);
    QTest::qWait(40);

    if (!save_btn->isVisible() || !reset_btn->isVisible()) {
        std::cerr << "[FAIL] Both Save View and Reset View should appear when camera is modified\n";
        return 1;
    }

    if (!ClickText(window, QStringLiteral("Reset View"))) {
        return 1;
    }
    if (controller.GetState().IsCameraModified() || save_btn->isVisible() || reset_btn->isVisible()) {
        std::cerr << "[FAIL] Clicking Reset View did not restore default camera or hide buttons\n";
        return 1;
    }

    // 偏离后点击 Save View，将 40 度视角设为新的默认视角，两按钮立即消失
    cam_args.SetField("yaw_deg", 40.0);
    controller.ExecuteCommand("viewport.set_camera", cam_args);
    QTest::qWait(40);
    if (!save_btn->isVisible() || !reset_btn->isVisible()) {
        std::cerr << "[FAIL] Save/Reset buttons should reappear after moving camera again\n";
        return 1;
    }
    if (!ClickText(window, QStringLiteral("Save View"))) {
        return 1;
    }
    if (controller.GetState().IsCameraModified() ||
        std::abs(controller.GetState().default_camera.yaw_deg - 40.0) > 1e-4 ||
        save_btn->isVisible() || reset_btn->isVisible()) {
        std::cerr << "[FAIL] Clicking Save View should save new default view and hide both buttons\n";
        return 1;
    }

    // 再次偏离至 65 度后点击 Reset View，应回到刚保存的 40 度新默认视角
    cam_args.SetField("yaw_deg", 65.0);
    controller.ExecuteCommand("viewport.set_camera", cam_args);
    QTest::qWait(40);
    if (!ClickText(window, QStringLiteral("Reset View"))) {
        return 1;
    }
    if (std::abs(controller.GetState().camera.yaw_deg - 40.0) > 1e-4 ||
        save_btn->isVisible() || reset_btn->isVisible()) {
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

    // 7. 验证速度控制器：最小档禁减号、最大档禁加号、Max 禁加减且取消后恢复原档位
    auto* dec_btn = window->findChild<QQuickItem*>(QStringLiteral("speedDecButton"));
    auto* inc_btn = window->findChild<QQuickItem*>(QStringLiteral("speedIncButton"));
    auto* max_btn = window->findChild<QQuickItem*>(QStringLiteral("speedMaxButton"));
    if (dec_btn == nullptr || inc_btn == nullptr || max_btn == nullptr) {
        std::cerr << "[FAIL] Could not find speed controller buttons\n";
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

    const bool grid_expanded_before = controller.GetState().renderers.front().expanded;
    if (!ClickText(window, QStringLiteral("Grid"))) {
        return 1;
    }
    if (controller.GetState().renderers.front().expanded == grid_expanded_before) {
        std::cerr << "[FAIL] Clicking renderer header title should toggle expanded state\n";
        return 1;
    }

    std::cout << "All ui_menu_test checks passed.\n";
    return 0;
}
