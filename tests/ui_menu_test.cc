#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

#include <QClipboard>
#include <QCloseEvent>
#include <QGuiApplication>
#include <QImage>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <QtQml>

#include "app/app_view_model.h"
#include "app/platform_window.h"
#include "app/track_timeline_item.h"
#include "core/parsers/builtin_parsers.h"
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

bool ClickQmlItem(QQuickWindow* window, QQuickItem* item) {
    if (window == nullptr || item == nullptr) {
        return false;
    }
    const QPoint pt = item->mapToScene(
        QPointF(item->width() * 0.5, item->height() * 0.5)).toPoint();
    QTest::mouseMove(window, pt);
    QTest::qWait(15);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, pt);
    QTest::qWait(35);
    return true;
}

bool ItemContainsText(QQuickItem* root, const QString& text) {
    if (root == nullptr) {
        return false;
    }
    if (root->property("text").toString() == text) {
        return true;
    }
    for (QQuickItem* child : root->childItems()) {
        if (ItemContainsText(child, text)) {
            return true;
        }
    }
    return false;
}

void CollectItemsByObjectName(QQuickItem* root, const QString& name, std::vector<QQuickItem*>* out) {
    if (root == nullptr) {
        return;
    }
    if (root->objectName() == name) {
        out->push_back(root);
    }
    for (QQuickItem* child : root->childItems()) {
        CollectItemsByObjectName(child, name, out);
    }
}

// 通过 Debug 面板顶部下拉列表切换调试信息标签页：展开下拉 -> 点击对应文字的弹出条目
bool SelectDebugTab(QQuickWindow* window, const QString& label) {
    auto* dropdown = FindItemByObjectName(window->contentItem(), QStringLiteral("debugTabsDropdown"));
    auto* popup = window->findChild<QQuickItem*>(QStringLiteral("framePopupMenu"));
    if (dropdown == nullptr || popup == nullptr) {
        std::cerr << "[FAIL] Could not find debugTabsDropdown or framePopupMenu\n";
        return false;
    }
    ClickQmlItem(window, dropdown);
    if (!popup->isVisible()) {
        std::cerr << "[FAIL] Clicking debugTabsDropdown should open popup\n";
        return false;
    }
    std::vector<QQuickItem*> rows;
    CollectItemsByObjectName(popup, QStringLiteral("popupMenuItemRow"), &rows);
    for (QQuickItem* row : rows) {
        if (row->isVisible() && ItemContainsText(row, label)) {
            ClickQmlItem(window, row);
            return !popup->isVisible();
        }
    }
    std::cerr << "[FAIL] Could not find debug tab popup row: " << label.toStdString() << "\n";
    return false;
}

bool VerifyCustomWindowTitleBarHidden(QQuickWindow* win, const char* name) {
    if (win == nullptr || !win->isVisible()) {
        std::cerr << "[FAIL] " << name << " must be visible for native window check\n";
        return false;
    }
    if ((win->flags() & Qt::FramelessWindowHint) != 0 ||
        (win->flags() & Qt::CustomizeWindowHint) != 0) {
        std::cerr << "[FAIL] " << name << " must use standard native window flags without Frameless/CustomizeWindowHint\n";
        return false;
    }
    if (FindItemByObjectName(win->contentItem(), QStringLiteral("windowTitleBar")) != nullptr ||
        FindItemByObjectName(win->contentItem(), QStringLiteral("windowOuterBorder")) != nullptr) {
        std::cerr << "[FAIL] " << name << " must NOT contain removed custom windowTitleBar or windowOuterBorder\n";
        return false;
    }
    return true;
}

bool VerifyDockedPanelHeaderNoRightClick(QQuickWindow* win, QQuickItem* panel, const char* name) {
    if (win == nullptr || panel == nullptr || !panel->isVisible()) {
        std::cerr << "[FAIL] " << name << " must be visible for docked titlebar right-click check\n";
        return false;
    }
    auto* hdr = FindItemByObjectName(panel, QStringLiteral("panelHeaderBar"));
    if (hdr == nullptr || !hdr->isVisible()) {
        std::cerr << "[FAIL] " << name << " missing visible panelHeaderBar\n";
        return false;
    }
    const QPoint pts[2] = {
        hdr->mapToScene(QPointF(hdr->width() * 0.5, hdr->height() * 0.5)).toPoint(),
        hdr->mapToScene(QPointF(hdr->width() * 0.35, hdr->height() * 0.5)).toPoint()
    };
    for (const QPoint& pt : pts) {
        QTest::mouseClick(win, Qt::RightButton, Qt::NoModifier, pt);
        QTest::qWait(30);
        if (win->property("popupOpen").toBool() ||
            FindItemByObjectName(win->contentItem(), QStringLiteral("titleBarContextMenu")) != nullptr ||
            FindTextCenterInWindow(win->contentItem(), QStringLiteral("Float Window")).x() >= 0 ||
            FindTextCenterInWindow(win->contentItem(), QStringLiteral("浮动窗口")).x() >= 0) {
            std::cerr << "[FAIL] Right-clicking docked " << name << " custom titlebar must NOT open any context menu\n";
            return false;
        }
    }
    return true;
}

QVariantMap FindQmlMenuItemData(QQuickWindow* window,
                                const QString& menu_id,
                                const QString& item_id) {
    (void)window;
    const QVariantList menus = robot_replay::GetNativeMenuBarModel();
    for (const QVariant& mv : menus) {
        const QVariantMap menu = mv.toMap();
        if (menu.value(QStringLiteral("id")).toString() != menu_id) {
            continue;
        }
        const QVariantList items = menu.value(QStringLiteral("items")).toList();
        for (const QVariant& iv : items) {
            const QVariantMap item = iv.toMap();
            if (item.value(QStringLiteral("id")).toString() == item_id) {
                return item;
            }
            const QVariantList sub = item.value(QStringLiteral("submenu")).toList();
            for (const QVariant& sv : sub) {
                const QVariantMap sub_item = sv.toMap();
                if (sub_item.value(QStringLiteral("id")).toString() == item_id) {
                    return sub_item;
                }
            }
        }
    }
    return {};
}

QVariantList FindNativeMenuItems(const QString& menu_id) {
    const QVariantList menus = robot_replay::GetNativeMenuBarModel();
    for (const QVariant& mv : menus) {
        const QVariantMap menu = mv.toMap();
        if (menu.value(QStringLiteral("id")).toString() == menu_id) {
            return menu.value(QStringLiteral("items")).toList();
        }
    }
    return {};
}

bool ClickQmlMenuItem(QQuickWindow* window, const QString& menu_id, const QString& item_id) {
    const QVariantMap item = FindQmlMenuItemData(window, menu_id, item_id);
    if (item.isEmpty()) {
        std::cerr << "[FAIL] Could not find native menu item: " << menu_id.toStdString()
                  << " -> " << item_id.toStdString() << "\n";
        return false;
    }
    if (!robot_replay::TriggerNativeMenuItem(item_id)) {
        std::cerr << "[FAIL] Native menu item is disabled or failed to trigger: "
                  << item_id.toStdString() << "\n";
        return false;
    }
    QTest::qWait(25);
    return true;
}

}  // namespace

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);

    robot_replay::AppController controller;
    robot_replay::AppViewModel view_model(controller);

    qmlRegisterType<robot_replay::GlViewportItem>(
        "RobotReplay.Render", 1, 0, "GlViewport");
    qmlRegisterType<robot_replay::TrackTimelineItem>(
        "RobotReplay.App", 1, 0, "TrackTimelineView");
    qmlRegisterType<robot_replay::TrackMinimapItem>(
        "RobotReplay.App", 1, 0, "TrackMinimapView");
    qmlRegisterType<robot_replay::TrackRulerItem>(
        "RobotReplay.App", 1, 0, "TrackRulerView");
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

    bool only_tracks = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--only-tracks") {
            only_tracks = true;
        }
    }
    if (!only_tracks) {

    // 1. 验证统一 QML 菜单 Preferences... 可以打开模态偏好设置窗口，且模态期间拦截主窗口点击
    if (!ClickQmlMenuItem(window, QStringLiteral("app"), QStringLiteral("app_preferences")) ||
        !controller.GetState().settings_window_open) {
        std::cerr << "[FAIL] QML Preferences menu item did not open settings window\n";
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

    // 2. 验证统一 QML View 菜单下 Displays Panel / Debug Panel 开关及其勾选态单向绑定（状态栏永久默认开启，不再提供开关）
    if (!ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_displays")) ||
        controller.GetState().left_panel_visible) {
        std::cerr << "[FAIL] View -> Displays Panel toggle did not hide displays panel\n";
        return 1;
    }

    if (!ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_debug")) ||
        !controller.GetState().debug_panel_visible) {
        std::cerr << "[FAIL] View -> Debug Panel toggle did not show debug panel\n";
        return 1;
    }

    // 3. 验证通过 AI 命令修改状态后，QML 菜单勾选标记依然保持同步
    robot_replay::JsonValue show_sidebar = robot_replay::JsonValue::MakeObject();
    show_sidebar.SetField("visible", true);
    controller.ExecuteCommand("ui.set_left_panel_visible", show_sidebar);
    QTest::qWait(30);

    const QVariantMap displays_toggle_data =
        FindQmlMenuItemData(window, QStringLiteral("view"), QStringLiteral("view_toggle_displays"));
    const QVariantMap displays_dock_data =
        FindQmlMenuItemData(window, QStringLiteral("view"), QStringLiteral("view_pos_displays_dock"));
    if (displays_toggle_data.isEmpty() || !displays_dock_data.isEmpty() ||
        !displays_toggle_data.value(QStringLiteral("checked")).toBool()) {
        std::cerr << "[FAIL] View -> Displays Panel checked state lost sync or removed Dock/Float option still present\n";
        return 1;
    }

    // 4. 验证左侧边栏 Frame Radio 组（map / base_link）切换正常，并用顶栏 Workspace 下拉验证弹窗左对齐与单选收起
    auto* frame_radio = window->findChild<QQuickItem*>(QStringLiteral("frameRadioGroup"));
    auto* frame_base_link_btn = FindItemByObjectName(
        window->contentItem(), QStringLiteral("frameOptionBaseLink")
    );
    if (frame_radio == nullptr || frame_base_link_btn == nullptr) {
        std::cerr << "[FAIL] Could not locate frameRadioGroup or frameOptionBaseLink\n";
        return 1;
    }

    if (!ClickText(window, QStringLiteral("base_link"))) {
        return 1;
    }
    if (controller.GetState().viewport.coord_frame != robot_replay::CoordFrame::BaseLink ||
        !frame_base_link_btn->property("active").toBool()) {
        std::cerr << "[FAIL] Frame radio group did not switch to base_link\n";
        return 1;
    }

    auto* ws_dropdown = window->findChild<QQuickItem*>(QStringLiteral("workspaceDropdown"));
    if (ws_dropdown == nullptr) {
        std::cerr << "[FAIL] Could not locate workspaceDropdown\n";
        return 1;
    }
    const QPoint ws_pt = ws_dropdown->mapToScene(
        QPointF(ws_dropdown->width() * 0.5, ws_dropdown->height() * 0.5)).toPoint();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, ws_pt);
    QTest::qWait(40);
    if (!popup->isVisible()) {
        std::cerr << "[FAIL] Workspace dropdown popup did not open\n";
        return 1;
    }
    const qreal dropdown_x = ws_dropdown->mapToScene(QPointF(0, 0)).x();
    const qreal popup_x = popup->mapToScene(QPointF(0, 0)).x();
    if (std::abs(dropdown_x - popup_x) > 0.5) {
        std::cerr << "[FAIL] Dropdown popup is not left-aligned with trigger ("
                  << "dropdown_x=" << dropdown_x << ", popup_x=" << popup_x << ")\n";
        return 1;
    }
    auto* popup_first_row = FindItemByObjectName(popup, QStringLiteral("popupMenuItemRow"));
    if (popup_first_row == nullptr || !ClickQmlItem(window, popup_first_row)) {
        std::cerr << "[FAIL] Failed to click first row inside opened workspace dropdown popup\n";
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

    if (!ClickQmlItem(window, reset_btn)) {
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
    if (!ClickQmlMenuItem(window, QStringLiteral("file"), QStringLiteral("file_save_layout"))) {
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
    if (!ClickQmlItem(window, reset_btn)) {
        return 1;
    }
    if (std::abs(controller.GetState().camera.yaw_deg - 40.0) > 1e-4 || reset_btn->isVisible()) {
        std::cerr << "[FAIL] Reset View should restore the newly saved 40-deg default view\n";
        return 1;
    }

    // 6. 验证 Displays Panel 与 Debug Panel 停靠态自绘标题栏：左侧 Float 按钮、右侧 Close 按钮，完全禁用右键菜单与右键提示
    auto* left_panel = window->findChild<QQuickItem*>(QStringLiteral("leftPanel"));
    auto* debug_panel = window->findChild<QQuickItem*>(QStringLiteral("debugPanel"));
    if (left_panel == nullptr || debug_panel == nullptr) {
        std::cerr << "[FAIL] Could not find leftPanel or debugPanel\n";
        return 1;
    }

    if (left_panel->findChild<QQuickItem*>(QStringLiteral("panelCloseButton")) != nullptr ||
        left_panel->findChild<QQuickItem*>(QStringLiteral("panelDetachButton")) != nullptr ||
        debug_panel->findChild<QQuickItem*>(QStringLiteral("panelCloseButton")) != nullptr ||
        debug_panel->findChild<QQuickItem*>(QStringLiteral("panelDetachButton")) != nullptr) {
        std::cerr << "[FAIL] Docked panel headers must NOT contain removed legacy close or float buttons\n";
        return 1;
    }

    auto* left_header = FindItemByObjectName(left_panel, QStringLiteral("panelHeaderBar"));
    auto* debug_header = FindItemByObjectName(debug_panel, QStringLiteral("panelHeaderBar"));
    if (left_header == nullptr || debug_header == nullptr) {
        std::cerr << "[FAIL] Could not find panelHeaderBar inside leftPanel or debugPanel\n";
        return 1;
    }

    // 悬停在停靠面板标题栏空白区不应再显示右键操作提示
    const QPoint left_hdr_pt = left_header->mapToScene(
        QPointF(left_header->width() * 0.5, left_header->height() * 0.5)).toPoint();
    QTest::mouseMove(window, left_hdr_pt);
    QTest::qWait(30);
    auto* status_strip_check = FindItemByObjectName(window->contentItem(), QStringLiteral("statusStrip"));
    if (status_strip_check == nullptr ||
        status_strip_check->property("hintText").toString().contains(QStringLiteral("Right-click"))) {
        std::cerr << "[FAIL] Hovering docked panel header must NOT show removed right-click hint in status bar\n";
        return 1;
    }

    if (!VerifyDockedPanelHeaderNoRightClick(window, left_panel, "DisplaysPanel") ||
        !VerifyDockedPanelHeaderNoRightClick(window, debug_panel, "DebugPanel")) {
        return 1;
    }

    auto* left_float_btn = FindItemByObjectName(left_header, QStringLiteral("titleBarFloatButton"));
    auto* left_close_btn = FindItemByObjectName(left_header, QStringLiteral("titleBarCloseButton"));
    auto* left_move_up_btn = FindItemByObjectName(left_header, QStringLiteral("titleBarMoveUpButton"));
    auto* left_move_down_btn = FindItemByObjectName(left_header, QStringLiteral("titleBarMoveDownButton"));
    auto* left_title_text = FindItemByObjectName(left_header, QStringLiteral("panelHeaderTitleText"));

    auto* debug_float_btn = FindItemByObjectName(debug_header, QStringLiteral("titleBarFloatButton"));
    auto* debug_close_btn = FindItemByObjectName(debug_header, QStringLiteral("titleBarCloseButton"));
    auto* debug_move_up_btn = FindItemByObjectName(debug_header, QStringLiteral("titleBarMoveUpButton"));
    auto* debug_move_down_btn = FindItemByObjectName(debug_header, QStringLiteral("titleBarMoveDownButton"));
    auto* debug_title_text = FindItemByObjectName(debug_header, QStringLiteral("panelHeaderTitleText"));

    if (left_float_btn == nullptr || left_close_btn == nullptr ||
        left_move_up_btn == nullptr || left_move_down_btn == nullptr || left_title_text == nullptr ||
        debug_float_btn == nullptr || debug_close_btn == nullptr ||
        debug_move_up_btn == nullptr || debug_move_down_btn == nullptr || debug_title_text == nullptr) {
        std::cerr << "[FAIL] Missing expected header bar buttons or title text on Displays/Debug panels\n";
        return 1;
    }

    // 鼠标未悬浮标题行时，四个按钮均应隐藏；标题始终保持水平居中且位置不受按钮显隐影响
    QTest::mouseMove(window, QPoint(window->width() / 2, window->height() / 2));
    QTest::qWait(40);
    if (left_float_btn->isVisible() || left_move_up_btn->isVisible() ||
        left_move_down_btn->isVisible() || left_close_btn->isVisible() ||
        debug_float_btn->isVisible() || debug_move_up_btn->isVisible() ||
        debug_move_down_btn->isVisible() || debug_close_btn->isVisible()) {
        std::cerr << "[FAIL] Panel title bar buttons must be hidden when not hovering the header bar\n";
        return 1;
    }
    const qreal left_title_cx_unhovered =
        left_title_text->mapToItem(left_header, QPointF(left_title_text->width() * 0.5, 0)).x();
    const qreal debug_title_cx_unhovered =
        debug_title_text->mapToItem(debug_header, QPointF(debug_title_text->width() * 0.5, 0)).x();
    if (std::abs(left_title_cx_unhovered - left_header->width() * 0.5) > 1.5 ||
        std::abs(debug_title_cx_unhovered - debug_header->width() * 0.5) > 1.5) {
        std::cerr << "[FAIL] Panel title must be horizontally centered in headerBar when buttons are hidden\n";
        return 1;
    }

    // 鼠标悬浮到 Displays 标题行时，四个按钮全部显示且标题位置保持不变
    QTest::mouseMove(window, left_header->mapToScene(QPointF(left_header->width() * 0.5, left_header->height() * 0.5)).toPoint());
    QTest::qWait(40);
    if (!left_float_btn->isVisible() || !left_move_up_btn->isVisible() ||
        !left_move_down_btn->isVisible() || !left_close_btn->isVisible()) {
        std::cerr << "[FAIL] All 4 Displays header buttons must become visible when hovering headerBar\n";
        return 1;
    }
    const qreal left_title_cx_hovered =
        left_title_text->mapToItem(left_header, QPointF(left_title_text->width() * 0.5, 0)).x();
    if (std::abs(left_title_cx_hovered - left_title_cx_unhovered) > 0.5) {
        std::cerr << "[FAIL] Displays panel title center shifted when header buttons appeared\n";
        return 1;
    }
    if (left_move_up_btn->mapToScene(QPointF(0, 0)).x() >= left_move_down_btn->mapToScene(QPointF(0, 0)).x() ||
        left_move_down_btn->mapToScene(QPointF(0, 0)).x() >= left_close_btn->mapToScene(QPointF(0, 0)).x()) {
        std::cerr << "[FAIL] Displays titleBarMoveUpButton and titleBarMoveDownButton must be to the left of titleBarCloseButton\n";
        return 1;
    }

    // 鼠标悬浮到 Debug 标题行时，四个按钮全部显示且标题位置保持不变
    QTest::mouseMove(window, debug_header->mapToScene(QPointF(debug_header->width() * 0.5, debug_header->height() * 0.5)).toPoint());
    QTest::qWait(40);
    if (!debug_float_btn->isVisible() || !debug_move_up_btn->isVisible() ||
        !debug_move_down_btn->isVisible() || !debug_close_btn->isVisible()) {
        std::cerr << "[FAIL] All 4 Debug header buttons must become visible when hovering headerBar\n";
        return 1;
    }
    const qreal debug_title_cx_hovered =
        debug_title_text->mapToItem(debug_header, QPointF(debug_title_text->width() * 0.5, 0)).x();
    if (std::abs(debug_title_cx_hovered - debug_title_cx_unhovered) > 0.5) {
        std::cerr << "[FAIL] Debug panel title center shifted when header buttons appeared\n";
        return 1;
    }
    if (debug_move_up_btn->mapToScene(QPointF(0, 0)).x() >= debug_move_down_btn->mapToScene(QPointF(0, 0)).x() ||
        debug_move_down_btn->mapToScene(QPointF(0, 0)).x() >= debug_close_btn->mapToScene(QPointF(0, 0)).x()) {
        std::cerr << "[FAIL] Debug titleBarMoveUpButton and titleBarMoveDownButton must be to the left of titleBarCloseButton\n";
        return 1;
    }

    // 验证所有可停靠面板（Selection、Details、Images、Logs）悬浮标题行时均暴露上/下按钮且位于关闭按钮左侧，并可直接点击上下调整边栏顺序
    {
        view_model.setSelectionPanelVisible(true);
        view_model.setDetailsPanelVisible(true);
        view_model.setImagesPanelVisible(true);
        view_model.setLogPanelVisible(true);
        QTest::qWait(80);

        for (const QString& panel_obj : {
                 QStringLiteral("selectionPanel"),
                 QStringLiteral("detailsPanel"),
                 QStringLiteral("imagesPanel"),
                 QStringLiteral("logPanel")
             }) {
            auto* p_item = FindItemByObjectName(window->contentItem(), panel_obj);
            auto* p_header = p_item != nullptr ? FindItemByObjectName(p_item, QStringLiteral("panelHeaderBar")) : nullptr;
            auto* p_up = p_header != nullptr ? FindItemByObjectName(p_header, QStringLiteral("titleBarMoveUpButton")) : nullptr;
            auto* p_down = p_header != nullptr ? FindItemByObjectName(p_header, QStringLiteral("titleBarMoveDownButton")) : nullptr;
            auto* p_close = p_header != nullptr ? FindItemByObjectName(p_header, QStringLiteral("titleBarCloseButton")) : nullptr;
            if (p_item == nullptr || !p_item->isVisible() || p_header == nullptr ||
                p_up == nullptr || p_down == nullptr || p_close == nullptr) {
                std::cerr << "[FAIL] Docked panel " << panel_obj.toStdString() << " missing header buttons\n";
                return 1;
            }
            QTest::mouseMove(window, p_header->mapToScene(QPointF(p_header->width() * 0.5, p_header->height() * 0.5)).toPoint());
            QTest::qWait(30);
            if (!p_up->isVisible() || !p_down->isVisible() || !p_close->isVisible() ||
                p_up->mapToScene(QPointF(0, 0)).x() >= p_down->mapToScene(QPointF(0, 0)).x() ||
                p_down->mapToScene(QPointF(0, 0)).x() >= p_close->mapToScene(QPointF(0, 0)).x()) {
                std::cerr << "[FAIL] Docked panel " << panel_obj.toStdString()
                          << " must expose visible up/down buttons to the left of titleBarCloseButton on hover\n";
                return 1;
            }
        }

        // 点击 Displays Panel 的下移按钮，验证其与 Selection Panel 在左侧边栏中互换顺序
        auto* sel_panel = FindItemByObjectName(window->contentItem(), QStringLiteral("selectionPanel"));
        if (sel_panel == nullptr ||
            left_panel->mapToScene(QPointF(0, 0)).y() >= sel_panel->mapToScene(QPointF(0, 0)).y()) {
            std::cerr << "[FAIL] Expected Displays Panel above Selection Panel initially\n";
            return 1;
        }
        QTest::mouseMove(window, left_header->mapToScene(QPointF(left_header->width() * 0.5, left_header->height() * 0.5)).toPoint());
        QTest::qWait(30);
        if (!ClickQmlItem(window, left_move_down_btn)) {
            std::cerr << "[FAIL] Clicking titleBarMoveDownButton on Displays Panel failed\n";
            return 1;
        }
        QTest::qWait(60);
        if (left_panel->mapToScene(QPointF(0, 0)).y() <= sel_panel->mapToScene(QPointF(0, 0)).y()) {
            std::cerr << "[FAIL] Displays Panel must move below Selection Panel after clicking Down button\n";
            return 1;
        }
        const QStringList left_order = view_model.LeftSidebarPanels();
        if (left_order.indexOf(QStringLiteral("selection")) < 0 ||
            left_order.indexOf(QStringLiteral("displays")) < 0 ||
            left_order.indexOf(QStringLiteral("selection")) > left_order.indexOf(QStringLiteral("displays"))) {
            std::cerr << "[FAIL] LeftSidebarPanels must persist reordered selection -> displays order\n";
            return 1;
        }

        // 再点击 Displays Panel 的上移按钮，恢复原顺序
        QTest::mouseMove(window, left_header->mapToScene(QPointF(left_header->width() * 0.5, left_header->height() * 0.5)).toPoint());
        QTest::qWait(30);
        if (!ClickQmlItem(window, left_move_up_btn)) {
            std::cerr << "[FAIL] Clicking titleBarMoveUpButton on Displays Panel failed\n";
            return 1;
        }
        QTest::qWait(60);
        if (left_panel->mapToScene(QPointF(0, 0)).y() >= sel_panel->mapToScene(QPointF(0, 0)).y()) {
            std::cerr << "[FAIL] Displays Panel must move back above Selection Panel after clicking Up button\n";
            return 1;
        }

        // 右侧边栏：点击 Details Panel 的下移按钮，验证其与 Images Panel 互换顺序后再点击上移恢复
        auto* details_panel = FindItemByObjectName(window->contentItem(), QStringLiteral("detailsPanel"));
        auto* images_panel = FindItemByObjectName(window->contentItem(), QStringLiteral("imagesPanel"));
        auto* details_header = details_panel != nullptr
            ? FindItemByObjectName(details_panel, QStringLiteral("panelHeaderBar"))
            : nullptr;
        auto* details_up_btn = details_panel != nullptr
            ? FindItemByObjectName(details_panel, QStringLiteral("titleBarMoveUpButton"))
            : nullptr;
        auto* details_down_btn = details_panel != nullptr
            ? FindItemByObjectName(details_panel, QStringLiteral("titleBarMoveDownButton"))
            : nullptr;
        if (details_panel == nullptr || details_header == nullptr || images_panel == nullptr ||
            details_up_btn == nullptr || details_down_btn == nullptr ||
            details_panel->mapToScene(QPointF(0, 0)).y() >= images_panel->mapToScene(QPointF(0, 0)).y()) {
            std::cerr << "[FAIL] Expected Details Panel above Images Panel initially\n";
            return 1;
        }
        QTest::mouseMove(window, details_header->mapToScene(QPointF(details_header->width() * 0.5, details_header->height() * 0.5)).toPoint());
        QTest::qWait(30);
        if (!ClickQmlItem(window, details_down_btn)) {
            std::cerr << "[FAIL] Clicking titleBarMoveDownButton on Details Panel failed\n";
            return 1;
        }
        QTest::qWait(60);
        if (details_panel->mapToScene(QPointF(0, 0)).y() <= images_panel->mapToScene(QPointF(0, 0)).y()) {
            std::cerr << "[FAIL] Details Panel must move below Images Panel after clicking Down button\n";
            return 1;
        }
        QTest::mouseMove(window, details_header->mapToScene(QPointF(details_header->width() * 0.5, details_header->height() * 0.5)).toPoint());
        QTest::qWait(30);
        if (!ClickQmlItem(window, details_up_btn)) {
            std::cerr << "[FAIL] Clicking titleBarMoveUpButton on Details Panel failed\n";
            return 1;
        }
        QTest::qWait(60);
        if (details_panel->mapToScene(QPointF(0, 0)).y() >= images_panel->mapToScene(QPointF(0, 0)).y()) {
            std::cerr << "[FAIL] Details Panel must move back above Images Panel after clicking Up button\n";
            return 1;
        }

        // 验证停靠态面板为圆角矩形卡片，且相邻面板之间的分割线常态隐藏、悬浮时高亮显示
        auto* left_dock_hl = FindItemByObjectName(window->contentItem(), QStringLiteral("leftDockSplitterHighlight"));
        auto* left_dock_mouse = FindItemByObjectName(window->contentItem(), QStringLiteral("leftDockSplitterMouse"));
        if (left_panel->property("radius").toDouble() <= 0.0 ||
            left_dock_hl == nullptr || left_dock_mouse == nullptr) {
            std::cerr << "[FAIL] Docked panel must be rounded card and expose leftDockSplitterHighlight/Mouse\n";
            return 1;
        }
        QTest::mouseMove(window, QPoint(window->width() / 2, window->height() / 2));
        QTest::qWait(30);
        if (left_dock_hl->isVisible()) {
            std::cerr << "[FAIL] Inner dock splitter highlight must be hidden when not hovered\n";
            return 1;
        }
        QTest::mouseMove(window, left_dock_mouse->mapToScene(QPointF(left_dock_mouse->width() * 0.5, left_dock_mouse->height() * 0.5)).toPoint());
        QTest::qWait(30);
        if (!left_dock_hl->isVisible() || std::abs(left_dock_hl->height() - 3.0) > 0.5) {
            std::cerr << "[FAIL] Inner dock splitter highlight must appear at 3px when hovered\n";
            return 1;
        }
        auto* playback_card = FindItemByObjectName(window->contentItem(), QStringLiteral("playbackCard"));
        if (playback_card == nullptr || playback_card->property("radius").toDouble() <= 0.0) {
            std::cerr << "[FAIL] Playback bar must render as a rounded card\n";
            return 1;
        }

        // 恢复初始关闭状态以免影响后续用例
        view_model.setSelectionPanelVisible(false);
        view_model.setDetailsPanelVisible(false);
        view_model.setImagesPanelVisible(false);
        view_model.setLogPanelVisible(false);
        QTest::qWait(60);
    }
    if (!ClickQmlItem(window, left_close_btn) || controller.GetState().left_panel_visible) {
        std::cerr << "[FAIL] Clicking titleBarCloseButton on Displays Panel must hide left panel\n";
        return 1;
    }
    if (!ClickQmlItem(window, debug_close_btn) || controller.GetState().debug_panel_visible) {
        std::cerr << "[FAIL] Clicking titleBarCloseButton on Debug Panel must hide debug panel\n";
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

    auto* ui_overlay = window->findChild<QQuickItem*>(QStringLiteral("uiDebugOverlay"));
    if (ui_overlay == nullptr) {
        std::cerr << "[FAIL] Could not find uiDebugOverlay\n";
        return 1;
    }
    if (!SelectDebugTab(window, QStringLiteral("UI"))) {
        return 1;
    }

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
    click_item(ws_dropdown);
    QTest::qWait(40);
    if (!popup->isVisible()) {
        std::cerr << "[FAIL] UI debug overlay must not block opening workspace dropdown\n";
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
    auto* debug_popup_row = FindItemByObjectName(popup, QStringLiteral("popupMenuItemRow"));
    if (debug_popup_row == nullptr || !ClickQmlItem(window, debug_popup_row) || popup->isVisible()) {
        std::cerr << "[FAIL] UI debug overlay must not block selecting an item inside opened popup\n";
        return 1;
    }

    // 验证打开独立模态窗口（Preferences / Configuration）时，各自的点击穿透 UiDebugOverlay 自动启用并采集框线
    if (!ClickQmlMenuItem(window, QStringLiteral("app"), QStringLiteral("app_preferences"))) {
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
            g.value(QStringLiteral("items")).toList().size() ==
                static_cast<qsizetype>(robot_replay::CreateBuiltinParsers().size())) {
            found_parser_group = true;
        }
        if (g.value(QStringLiteral("groupName")).toString() == QStringLiteral("simulation")) {
            const QVariantList sim_items = g.value(QStringLiteral("items")).toList();
            if (sim_items.size() == 2 &&
                sim_items[0].toMap().value(QStringLiteral("widget")).toString() == QStringLiteral("radio") &&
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

    auto* mem_view = window->findChild<QQuickItem*>(QStringLiteral("memoryDebugView"));
    if (mem_view == nullptr) {
        std::cerr << "[FAIL] Could not find memoryDebugView\n";
        return 1;
    }
    if (!SelectDebugTab(window, QStringLiteral("Memory"))) {
        return 1;
    }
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

    const QVariantMap save_layout_data =
        FindQmlMenuItemData(window, QStringLiteral("file"), QStringLiteral("file_save_layout"));
    const QVariantMap revert_layout_data =
        FindQmlMenuItemData(window, QStringLiteral("file"), QStringLiteral("file_revert_layout"));
    if (save_layout_data.isEmpty() || revert_layout_data.isEmpty() ||
        !save_layout_data.value(QStringLiteral("enabled")).toBool() ||
        !revert_layout_data.value(QStringLiteral("enabled")).toBool()) {
        std::cerr << "[FAIL] Save Layout and Revert Layout Changes menu items must be enabled when dirty\n";
        return 1;
    }

    // 触发 File -> Revert Layout Changes：星号与加粗应立刻消失，且菜单项自动禁用
    if (!ClickQmlMenuItem(window, QStringLiteral("file"), QStringLiteral("file_revert_layout"))) {
        return 1;
    }
    const QVariantMap save_layout_after_revert =
        FindQmlMenuItemData(window, QStringLiteral("file"), QStringLiteral("file_save_layout"));
    if (controller.GetState().workspace_modified ||
        ws_drop->property("currentValue").toString() != QStringLiteral("default") ||
        ws_drop->property("boldText").toBool() ||
        save_layout_after_revert.value(QStringLiteral("enabled")).toBool()) {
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
    if (!VerifyCustomWindowTitleBarHidden(unsaved_win, "UnsavedChangesWindow")) {
        return 1;
    }

    // 系统窗口关闭按钮即等价于“取消”：触发关闭后窗口隐藏且保持在 default 工作区
    unsaved_win->close();
    QTest::qWait(40);
    if (unsaved_win->isVisible() || controller.GetState().active_workspace != "default") {
        std::cerr << "[FAIL] Closing UnsavedChangesWindow via close button should cancel and keep active workspace\n";
        return 1;
    }

    // 13. 验证 Robot Replay 菜单下的 About 模态小窗口（无边界图标、无内部按钮、仅保留关闭按钮）
    if (!ClickQmlMenuItem(window, QStringLiteral("app"), QStringLiteral("app_about"))) {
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

    // 验证 About 窗口在中/英文状态下宽高比均严格锁定为 3:2，且内容不溢出
    {
        const QString saved_language = view_model.LanguageString();
        auto* about_content = FindItemByObjectName(about_win->contentItem(), QStringLiteral("aboutContent"));
        auto* about_content_area = about_win->contentItem();
        if (about_content == nullptr || about_content_area == nullptr) {
            std::cerr << "[FAIL] AboutWindow must expose aboutContent\n";
            return 1;
        }
        for (const char* lang : {"en", "zh_CN"}) {
            view_model.setLanguage(QString::fromLatin1(lang));
            QTest::qWait(40);
            const int w = about_win->width();
            const int h = about_win->height();
            if (w <= 0 || h <= 0 || w * 2 != h * 3) {
                std::cerr << "[FAIL] AboutWindow aspect ratio must be 3:2 for lang=" << lang
                          << " got " << w << "x" << h << "\n";
                return 1;
            }
            const qreal avail_h = about_content_area->height();
            const qreal content_h = about_content->implicitHeight();
            if (content_h > avail_h || about_content->y() < 0.0 ||
                about_content->y() + content_h > avail_h + 0.5) {
                std::cerr << "[FAIL] AboutWindow content overflows contentArea for lang=" << lang
                          << " contentH=" << content_h << " availH=" << avail_h
                          << " y=" << about_content->y() << "\n";
                return 1;
            }
        }
        view_model.setLanguage(saved_language);
        QTest::qWait(30);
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

        // 勾选/新增 LogView 渲染器不应自动打开 Logs Panel，需通过显式打开窗口展示
        if (controller.GetState().logs_panel_visible) {
            std::cerr << "[FAIL] Enabling LogView renderer must NOT auto-open Logs Panel\n";
            return 1;
        }
        view_model.setLogPanelVisible(true);
        QTest::qWait(40);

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

        // 打开 Debug 停靠面板使右侧边栏上下等分（logListView 高度约 280px），检验虚拟列表完整历史与滚动规则
        if (!controller.GetState().debug_panel_visible) {
            ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_debug"));
            QTest::qWait(40);
        }

        // 向前推进到第 40 条日志（ts=14000），验证虚拟列表完整保留已播放的 41 条历史（0..40），且 Follow 将高亮行贴紧最底部
        robot_replay::JsonValue seek_40 = robot_replay::JsonValue::MakeObject();
        seek_40.SetField("timestamp_ms", static_cast<int64_t>(14000));
        controller.ExecuteCommand("playback.seek", seek_40);
        QTest::qWait(50);

        if (view_model.VisibleLogsModel().size() != 41 ||
            log_list_view->property("count").toInt() != 41) {
            std::cerr << "[FAIL] Virtual LogListModel must preserve all 41 viewed logs (visible="
                      << view_model.VisibleLogsModel().size()
                      << ", listCount=" << log_list_view->property("count").toInt() << ")\n";
            return 1;
        }
        const qreal origin_y_at_40 = log_list_view->property("originY").toReal();
        const qreal content_y_at_40 = log_list_view->property("contentY").toReal();
        const qreal content_h_at_40 = log_list_view->property("contentHeight").toReal();
        const qreal view_h = log_list_view->height();
        if (content_h_at_40 <= view_h || content_y_at_40 <= origin_y_at_40) {
            std::cerr << "[FAIL] Expected 41-row logListView to overflow and scroll down at row 40\n";
            return 1;
        }
        if (std::abs((content_y_at_40 + view_h) - (origin_y_at_40 + content_h_at_40)) > 4.0) {
            std::cerr << "[FAIL] Follow moving down should pin active last row flush to bottom edge\n";
            return 1;
        }

        // 往前回退 1 条日志（ts=13900，仍在当前视野内）：已刷出日志不删，且滚动位置保持不动
        robot_replay::JsonValue seek_39 = robot_replay::JsonValue::MakeObject();
        seek_39.SetField("timestamp_ms", static_cast<int64_t>(13900));
        controller.ExecuteCommand("playback.seek", seek_39);
        QTest::qWait(40);
        if (view_model.VisibleLogsModel().size() != 41 ||
            log_list_view->property("count").toInt() != 41 ||
            std::abs(log_list_view->property("contentY").toReal() - content_y_at_40) > 1.0) {
            std::cerr << "[FAIL] Stepping back within viewport must keep all viewed logs and keep contentY unchanged\n";
            return 1;
        }

        // 往前回退到首条日志（i=0, ts=10000，超出视野上方）：应保留全部 41 条历史并向上滚动使首条贴紧最顶部（contentY == originY）
        robot_replay::JsonValue seek_0 = robot_replay::JsonValue::MakeObject();
        seek_0.SetField("timestamp_ms", static_cast<int64_t>(10000));
        controller.ExecuteCommand("playback.seek", seek_0);
        QTest::qWait(40);
        const qreal origin_y_at_0 = log_list_view->property("originY").toReal();
        if (log_list_view->property("count").toInt() != 41 ||
            std::abs(log_list_view->property("contentY").toReal() - origin_y_at_0) > 1.5) {
            std::cerr << "[FAIL] Seeking to row 0 in Follow=ON must keep all viewed logs and pin row 0 flush to top (contentY=originY)\n";
            return 1;
        }

        // 关闭 Follow：恢复自由滚动，再向前跳转至第 41 条日志（ts=14100）时尾部增量追加至 42 条且当前视口纹丝不动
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
        if (log_list_view->property("count").toInt() != 42 ||
            std::abs(log_list_view->property("contentY").toReal() -
                     log_list_view->property("originY").toReal()) > 1.5) {
            std::cerr << "[FAIL] Follow=OFF must append new rows at tail without moving current viewport\n";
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

        // 回归测试：变高多行日志（上方短行 1 行、下方未实例化长行多行 + 同时间戳多条日志）下，
        // Follow=OFF 首次点击 Locate 必须一步精确对齐（0 像素裁切、二次点击不再发生像素位移）
        {
            const std::filesystem::path mix_dir =
                std::filesystem::temp_directory_path() / "robot_replay_mix_height_locate_test";
            std::filesystem::remove_all(mix_dir);
            std::filesystem::create_directories(mix_dir);
            {
                std::ofstream out(mix_dir / "runtime.log");
                for (int i = 0; i < 60; ++i) {
                    const int64_t ts = 20000 + static_cast<int64_t>(i) * 100;
                    if (i < 50) {
                        out << ts << "|INFO|nav|short_" << i << "\n";
                    } else {
                        out << ts << "|ERROR|obstacle_tracker.cc:308|very_long_multiline_message_for_row_" << i
                            << "_payload_aaaa_bbbb_cccc_dddd_eeee_ffff_gggg_hhhh_iiii_jjjj\n";
                    }
                }
                // 尾部追加 3 条同时间戳变高日志（ts=26000）
                out << "26000|INFO|nav|same_ts_first_short\n";
                out << "26000|WARN|nav|same_ts_second_long_payload_aaaa_bbbb_cccc_dddd_eeee_ffff_gggg_hhhh\n";
                out << "26000|ERROR|nav|same_ts_third_long_payload_aaaa_bbbb_cccc_dddd_eeee_ffff_gggg_hhhh_iiii_jjjj\n";
            }

            auto item_at = [&](int idx) -> QQuickItem* {
                QQuickItem* row_item = nullptr;
                QMetaObject::invokeMethod(log_list_view, "itemAtIndex",
                                          Q_RETURN_ARG(QQuickItem*, row_item),
                                          Q_ARG(int, idx));
                return row_item;
            };

            controller.ExecuteCommand("playback.stop", robot_replay::JsonValue::MakeObject());
            QTest::qWait(20);
            robot_replay::JsonValue set_mix = robot_replay::JsonValue::MakeObject();
            set_mix.SetField("path", mix_dir.string());
            controller.ExecuteCommand("data.set_directory", set_mix);

            robot_replay::JsonValue fo = robot_replay::JsonValue::MakeObject();
            fo.SetField("id", log_renderer_id);
            fo.SetField("follow", false);
            controller.ExecuteCommand("renderer.update", fo);

            controller.ExecuteCommand("playback.play");
            for (int w = 0; w < 60 && !controller.Playback().GetState().loading_finished; ++w) {
                controller.TickPlayback(10);
                QTest::qWait(10);
            }
            controller.ExecuteCommand("playback.pause");

            auto* log_panel_view = log_panel->parentItem();
            const qreal vh = log_list_view->height();

            // 场景 1：末尾单条高行（未曾实例化）—— 首次 Locate 即应与底边零偏差，二次 Locate 不再位移
            robot_replay::JsonValue seek_59 = robot_replay::JsonValue::MakeObject();
            seek_59.SetField("timestamp_ms", static_cast<int64_t>(25900));
            controller.ExecuteCommand("playback.seek", seek_59);
            QTest::qWait(40);
            log_list_view->setProperty("contentY", log_list_view->property("originY"));
            QTest::qWait(30);

            const int al_single = log_panel_view ? log_panel_view->property("activeLogLastIndex").toInt() : -1;
            click_item(locate_btn);
            QTest::qWait(40);
            const qreal cy_s1 = log_list_view->property("contentY").toReal();
            QQuickItem* row_s1 = item_at(al_single);
            if (row_s1 == nullptr ||
                std::abs((row_s1->y() + row_s1->height()) - (cy_s1 + vh)) > 1.0) {
                std::cerr << "[FAIL] First Locate click on tall tail row must align flush with bottom edge\n";
                std::filesystem::remove_all(mix_dir);
                return 1;
            }
            click_item(locate_btn);
            QTest::qWait(40);
            const qreal cy_s2 = log_list_view->property("contentY").toReal();
            if (std::abs(cy_s2 - cy_s1) > 0.5) {
                std::cerr << "[FAIL] Second Locate click on tall tail row must not shift contentY (delta="
                          << (cy_s2 - cy_s1) << ")\n";
                std::filesystem::remove_all(mix_dir);
                return 1;
            }

            // 场景 2：末尾同时间戳 3 条变高日志 —— 首次 Locate 即应完整显示首尾行并贴紧底边，二次 Locate 不再位移
            log_list_view->setProperty("contentY", log_list_view->property("originY"));
            QTest::qWait(30);
            robot_replay::JsonValue seek_62 = robot_replay::JsonValue::MakeObject();
            seek_62.SetField("timestamp_ms", static_cast<int64_t>(26000));
            controller.ExecuteCommand("playback.seek", seek_62);
            QTest::qWait(40);
            const int af_multi = log_panel_view ? log_panel_view->property("activeLogFirstIndex").toInt() : -1;
            const int al_multi = log_panel_view ? log_panel_view->property("activeLogLastIndex").toInt() : -1;
            click_item(locate_btn);
            QTest::qWait(40);
            const qreal cy_m1 = log_list_view->property("contentY").toReal();
            QQuickItem* row_mf = item_at(af_multi);
            QQuickItem* row_ml = item_at(al_multi);
            if (row_mf == nullptr || row_ml == nullptr ||
                row_mf->y() < cy_m1 - 0.5 ||
                std::abs((row_ml->y() + row_ml->height()) - (cy_m1 + vh)) > 1.0) {
                std::cerr << "[FAIL] First Locate click on multi-row tail group must show full group flush to bottom\n";
                std::filesystem::remove_all(mix_dir);
                return 1;
            }
            click_item(locate_btn);
            QTest::qWait(40);
            const qreal cy_m2 = log_list_view->property("contentY").toReal();
            if (std::abs(cy_m2 - cy_m1) > 0.5) {
                std::cerr << "[FAIL] Second Locate click on multi-row tail group must not shift contentY (delta="
                          << (cy_m2 - cy_m1) << ")\n";
                std::filesystem::remove_all(mix_dir);
                return 1;
            }

            // 场景 3：中间位置的高行（row 52）—— 首次 Locate 即应稳定居中，二次 Locate 不再位移
            robot_replay::JsonValue seek_52 = robot_replay::JsonValue::MakeObject();
            seek_52.SetField("timestamp_ms", static_cast<int64_t>(25200));
            controller.ExecuteCommand("playback.seek", seek_52);
            QTest::qWait(30);
            log_list_view->setProperty("contentY", log_list_view->property("originY"));
            QTest::qWait(30);
            const int idx_mid = log_panel_view ? log_panel_view->property("activeLogFirstIndex").toInt() : -1;
            click_item(locate_btn);
            QTest::qWait(40);
            const qreal cy_mid1 = log_list_view->property("contentY").toReal();
            QQuickItem* row_mid = item_at(idx_mid);
            if (row_mid == nullptr ||
                row_mid->y() < cy_mid1 - 0.5 ||
                (row_mid->y() + row_mid->height()) > (cy_mid1 + vh + 0.5)) {
                std::cerr << "[FAIL] First Locate click on mid tall row must bring full row cleanly into view\n";
                std::filesystem::remove_all(mix_dir);
                return 1;
            }
            click_item(locate_btn);
            QTest::qWait(40);
            const qreal cy_mid2 = log_list_view->property("contentY").toReal();
            if (std::abs(cy_mid2 - cy_mid1) > 0.5) {
                std::cerr << "[FAIL] Second Locate click on mid tall row must not shift contentY (delta="
                          << (cy_mid2 - cy_mid1) << ")\n";
                std::filesystem::remove_all(mix_dir);
                return 1;
            }

            std::filesystem::remove_all(mix_dir);

            // 恢复原有测试日志目录与播放状态，继续后续断言
            controller.ExecuteCommand("playback.stop", robot_replay::JsonValue::MakeObject());
            QTest::qWait(20);
            controller.ExecuteCommand("data.set_directory", set_dir);
            controller.ExecuteCommand("playback.play");
            for (int w = 0; w < 60 && !controller.Playback().GetState().loading_finished; ++w) {
                controller.TickPlayback(10);
                QTest::qWait(10);
            }
            controller.ExecuteCommand("playback.pause");
            controller.ExecuteCommand("playback.seek", seek_41);
            QTest::qWait(40);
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
        // 当前时刻为 ts=14100（i=41, 41%4==1 -> WARN；0..41 中 Tagged 总数 32，ERROR 总数 10）
        robot_replay::JsonValue filter_tagged = robot_replay::JsonValue::MakeObject();
        filter_tagged.SetField("id", log_renderer_id);
        filter_tagged.SetField("tag_filter", "Tagged");
        controller.ExecuteCommand("renderer.update", filter_tagged);
        QTest::qWait(40);
        const QVariantList tagged_logs = view_model.VisibleLogsModel();
        if (tagged_logs.size() != 32 || log_list_view->property("count").toInt() != 32) {
            std::cerr << "[FAIL] Expected all 32 Tagged logs in virtual LogListModel (visible="
                      << tagged_logs.size()
                      << ", listCount=" << log_list_view->property("count").toInt() << ")\n";
            return 1;
        }
        if (controller.GetState().debug_panel_visible) {
            ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_debug"));
            QTest::qWait(20);
        }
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
        QTest::qWait(20);
        auto* step_drop = window->findChild<QQuickItem*>(QStringLiteral("stepFilterDropdown"));
        const QVariantList step_opts = view_model.StepOptionItems();
        if (step_drop == nullptr ||
            step_opts.size() < 2 ||
            step_opts.first().toMap().value(QStringLiteral("label")).toString() != QStringLiteral("Any") ||
            step_drop->property("currentValue").toString() != QStringLiteral("/input/system/log") ||
            step_drop->property("currentBadge").toString() != QStringLiteral("Log")) {
            std::cerr << "[FAIL] Step filter dropdown must capitalize 'Any' and expose topic data type badge\n";
            return 1;
        }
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

        // 切回 "All" 并关闭 Show Tag：完整 42 条历史立即恢复、隐藏所有胶囊且高亮行重新定位保持可见
        robot_replay::JsonValue back_all = robot_replay::JsonValue::MakeObject();
        back_all.SetField("id", log_renderer_id);
        back_all.SetField("tag_filter", "All");
        back_all.SetField("show_tag", false);
        back_all.SetField("rainbow_colors", false);
        controller.ExecuteCommand("renderer.update", back_all);
        QTest::qWait(40);
        if (view_model.VisibleLogsModel().size() != 42 ||
            log_list_view->property("count").toInt() != 42) {
            std::cerr << "[FAIL] Switching Tag Filter back to 'All' must restore all 42 viewed logs (visible="
                      << view_model.VisibleLogsModel().size()
                      << ", listCount=" << log_list_view->property("count").toInt() << ")\n";
            return 1;
        }
        auto* hidden_pill = FindItemByObjectName(log_list_view, QStringLiteral("logTagPill"));
        if (hidden_pill != nullptr && hidden_pill->isVisible()) {
            std::cerr << "[FAIL] Turning Show Tag off must hide capsule tag pills\n";
            return 1;
        }

        controller.ExecuteCommand("playback.stop");
        // 恢复默认 Follow Playback 投喂模式，避免影响后续 Tracks 部分已播区间测试
        {
            robot_replay::JsonValue reset_fm = robot_replay::JsonValue::MakeObject();
            reset_fm.SetField("group", "simulation");
            reset_fm.SetField("key", "feed_mode");
            reset_fm.SetField("value", "Follow Playback");
            controller.ExecuteCommand("workspace.set_config_value", reset_fm);
        }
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

        // 15.1 有旁白 Label 的组件（如 Frame Radio 组）不再配置冗余功能性 Tooltip
        auto* frame_radio_check = window->findChild<QQuickItem*>(QStringLiteral("frameRadioGroup"));
        if (frame_radio_check == nullptr || !frame_radio_check->property("tooltipText").toString().isEmpty()) {
            std::cerr << "[FAIL] Labeled controls like frameRadioGroup should not carry redundant functional tooltipText\n";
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
        if (!ClickQmlMenuItem(window, QStringLiteral("app"), QStringLiteral("app_preferences"))) {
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

        // 16.2 统一可停靠组件 AppPanel（Displays Panel / Logs Panel / Debug Panel）：
        // - 停靠态自绘标题栏左侧为 Float 按钮、右侧为 Close 按钮，完全禁用右键菜单；
        // - 浮动后独立窗口标题统一为 "Displays Panel"，内层自绘标题栏左侧保留 Dock 按钮且同样无右键菜单。
        robot_replay::JsonValue show_left_again = robot_replay::JsonValue::MakeObject();
        show_left_again.SetField("visible", true);
        controller.ExecuteCommand("ui.set_left_panel_visible", show_left_again);
        QTest::qWait(40);

        auto* lp = window->findChild<QQuickItem*>(QStringLiteral("leftPanel"));
        auto* lp_header = lp != nullptr ? FindItemByObjectName(lp, QStringLiteral("panelHeaderBar")) : nullptr;
        auto* lp_float_btn = lp_header != nullptr ? FindItemByObjectName(lp_header, QStringLiteral("titleBarFloatButton")) : nullptr;
        auto* lp_dock_btn = lp_header != nullptr ? FindItemByObjectName(lp_header, QStringLiteral("titleBarDockButton")) : nullptr;
        auto* lp_close_btn = lp_header != nullptr ? FindItemByObjectName(lp_header, QStringLiteral("titleBarCloseButton")) : nullptr;
        auto* first_card = lp != nullptr ? FindItemByObjectName(lp, QStringLiteral("rendererCardItem")) : nullptr;
        auto* type_badge = first_card != nullptr ? FindItemByObjectName(first_card, QStringLiteral("rendererTypeBadge")) : nullptr;
        auto* type_field = first_card != nullptr ? FindItemByObjectName(first_card, QStringLiteral("rendererTypeField")) : nullptr;
        if (lp_header != nullptr) {
            QTest::mouseMove(window, lp_header->mapToScene(QPointF(lp_header->width() * 0.5, lp_header->height() * 0.5)).toPoint());
            QTest::qWait(30);
        }
        if (lp == nullptr || lp_header == nullptr || !lp_header->isVisible() ||
            lp_float_btn == nullptr || !lp_float_btn->isVisible() ||
            lp_close_btn == nullptr || !lp_close_btn->isVisible() ||
            (lp_dock_btn != nullptr && lp_dock_btn->isVisible()) ||
            lp_float_btn->mapToScene(QPointF(0, 0)).x() >= lp_close_btn->mapToScene(QPointF(0, 0)).x() - 40.0 ||
            lp->property("title").toString() != QStringLiteral("Displays Panel")) {
            std::cerr << "[FAIL] Docked Displays AppPanel must place Float on the left and Close on the right\n";
            return 1;
        }
        // 验证停靠态面板右侧 Close 按钮真实可点击（隐藏面板后再恢复显示）
        if (!ClickQmlItem(window, lp_close_btn) || controller.GetState().left_panel_visible) {
            std::cerr << "[FAIL] Clicking docked Displays panel Close button must hide the panel\n";
            return 1;
        }
        controller.ExecuteCommand("ui.set_left_panel_visible", show_left_again);
        QTest::qWait(40);
        if (!lp->isVisible()) {
            std::cerr << "[FAIL] Displays panel should reappear after re-enabling visibility\n";
            return 1;
        }
        if (first_card == nullptr || type_badge == nullptr || type_field == nullptr ||
            !type_field->property("readOnly").toBool()) {
            std::cerr << "[FAIL] Every renderer card must provide both rendererTypeBadge and read-only rendererTypeField\n";
            return 1;
        }
        const bool first_expanded = controller.GetState().renderers.front()->expanded;
        if (type_badge->isVisible() == first_expanded || type_field->isVisible() != first_expanded) {
            std::cerr << "[FAIL] Header rendererTypeBadge must show only when collapsed, and rendererTypeField when expanded\n";
            return 1;
        }

        if (!VerifyDockedPanelHeaderNoRightClick(window, lp, "DockedDisplaysPanel")) {
            return 1;
        }
        if (!ClickQmlItem(window, lp_float_btn)) {
            std::cerr << "[FAIL] Clicking titleBarFloatButton on docked Displays Panel failed\n";
            return 1;
        }
        QTest::qWait(60);

        auto* detached_layers_win = lp->property("detachedWindowItem").value<QQuickWindow*>();
        auto* detached_card = detached_layers_win != nullptr
            ? FindItemByObjectName(detached_layers_win->contentItem(), QStringLiteral("detachedPanelCard"))
            : nullptr;
        if (detached_layers_win == nullptr || !detached_layers_win->isVisible() ||
            detached_card == nullptr || detached_card->property("radius").toDouble() <= 0.0 ||
            lp->isVisible() ||
            FindItemByObjectName(detached_layers_win->contentItem(), QStringLiteral("titleBarMoveUpButton")) != nullptr ||
            FindItemByObjectName(detached_layers_win->contentItem(), QStringLiteral("titleBarMoveDownButton")) != nullptr ||
            detached_layers_win->title() != QStringLiteral("Displays Panel") ||
            detached_layers_win->modality() != Qt::NonModal ||
            (detached_layers_win->flags() & Qt::FramelessWindowHint) != 0) {
            std::cerr << "[FAIL] Detaching Displays Panel must hide docked panel and open native non-modal window 'Displays Panel'\n";
            return 1;
        }
        if (!VerifyCustomWindowTitleBarHidden(detached_layers_win, "DetachedDisplaysWindow")) {
            return 1;
        }
        auto* disp_dock_row = FindItemByObjectName(detached_layers_win->contentItem(), QStringLiteral("detachedDockActionRow"));
        auto* disp_tb_dock = disp_dock_row != nullptr ? FindItemByObjectName(disp_dock_row, QStringLiteral("titleBarDockButton")) : nullptr;
        if (disp_dock_row == nullptr || disp_tb_dock == nullptr || !disp_tb_dock->isVisible() ||
            disp_tb_dock->mapToScene(QPointF(0, 0)).x() > 12.0) {
            std::cerr << "[FAIL] Floating Displays window must place standalone Dock button on the top-left row\n";
            return 1;
        }

        // 验证独立 Displays 窗口永久带有 3 行状态栏且 View -> Options -> Displays Panel 不再包含 Status Bar 开关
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
        // 验证 View 菜单已移除各面板 Dock Window / Float Window 选项子菜单，且浮动窗口不包含旧版 inside 按钮
        if (!FindQmlMenuItemData(window, QStringLiteral("view"), QStringLiteral("view_pos_displays")).isEmpty() ||
            !FindQmlMenuItemData(window, QStringLiteral("view"), QStringLiteral("view_pos_displays_dock")).isEmpty() ||
            !FindQmlMenuItemData(window, QStringLiteral("view"), QStringLiteral("view_pos_displays_float")).isEmpty() ||
            !FindQmlMenuItemData(window, QStringLiteral("view"), QStringLiteral("view_pos_displays_status_bar")).isEmpty()) {
            std::cerr << "[FAIL] View menu must NOT expose removed Dock/Float or Status Bar options\n";
            return 1;
        }
        if (FindItemByObjectName(detached_layers_win->contentItem(), QStringLiteral("displaysDockInButton")) != nullptr) {
            std::cerr << "[FAIL] Detached Displays window must NOT contain removed inside button\n";
            return 1;
        }

        if (!ClickQmlItem(detached_layers_win, disp_tb_dock)) {
            std::cerr << "[FAIL] Clicking titleBarDockButton on floating Displays failed\n";
            return 1;
        }
        QTest::qWait(50);
        if (detached_layers_win->isVisible() || !lp->isVisible() || lp->property("detached").toBool()) {
            std::cerr << "[FAIL] Clicking Dock button must dock Displays back to sidebar\n";
            return 1;
        }

        // 再次通过停靠态 Float 按钮弹出并关闭原生窗口：隐藏面板并复位 detached，再从 View 菜单打开应恢复停靠
        if (!ClickQmlItem(window, lp_float_btn)) {
            std::cerr << "[FAIL] Clicking titleBarFloatButton to re-float Displays Panel failed\n";
            return 1;
        }
        QTest::qWait(50);
        detached_layers_win->close();
        QTest::qWait(50);
        if (detached_layers_win->isVisible() || controller.GetState().left_panel_visible ||
            lp->property("detached").toBool()) {
            std::cerr << "[FAIL] Closing detached Displays window should hide panel and reset detached flag\n";
            return 1;
        }

        // 关闭浮动态 Displays Panel 后，直接从 View 菜单重新打开必须默认以 Dock 模式启动
        if (!ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_displays"))) {
            return 1;
        }
        QTest::qWait(40);
        if (!controller.GetState().left_panel_visible || !lp->isVisible() || detached_layers_win->isVisible()) {
            std::cerr << "[FAIL] Reopening closed detached panel must always start in Dock mode\n";
            return 1;
        }

        // 16.2.5 验证统一单一 Logs Panel：标题栏下方下拉列表切换已勾选 LogView、空态提示、标题栏 Float/Dock 按钮与 Window 菜单
        {
            // 先关闭 Logs Panel，验证勾选/新增 LogView 渲染器不会自动打开 Logs Panel
            view_model.setLogPanelVisible(false);
            QTest::qWait(30);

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
            QTest::qWait(40);
            if (controller.GetState().logs_panel_visible) {
                std::cerr << "[FAIL] Adding/enabling LogView renderers must NOT auto-open Logs Panel\n";
                return 1;
            }

            // 通过 View 菜单显式打开单一 Logs Panel 与 Debug Panel：二者在右侧边栏上下 2 等分
            if (!ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_logs"))) {
                return 1;
            }
            if (!controller.GetState().debug_panel_visible) {
                ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_debug"));
            }
            QTest::qWait(60);

            auto* log_panel = FindItemByObjectName(window->contentItem(), QStringLiteral("logPanel"));
            auto* legacy_log_panel_2 = FindItemByObjectName(
                window->contentItem(), QStringLiteral("logPanel_") + QString::fromStdString(second_log_id));
            auto* dbg_panel = window->findChild<QQuickItem*>(QStringLiteral("debugPanel"));
            if (log_panel == nullptr || legacy_log_panel_2 != nullptr || dbg_panel == nullptr ||
                !log_panel->isVisible() || !dbg_panel->isVisible() ||
                log_panel->property("title").toString() != QStringLiteral("Logs Panel") ||
                dbg_panel->property("title").toString() != QStringLiteral("Debug Panel") ||
                std::abs(log_panel->height() - dbg_panel->height()) > 3.0) {
                std::cerr << "[FAIL] Unified single Logs Panel + Debug must split right sidebar equally (hLog="
                          << (log_panel ? log_panel->height() : -1) << ", hDbg="
                          << (dbg_panel ? dbg_panel->height() : -1) << ")\n";
                return 1;
            }
            if (!VerifyDockedPanelHeaderNoRightClick(window, log_panel, "DockedLogPanel") ||
                !VerifyDockedPanelHeaderNoRightClick(window, dbg_panel, "DockedDebugPanel")) {
                return 1;
            }

            // 验证 Logs Panel 标题栏下方下拉列表仅列出已勾选 LogView 并支持切换
            auto* log_selector_drop = FindItemByObjectName(log_panel, QStringLiteral("logViewSelectorDropdown"));
            auto* log_empty_text = FindItemByObjectName(log_panel, QStringLiteral("logEmptyStateText"));
            if (log_selector_drop == nullptr || !log_selector_drop->isVisible() ||
                !log_selector_drop->property("enabledState").toBool() ||
                (log_empty_text != nullptr && log_empty_text->isVisible())) {
                std::cerr << "[FAIL] Logs Panel must show enabled logViewSelectorDropdown and hide empty state when LogViews are enabled\n";
                return 1;
            }
            view_model.setActiveLogViewId(QString::fromStdString(second_log_id));
            QTest::qWait(40);
            if (view_model.ActiveLogViewId() != QString::fromStdString(second_log_id) ||
                log_selector_drop->property("displayTextOverride").toString() != QStringLiteral("Planner Log")) {
                std::cerr << "[FAIL] Switching Logs Panel dropdown to second LogView failed\n";
                return 1;
            }

            // 取消勾选全部 LogView 渲染器：Logs Panel 不自动关闭，下拉列表为空并显示空态提示
            robot_replay::JsonValue dis_first_tmp = robot_replay::JsonValue::MakeObject();
            dis_first_tmp.SetField("id", first_log_id);
            dis_first_tmp.SetField("enabled", false);
            controller.ExecuteCommand("renderer.update", dis_first_tmp);
            robot_replay::JsonValue dis_second_tmp = robot_replay::JsonValue::MakeObject();
            dis_second_tmp.SetField("id", second_log_id);
            dis_second_tmp.SetField("enabled", false);
            controller.ExecuteCommand("renderer.update", dis_second_tmp);
            QTest::qWait(40);
            if (!controller.GetState().logs_panel_visible || !log_panel->isVisible() ||
                log_selector_drop->property("enabledState").toBool() ||
                log_empty_text == nullptr || !log_empty_text->isVisible()) {
                std::cerr << "[FAIL] Unchecking all LogViews must keep Logs Panel open and display empty state prompt\n";
                return 1;
            }

            // 重新勾选 LogView 后恢复列表，并通过停靠标题栏左侧 Float 按钮进入浮动窗口
            en_first.SetField("enabled", true);
            controller.ExecuteCommand("renderer.update", en_first);
            robot_replay::JsonValue en_second = robot_replay::JsonValue::MakeObject();
            en_second.SetField("id", second_log_id);
            en_second.SetField("enabled", true);
            controller.ExecuteCommand("renderer.update", en_second);
            QTest::qWait(40);

            auto* log_float_btn = FindItemByObjectName(log_panel, QStringLiteral("titleBarFloatButton"));
            if (log_float_btn == nullptr || !ClickQmlItem(window, log_float_btn)) {
                std::cerr << "[FAIL] Clicking titleBarFloatButton on docked Logs Panel failed\n";
                return 1;
            }
            QTest::qWait(60);

            auto* log_win = log_panel->property("detachedWindowItem").value<QQuickWindow*>();
            if (log_win == nullptr || !log_win->isVisible() ||
                log_win->title() != QStringLiteral("Logs Panel")) {
                std::cerr << "[FAIL] Detached Logs Panel window must be visible with title 'Logs Panel'\n";
                return 1;
            }
            if (FindItemByObjectName(log_win->contentItem(), QStringLiteral("logsDockInButton")) != nullptr) {
                std::cerr << "[FAIL] Detached Logs window must NOT contain removed inside button\n";
                return 1;
            }
            if (!VerifyCustomWindowTitleBarHidden(log_win, "DetachedLogsWindow")) {
                return 1;
            }

            // 验证独立 Logs 窗口永久开启底部 3 行状态栏，且日志列表严格位于状态栏之上（无遮挡）
            auto* log_status = FindItemByObjectName(log_win->contentItem(), QStringLiteral("detachedPanelStatusBar"));
            auto* log_list = FindItemByObjectName(log_win->contentItem(), QStringLiteral("logListView"));
            if (log_status == nullptr || log_list == nullptr || !log_status->isVisible()) {
                std::cerr << "[FAIL] Detached Logs window must expose visible 3-line status bar and logListView\n";
                return 1;
            }
            const double log_list_bottom =
                log_list->mapToScene(QPointF(0, log_list->height())).y();
            const double log_status_top = log_status->mapToScene(QPointF(0, 0)).y();
            if (log_list_bottom > log_status_top + 0.5) {
                std::cerr << "[FAIL] Detached logListView bottom must stay strictly above 3-line status bar ("
                          << log_list_bottom << " > " << log_status_top << ")\n";
                return 1;
            }

            // 验证 Window 菜单列出主窗口与当前打开的独立 Logs Panel 窗口
            const QString win_logs_id = QStringLiteral("window_activate_logs");
            const QVariantMap win_main_data =
                FindQmlMenuItemData(window, QStringLiteral("window"), QStringLiteral("window_activate_main"));
            const QVariantMap win_logs_data =
                FindQmlMenuItemData(window, QStringLiteral("window"), win_logs_id);
            if (win_main_data.isEmpty() || win_logs_data.isEmpty() ||
                win_logs_data.value(QStringLiteral("label")).toString() != QStringLiteral("Logs Panel")) {
                std::cerr << "[FAIL] Window menu must list Robot Replay and Logs Panel\n";
                return 1;
            }

            ClickQmlMenuItem(window, QStringLiteral("window"), win_logs_id);
            QTest::qWait(40);
            if (!FindQmlMenuItemData(window, QStringLiteral("window"), win_logs_id).value(QStringLiteral("checked")).toBool() ||
                FindQmlMenuItemData(window, QStringLiteral("window"), QStringLiteral("window_activate_main")).value(QStringLiteral("checked")).toBool()) {
                std::cerr << "[FAIL] Selecting 'Logs Panel' in Window menu must check it as active window\n";
                return 1;
            }

            ClickQmlMenuItem(window, QStringLiteral("window"), QStringLiteral("window_activate_main"));
            QTest::qWait(40);
            if (!FindQmlMenuItemData(window, QStringLiteral("window"), QStringLiteral("window_activate_main")).value(QStringLiteral("checked")).toBool() ||
                FindQmlMenuItemData(window, QStringLiteral("window"), win_logs_id).value(QStringLiteral("checked")).toBool()) {
                std::cerr << "[FAIL] Selecting 'Robot Replay' in Window menu must check main window as active\n";
                return 1;
            }

            // 关闭浮动 Logs Panel 后再次通过 View 菜单打开，必须以 Dock 模式出现
            log_win->close();
            QTest::qWait(40);
            if (log_win->isVisible() || controller.GetState().logs_panel_visible) {
                std::cerr << "[FAIL] Closing floating Logs Panel must hide it\n";
                return 1;
            }
            if (!ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_logs"))) {
                return 1;
            }
            QTest::qWait(40);
            if (!controller.GetState().logs_panel_visible || !log_panel->isVisible() || log_win->isVisible()) {
                std::cerr << "[FAIL] Reopening closed floating Logs Panel must start in Dock mode\n";
                return 1;
            }

            // 验证 Debug 浮动窗口通过 Float 按钮弹出，无自绘标题栏，第一行提供独立 Dock 按钮
            auto* dbg_float_btn = FindItemByObjectName(dbg_panel, QStringLiteral("titleBarFloatButton"));
            if (dbg_float_btn == nullptr || !ClickQmlItem(window, dbg_float_btn)) {
                std::cerr << "[FAIL] Clicking titleBarFloatButton on docked Debug Panel failed\n";
                return 1;
            }
            QTest::qWait(50);
            auto* dbg_win = dbg_panel->property("detachedWindowItem").value<QQuickWindow*>();
            if (dbg_win == nullptr || !dbg_win->isVisible() ||
                dbg_win->title() != QStringLiteral("Debug Panel") ||
                FindItemByObjectName(dbg_win->contentItem(), QStringLiteral("debugDockInButton")) != nullptr) {
                std::cerr << "[FAIL] Floating Debug Panel window must open with native frame and omit removed inside button\n";
                return 1;
            }
            if (!VerifyCustomWindowTitleBarHidden(dbg_win, "DetachedDebugWindow")) {
                return 1;
            }
            auto* dbg_dock_btn = FindItemByObjectName(dbg_win->contentItem(), QStringLiteral("titleBarDockButton"));
            if (dbg_dock_btn == nullptr || !ClickQmlItem(dbg_win, dbg_dock_btn)) {
                std::cerr << "[FAIL] Clicking Dock button on floating Debug window failed\n";
                return 1;
            }
            QTest::qWait(50);
            if (dbg_win->isVisible() || !dbg_panel->isVisible()) {
                std::cerr << "[FAIL] Clicking Dock button on floating Debug window must re-dock Debug\n";
                return 1;
            }

            // 清理临时新增的第二个 LogView 并关闭 Logs/Debug 恢复干净状态
            robot_replay::JsonValue rm_log2 = robot_replay::JsonValue::MakeObject();
            rm_log2.SetField("id", second_log_id);
            controller.ExecuteCommand("renderer.remove", rm_log2);
            robot_replay::JsonValue dis_first = robot_replay::JsonValue::MakeObject();
            dis_first.SetField("id", first_log_id);
            dis_first.SetField("enabled", false);
            controller.ExecuteCommand("renderer.update", dis_first);
            view_model.setLogPanelVisible(false);
            QTest::qWait(40);
            if (controller.GetState().debug_panel_visible) {
                ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_debug"));
                QTest::qWait(40);
            }
        }

        // 16.3 验证视口右上角等宽纵向排列的 Persp / Top / Side 按钮：
        // 切换浏览模式不触发 Reset View 也不标脏工作区；发生真实相机移动后 Reset View 显示在右下角
        controller.ExecuteCommand("workspace.save_layout");
        QTest::qWait(30);

        auto* persp_btn = FindItemByObjectName(window->contentItem(), QStringLiteral("perspViewButton"));
        auto* top_btn = FindItemByObjectName(window->contentItem(), QStringLiteral("topViewButton"));
        auto* side_btn = FindItemByObjectName(window->contentItem(), QStringLiteral("sideViewButton"));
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

        // 真实移动相机后，Reset View 图标按钮（undo.png）应显示在视口左下角
        robot_replay::JsonValue move_cam = robot_replay::JsonValue::MakeObject();
        move_cam.SetField("yaw_deg", yaw_before + 18.0);
        controller.ExecuteCommand("viewport.set_camera", move_cam);
        QTest::qWait(30);
        const QPointF reset_pos = reset_view_btn->mapToScene(QPointF(0, 0));
        const QPointF side_pos = side_btn->mapToScene(QPointF(0, 0));
        if (!reset_view_btn->isVisible() ||
            reset_pos.y() <= side_pos.y() + 100.0 ||
            reset_pos.x() >= side_pos.x() - 50.0 ||
            !reset_view_btn->property("text").toString().isEmpty() ||
            !reset_view_btn->property("iconSource").toString().endsWith(QStringLiteral("undo.png"))) {
            std::cerr << "[FAIL] Reset View undo icon button must appear in bottom-left corner after camera movement\n";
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

    // 16.5 验证主窗口左侧自定义 QML 菜单栏已彻底移除，改为原生全局菜单栏同步：
    // - 场景树中不再存在 appMenuBar 或任何自定义顶层触发按钮；
    // - 原生全局菜单栏包含 Robot Replay / File / View / Window 四项，所有菜单项均保持现状；
    // - Window 菜单仅列出当前已打开的窗口名并支持点击置前。
    {
        if (FindItemByObjectName(window->contentItem(), QStringLiteral("appMenuBar")) != nullptr ||
            FindItemByObjectName(window->contentItem(), QStringLiteral("appMenuBarTrigger_app")) != nullptr ||
            FindItemByObjectName(window->contentItem(), QStringLiteral("appMenuBarTrigger_file")) != nullptr ||
            FindItemByObjectName(window->contentItem(), QStringLiteral("appMenuBarTrigger_view")) != nullptr ||
            FindItemByObjectName(window->contentItem(), QStringLiteral("appMenuBarTrigger_window")) != nullptr) {
            std::cerr << "[FAIL] Custom QML AppMenuBar must be completely removed from main window\n";
            return 1;
        }

        const QVariantList native_menus = robot_replay::GetNativeMenuBarModel();
        if (native_menus.size() != 4 ||
            native_menus[0].toMap().value(QStringLiteral("id")).toString() != QStringLiteral("app") ||
            native_menus[1].toMap().value(QStringLiteral("id")).toString() != QStringLiteral("file") ||
            native_menus[2].toMap().value(QStringLiteral("id")).toString() != QStringLiteral("view") ||
            native_menus[3].toMap().value(QStringLiteral("id")).toString() != QStringLiteral("window")) {
            std::cerr << "[FAIL] Native global menu bar must expose app/file/view/window top menus\n";
            return 1;
        }

        // 1) 验证应用菜单：包含 About / Preferences... / Quit，触发 About 打开关于窗口
        if (FindQmlMenuItemData(window, QStringLiteral("app"), QStringLiteral("app_about")).isEmpty() ||
            FindQmlMenuItemData(window, QStringLiteral("app"), QStringLiteral("app_preferences")).isEmpty() ||
            FindQmlMenuItemData(window, QStringLiteral("app"), QStringLiteral("app_quit")).isEmpty()) {
            std::cerr << "[FAIL] Native app menu must expose About, Preferences..., and Quit\n";
            return 1;
        }
        if (!ClickQmlMenuItem(window, QStringLiteral("app"), QStringLiteral("app_about"))) {
            return 1;
        }
        QTest::qWait(40);
        auto* custom_about_win = window->findChild<QQuickWindow*>(QStringLiteral("aboutWindow"));
        if (custom_about_win == nullptr || !custom_about_win->isVisible()) {
            std::cerr << "[FAIL] Triggering About in native menu bar must open AboutWindow\n";
            return 1;
        }
        custom_about_win->close();
        QTest::qWait(30);

        // 2) 验证 File 菜单：包含 Open Log Directory... / Save Layout / Revert Layout Changes
        if (FindQmlMenuItemData(window, QStringLiteral("file"), QStringLiteral("file_open_log_dir")).isEmpty() ||
            FindQmlMenuItemData(window, QStringLiteral("file"), QStringLiteral("file_save_layout")).isEmpty() ||
            FindQmlMenuItemData(window, QStringLiteral("file"), QStringLiteral("file_revert_layout")).isEmpty()) {
            std::cerr << "[FAIL] Native File menu must expose Open Log Directory..., Save Layout, and Revert Layout Changes\n";
            return 1;
        }

        // 3) 验证 View 菜单：仅保留 Layout 显隐开关，不含已移除的 Options 与各窗口 Dock/Float 子菜单
        // 先确保 Displays 当前处于可见且停靠状态
        robot_replay::JsonValue show_disp = robot_replay::JsonValue::MakeObject();
        show_disp.SetField("visible", true);
        controller.ExecuteCommand("ui.set_left_panel_visible", show_disp);
        QTest::qWait(30);

        auto* lp_item = window->findChild<QQuickItem*>(QStringLiteral("leftPanel"));
        auto* lp_detached_win = lp_item != nullptr
                                    ? lp_item->property("detachedWindowItem").value<QQuickWindow*>()
                                    : nullptr;
        if (lp_item == nullptr || lp_detached_win == nullptr) {
            std::cerr << "[FAIL] Could not resolve leftPanel or its detachedWindowItem\n";
            return 1;
        }

        const QVariantList view_primary_items = FindNativeMenuItems(QStringLiteral("view"));
        bool found_options_section = false;
        bool found_any_pos_item = false;
        for (const QVariant& item_var : view_primary_items) {
            const QVariantMap m = item_var.toMap();
            const QString id_str = m.value(QStringLiteral("id")).toString();
            if (m.value(QStringLiteral("type")).toString() == QStringLiteral("section") &&
                m.value(QStringLiteral("label")).toString() == QStringLiteral("Options")) {
                found_options_section = true;
            } else if (id_str.startsWith(QStringLiteral("view_pos_"))) {
                found_any_pos_item = true;
            }
        }
        if (FindQmlMenuItemData(window, QStringLiteral("view"), QStringLiteral("view_toggle_displays")).isEmpty() ||
            FindQmlMenuItemData(window, QStringLiteral("view"), QStringLiteral("view_toggle_logs")).isEmpty() ||
            !FindQmlMenuItemData(window, QStringLiteral("view"), QStringLiteral("view_toggle_main_status_bar")).isEmpty() ||
            found_options_section || found_any_pos_item) {
            std::cerr << "[FAIL] Native View menu must expose panel toggles including Displays/Logs Panel, and NO Options/Dock/Float items\n";
            return 1;
        }

        // 通过停靠态 Displays Panel 标题栏左侧 Float 按钮弹出浮动窗口（唯一进入 Float 模式的入口）
        auto* lp_float_btn2 = FindItemByObjectName(lp_item, QStringLiteral("titleBarFloatButton"));
        if (lp_float_btn2 == nullptr || !ClickQmlItem(window, lp_float_btn2)) {
            std::cerr << "[FAIL] Clicking titleBarFloatButton on docked Displays Panel failed\n";
            return 1;
        }
        QTest::qWait(50);
        if (!controller.GetState().left_panel_visible || !lp_detached_win->isVisible() ||
            window->property("displaysPosition").toString() != QStringLiteral("float")) {
            std::cerr << "[FAIL] Clicking titleBarFloatButton must float Displays Panel\n";
            return 1;
        }

        // 3b) 在 Window 菜单中确认仅列出当前打开窗口（Robot Replay + Displays，无 Minimize/Zoom/Bring All to Front）
        const QVariantList win_menu_items = FindNativeMenuItems(QStringLiteral("window"));
        if (FindQmlMenuItemData(window, QStringLiteral("window"), QStringLiteral("window_activate_main")).isEmpty() ||
            FindQmlMenuItemData(window, QStringLiteral("window"), QStringLiteral("window_activate_displays")).isEmpty() ||
            win_menu_items.size() != 2) {
            std::cerr << "[FAIL] Native Window menu must list only open window names (expected 2, got "
                      << win_menu_items.size() << ")\n";
            return 1;
        }
        if (!ClickQmlMenuItem(window, QStringLiteral("window"), QStringLiteral("window_activate_main"))) {
            return 1;
        }
        QTest::qWait(30);

        // 3c) 在 View 菜单取消勾选 Displays：隐藏浮动窗口并将模式重置为 Dock
        if (!ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_displays"))) {
            return 1;
        }
        QTest::qWait(40);
        if (controller.GetState().left_panel_visible || lp_detached_win->isVisible() ||
            window->property("displaysPosition").toString() != QStringLiteral("dock")) {
            std::cerr << "[FAIL] Closing floating Displays Panel must hide it and reset dock mode to Dock\n";
            return 1;
        }

        // 3d) 在 View 菜单重新勾选 Displays：关闭后再打开必须默认以 Dock 模式出现
        if (!ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_displays"))) {
            return 1;
        }
        QTest::qWait(50);
        if (!controller.GetState().left_panel_visible || !lp_item->isVisible() || lp_detached_win->isVisible() ||
            window->property("displaysPosition").toString() != QStringLiteral("dock")) {
            std::cerr << "[FAIL] Re-opening closed floating Displays Panel must start in Dock mode\n";
            return 1;
        }

        // 3f) 验证主状态栏永久默认可见
        if (auto* main_sb = FindItemByObjectName(window->contentItem(), QStringLiteral("statusStrip"));
            main_sb == nullptr || !main_sb->isVisible()) {
            std::cerr << "[FAIL] Main status bar must always stay visible\n";
            return 1;
        }
    }

    // 16.5 验证播放中（Playing 及 Paused）禁用日志目录选择/打开、Workspace 切换与参数配置窗口开启，
    // 仅在点击 Stop 完全停止播放后恢复可用
    {
        const std::filesystem::path lock_test_dir =
            std::filesystem::temp_directory_path() / "robot_replay_ui_playback_lock_test";
        std::error_code ec;
        std::filesystem::remove_all(lock_test_dir, ec);
        std::filesystem::create_directories(lock_test_dir, ec);
        {
            std::ofstream log_out(lock_test_dir / "runtime.log");
            log_out << "10000|INFO|nav|lock_line_0\n";
            log_out << "11000|INFO|nav|lock_line_1\n";
        }

        auto* browse_btn = window->findChild<QQuickItem*>(QStringLiteral("browseButton"));
        auto* log_dir_dd = window->findChild<QQuickItem*>(QStringLiteral("logDirDropdown"));
        auto* ws_dd = window->findChild<QQuickItem*>(QStringLiteral("workspaceDropdown"));
        auto* ws_cfg_btn = window->findChild<QQuickItem*>(QStringLiteral("workspaceConfigButton"));
        if (browse_btn == nullptr || log_dir_dd == nullptr ||
            ws_dd == nullptr || ws_cfg_btn == nullptr) {
            std::cerr << "[FAIL] Expected browseButton, logDirDropdown, workspaceDropdown, workspaceConfigButton\n";
            return 1;
        }

        // 停止状态下：设置日志目录、打开参数配置窗口以及所有顶栏控件/File 菜单均应可用
        robot_replay::JsonValue set_dir_args = robot_replay::JsonValue::MakeObject();
        set_dir_args.SetField("path", lock_test_dir.string());
        if (!controller.ExecuteCommand("data.set_directory", set_dir_args).ok) {
            std::cerr << "[FAIL] data.set_directory must succeed while playback is stopped\n";
            return 1;
        }
        robot_replay::JsonValue open_cfg_args = robot_replay::JsonValue::MakeObject();
        open_cfg_args.SetField("open", true);
        if (!controller.ExecuteCommand("ui.set_config_window_open", open_cfg_args).ok ||
            !controller.GetState().config_window_open) {
            std::cerr << "[FAIL] ui.set_config_window_open(true) must succeed while playback is stopped\n";
            return 1;
        }
        QTest::qWait(30);

        const QVariantMap open_dir_stopped =
            FindQmlMenuItemData(window, QStringLiteral("file"), QStringLiteral("file_open_log_dir"));
        if (!browse_btn->property("enabledState").toBool() ||
            !log_dir_dd->property("enabledState").toBool() ||
            !ws_dd->property("enabledState").toBool() ||
            !ws_cfg_btn->property("enabledState").toBool() ||
            !open_dir_stopped.value(QStringLiteral("enabled")).toBool()) {
            std::cerr << "[FAIL] Directory/Workspace/Config controls must be enabled while stopped\n";
            return 1;
        }

        auto verify_locked = [&](const char* phase_label) -> bool {
            const QVariantMap open_dir_item =
                FindQmlMenuItemData(window, QStringLiteral("file"), QStringLiteral("file_open_log_dir"));
            if (browse_btn->property("enabledState").toBool() ||
                log_dir_dd->property("enabledState").toBool() ||
                ws_dd->property("enabledState").toBool() ||
                ws_cfg_btn->property("enabledState").toBool() ||
                open_dir_item.value(QStringLiteral("enabled")).toBool()) {
                std::cerr << "[FAIL] Controls must be disabled during " << phase_label << "\n";
                return false;
            }

            // 点击下拉框与参数配置按钮不得弹出菜单或打开配置窗口
            ClickQmlItem(window, log_dir_dd);
            QTest::qWait(20);
            if (window->property("popupOpen").toBool()) {
                std::cerr << "[FAIL] logDirDropdown must not open popup during " << phase_label << "\n";
                return false;
            }
            ClickQmlItem(window, ws_dd);
            QTest::qWait(20);
            if (window->property("popupOpen").toBool()) {
                std::cerr << "[FAIL] workspaceDropdown must not open popup during " << phase_label << "\n";
                return false;
            }
            ClickQmlItem(window, ws_cfg_btn);
            QTest::qWait(20);
            if (controller.GetState().config_window_open) {
                std::cerr << "[FAIL] workspaceConfigButton must not open config window during "
                          << phase_label << "\n";
                return false;
            }

            // 核心命令层同样拒绝切目录、删历史、切工作区、打开参数窗口
            if (controller.ExecuteCommand("data.set_directory", set_dir_args).ok) {
                std::cerr << "[FAIL] data.set_directory must be rejected during " << phase_label << "\n";
                return false;
            }
            if (controller.ExecuteCommand("data.remove_recent_directory", set_dir_args).ok) {
                std::cerr << "[FAIL] data.remove_recent_directory must be rejected during " << phase_label << "\n";
                return false;
            }
            robot_replay::JsonValue ws_args = robot_replay::JsonValue::MakeObject();
            ws_args.SetField("name", "default");
            if (controller.ExecuteCommand("workspace.select", ws_args).ok) {
                std::cerr << "[FAIL] workspace.select must be rejected during " << phase_label << "\n";
                return false;
            }
            if (controller.ExecuteCommand("ui.set_config_window_open", open_cfg_args).ok ||
                controller.GetState().config_window_open) {
                std::cerr << "[FAIL] ui.set_config_window_open(true) must be rejected during "
                          << phase_label << "\n";
                return false;
            }
            return true;
        };

        // 开始播放：已打开的参数配置窗口应自动关闭，且全部相关入口被禁用
        if (!controller.ExecuteCommand("playback.play").ok) {
            std::cerr << "[FAIL] playback.play failed in playback-lock test\n";
            return 1;
        }
        QTest::qWait(40);
        if (controller.GetState().config_window_open) {
            std::cerr << "[FAIL] Starting playback must automatically close open Configuration window\n";
            return 1;
        }
        if (!verify_locked("Playing")) {
            return 1;
        }

        // 暂停状态：仍未停止播放，必须保持禁用
        controller.ExecuteCommand("playback.pause");
        QTest::qWait(30);
        if (view_model.PlaybackStatusString() != QStringLiteral("paused")) {
            std::cerr << "[FAIL] Expected playbackStatus == 'paused'\n";
            return 1;
        }
        if (!verify_locked("Paused")) {
            return 1;
        }

        // 停止播放后：所有控件、File 菜单项与核心命令恢复可用
        controller.ExecuteCommand("playback.stop");
        QTest::qWait(30);
        const QVariantMap open_dir_resumed =
            FindQmlMenuItemData(window, QStringLiteral("file"), QStringLiteral("file_open_log_dir"));
        if (!browse_btn->property("enabledState").toBool() ||
            !log_dir_dd->property("enabledState").toBool() ||
            !ws_dd->property("enabledState").toBool() ||
            !ws_cfg_btn->property("enabledState").toBool() ||
            !open_dir_resumed.value(QStringLiteral("enabled")).toBool()) {
            std::cerr << "[FAIL] Controls must re-enable after playback.stop\n";
            return 1;
        }
        ClickQmlItem(window, ws_cfg_btn);
        QTest::qWait(30);
        if (!controller.GetState().config_window_open) {
            std::cerr << "[FAIL] Clicking workspaceConfigButton must open config window after playback.stop\n";
            return 1;
        }
        robot_replay::JsonValue close_cfg_args = robot_replay::JsonValue::MakeObject();
        close_cfg_args.SetField("open", false);
        controller.ExecuteCommand("ui.set_config_window_open", close_cfg_args);
        QTest::qWait(20);
        if (!controller.ExecuteCommand("data.set_directory", set_dir_args).ok) {
            std::cerr << "[FAIL] data.set_directory must succeed again after playback.stop\n";
            return 1;
        }
        controller.ExecuteCommand("data.remove_recent_directory", set_dir_args);
        std::filesystem::remove_all(lock_test_dir, ec);
    }

    // 17. 验证原生 Platform.MenuBar 已彻底移除，仅保留统一自绘 AppMenuBar（含简洁 About / Quit 项），
    // 且关闭主窗口时直接触发应用退出（Qt.quit）
    if (window->findChild<QObject*>(QStringLiteral("menuAbout")) != nullptr ||
        window->findChild<QObject*>(QStringLiteral("menuQuit")) != nullptr) {
        std::cerr << "[FAIL] Legacy native Platform.MenuBar items must be completely removed\n";
        return 1;
    }
    const QVariantMap qml_about =
        FindQmlMenuItemData(window, QStringLiteral("app"), QStringLiteral("app_about"));
    const QVariantMap qml_quit =
        FindQmlMenuItemData(window, QStringLiteral("app"), QStringLiteral("app_quit"));
    if (qml_about.value(QStringLiteral("label")).toString() != QStringLiteral("About") ||
        qml_quit.value(QStringLiteral("label")).toString() != QStringLiteral("Quit")) {
        std::cerr << "[FAIL] Unified QML app menu should have concise 'About' and 'Quit' items\n";
        return 1;
    }

    robot_replay::JsonValue disable_prompt = robot_replay::JsonValue::MakeObject();
    disable_prompt.SetField("enabled", false);
    controller.ExecuteCommand("ui.set_confirm_unsaved_workspace", disable_prompt);
    QTest::qWait(20);

    // 验证菜单 Quit 触发标准 Qt.quit()（QQmlEngine::quit）
    bool qml_quit_emitted = false;
    QObject::connect(&engine, &QQmlEngine::quit, &app, [&qml_quit_emitted]() {
        qml_quit_emitted = true;
    });
    if (!ClickQmlMenuItem(window, QStringLiteral("app"), QStringLiteral("app_quit")) ||
        !qml_quit_emitted) {
        std::cerr << "[FAIL] Clicking Quit in app menu must trigger standard Qt.quit()\n";
        return 1;
    }

    // 验证打开并关闭过 About / Preferences / Configuration / 浮动面板后，各子窗口都必须接受 QCloseEvent，
    // 绝不因 closeEvent.accepted = false 阻塞 QGuiApplication 的 QEvent::Quit 正常退出流程
    {
        auto* about_win_check = window->findChild<QQuickWindow*>(QStringLiteral("aboutWindow"));
        auto* settings_win_check = window->findChild<QQuickWindow*>(QStringLiteral("settingsWindow"));
        auto* config_win_check = window->findChild<QQuickWindow*>(QStringLiteral("configWindow"));
        if (about_win_check == nullptr || settings_win_check == nullptr || config_win_check == nullptr) {
            std::cerr << "[FAIL] Expected child modal windows for close-acceptance regression test\n";
            return 1;
        }

        // 验证主窗口使用标准原生窗体且无自绘标题栏与自绘外框
        if (!VerifyCustomWindowTitleBarHidden(window, "MainWindow")) {
            return 1;
        }

        // 验证 Preferences / Configuration / About 均使用标准原生窗体且无自绘标题栏
        view_model.setSettingsWindowOpen(true);
        QTest::qWait(40);
        if (!VerifyCustomWindowTitleBarHidden(settings_win_check, "SettingsWindow")) {
            return 1;
        }
        view_model.setSettingsWindowOpen(false);
        QTest::qWait(30);

        view_model.setConfigWindowOpen(true);
        QTest::qWait(40);
        if (!VerifyCustomWindowTitleBarHidden(config_win_check, "ConfigurationWindow")) {
            return 1;
        }
        view_model.setConfigWindowOpen(false);
        QTest::qWait(30);

        // 打开再关闭 About，验证标准原生窗体、关完还能再次打开、隐藏态 QCloseEvent 必须 accepted == true
        window->setProperty("aboutWindowOpen", true);
        QTest::qWait(30);
        if (!VerifyCustomWindowTitleBarHidden(about_win_check, "AboutWindow")) {
            return 1;
        }
        about_win_check->close();
        QTest::qWait(30);
        if (about_win_check->isVisible() || window->property("aboutWindowOpen").toBool()) {
            std::cerr << "[FAIL] Closing AboutWindow must hide it and sync aboutWindowOpen=false\n";
            return 1;
        }
        window->setProperty("aboutWindowOpen", true);
        QTest::qWait(30);
        if (!about_win_check->isVisible()) {
            std::cerr << "[FAIL] AboutWindow must be reopenable after close()\n";
            return 1;
        }
        about_win_check->close();
        QTest::qWait(30);

        for (QQuickWindow* sub_win : {about_win_check, settings_win_check, config_win_check}) {
            QCloseEvent ev;
            QCoreApplication::sendEvent(sub_win, &ev);
            if (!ev.isAccepted()) {
                std::cerr << "[FAIL] Child window '" << sub_win->objectName().toStdString()
                          << "' rejected QCloseEvent and would block QEvent::Quit\n";
                return 1;
            }
        }
    }

    // 验证 3D 数据渲染器（PointCloud / Pose2D / Pose3D）在 Displays 面板中提供独立的 Decay (ms) 配置
    {
        QString pc_id;
        QString grid_id;
        for (const QVariant& entry : view_model.RenderersModel()) {
            const QVariantMap map = entry.toMap();
            const QString kind = map.value(QStringLiteral("kind")).toString();
            if (kind == QStringLiteral("point_cloud") && pc_id.isEmpty()) {
                pc_id = map.value(QStringLiteral("id")).toString();
            } else if (kind == QStringLiteral("grid") && grid_id.isEmpty()) {
                grid_id = map.value(QStringLiteral("id")).toString();
            }
        }
        if (pc_id.isEmpty() || grid_id.isEmpty()) {
            std::cerr << "[FAIL] Expected default PointCloud and Grid renderers for decay UI check\n";
            return 1;
        }
        view_model.setRendererExpanded(pc_id, true);
        view_model.setRendererExpanded(grid_id, true);
        QTest::qWait(40);

        auto* pc_decay_field = FindItemByObjectName(
            window->contentItem(), QStringLiteral("rendererDecayField_") + pc_id);
        auto* grid_decay_field = FindItemByObjectName(
            window->contentItem(), QStringLiteral("rendererDecayField_") + grid_id);
        if (pc_decay_field == nullptr || !pc_decay_field->isVisible()) {
            std::cerr << "[FAIL] PointCloud renderer card must display Decay (ms) input field\n";
            return 1;
        }
        if (pc_decay_field->property("text").toString() != QStringLiteral("100")) {
            std::cerr << "[FAIL] PointCloud Decay (ms) field must default to '100', got '"
                      << pc_decay_field->property("text").toString().toStdString() << "'\n";
            return 1;
        }
        if (grid_decay_field != nullptr && grid_decay_field->isVisible()) {
            std::cerr << "[FAIL] Grid renderer card must NOT show Decay (ms) input field\n";
            return 1;
        }

        view_model.setRendererDecayMs(pc_id, 250.0);
        QTest::qWait(40);
        pc_decay_field = FindItemByObjectName(
            window->contentItem(), QStringLiteral("rendererDecayField_") + pc_id);
        if (pc_decay_field == nullptr ||
            pc_decay_field->property("text").toString() != QStringLiteral("250")) {
            std::cerr << "[FAIL] Updating PointCloud decay_ms must reflect '250' in Displays UI\n";
            return 1;
        }

        view_model.setRendererDecayMs(pc_id, -10.0);
        QTest::qWait(40);
        pc_decay_field = FindItemByObjectName(
            window->contentItem(), QStringLiteral("rendererDecayField_") + pc_id);
        if (pc_decay_field == nullptr ||
            pc_decay_field->property("text").toString() != QStringLiteral("0")) {
            std::cerr << "[FAIL] Negative decay_ms must clamp back to '0' in Displays UI\n";
            return 1;
        }
    }

    // 验证视口右下角 Play / Select 模式切换按钮与 Selection Panel：
    // - 默认处于 Play 模式、默认 Level 为 Element；
    // - 点击 Select 进入选择模式并自动打开 Selection Panel，点击 Play 回到播放模式且保持面板现状；
    // - Selection Panel 不再包含独立的 Box Select 与 Clear 按钮，支持停靠/浮动与规则切换。
    {
        if (view_model.SelectionPanelVisible() ||
            view_model.SelectionToolActive() ||
            view_model.SelectionGranularityString() != QStringLiteral("element")) {
            std::cerr << "[FAIL] Defaults must be SelectionPanel hidden, Play mode active, and Level=element\n";
            return 1;
        }

        auto* vp_play_btn =
            FindItemByObjectName(window->contentItem(), QStringLiteral("viewportPlayButton"));
        auto* vp_select_btn =
            FindItemByObjectName(window->contentItem(), QStringLiteral("viewportSelectButton"));
        if (vp_play_btn == nullptr || vp_select_btn == nullptr ||
            !vp_play_btn->isVisible() || !vp_select_btn->isVisible() ||
            !vp_play_btn->property("active").toBool() ||
            vp_select_btn->property("active").toBool() ||
            vp_select_btn->mapToScene(QPointF(0, 0)).y() <= vp_play_btn->mapToScene(QPointF(0, 0)).y()) {
            std::cerr << "[FAIL] Viewport bottom-right must display Play above Select with Play active by default\n";
            return 1;
        }

        // 点击 Select 进入选择模式，自动打开 Selection Panel
        if (!ClickQmlItem(window, vp_select_btn)) {
            return 1;
        }
        QTest::qWait(40);
        if (!view_model.SelectionToolActive() || !view_model.SelectionPanelVisible() ||
            !vp_select_btn->property("active").toBool() || vp_play_btn->property("active").toBool()) {
            std::cerr << "[FAIL] Clicking viewport Select must activate Select mode and open Selection Panel\n";
            return 1;
        }

        auto* sel_panel = FindItemByObjectName(window->contentItem(), QStringLiteral("selectionPanel"));
        if (sel_panel == nullptr || !sel_panel->isVisible()) {
            std::cerr << "[FAIL] Selection Panel must be visibly docked on the left sidebar\n";
            return 1;
        }

        // Selection Panel 中已移除独立的 Box Select 与 Clear 按钮
        if (FindItemByObjectName(window->contentItem(), QStringLiteral("selectionBoxSelectButton")) != nullptr ||
            FindItemByObjectName(window->contentItem(), QStringLiteral("selectionClearButton")) != nullptr) {
            std::cerr << "[FAIL] Selection Panel must NOT contain removed Box Select or Clear buttons\n";
            return 1;
        }

        // 验证选择模式下禁用鼠标中键/右键平移与滚轮缩放
        auto* gl_vp = window->findChild<robot_replay::GlViewportItem*>();
        if (gl_vp == nullptr) {
            std::cerr << "[FAIL] Failed to find GlViewportItem in main window\n";
            return 1;
        }
        const QPoint vp_center =
            gl_vp->mapToScene(QPointF(gl_vp->width() * 0.5, gl_vp->height() * 0.5)).toPoint();
        const QPoint vp_drag_end(vp_center.x() + 60, vp_center.y() + 40);
        const double cam_tx_sel = view_model.CameraTargetX();
        const double cam_ty_sel = view_model.CameraTargetY();
        const double cam_tz_sel = view_model.CameraTargetZ();
        const double cam_dist_sel = view_model.CameraDistance();

        // 右键拖拽不应平移
        QTest::mousePress(window, Qt::RightButton, Qt::NoModifier, vp_center);
        QTest::mouseMove(window, vp_drag_end);
        QTest::mouseRelease(window, Qt::RightButton, Qt::NoModifier, vp_drag_end);
        QTest::qWait(30);
        if (std::abs(view_model.CameraTargetX() - cam_tx_sel) > 1e-6 ||
            std::abs(view_model.CameraTargetY() - cam_ty_sel) > 1e-6 ||
            std::abs(view_model.CameraTargetZ() - cam_tz_sel) > 1e-6) {
            std::cerr << "[FAIL] Right-drag pan must be disabled in Select mode\n";
            return 1;
        }

        // 中键拖拽不应平移
        QTest::mousePress(window, Qt::MiddleButton, Qt::NoModifier, vp_center);
        QTest::mouseMove(window, vp_drag_end);
        QTest::mouseRelease(window, Qt::MiddleButton, Qt::NoModifier, vp_drag_end);
        QTest::qWait(30);
        if (std::abs(view_model.CameraTargetX() - cam_tx_sel) > 1e-6 ||
            std::abs(view_model.CameraTargetY() - cam_ty_sel) > 1e-6 ||
            std::abs(view_model.CameraTargetZ() - cam_tz_sel) > 1e-6) {
            std::cerr << "[FAIL] Middle-drag pan must be disabled in Select mode\n";
            return 1;
        }

        // 鼠标滚轮不应缩放
        {
            QWheelEvent sel_wheel_evt(
                QPointF(vp_center),
                QPointF(window->mapToGlobal(vp_center)),
                QPoint(0, 0),
                QPoint(0, 120),
                Qt::NoButton,
                Qt::NoModifier,
                Qt::NoScrollPhase,
                false
            );
            QCoreApplication::sendEvent(window, &sel_wheel_evt);
            QTest::qWait(30);
            if (std::abs(view_model.CameraDistance() - cam_dist_sel) > 1e-6) {
                std::cerr << "[FAIL] Mouse wheel zoom must be disabled in Select mode\n";
                return 1;
            }
        }

        // 点击 Play 回到播放模式：关闭选择模式，但保持 Selection Panel 仍为打开状态
        if (!ClickQmlItem(window, vp_play_btn)) {
            return 1;
        }
        QTest::qWait(40);
        if (view_model.SelectionToolActive() || !view_model.SelectionPanelVisible() ||
            !vp_play_btn->property("active").toBool() || vp_select_btn->property("active").toBool()) {
            std::cerr << "[FAIL] Clicking viewport Play must exit Select mode while keeping Selection Panel open\n";
            return 1;
        }

        // 回到播放模式后，右键平移与滚轮缩放应恢复可用
        const double cam_tx_play = view_model.CameraTargetX();
        const double cam_ty_play = view_model.CameraTargetY();
        const double cam_dist_play = view_model.CameraDistance();
        QTest::mousePress(window, Qt::RightButton, Qt::NoModifier, vp_center);
        QTest::mouseMove(window, vp_drag_end);
        QTest::mouseRelease(window, Qt::RightButton, Qt::NoModifier, vp_drag_end);
        QTest::qWait(30);
        if (std::abs(view_model.CameraTargetX() - cam_tx_play) < 1e-6 &&
            std::abs(view_model.CameraTargetY() - cam_ty_play) < 1e-6) {
            std::cerr << "[FAIL] Right-drag pan must work again after exiting Select mode\n";
            return 1;
        }
        {
            QWheelEvent play_wheel_evt(
                QPointF(vp_center),
                QPointF(window->mapToGlobal(vp_center)),
                QPoint(0, 0),
                QPoint(0, 120),
                Qt::NoButton,
                Qt::NoModifier,
                Qt::NoScrollPhase,
                false
            );
            QCoreApplication::sendEvent(window, &play_wheel_evt);
            QTest::qWait(30);
            if (std::abs(view_model.CameraDistance() - cam_dist_play) < 1e-6) {
                std::cerr << "[FAIL] Mouse wheel zoom must work again after exiting Select mode\n";
                return 1;
            }
        }

        // 展开 Options 折叠卡片后，切换粒度（Element -> Object -> Element）与包含/穿透选项按钮
        auto* sel_options_header =
            FindItemByObjectName(window->contentItem(), QStringLiteral("selectionOptionsHeader"));
        if (sel_options_header == nullptr || !ClickQmlItem(window, sel_options_header)) {
            std::cerr << "[FAIL] Failed to expand Selection Panel Options header\n";
            return 1;
        }
        QTest::qWait(30);
        auto* obj_btn =
            FindItemByObjectName(window->contentItem(), QStringLiteral("selectionGranularityObjectBtn"));
        auto* elem_btn =
            FindItemByObjectName(window->contentItem(), QStringLiteral("selectionGranularityElementBtn"));
        auto* contain_btn =
            FindItemByObjectName(window->contentItem(), QStringLiteral("selectionContainmentContainBtn"));
        auto* vis_btn =
            FindItemByObjectName(window->contentItem(), QStringLiteral("selectionOcclusionVisibleBtn"));
        if (!ClickQmlItem(window, obj_btn) ||
            view_model.SelectionGranularityString() != QStringLiteral("object") ||
            !ClickQmlItem(window, elem_btn) || !ClickQmlItem(window, contain_btn) ||
            !ClickQmlItem(window, vis_btn)) {
            std::cerr << "[FAIL] Failed to click Selection Panel option buttons\n";
            return 1;
        }
        if (view_model.SelectionGranularityString() != QStringLiteral("element") ||
            view_model.SelectionContainmentString() != QStringLiteral("contain") ||
            view_model.SelectionOcclusionString() != QStringLiteral("visible_only")) {
            std::cerr << "[FAIL] Selection Panel option buttons did not update AppViewModel options\n";
            return 1;
        }

        // 测试 Selection Panel 通过标题栏左侧 Float / Dock 按钮浮动与回归停靠
        auto* sel_float_btn = FindItemByObjectName(sel_panel, QStringLiteral("titleBarFloatButton"));
        if (sel_float_btn == nullptr || !ClickQmlItem(window, sel_float_btn)) {
            std::cerr << "[FAIL] Clicking titleBarFloatButton on Selection Panel failed\n";
            return 1;
        }
        QTest::qWait(40);
        auto* sel_win = sel_panel->property("detachedWindowItem").value<QQuickWindow*>();
        if (sel_win == nullptr || !sel_win->isVisible()) {
            std::cerr << "[FAIL] Floating Selection Panel must open its detached window\n";
            return 1;
        }

        auto* sel_dock_btn = FindItemByObjectName(sel_win->contentItem(), QStringLiteral("titleBarDockButton"));
        if (sel_dock_btn == nullptr || !ClickQmlItem(sel_win, sel_dock_btn)) {
            std::cerr << "[FAIL] Clicking titleBarDockButton on floating Selection Panel failed\n";
            return 1;
        }
        QTest::qWait(40);
        if (sel_win->isVisible() || !sel_panel->isVisible()) {
            std::cerr << "[FAIL] Docking Selection Panel must return it to the left sidebar\n";
            return 1;
        }

        if (!ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_selection"))) {
            return 1;
        }
        QTest::qWait(40);
        if (view_model.SelectionPanelVisible()) {
            std::cerr << "[FAIL] Clicking View -> Selection Panel again must close Selection Panel\n";
            return 1;
        }
    }

    // 25. 验证 Details / Images 渲染器、右侧停靠面板、默认 100ms Decay、可折叠 k-v 卡片与非布局脏标记隔离
    {
        // 先确保回放停止并保存当前基线，便于精确验证运行期面板交互绝不触发 workspace_modified
        controller.ExecuteCommand("playback.stop");
        QTest::qWait(30);

        const std::filesystem::path di_dir =
            std::filesystem::temp_directory_path() / "robot_replay_ui_details_images_test";
        std::error_code ec;
        std::filesystem::remove_all(di_dir, ec);
        std::filesystem::create_directories(di_dir / "cam_front", ec);
        std::filesystem::create_directories(di_dir / "cam_stereo", ec);

        {
            std::ofstream out(di_dir / "details.txt");
            out << "30000|/input/details/vehicle_state|mode=CRUISING|speed=0.80\n";
            out << "30000|/input/details/camera_params|fx=615.4|fy=615.2|cx=640.0\n";
            out << "30200|/input/details/vehicle_state|mode=TURNING\n";
        }
        // 写入最小合法 1x1 PNG 供 QML Image 组件实际解码加载
        const unsigned char TINY_PNG[] = {
            0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
            0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
            0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xDE, 0x00, 0x00, 0x00,
            0x0C, 0x49, 0x44, 0x41, 0x54, 0x08, 0xD7, 0x63, 0xF8, 0xCF, 0xC0, 0x00,
            0x00, 0x03, 0x01, 0x01, 0x00, 0x18, 0xDD, 0x8D, 0xB0, 0x00, 0x00, 0x00,
            0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82
        };
        auto write_tiny_png = [&](const std::filesystem::path& p) {
            std::ofstream f(p, std::ios::binary);
            f.write(reinterpret_cast<const char*>(TINY_PNG), sizeof(TINY_PNG));
        };
        write_tiny_png(di_dir / "cam_front" / "30000_front.png");
        write_tiny_png(di_dir / "cam_stereo" / "30000_left.png");
        write_tiny_png(di_dir / "cam_stereo" / "30000_right.png");
        write_tiny_png(di_dir / "cam_stereo" / "30200_left.png");

        robot_replay::JsonValue add_det1 = robot_replay::JsonValue::MakeObject();
        add_det1.SetField("kind", "details");
        add_det1.SetField("topic", "/input/details/vehicle_state");
        const auto det1_res = controller.ExecuteCommand("renderer.add", add_det1);
        robot_replay::JsonValue add_det2 = robot_replay::JsonValue::MakeObject();
        add_det2.SetField("kind", "details");
        add_det2.SetField("topic", "/input/details/camera_params");
        const auto det2_res = controller.ExecuteCommand("renderer.add", add_det2);
        robot_replay::JsonValue add_img1 = robot_replay::JsonValue::MakeObject();
        add_img1.SetField("kind", "images");
        add_img1.SetField("topic", "/input/camera/front");
        const auto img1_res = controller.ExecuteCommand("renderer.add", add_img1);
        robot_replay::JsonValue add_img2 = robot_replay::JsonValue::MakeObject();
        add_img2.SetField("kind", "images");
        add_img2.SetField("topic", "/input/camera/stereo");
        const auto img2_res = controller.ExecuteCommand("renderer.add", add_img2);
        if (!det1_res.ok || !det2_res.ok || !img1_res.ok || !img2_res.ok) {
            std::cerr << "[FAIL] Failed to add Details/Images renderers in UI test\n";
            return 1;
        }
        QTest::qWait(40);

        // 新增/勾选 Details 与 Images 渲染器不再自动打开对应窗口，且未打开时不构建渲染模型
        auto* det_panel = window->findChild<QQuickItem*>(QStringLiteral("detailsPanel"));
        auto* img_panel = window->findChild<QQuickItem*>(QStringLiteral("imagesPanel"));
        if (det_panel == nullptr || det_panel->isVisible() ||
            img_panel == nullptr || img_panel->isVisible() ||
            controller.GetState().details_panel_visible ||
            controller.GetState().images_panel_visible) {
            std::cerr << "[FAIL] Adding Details/Images renderers must NOT auto-open Details/Images panels\n";
            return 1;
        }

        robot_replay::JsonValue dir_arg = robot_replay::JsonValue::MakeObject();
        dir_arg.SetField("path", di_dir.string());
        controller.ExecuteCommand("data.set_directory", dir_arg);
        robot_replay::JsonValue spd_arg = robot_replay::JsonValue::MakeObject();
        spd_arg.SetField("speed", "MAX");
        controller.ExecuteCommand("playback.set_speed", spd_arg);
        controller.ExecuteCommand("playback.play");
        for (int wait_i = 0; wait_i < 60 && !controller.Playback().GetState().loading_finished; ++wait_i) {
            QTest::qWait(20);
        }
        controller.TickPlayback(500);
        controller.ExecuteCommand("playback.pause");
        robot_replay::JsonValue seek_30000 = robot_replay::JsonValue::MakeObject();
        seek_30000.SetField("timestamp_ms", static_cast<int64_t>(30000));
        controller.ExecuteCommand("playback.seek", seek_30000);
        QTest::qWait(40);

        // 窗口未打开时后台数据已正常刷新，但渲染模型应为空（跳过渲染）
        if (!view_model.DetailsGroupsModel().isEmpty() || !view_model.ImagesGroupsModel().isEmpty()) {
            std::cerr << "[FAIL] Closed Details/Images panels must skip UI rendering model generation\n";
            return 1;
        }

        // 显式打开 Details / Images 窗口后，立即展示后台已刷新的最新数据
        if (!ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_details")) ||
            !ClickQmlMenuItem(window, QStringLiteral("view"), QStringLiteral("view_toggle_images"))) {
            return 1;
        }
        controller.ExecuteCommand("workspace.save_layout");
        QTest::qWait(60);

        if (!det_panel->isVisible() || !img_panel->isVisible()) {
            std::cerr << "[FAIL] Details and Images panels must be visible and docked on right sidebar after opening\n";
            return 1;
        }

        if (view_model.DetailsGroupsModel().size() != 2 ||
            view_model.ImagesGroupsModel().size() != 2) {
            std::cerr << "[FAIL] Expected 2 Details groups and 2 Images groups at t=30000\n";
            return 1;
        }

        auto collect_visual_by_name = [](QQuickItem* root_item, const QString& obj_name) {
            QList<QQuickItem*> found;
            auto walk = [&](auto& self, QQuickItem* node) -> void {
                if (node == nullptr) {
                    return;
                }
                if (node->objectName() == obj_name) {
                    found.append(node);
                }
                for (QQuickItem* ch : node->childItems()) {
                    self(self, ch);
                }
            };
            walk(walk, root_item);
            return found;
        };

        const auto det_cards = collect_visual_by_name(det_panel, QStringLiteral("detailsKvCard"));
        const auto img_cards = collect_visual_by_name(img_panel, QStringLiteral("imagesKvCard"));
        if (det_cards.size() != 5 || img_cards.size() != 3) {
            std::cerr << "[FAIL] Expected 5 Details k-v cards and 3 Images k-v cards at t=30000 (got "
                      << det_cards.size() << " and " << img_cards.size() << ")\n";
            return 1;
        }
        if (!det_cards.first()->property("cardExpanded").toBool() ||
            !img_cards.first()->property("cardExpanded").toBool()) {
            std::cerr << "[FAIL] Details and Images k-v cards must be expanded by default\n";
            return 1;
        }
        // 验证同一 Topic 分组下方的 k-v 卡片相对组标题向右缩进，层级归属清晰
        const auto det_groups = collect_visual_by_name(det_panel, QStringLiteral("detailsGroupItem"));
        const auto img_groups = collect_visual_by_name(img_panel, QStringLiteral("imagesGroupItem"));
        if (det_groups.isEmpty() || img_groups.isEmpty() ||
            det_cards.first()->mapToScene(QPointF(0, 0)).x() <=
                det_groups.first()->mapToScene(QPointF(0, 0)).x() + 6.0 ||
            img_cards.first()->mapToScene(QPointF(0, 0)).x() <=
                img_groups.first()->mapToScene(QPointF(0, 0)).x() + 6.0) {
            std::cerr << "[FAIL] Details and Images k-v cards must be indented under their Topic group header\n";
            return 1;
        }

        // 点击 Details 首张卡片标题折叠它不可触发 workspace_modified；修改 Decay 会进入工作区记忆并标脏
        const QPoint card_hdr_pt = det_cards.first()->mapToScene(QPointF(20, 12)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, card_hdr_pt);
        QTest::qWait(40);
        if (det_cards.first()->property("cardExpanded").toBool()) {
            std::cerr << "[FAIL] Clicking Details k-v card header should collapse it\n";
            return 1;
        }
        if (controller.GetState().workspace_modified) {
            std::cerr << "[FAIL] Collapsing cards in Details must NOT mark workspace_modified\n";
            return 1;
        }
        view_model.setDetailsDecayMs(50);
        view_model.setImagesDecayMs(50);
        QTest::qWait(30);
        if (!controller.GetState().workspace_modified) {
            std::cerr << "[FAIL] Editing Details/Images Decay must mark workspace_modified for workspace persistence\n";
            return 1;
        }

        // 跳到 t=30200：cam_stereo 仅剩 left 单图（不丢弃），camera_params 已超 50ms decay 消失
        robot_replay::JsonValue seek_30200 = robot_replay::JsonValue::MakeObject();
        seek_30200.SetField("timestamp_ms", static_cast<int64_t>(30200));
        controller.ExecuteCommand("playback.seek", seek_30200);
        QTest::qWait(50);
        if (view_model.DetailsGroupsModel().size() != 1 ||
            view_model.ImagesGroupsModel().size() != 1) {
            std::cerr << "[FAIL] Expired Details/Images groups must disappear beyond decay window\n";
            return 1;
        }
        const QVariantList stereo_items =
            view_model.ImagesGroupsModel().first().toMap().value(QStringLiteral("items")).toList();
        if (stereo_items.size() != 1 ||
            stereo_items.first().toMap().value(QStringLiteral("key")).toString() != QStringLiteral("left")) {
            std::cerr << "[FAIL] Unmatched stereo frame at t=30200 should show single 'left' image\n";
            return 1;
        }

        controller.ExecuteCommand("playback.stop");
        view_model.closeDetailsPanel();
        view_model.closeImagesPanel();
        QTest::qWait(30);
        std::filesystem::remove_all(di_dir, ec);
    }

    // 验证全平台自建 QML 模态日志目录选择器：
    // 前进/后退、路径输入 + Go 跳转、Name/Type/Modified 升降序排序、Show Files / Show Hidden 切换刷新、
    // 窗口与列宽调整、Workdir 与 SHARE_DIR 固定快捷按钮以及最终确认选定目录
    {
        std::error_code ec;
        const std::filesystem::path picker_root =
            std::filesystem::temp_directory_path() / "robot_replay_dir_picker_test";
        std::filesystem::remove_all(picker_root, ec);
        std::filesystem::create_directories(picker_root / "alpha_run", ec);
        std::filesystem::create_directories(picker_root / "zeta_run", ec);
        std::filesystem::create_directories(picker_root / ".hidden_run", ec);

        {
            std::ofstream f1(picker_root / "b_trace.log");
            f1 << "log\n";
        }
        {
            std::ofstream f2(picker_root / "a_cloud.bin");
            f2 << "bin\n";
        }
        {
            std::ofstream f3(picker_root / ".secret.txt");
            f3 << "secret\n";
        }

        const auto base_time = std::filesystem::file_time_type::clock::now() - std::chrono::hours(2);
        std::filesystem::last_write_time(picker_root / "alpha_run", base_time + std::chrono::minutes(10), ec);
        std::filesystem::last_write_time(picker_root / "zeta_run", base_time + std::chrono::minutes(50), ec);
        std::filesystem::last_write_time(picker_root / "b_trace.log", base_time + std::chrono::minutes(30), ec);
        std::filesystem::last_write_time(picker_root / "a_cloud.bin", base_time + std::chrono::minutes(5), ec);

        auto* browse_btn = window->findChild<QQuickItem*>(QStringLiteral("browseButton"));
        if (browse_btn == nullptr) {
            std::cerr << "[FAIL] Could not find browseButton\n";
            return 1;
        }
        click_item(browse_btn);
        QTest::qWait(50);

        auto* picker_win = window->findChild<QQuickWindow*>(QStringLiteral("directoryPickerWindow"));
        if (picker_win == nullptr || !picker_win->isVisible()) {
            std::cerr << "[FAIL] Clicking Browse... must open QML modal directoryPickerWindow\n";
            return 1;
        }
        if (!VerifyCustomWindowTitleBarHidden(picker_win, "DirectoryPickerWindow")) {
            return 1;
        }

        auto* path_input = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerPathInput"));
        auto* go_btn = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerGoButton"));
        auto* back_btn = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerBackButton"));
        auto* fwd_btn = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerForwardButton"));
        auto* workdir_btn = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerWorkdirButton"));
        auto* shared_btn = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerSharedDirButton"));
        auto* show_files_toggle = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerShowFilesToggle"));
        auto* show_hidden_toggle = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerShowHiddenToggle"));
        auto* hdr_name = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerHeaderName"));
        auto* hdr_type = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerHeaderType"));
        auto* hdr_mod = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerHeaderModified"));
        auto* select_btn = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerSelectButton"));
        auto* list_view = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerListView"));
        if (path_input == nullptr || go_btn == nullptr || back_btn == nullptr || fwd_btn == nullptr ||
            workdir_btn == nullptr || shared_btn == nullptr || show_files_toggle == nullptr ||
            show_hidden_toggle == nullptr || hdr_name == nullptr || hdr_type == nullptr ||
            hdr_mod == nullptr || select_btn == nullptr || list_view == nullptr) {
            std::cerr << "[FAIL] Missing required controls inside directoryPickerWindow\n";
            return 1;
        }

        auto click_picker = [&](QQuickItem* item) {
            const QPoint pt = item->mapToScene(QPointF(item->width() * 0.5, item->height() * 0.5)).toPoint();
            QTest::mouseClick(picker_win, Qt::LeftButton, Qt::NoModifier, pt);
            QTest::qWait(35);
        };

        // 1) 在路径框输入临时测试目录并点击 Go 直接跳转
        const QString picker_root_qstr = QString::fromStdString(picker_root.string());
        path_input->setProperty("text", picker_root_qstr);
        click_picker(go_btn);
        if (picker_win->property("currentPath").toString() != picker_root_qstr ||
            picker_win->property("dirCount").toInt() != 2 ||
            picker_win->property("fileCount").toInt() != 0 ||
            list_view->property("count").toInt() != 2) {
            std::cerr << "[FAIL] Go button did not jump to test directory or default filter count mismatch\n";
            return 1;
        }

        // 2) 非法路径应展示错误条且保留当前有效目录
        path_input->setProperty("text", picker_root_qstr + QStringLiteral("/non_existent_dir_xyz"));
        click_picker(go_btn);
        if (picker_win->property("errorMessage").toString().isEmpty() ||
            picker_win->property("currentPath").toString() != picker_root_qstr) {
            std::cerr << "[FAIL] Invalid path must show error banner without losing current directory\n";
            return 1;
        }

        // 3) 勾选 Show Files 与 Show Hidden 后列表必须立即正确刷新，取消勾选后恢复
        click_picker(show_files_toggle);
        if (!picker_win->property("showFiles").toBool() ||
            picker_win->property("fileCount").toInt() != 2 ||
            list_view->property("count").toInt() != 4) {
            std::cerr << "[FAIL] Enabling Show Files must refresh list to 2 folders + 2 files\n";
            return 1;
        }

        click_picker(show_hidden_toggle);
        if (!picker_win->property("showHidden").toBool() ||
            picker_win->property("dirCount").toInt() != 3 ||
            picker_win->property("fileCount").toInt() != 3 ||
            list_view->property("count").toInt() != 6) {
            std::cerr << "[FAIL] Enabling Show Hidden must refresh list to include .hidden_run and .secret.txt\n";
            return 1;
        }

        // 取消 Show Hidden 回到 4 项（2 文件夹 + 2 文件），检查各列升降序排序
        click_picker(show_hidden_toggle);
        if (list_view->property("count").toInt() != 4) {
            std::cerr << "[FAIL] Disabling Show Hidden must immediately hide hidden entries\n";
            return 1;
        }

        // 默认按 Name 升序：a_cloud.bin 应在首行；再次点击 Name 表头切换降序：zeta_run 应在首行
        auto* row0_name_asc = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerRow_0"));
        if (row0_name_asc == nullptr || row0_name_asc->property("name").toString() != QStringLiteral("a_cloud.bin")) {
            std::cerr << "[FAIL] Expected a_cloud.bin first under Name ascending sort\n";
            return 1;
        }
        click_picker(hdr_name);
        auto* row0_name_desc = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerRow_0"));
        if (row0_name_desc == nullptr ||
            picker_win->property("sortAscending").toBool() ||
            row0_name_desc->property("name").toString() != QStringLiteral("zeta_run")) {
            std::cerr << "[FAIL] Expected zeta_run first under Name descending sort\n";
            return 1;
        }

        // 按 Type 升序（BIN File -> Folder -> LOG File）与降序（LOG File 在首）
        click_picker(hdr_type);
        auto* row0_type_asc = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerRow_0"));
        if (row0_type_asc == nullptr || row0_type_asc->property("typeLabel").toString() != QStringLiteral("BIN File")) {
            std::cerr << "[FAIL] Expected BIN File first under Type ascending sort\n";
            return 1;
        }
        click_picker(hdr_type);
        auto* row0_type_desc = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerRow_0"));
        if (row0_type_desc == nullptr || row0_type_desc->property("typeLabel").toString() != QStringLiteral("LOG File")) {
            std::cerr << "[FAIL] Expected LOG File first under Type descending sort\n";
            return 1;
        }

        // 按 Modified 升序（a_cloud.bin 最早）与降序（zeta_run 最新）
        click_picker(hdr_mod);
        auto* row0_mod_asc = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerRow_0"));
        if (row0_mod_asc == nullptr || row0_mod_asc->property("name").toString() != QStringLiteral("a_cloud.bin")) {
            std::cerr << "[FAIL] Expected oldest entry a_cloud.bin first under Modified ascending sort\n";
            return 1;
        }
        click_picker(hdr_mod);
        auto* row0_mod_desc = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerRow_0"));
        if (row0_mod_desc == nullptr || row0_mod_desc->property("name").toString() != QStringLiteral("zeta_run")) {
            std::cerr << "[FAIL] Expected newest entry zeta_run first under Modified descending sort\n";
            return 1;
        }

        // 4) 验证目录选择器图标按钮配置（全部无框纯图标）及历史栈
        auto* up_btn = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerUpButton"));
        if (up_btn == nullptr ||
            !back_btn->property("iconSource").toString().endsWith(QStringLiteral("backward.png")) ||
            !back_btn->property("borderless").toBool() ||
            !fwd_btn->property("iconSource").toString().endsWith(QStringLiteral("forward.png")) ||
            !fwd_btn->property("borderless").toBool() ||
            !up_btn->property("iconSource").toString().endsWith(QStringLiteral("up.png")) ||
            !up_btn->property("borderless").toBool() ||
            !go_btn->property("iconSource").toString().endsWith(QStringLiteral("go.png")) ||
            !go_btn->property("borderless").toBool() ||
            !workdir_btn->property("iconSource").toString().endsWith(QStringLiteral("workdir.png")) ||
            !workdir_btn->property("borderless").toBool() ||
            !shared_btn->property("iconSource").toString().endsWith(QStringLiteral("favorites.png")) ||
            !shared_btn->property("borderless").toBool() ||
            FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerOptionsBar")) != nullptr ||
            FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerSelectedPathText")) != nullptr) {
            std::cerr << "[FAIL] Directory picker navigation/shortcut icon button config mismatch\n";
            return 1;
        }
        click_picker(shared_btn);
        if (picker_win->property("currentPath").toString() != view_model.sharedLogDirectoryPath() ||
            shared_btn->property("active").toBool()) {
            std::cerr << "[FAIL] SHARE_DIR shortcut button did not jump cleanly as a plain button\n";
            return 1;
        }
        click_picker(workdir_btn);
        if (picker_win->property("currentPath").toString() != view_model.workingDirectoryPath() ||
            workdir_btn->property("active").toBool()) {
            std::cerr << "[FAIL] Work Dir shortcut button did not jump cleanly as a plain button\n";
            return 1;
        }
        click_picker(back_btn);
        if (picker_win->property("currentPath").toString() != view_model.sharedLogDirectoryPath()) {
            std::cerr << "[FAIL] Back button did not return to SHARE_DIR\n";
            return 1;
        }
        click_picker(back_btn);
        if (picker_win->property("currentPath").toString() != picker_root_qstr) {
            std::cerr << "[FAIL] Second Back click did not return to picker_root\n";
            return 1;
        }
        click_picker(fwd_btn);
        if (picker_win->property("currentPath").toString() != view_model.sharedLogDirectoryPath()) {
            std::cerr << "[FAIL] Forward button did not advance back to SHARE_DIR\n";
            return 1;
        }
        click_picker(back_btn);

        // 5) 验证窗口尺寸与三列列宽调整约束有效
        picker_win->setWidth(920);
        picker_win->setHeight(600);
        picker_win->setProperty("desiredTypeColWidth", 150.0);
        picker_win->setProperty("desiredModifiedColWidth", 200.0);
        QTest::qWait(30);
        const double name_col_w = picker_win->property("nameColWidth").toDouble();
        const double type_col_w = picker_win->property("typeColWidth").toDouble();
        const double mod_col_w = picker_win->property("modifiedColWidth").toDouble();
        if (std::abs(type_col_w - 150.0) > 1.0 || std::abs(mod_col_w - 200.0) > 1.0 || name_col_w < 180.0) {
            std::cerr << "[FAIL] Directory picker column width resizing failed\n";
            return 1;
        }

        // 6) 单击选中 zeta_run 目录并点击 Select，应关闭弹窗并更新回放日志目录（且不预加载）
        click_picker(show_files_toggle);  // 关闭 Show Files，确保列表仅含目录
        auto* row0_dir = FindItemByObjectName(picker_win->contentItem(), QStringLiteral("dirPickerRow_0"));
        if (row0_dir == nullptr) {
            std::cerr << "[FAIL] Could not find first directory row for selection\n";
            return 1;
        }
        const QString expected_selected = row0_dir->property("path").toString();
        click_picker(row0_dir);
        click_picker(select_btn);
        QTest::qWait(40);
        if (picker_win->isVisible() ||
            QString::fromStdString(controller.Playback().GetState().log_directory) != expected_selected ||
            controller.Playback().GetState().has_data) {
            std::cerr << "[FAIL] Selecting folder in QML directory picker must close window and set log directory without preloading\n";
            return 1;
        }

        std::filesystem::remove_all(picker_root, ec);
    }

    }  // if (!only_tracks)

    // 验证 Tracks 按钮与非模态 Tracks 窗口：分组过滤、左右同步悬浮高亮（含组名行）、加载进度与 TopicSlice 高亮
    {
        auto* tracks_btn = FindItemByObjectName(window->contentItem(), QStringLiteral("tracksButton"));
        auto* step_row = FindItemByObjectName(window->contentItem(), QStringLiteral("playbackControlRow"));
        if (tracks_btn == nullptr || step_row == nullptr) {
            std::cerr << "[FAIL] Could not find tracksButton in playbackControlRow\n";
            return 1;
        }
        if (tracks_btn->property("iconSource").toString() != QStringLiteral(":/ui_icons/tracks.png") ||
            !tracks_btn->property("borderless").toBool() ||
            !tracks_btn->property("text").toString().isEmpty()) {
            std::cerr << "[FAIL] tracksButton must be a borderless icon button using :/ui_icons/tracks.png\n";
            return 1;
        }

        // 点击 Tracks 按钮打开非模态窗口
        if (!ClickQmlItem(window, tracks_btn)) {
            std::cerr << "[FAIL] Failed to click Tracks button\n";
            return 1;
        }
        QTest::qWait(40);

        auto* tracks_win = window->findChild<QQuickWindow*>(QStringLiteral("tracksWindow"));
        if (tracks_win == nullptr || !tracks_win->isVisible()) {
            std::cerr << "[FAIL] Clicking Tracks button must open TracksWindow\n";
            return 1;
        }
        if (!VerifyCustomWindowTitleBarHidden(tracks_win, "TracksWindow")) {
            return 1;
        }
        if (tracks_win->modality() != Qt::NonModal) {
            std::cerr << "[FAIL] TracksWindow must be non-modal (Qt::NonModal)\n";
            return 1;
        }
        if (!controller.GetState().tracks_window_open) {
            std::cerr << "[FAIL] AppState::tracks_window_open must be true when TracksWindow is open\n";
            return 1;
        }

        // 校验左侧仅列出已开启且绑定非空 Topic 的渲染器，并按渲染器类型分组（不含 Grid/Axes）
        const auto rows = view_model.BuildTrackRows();
        bool saw_group = false;
        bool saw_topic = false;
        for (const auto& row : rows) {
            if (row.renderer_kind == robot_replay::RendererKind::Grid ||
                row.renderer_kind == robot_replay::RendererKind::Axes) {
                std::cerr << "[FAIL] TracksWindow must not list Grid or Axes renderers\n";
                return 1;
            }
            if (row.is_group) {
                saw_group = true;
            } else {
                saw_topic = true;
                if (row.topic.empty()) {
                    std::cerr << "[FAIL] TracksWindow topic row must have non-empty topic\n";
                    return 1;
                }
            }
        }
        if (!saw_group || !saw_topic) {
            std::cerr << "[FAIL] Default workspace must produce grouped topic rows in TracksWindow\n";
            return 1;
        }

        // 校验鼠标悬浮左侧组名行与 Topic 行、右侧组名行与轨道行均同步高亮整行
        auto* first_group_row = FindItemByObjectName(
            tracks_win->contentItem(),
            QStringLiteral("tracksGroupRow_") +
                QString::fromStdString(robot_replay::RendererKindToString(rows[0].renderer_kind)));
        auto* right_canvas =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("trackTimelineCanvas"));
        if (first_group_row == nullptr || right_canvas == nullptr) {
            std::cerr << "[FAIL] Could not find TracksWindow group row or right timeline canvas\n";
            return 1;
        }

        // 悬浮左侧第 0 行（组名行）
        const QPoint left_group_pt = first_group_row
                                         ->mapToScene(QPointF(first_group_row->width() * 0.5,
                                                              first_group_row->height() * 0.5))
                                         .toPoint();
        QTest::mouseMove(tracks_win, left_group_pt);
        QTest::qWait(30);
        if (tracks_win->property("hoveredRowIndex").toInt() != 0 ||
            right_canvas->property("hoveredRowIndex").toInt() != 0) {
            std::cerr << "[FAIL] Hovering left group header row must highlight row 0 on both left and right\n";
            return 1;
        }

        // 悬浮右侧第 0 行（组名行）与第 1 行（Topic 轨道行）
        const int group_h = tracks_win->property("groupRowHeight").toInt();
        const int topic_h = tracks_win->property("topicRowHeight").toInt();
        const QPoint right_group_pt =
            right_canvas->mapToScene(QPointF(right_canvas->width() * 0.5, group_h * 0.5)).toPoint();
        QTest::mouseMove(tracks_win, right_group_pt);
        QTest::qWait(30);
        if (tracks_win->property("hoveredRowIndex").toInt() != 0 ||
            right_canvas->property("hoveredRowIndex").toInt() != 0) {
            std::cerr << "[FAIL] Hovering right side of group header row must highlight row 0 on both sides\n";
            return 1;
        }

        const QPoint right_topic_pt =
            right_canvas->mapToScene(QPointF(right_canvas->width() * 0.5, group_h + topic_h * 0.5))
                .toPoint();
        QTest::mouseMove(tracks_win, right_topic_pt);
        QTest::qWait(30);
        if (tracks_win->property("hoveredRowIndex").toInt() != 1 ||
            right_canvas->property("hoveredRowIndex").toInt() != 1) {
            std::cerr << "[FAIL] Hovering right side of topic row 1 must highlight row 1 on both sides\n";
            return 1;
        }

        // 生成样本日志并启动播放，验证加载进度、TopicSlice 命中与 TracksWindow 实时刷新
        std::error_code tracks_ec;
        const auto tracks_sample_dir =
            std::filesystem::temp_directory_path(tracks_ec) / "robot_replay_tracks_ui_test";
        std::filesystem::remove_all(tracks_sample_dir, tracks_ec);
        std::filesystem::create_directories(tracks_sample_dir, tracks_ec);
        {
            std::ofstream pose_out(tracks_sample_dir / "pose.txt");
            for (int i = 0; i < 60; ++i) {
                pose_out << (10000 + i * 100) << " " << i << " " << (i * 0.1) << " 0.0 0.0 0.0\n";
            }
            std::ofstream log_out(tracks_sample_dir / "runtime.log");
            for (int i = 0; i < 60; ++i) {
                log_out << (10000 + i * 100) << "|INFO|nav|tracks_msg_" << i << "\n";
            }
        }

        view_model.setTargetSpeed(QStringLiteral("1x"));
        view_model.setLogDirectory(QString::fromStdString(tracks_sample_dir.string()));
        view_model.togglePlayPause();
        for (int iter = 0; iter < 40 && !controller.Playback().GetState().loading_finished; ++iter) {
            controller.TickPlayback(50);
            QTest::qWait(15);
        }
        for (int step = 0; step < 8; ++step) {
            controller.TickPlayback(50);
        }
        if (view_model.IsPlaying()) {
            view_model.togglePlayPause();
        }
        QTest::qWait(40);

        const auto pb_after = controller.Playback().GetState();
        if (!pb_after.has_data || pb_after.loaded_end_ts_ms <= pb_after.start_ts_ms) {
            std::cerr << "[FAIL] Sample log failed to load during TracksWindow playback test\n";
            return 1;
        }

        const auto rows_playing = view_model.BuildTrackRows();
        bool found_active_slice = false;
        bool found_occupied_pixel = false;
        for (const auto& r : rows_playing) {
            if (!r.is_group && r.has_matched_slice) {
                found_active_slice = true;
            }
            if (!r.is_group) {
                std::vector<uint8_t> occ(200, 0);
                view_model.MarkTrackOccupiedPixels(
                    r.data_type, r.topic, pb_after.start_ts_ms, pb_after.loaded_end_ts_ms, 200, occ);
                for (uint8_t v : occ) {
                    if (v != 0) {
                        found_occupied_pixel = true;
                        break;
                    }
                }
            }
        }
        if (!found_active_slice || !found_occupied_pixel) {
            std::cerr << "[FAIL] TracksWindow must display loaded track rectangles and active TopicSlice\n";
            return 1;
        }

        // 验证底部小地图高度（约等于 3 条轨道）、滚轮缩放与拖拽平移
        auto* minimap_bar = FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksMinimapBar"));
        auto* minimap_card = FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksMinimapCard"));
        auto* preview_card = FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksPreviewCard"));
        auto* topics_card = FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksTopicsCard"));
        auto* timeline_card = FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksTimelineCard"));
        auto* minimap_mouse = FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksMinimapMouse"));
        if (minimap_bar == nullptr || minimap_mouse == nullptr ||
            minimap_card == nullptr || minimap_card->property("radius").toDouble() <= 0.0 ||
            preview_card == nullptr || preview_card->property("radius").toDouble() <= 0.0 ||
            topics_card == nullptr || topics_card->property("radius").toDouble() > 0.0 ||
            timeline_card == nullptr) {
            std::cerr << "[FAIL] Could not find rounded tracksMinimapCard, tracksPreviewCard, tracksTopicsCard, tracksTimelineCard, or tracksMinimapMouse\n";
            return 1;
        }
        if (static_cast<int>(std::llround(minimap_card->height())) != topic_h * 3) {
            std::cerr << "[FAIL] Minimap height must equal 3 topic rows (" << (topic_h * 3)
                      << "), got " << minimap_card->height() << "\n";
            return 1;
        }

        const QPoint minimap_center =
            minimap_mouse->mapToScene(QPointF(minimap_mouse->width() * 0.5, minimap_mouse->height() * 0.5))
                .toPoint();
        {
            QWheelEvent zoom_in_evt(
                QPointF(minimap_center),
                QPointF(tracks_win->mapToGlobal(minimap_center)),
                QPoint(),
                QPoint(0, 240),
                Qt::NoButton,
                Qt::NoModifier,
                Qt::NoScrollPhase,
                false);
            QCoreApplication::sendEvent(tracks_win, &zoom_in_evt);
            QTest::qWait(30);
        }
        const double zoomed_start = tracks_win->property("viewStartRatio").toDouble();
        const double zoomed_end = tracks_win->property("viewEndRatio").toDouble();
        const double zoomed_span = zoomed_end - zoomed_start;
        if (!(zoomed_span < 0.95 && zoomed_span > 0.01)) {
            std::cerr << "[FAIL] Scrolling wheel up on minimap must zoom in viewport range, got ["
                      << zoomed_start << ", " << zoomed_end << "]\n";
            return 1;
        }

        // 拖拽小地图高亮矩形平移视口范围
        const double pad_px = tracks_win->property("timelineHorizontalPadding").toDouble();
        const double usable_minimap_w = std::max(1.0, minimap_mouse->width() - 2.0 * pad_px);
        const double vp_center_local_x = pad_px + ((zoomed_start + zoomed_end) * 0.5) * usable_minimap_w;
        const QPoint drag_from =
            minimap_mouse->mapToScene(QPointF(vp_center_local_x, minimap_mouse->height() * 0.5)).toPoint();
        const QPoint drag_to =
            minimap_mouse->mapToScene(QPointF(vp_center_local_x + 40.0, minimap_mouse->height() * 0.5)).toPoint();
        QTest::mousePress(tracks_win, Qt::LeftButton, Qt::NoModifier, drag_from);
        QTest::mouseMove(tracks_win, drag_to);
        QTest::mouseRelease(tracks_win, Qt::LeftButton, Qt::NoModifier, drag_to);
        QTest::qWait(30);
        const double panned_start = tracks_win->property("viewStartRatio").toDouble();
        const double panned_end = tracks_win->property("viewEndRatio").toDouble();
        if (!(panned_start > zoomed_start + 0.01 && std::abs((panned_end - panned_start) - zoomed_span) < 0.02)) {
            std::cerr << "[FAIL] Dragging minimap highlight rect must pan viewport preserving span\n";
            return 1;
        }

        // 复位视口以便测试完整时间轴上的标尺悬浮与数据块点击预览
        QMetaObject::invokeMethod(tracks_win, "resetViewportRange");
        QTest::qWait(25);

        // 验证轨道上方标尺悬浮：显示时间 Tooltip 与浅红色纵向参考线
        auto* ruler_mouse = FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksRulerMouse"));
        auto* ruler_tooltip = FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksRulerTooltip"));
        auto* ruler_line = FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksRulerHoverLine"));
        if (ruler_mouse == nullptr || ruler_tooltip == nullptr || ruler_line == nullptr) {
            std::cerr << "[FAIL] Could not find ruler mouse, tooltip, or hover line\n";
            return 1;
        }
        const QPoint ruler_pt =
            ruler_mouse->mapToScene(QPointF(ruler_mouse->width() * 0.4, ruler_mouse->height() * 0.5)).toPoint();
        QTest::mouseMove(tracks_win, ruler_pt);
        QTest::qWait(30);
        if (!tracks_win->property("rulerHoverActive").toBool() ||
            !ruler_tooltip->isVisible() ||
            !ruler_line->isVisible()) {
            std::cerr << "[FAIL] Hovering ruler must show time tooltip and light-red vertical line\n";
            return 1;
        }

        // 验证鼠标悬浮在轨道数据小矩形上时命中高亮，点击后右侧预览窗口显示详细信息
        int target_topic_row = -1;
        for (size_t i = 0; i < rows_playing.size(); ++i) {
            if (!rows_playing[i].is_group && rows_playing[i].has_matched_slice) {
                target_topic_row = static_cast<int>(i);
                break;
            }
        }
        if (target_topic_row < 0) {
            std::cerr << "[FAIL] Expected at least one topic row with data for click preview test\n";
            return 1;
        }
        double target_row_y = 0.0;
        for (int i = 0; i < target_topic_row; ++i) {
            target_row_y += rows_playing[static_cast<size_t>(i)].is_group ? group_h : topic_h;
        }
        target_row_y += topic_h * 0.5;
        const double total_span_ms = static_cast<double>(pb_after.loaded_end_ts_ms - pb_after.start_ts_ms);
        const double tick_ratio =
            (total_span_ms > 0.0)
                ? static_cast<double>(rows_playing[static_cast<size_t>(target_topic_row)].matched_ts_ms -
                                      pb_after.start_ts_ms) /
                      total_span_ms
                : 0.0;
        const double usable_canvas_w = std::max(1.0, right_canvas->width() - 2.0 * pad_px);
        const QPoint tick_scene_pt =
            right_canvas->mapToScene(QPointF(pad_px + tick_ratio * usable_canvas_w, target_row_y)).toPoint();
        QTest::mouseMove(tracks_win, tick_scene_pt);
        QTest::qWait(30);
        auto* tick_tooltip =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksTickTooltip"));
        if (!right_canvas->property("hasHoveredTick").toBool() ||
            tick_tooltip == nullptr ||
            !tick_tooltip->isVisible() ||
            tick_tooltip->mapToScene(QPointF(0, 0)).y() >= tick_scene_pt.y()) {
            std::cerr << "[FAIL] Hovering over a track data rectangle must show full-height hovered tick and immediate timestamp tooltip above it\n";
            return 1;
        }
        QTest::mouseClick(tracks_win, Qt::LeftButton, Qt::NoModifier, tick_scene_pt);
        QTest::qWait(40);
        auto* preview_topic_txt =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksPreviewTopicText"));
        auto* preview_json_txt =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksPreviewJsonText"));
        if (!tracks_win->property("hasSelectedTick").toBool() ||
            preview_topic_txt == nullptr ||
            preview_topic_txt->property("text").toString().isEmpty() ||
            preview_json_txt == nullptr ||
            preview_json_txt->property("text").toString().isEmpty()) {
            std::cerr << "[FAIL] Clicking a track data rectangle must display detailed info in right preview pane\n";
            return 1;
        }
        auto* raw_json_card =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksPreviewRawJsonCard"));
        auto* raw_json_header =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksPreviewRawJsonHeader"));
        if (raw_json_card == nullptr || raw_json_header == nullptr ||
            raw_json_card->property("expanded").toBool() || preview_json_txt->isVisible()) {
            std::cerr << "[FAIL] Raw JSON preview card must be collapsed by default\n";
            return 1;
        }
        if (!ClickQmlItem(tracks_win, raw_json_header) ||
            !raw_json_card->property("expanded").toBool() || !preview_json_txt->isVisible()) {
            std::cerr << "[FAIL] Clicking Raw JSON preview card header must expand JSON content\n";
            return 1;
        }

        // 验证按住小矩形左右拖拽：实时刷新预览时间戳，且即使纵坐标越过当前轨道仍严格锁定在原轨道上
        const QString locked_topic = tracks_win->property("selectedTickTopic").toString();
        const double locked_ts_before = tracks_win->property("selectedTickTsMs").toDouble();
        const QPoint scrub_drag_to =
            right_canvas->mapToScene(QPointF(pad_px + 0.85 * usable_canvas_w, target_row_y + 90.0)).toPoint();
        QTest::mousePress(tracks_win, Qt::LeftButton, Qt::NoModifier, tick_scene_pt);
        QTest::mouseMove(tracks_win, scrub_drag_to);
        QTest::qWait(30);
        const QString locked_topic_during = tracks_win->property("selectedTickTopic").toString();
        const double locked_ts_during = tracks_win->property("selectedTickTsMs").toDouble();
        const int hovered_row_during = tracks_win->property("hoveredRowIndex").toInt();
        QTest::mouseRelease(tracks_win, Qt::LeftButton, Qt::NoModifier, scrub_drag_to);
        QTest::qWait(25);
        if (locked_topic_during != locked_topic ||
            hovered_row_during != target_topic_row ||
            std::abs(locked_ts_during - locked_ts_before) < 1.0) {
            std::cerr << "[FAIL] Dragging a track tick must stay locked to its original row even when moving vertically off-row and live-update preview\n";
            return 1;
        }

        // 验证垂直滚动条已位于左侧 Topics 区域内部
        auto* left_pane_item =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksLeftPane"));
        auto* vscroll_in_left =
            left_pane_item ? FindItemByObjectName(left_pane_item, QStringLiteral("tracksVScrollBar")) : nullptr;
        if (vscroll_in_left == nullptr) {
            std::cerr << "[FAIL] Vertical scrollbar must be located inside tracksLeftPane\n";
            return 1;
        }

        // 验证 Tracks 状态栏与标尺点击跳转 / 轨道小矩形右键单击跳转（仅限已播放快照区间，右键不支持拖拽）
        auto* tracks_status_bar =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksStatusBar"));
        auto* tracks_status_text =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksStatusHintText"));
        if (tracks_status_bar == nullptr || !tracks_status_bar->isVisible() ||
            tracks_status_text == nullptr || tracks_status_text->property("text").toString().isEmpty()) {
            std::cerr << "[FAIL] TracksWindow must display bottom status bar with operation hint text\n";
            return 1;
        }

        // 暂停回放并确保同时存在已播区间（含快照）与未播区间（无快照）
        if (view_model.IsPlaying()) {
            view_model.togglePlayPause();
            QTest::qWait(25);
        }
        auto pb_seek = controller.Playback().GetState();
        if (pb_seek.max_played_ts_ms < pb_seek.start_ts_ms + 300) {
            view_model.togglePlayPause();
            controller.TickPlayback(400);
            view_model.togglePlayPause();
            QTest::qWait(30);
            pb_seek = controller.Playback().GetState();
        }
        if (!(pb_seek.max_played_ts_ms >= pb_seek.start_ts_ms + 200 &&
              pb_seek.max_played_ts_ms < pb_seek.loaded_end_ts_ms - 200)) {
            std::cerr << "[FAIL] Expected partial playback window with both played and unplayed regions: start="
                      << pb_seek.start_ts_ms << " max_played=" << pb_seek.max_played_ts_ms
                      << " loaded_end=" << pb_seek.loaded_end_ts_ms << "\n";
            return 1;
        }

        const double seek_span_ms = static_cast<double>(pb_seek.loaded_end_ts_ms - pb_seek.start_ts_ms);
        const double usable_ruler_w = std::max(1.0, ruler_mouse->width() - 2.0 * pad_px);

        // 验证按阶段区分快照仓库（深色）与待分发队列（浅色）：部分回放时两类像素必须同时存在且前深后浅
        {
            const auto& target_row = rows_playing[static_cast<size_t>(target_topic_row)];
            std::vector<uint8_t> store_px(200, 0);
            std::vector<uint8_t> staging_px(200, 0);
            view_model.MarkTrackOccupiedPixelsByStage(
                target_row.data_type,
                target_row.topic,
                pb_seek.start_ts_ms,
                pb_seek.loaded_end_ts_ms,
                200,
                store_px,
                staging_px);
            bool has_store_px = false;
            bool has_staged_only_px = false;
            for (size_t i = 0; i < 200; ++i) {
                if (store_px[i] != 0) {
                    has_store_px = true;
                }
                if (store_px[i] == 0 && staging_px[i] != 0) {
                    has_staged_only_px = true;
                }
            }
            if (!has_store_px || !has_staged_only_px) {
                std::cerr << "[FAIL] Partial playback must distinguish in-snapshot pixels from staged-only pixels\n";
                return 1;
            }
        }
        const int64_t ts_before_unplayed_ruler = controller.Playback().GetState().current_ts_ms;

        // 1) 右键点击标尺未播区域（> maxPlayedTsMs）：不应跳转，且状态栏显示未播提示，Tooltip 位于标尺上方
        const double unplayed_ts = static_cast<double>(pb_seek.loaded_end_ts_ms - 100);
        const double unplayed_ratio = (unplayed_ts - pb_seek.start_ts_ms) / seek_span_ms;
        const QPoint ruler_unplayed_pt =
            ruler_mouse->mapToScene(QPointF(pad_px + unplayed_ratio * usable_ruler_w, ruler_mouse->height() * 0.5))
                .toPoint();
        QTest::mouseMove(tracks_win, ruler_unplayed_pt);
        QTest::qWait(25);
        if (!tracks_status_text->property("text").toString().contains(QStringLiteral("Unplayed"))) {
            std::cerr << "[FAIL] Hovering unplayed ruler region must update Tracks status bar hint\n";
            return 1;
        }
        if (ruler_tooltip->mapToScene(QPointF(0, 0)).y() >= ruler_mouse->mapToScene(QPointF(0, 0)).y()) {
            std::cerr << "[FAIL] Ruler hover tooltip must pop out above the ruler\n";
            return 1;
        }
        auto* view_span_lbl =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksViewSpanLabel"));
        const QString span_txt = view_span_lbl ? view_span_lbl->property("text").toString() : QString();
        if (view_span_lbl == nullptr ||
            (!span_txt.contains(QStringLiteral("ms/cell)")) &&
             !span_txt.contains(QStringLiteral("s/cell)")) &&
             !span_txt.contains(QStringLiteral("min/cell)")))) {
            std::cerr << "[FAIL] Ruler left span label must include per-cell duration like '(Xms/cell)' or '(Xs/cell)'\n";
            return 1;
        }
        QTest::mouseClick(tracks_win, Qt::RightButton, Qt::NoModifier, ruler_unplayed_pt);
        QTest::qWait(30);
        if (controller.Playback().GetState().current_ts_ms != ts_before_unplayed_ruler) {
            std::cerr << "[FAIL] Right-clicking unplayed region on ruler must not seek\n";
            return 1;
        }

        // 2) 左键点击标尺已播区域不应跳转；右键单击标尺已播区域（<= maxPlayedTsMs）直接跳转
        const double played_ruler_ts = static_cast<double>(pb_seek.start_ts_ms + 100);
        const double played_ruler_ratio = (played_ruler_ts - pb_seek.start_ts_ms) / seek_span_ms;
        const QPoint ruler_played_pt =
            ruler_mouse->mapToScene(QPointF(pad_px + played_ruler_ratio * usable_ruler_w, ruler_mouse->height() * 0.5))
                .toPoint();
        QTest::mouseMove(tracks_win, ruler_played_pt);
        QTest::mouseClick(tracks_win, Qt::LeftButton, Qt::NoModifier, ruler_played_pt);
        QTest::qWait(25);
        if (controller.Playback().GetState().current_ts_ms != ts_before_unplayed_ruler) {
            std::cerr << "[FAIL] Left-clicking ruler must not seek (only right-click seeks)\n";
            return 1;
        }
        QTest::mouseClick(tracks_win, Qt::RightButton, Qt::NoModifier, ruler_played_pt);
        QTest::qWait(30);
        if (std::llabs(controller.Playback().GetState().current_ts_ms - static_cast<int64_t>(played_ruler_ts)) > 25) {
            std::cerr << "[FAIL] Right-clicking played region on ruler must seek to clicked timestamp\n";
            return 1;
        }

        // 3) 右键单击轨道上未播放的小矩形：不可跳转
        const int64_t ts_before_right_unplayed = controller.Playback().GetState().current_ts_ms;
        const QPoint tick_unplayed_pt =
            right_canvas->mapToScene(QPointF(pad_px + unplayed_ratio * usable_canvas_w, target_row_y)).toPoint();
        QTest::mouseMove(tracks_win, tick_unplayed_pt);
        QTest::mouseClick(tracks_win, Qt::RightButton, Qt::NoModifier, tick_unplayed_pt);
        QTest::qWait(30);
        if (controller.Playback().GetState().current_ts_ms != ts_before_right_unplayed) {
            std::cerr << "[FAIL] Right-clicking an unplayed track data block must not seek\n";
            return 1;
        }

        // 4) 右键单击轨道上已播放的小矩形：直接跳转到该小矩形精确时间戳
        const int64_t played_tick_ts = pb_seek.start_ts_ms + 200;
        const double played_tick_ratio = static_cast<double>(played_tick_ts - pb_seek.start_ts_ms) / seek_span_ms;
        const QPoint tick_played_pt =
            right_canvas->mapToScene(QPointF(pad_px + played_tick_ratio * usable_canvas_w, target_row_y)).toPoint();
        QTest::mouseMove(tracks_win, tick_played_pt);
        QTest::mouseClick(tracks_win, Qt::RightButton, Qt::NoModifier, tick_played_pt);
        QTest::qWait(30);
        if (controller.Playback().GetState().current_ts_ms != played_tick_ts) {
            std::cerr << "[FAIL] Right-clicking a played track data block must seek to its exact timestamp ("
                      << played_tick_ts << "), got " << controller.Playback().GetState().current_ts_ms << "\n";
            return 1;
        }

        // 5) 右键按住拖拽：不触发任何拖拽/滑动跳转
        const QPoint tick_start_pt =
            right_canvas->mapToScene(QPointF(pad_px, target_row_y)).toPoint();
        QTest::mousePress(tracks_win, Qt::RightButton, Qt::NoModifier, tick_played_pt);
        QTest::mouseMove(tracks_win, tick_start_pt);
        QTest::mouseRelease(tracks_win, Qt::RightButton, Qt::NoModifier, tick_start_pt);
        QTest::qWait(30);
        if (controller.Playback().GetState().current_ts_ms != played_tick_ts) {
            std::cerr << "[FAIL] Right-button drag on track must not trigger any seek or slide\n";
            return 1;
        }

        // 验证点击组名行可折叠并再次点击展开该组
        const int rows_before_fold = tracks_win->property("visibleTrackRows").toList().size();
        const QString first_group_kind =
            QString::fromStdString(robot_replay::RendererKindToString(rows_playing.front().renderer_kind));
        auto* fold_group_row = FindItemByObjectName(
            tracks_win->contentItem(),
            QStringLiteral("tracksGroupRow_") + first_group_kind);
        if (fold_group_row == nullptr || !ClickQmlItem(tracks_win, fold_group_row)) {
            std::cerr << "[FAIL] Failed to click group header row to collapse\n";
            return 1;
        }
        QTest::qWait(30);
        const int rows_after_fold = tracks_win->property("visibleTrackRows").toList().size();
        if (rows_after_fold >= rows_before_fold) {
            std::cerr << "[FAIL] Clicking group header row must collapse its topic rows\n";
            return 1;
        }
        fold_group_row = FindItemByObjectName(
            tracks_win->contentItem(),
            QStringLiteral("tracksGroupRow_") + first_group_kind);
        if (fold_group_row == nullptr || !ClickQmlItem(tracks_win, fold_group_row)) {
            std::cerr << "[FAIL] Failed to click group header row to expand\n";
            return 1;
        }
        QTest::qWait(30);
        if (tracks_win->property("visibleTrackRows").toList().size() != rows_before_fold) {
            std::cerr << "[FAIL] Clicking collapsed group row again must expand its topic rows\n";
            return 1;
        }

        // 验证 Topics (N) 格式、Group by 下拉切换（Renderer / Data Type / None）、图标按钮与精细滚轮平移
        auto* topic_count_lbl =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksTopicCountLabel"));
        auto* group_by_lbl =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksGroupByLabel"));
        auto* group_by_drop =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksGroupByDropdown"));
        auto* copy_btn =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksCopyPreviewButton"));
        auto* reset_btn =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksResetZoomButton"));
        if (topic_count_lbl == nullptr ||
            !topic_count_lbl->property("text").toString().startsWith(QStringLiteral("Topics (")) ||
            group_by_lbl == nullptr || group_by_drop == nullptr ||
            copy_btn == nullptr || copy_btn->property("iconSource").toString() != QStringLiteral(":/ui_icons/copy.png") ||
            copy_btn->property("tooltipText").toString() != QStringLiteral("Copy JSON") ||
            reset_btn == nullptr || reset_btn->property("iconSource").toString() != QStringLiteral(":/ui_icons/undo.png") ||
            reset_btn->property("tooltipText").toString() != QStringLiteral("Reset")) {
            std::cerr << "[FAIL] Tracks header format, Group by controls, or icon buttons mismatch\n";
            return 1;
        }

        const int enabled_topic_cnt = tracks_win->property("enabledTopicCount").toInt();
        view_model.setTracksGroupBy(QStringLiteral("data_type"));
        QTest::qWait(30);
        const QVariantList dt_rows = tracks_win->property("visibleTrackRows").toList();
        bool has_dt_group = false;
        for (const QVariant& v : dt_rows) {
            if (v.toMap().value(QStringLiteral("isGroup")).toBool()) {
                has_dt_group = true;
                break;
            }
        }
        if (!has_dt_group) {
            std::cerr << "[FAIL] Group by Data Type must produce DataType group header rows\n";
            return 1;
        }

        view_model.setTracksGroupBy(QStringLiteral("none"));
        QTest::qWait(30);
        const QVariantList flat_rows = tracks_win->property("visibleTrackRows").toList();
        bool any_group_in_none = false;
        for (const QVariant& v : flat_rows) {
            if (v.toMap().value(QStringLiteral("isGroup")).toBool()) {
                any_group_in_none = true;
                break;
            }
        }
        if (any_group_in_none || flat_rows.size() != enabled_topic_cnt) {
            std::cerr << "[FAIL] Group by None must list flat topic rows without group headers\n";
            return 1;
        }

        view_model.setTracksGroupBy(QStringLiteral("renderer"));
        QTest::qWait(30);

        // 验证轨道区域滚轮精细横向平移时间轴（放大后在轨道区向下滚动应小步幅向右平移视口）
        tracks_win->setProperty("viewStartRatio", 0.2);
        tracks_win->setProperty("viewEndRatio", 0.5);
        QTest::qWait(20);
        const double fine_pan_before = tracks_win->property("viewStartRatio").toDouble();
        const QPoint track_wheel_pt =
            right_canvas->mapToScene(QPointF(right_canvas->width() * 0.5, right_canvas->height() * 0.5))
                .toPoint();
        {
            QWheelEvent fine_pan_evt(
                QPointF(track_wheel_pt),
                QPointF(tracks_win->mapToGlobal(track_wheel_pt)),
                QPoint(),
                QPoint(0, -120),
                Qt::NoButton,
                Qt::NoModifier,
                Qt::NoScrollPhase,
                false);
            QCoreApplication::sendEvent(tracks_win, &fine_pan_evt);
            QTest::qWait(30);
        }
        const double fine_pan_after = tracks_win->property("viewStartRatio").toDouble();
        const double fine_pan_delta = fine_pan_after - fine_pan_before;
        if (!(fine_pan_delta > 0.005 && fine_pan_delta < 0.05)) {
            std::cerr << "[FAIL] Wheel on tracks canvas must pan timeline horizontally in fine steps, got delta="
                      << fine_pan_delta << "\n";
            return 1;
        }

        // 验证缩小窗口高度后垂直滚动条可见且可交互拖拽，左侧 Topics 区域滚轮可上下滚动
        const int orig_tracks_h = tracks_win->height();
        tracks_win->setHeight(360);
        QTest::qWait(40);
        auto* left_flick =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksLeftFlickable"));
        auto* vscroll_mouse =
            FindItemByObjectName(tracks_win->contentItem(), QStringLiteral("tracksVScrollMouse"));
        if (left_flick != nullptr && vscroll_mouse != nullptr && vscroll_mouse->isVisible()) {
            const double y0 = left_flick->property("contentY").toDouble();
            const QPoint sb_top =
                vscroll_mouse->mapToScene(QPointF(vscroll_mouse->width() * 0.5, 10.0)).toPoint();
            const QPoint sb_bot =
                vscroll_mouse->mapToScene(QPointF(vscroll_mouse->width() * 0.5, vscroll_mouse->height() - 10.0))
                    .toPoint();
            QTest::mousePress(tracks_win, Qt::LeftButton, Qt::NoModifier, sb_top);
            QTest::mouseMove(tracks_win, sb_bot);
            QTest::mouseRelease(tracks_win, Qt::LeftButton, Qt::NoModifier, sb_bot);
            QTest::qWait(30);
            if (!(left_flick->property("contentY").toDouble() > y0 + 1.0)) {
                std::cerr << "[FAIL] Dragging tracks vertical scrollbar must scroll track rows\n";
                return 1;
            }
        }
        tracks_win->setHeight(orig_tracks_h);
        QTest::qWait(30);

        // 验证主窗口左右侧边栏相邻停靠面板的高度可拖拽调节
        view_model.setLeftPanelVisible(true);
        view_model.setSelectionPanelVisible(true);
        view_model.setDetailsPanelVisible(true);
        view_model.setDebugPanelVisible(true);
        QTest::qWait(50);

        auto* left_panel_item = FindItemByObjectName(window->contentItem(), QStringLiteral("leftPanel"));
        auto* left_splitter = FindItemByObjectName(window->contentItem(), QStringLiteral("leftDockSplitter"));
        if (left_panel_item == nullptr || left_splitter == nullptr || !left_splitter->isVisible()) {
            std::cerr << "[FAIL] Left dock splitter must be visible when Displays and Selection are both docked\n";
            return 1;
        }
        const double left_h_before = left_panel_item->height();
        const QPoint left_split_from =
            left_splitter->mapToScene(QPointF(left_splitter->width() * 0.5, 0.5)).toPoint();
        const QPoint left_split_to(left_split_from.x(), left_split_from.y() + 45);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, left_split_from);
        QTest::mouseMove(window, left_split_to);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, left_split_to);
        QTest::qWait(30);
        if (!(left_panel_item->height() > left_h_before + 25.0)) {
            std::cerr << "[FAIL] Dragging left dock splitter must resize Displays and Selection panel heights\n";
            return 1;
        }

        auto* right_splitter0 = FindItemByObjectName(window->contentItem(), QStringLiteral("rightDockSplitter_0"));
        if (right_splitter0 == nullptr || !right_splitter0->isVisible()) {
            std::cerr << "[FAIL] Right dock splitter must be visible when multiple right panels are docked\n";
            return 1;
        }
        const double right_split_y_before = right_splitter0->y();
        const QPoint right_split_from =
            right_splitter0->mapToScene(QPointF(right_splitter0->width() * 0.5, 0.5)).toPoint();
        const QPoint right_split_to(right_split_from.x(), right_split_from.y() + 40);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, right_split_from);
        QTest::mouseMove(window, right_split_to);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, right_split_to);
        QTest::qWait(30);
        if (!(right_splitter0->y() > right_split_y_before + 20.0)) {
            std::cerr << "[FAIL] Dragging right dock splitter must resize adjacent right sidebar panel heights\n";
            return 1;
        }

        view_model.stopPlayback();
        view_model.setTracksWindowOpen(false);
        QTest::qWait(30);
        if (tracks_win->isVisible() || controller.GetState().tracks_window_open) {
            std::cerr << "[FAIL] Closing TracksWindow must hide window and update tracks_window_open\n";
            return 1;
        }
        std::filesystem::remove_all(tracks_sample_dir, tracks_ec);
    }

    // 验证 Preferences 窗口中的 Async Loading（Full Speed / Adaptive）选项及即时切换
    {
        view_model.setSettingsWindowOpen(true);
        QTest::qWait(40);
        auto* pref_win = window->findChild<QQuickWindow*>(QStringLiteral("settingsWindow"));
        if (pref_win == nullptr || !pref_win->isVisible()) {
            std::cerr << "[FAIL] Failed to open SettingsWindow for Async Loading check\n";
            return 1;
        }
        auto* btn_full = FindItemByObjectName(
            pref_win->contentItem(), QStringLiteral("prefAsyncLoadFullSpeed"));
        auto* btn_adaptive = FindItemByObjectName(
            pref_win->contentItem(), QStringLiteral("prefAsyncLoadAdaptive"));
        if (btn_full == nullptr || btn_adaptive == nullptr) {
            std::cerr << "[FAIL] Could not find Async Loading preference buttons in SettingsWindow\n";
            return 1;
        }
        if (view_model.AsyncLoadModeString() != QStringLiteral("full_speed")) {
            std::cerr << "[FAIL] Default asyncLoadMode must be 'full_speed'\n";
            return 1;
        }
        if (!ClickQmlItem(pref_win, btn_adaptive)) {
            std::cerr << "[FAIL] Failed to click Adaptive preference button\n";
            return 1;
        }
        if (view_model.AsyncLoadModeString() != QStringLiteral("adaptive") ||
            controller.GetState().async_load_mode != robot_replay::AsyncLoadMode::Adaptive) {
            std::cerr << "[FAIL] Clicking Adaptive must switch asyncLoadMode to 'adaptive'\n";
            return 1;
        }
        if (!ClickQmlItem(pref_win, btn_full)) {
            std::cerr << "[FAIL] Failed to click Full Speed preference button\n";
            return 1;
        }
        if (view_model.AsyncLoadModeString() != QStringLiteral("full_speed") ||
            controller.GetState().async_load_mode != robot_replay::AsyncLoadMode::FullSpeed) {
            std::cerr << "[FAIL] Clicking Full Speed must switch asyncLoadMode back to 'full_speed'\n";
            return 1;
        }

        // 验证 Preferences 窗口中的非等宽字体、等宽字体及各自字号下拉列表选择、布局与即时切换
        auto* ui_font_dd = FindItemByObjectName(
            pref_win->contentItem(), QStringLiteral("prefUiFontDropdown"));
        auto* ui_font_size_dd = FindItemByObjectName(
            pref_win->contentItem(), QStringLiteral("prefUiFontSizeDropdown"));
        auto* mono_font_dd = FindItemByObjectName(
            pref_win->contentItem(), QStringLiteral("prefMonoFontDropdown"));
        auto* mono_font_size_dd = FindItemByObjectName(
            pref_win->contentItem(), QStringLiteral("prefMonoFontSizeDropdown"));
        if (ui_font_dd == nullptr || ui_font_size_dd == nullptr ||
            mono_font_dd == nullptr || mono_font_size_dd == nullptr) {
            std::cerr << "[FAIL] Could not find UI/Mono font or size dropdowns in SettingsWindow\n";
            return 1;
        }
        if (ui_font_size_dd->x() < ui_font_dd->x() + ui_font_dd->width() ||
            mono_font_size_dd->x() < mono_font_dd->x() + mono_font_dd->width()) {
            std::cerr << "[FAIL] Font size dropdowns must sit to the right of font family dropdowns without overlap\n";
            return 1;
        }
        if (view_model.UiFontId() != QStringLiteral("sarasa_ui_sc") ||
            view_model.MonoFontId() != QStringLiteral("maple_mono_cn") ||
            view_model.UiFontSize() != 12 ||
            view_model.MonoFontSize() != 12) {
            std::cerr << "[FAIL] Unexpected default uiFont/monoFont ids or sizes\n";
            return 1;
        }
        QMetaObject::invokeMethod(ui_font_dd, "optionSelected",
                                  Q_ARG(QString, QStringLiteral("IBM Plex Sans SC")));
        QTest::qWait(20);
        if (view_model.UiFontId() != QStringLiteral("ibm_plex_sans_sc") ||
            view_model.UiFontFamily() != QStringLiteral("IBM Plex Sans SC")) {
            std::cerr << "[FAIL] Selecting IBM Plex Sans SC from dropdown did not update uiFont/uiFontFamily\n";
            return 1;
        }
        QMetaObject::invokeMethod(mono_font_dd, "optionSelected",
                                  Q_ARG(QString, QStringLiteral("Sarasa Mono SC")));
        QTest::qWait(20);
        if (view_model.MonoFontId() != QStringLiteral("sarasa_mono_sc") ||
            view_model.MonoFontFamily() != QStringLiteral("Sarasa Mono SC")) {
            std::cerr << "[FAIL] Selecting Sarasa Mono SC from dropdown did not update monoFont/monoFontFamily\n";
            return 1;
        }

        // 验证非等宽字号与等宽字号独立调节
        auto* ui_status_text = FindItemByObjectName(
            pref_win->contentItem(), QStringLiteral("settingsStatusText"));
        auto* mono_hud_text = FindItemByObjectName(
            window->contentItem(), QStringLiteral("timestampHud"));
        if (ui_status_text == nullptr || mono_hud_text == nullptr) {
            std::cerr << "[FAIL] Could not find settingsStatusText or timestampHud for font size verification\n";
            return 1;
        }
        const int base_ui_px = ui_status_text->property("font").value<QFont>().pixelSize();
        const int base_mono_px = mono_hud_text->property("font").value<QFont>().pixelSize();

        QMetaObject::invokeMethod(ui_font_size_dd, "optionSelected",
                                  Q_ARG(QString, QStringLiteral("15")));
        QTest::qWait(20);
        if (view_model.UiFontSize() != 15 || view_model.MonoFontSize() != 12) {
            std::cerr << "[FAIL] Selecting UI font size 15 must not alter monoFontSize\n";
            return 1;
        }
        const int updated_ui_px = ui_status_text->property("font").value<QFont>().pixelSize();
        const int mono_px_after_ui = mono_hud_text->property("font").value<QFont>().pixelSize();
        if (updated_ui_px <= base_ui_px || mono_px_after_ui != base_mono_px) {
            std::cerr << "[FAIL] Changing UI font size must scale UI text without affecting mono text\n";
            return 1;
        }

        QMetaObject::invokeMethod(mono_font_size_dd, "optionSelected",
                                  Q_ARG(QString, QStringLiteral("16")));
        QTest::qWait(20);
        if (view_model.MonoFontSize() != 16 || view_model.UiFontSize() != 15) {
            std::cerr << "[FAIL] Selecting Mono font size 16 must not alter uiFontSize\n";
            return 1;
        }
        const int ui_px_after_mono = ui_status_text->property("font").value<QFont>().pixelSize();
        const int updated_mono_px = mono_hud_text->property("font").value<QFont>().pixelSize();
        if (updated_mono_px <= base_mono_px || ui_px_after_mono != updated_ui_px) {
            std::cerr << "[FAIL] Changing Mono font size must scale mono text without affecting UI text\n";
            return 1;
        }

        // 恢复默认字体与字号选项
        QMetaObject::invokeMethod(ui_font_dd, "optionSelected",
                                  Q_ARG(QString, QStringLiteral("Sarasa UI SC")));
        QMetaObject::invokeMethod(mono_font_dd, "optionSelected",
                                  Q_ARG(QString, QStringLiteral("Maple Mono CN")));
        QMetaObject::invokeMethod(ui_font_size_dd, "optionSelected",
                                  Q_ARG(QString, QStringLiteral("12")));
        QMetaObject::invokeMethod(mono_font_size_dd, "optionSelected",
                                  Q_ARG(QString, QStringLiteral("12")));
        QTest::qWait(20);

        view_model.setSettingsWindowOpen(false);
        QTest::qWait(30);
    }

    // 验证关闭主窗口时，归属于主窗口的浮动独立窗口也一并自动关闭
    auto* final_lp = window->findChild<QQuickItem*>(QStringLiteral("leftPanel"));
    if (final_lp != nullptr) {
        auto* final_lp_float_btn = FindItemByObjectName(final_lp, QStringLiteral("titleBarFloatButton"));
        if (final_lp_float_btn == nullptr || !ClickQmlItem(window, final_lp_float_btn)) {
            std::cerr << "[FAIL] Clicking titleBarFloatButton on Displays Panel before main window close check failed\n";
            return 1;
        }
        QTest::qWait(40);
        auto* final_lp_win = final_lp->property("detachedWindowItem").value<QQuickWindow*>();
        if (final_lp_win == nullptr || !final_lp_win->isVisible()) {
            std::cerr << "[FAIL] Expected floating Displays Panel before main window close check\n";
            return 1;
        }
        window->close();
        QTest::qWait(40);
        if (window->isVisible() || final_lp_win->isVisible()) {
            std::cerr << "[FAIL] Closing main window must also close its owned floating panel windows\n";
            return 1;
        }
        QCloseEvent lp_close_ev;
        QCoreApplication::sendEvent(final_lp_win, &lp_close_ev);
        if (!lp_close_ev.isAccepted()) {
            std::cerr << "[FAIL] Detached floating panel rejected QCloseEvent after hide\n";
            return 1;
        }
    }

    // 端到端 UI 重启复原测试：验证面板浮动/停靠、独立状态栏、主状态栏、左右边栏顺序与高度比例从磁盘完全恢复到 QML 界面
    {
        std::error_code persist_ec;
        const std::filesystem::path persist_cfg_dir =
            std::filesystem::temp_directory_path() / "robot_replay_ui_persist_restore_test";
        std::filesystem::remove_all(persist_cfg_dir, persist_ec);

        {
            robot_replay::AppController c_save(robot_replay::DualBufferConfig{}, persist_cfg_dir);
            robot_replay::JsonValue a = robot_replay::JsonValue::MakeObject();
            a.SetField("visible", true);
            c_save.ExecuteCommand("ui.set_selection_panel_visible", a);
            c_save.ExecuteCommand("ui.set_debug_panel_visible", a);
            robot_replay::JsonValue open_tracks = robot_replay::JsonValue::MakeObject();
            open_tracks.SetField("open", true);
            c_save.ExecuteCommand("ui.set_tracks_window_open", open_tracks);

            // 浮动 Debug 面板
            robot_replay::JsonValue dbg_float = robot_replay::JsonValue::MakeObject();
            dbg_float.SetField("panel", "debug");
            dbg_float.SetField("mode", "float");
            c_save.ExecuteCommand("ui.set_panel_dock_mode", dbg_float);

            // 调整左侧边栏顺序（Selection 在上，Displays 在下）与高度权重（0.3 / 0.7）
            robot_replay::JsonValue lsb = robot_replay::JsonValue::MakeObject();
            lsb.SetField("side", "left");
            robot_replay::JsonValue lorder = robot_replay::JsonValue::MakeArray();
            lorder.PushBack("selection");
            lorder.PushBack("displays");
            lsb.SetField("panels", std::move(lorder));
            robot_replay::JsonValue lweights = robot_replay::JsonValue::MakeObject();
            lweights.SetField("selection", 0.30);
            lweights.SetField("displays", 0.70);
            lsb.SetField("weights", std::move(lweights));
            c_save.ExecuteCommand("ui.set_sidebar_layout", lsb);

            c_save.ExecuteCommand("workspace.save_layout");
            // 自定义编辑 config.json：删掉部分解析器、保留一个 false 解析器并新增自定义分组与参数，
            // 验证软件重启后严格按 config.json 展示，且取消勾选 checkbox 不会删除条目、可再次勾回
            {
                std::ofstream custom_cfg(persist_cfg_dir / "workspaces" / "default" / "config.json",
                                         std::ios::trunc);
                custom_cfg << R"({
    "parser": {
        "PointCloudBinParser": true,
        "PoseTextParser": false
    },
    "simulation": {
        "feed_mode": "Follow Playback",
        "sim_speed": "1x"
    },
    "custom_algo": {
        "enable_filter": false,
        "threshold": 0.75
    }
}
)";
            }
        }

        {
            robot_replay::AppController c_load(robot_replay::DualBufferConfig{}, persist_cfg_dir);
            robot_replay::AppViewModel vm_load(c_load);
            qmlRegisterSingletonInstance("RobotReplay.App", 1, 0, "AppViewModel", &vm_load);

            // 校验 config.json 内容未被默认解析器覆盖，未列出的解析器视为关闭，false 条目完整保留且可再次勾选
            if (robot_replay::IsParserEnabledInConfig(c_load.GetState().workspace_config, "RuntimeLogParser") ||
                robot_replay::IsParserEnabledInConfig(c_load.GetState().workspace_config, "PoseTextParser") ||
                !robot_replay::IsParserEnabledInConfig(c_load.GetState().workspace_config, "PointCloudBinParser")) {
                std::cerr << "[FAIL] Loaded config.json must respect removed and disabled parser keys\n";
                return 1;
            }
            const QVariantList custom_groups = vm_load.WorkspaceConfigGroups();
            int parser_item_count = 0;
            bool saw_false_pose = false;
            bool saw_custom_group = false;
            for (const QVariant& gv : custom_groups) {
                const QVariantMap gm = gv.toMap();
                const QString gname = gm.value(QStringLiteral("groupName")).toString();
                const QVariantList items = gm.value(QStringLiteral("items")).toList();
                if (gname == QStringLiteral("parser")) {
                    parser_item_count = items.size();
                    for (const QVariant& iv : items) {
                        const QVariantMap im = iv.toMap();
                        if (im.value(QStringLiteral("key")).toString() == QStringLiteral("PoseTextParser") &&
                            !im.value(QStringLiteral("value")).toBool()) {
                            saw_false_pose = true;
                        }
                    }
                } else if (gname == QStringLiteral("custom_algo") && items.size() == 2) {
                    saw_custom_group = true;
                }
            }
            if (parser_item_count != 2 || !saw_false_pose || !saw_custom_group) {
                std::cerr << "[FAIL] ConfigurationWindow must render exactly keys present in config.json including unchecked checkboxes and custom groups\n";
                return 1;
            }

            // 取消勾选 PointCloudBinParser 后条目仍保留（值变为 false），且可再次勾回 true
            vm_load.setWorkspaceConfigValue(
                QStringLiteral("parser"), QStringLiteral("PointCloudBinParser"), false);
            bool still_present_false = false;
            for (const QVariant& gv : vm_load.WorkspaceConfigGroups()) {
                const QVariantMap gm = gv.toMap();
                if (gm.value(QStringLiteral("groupName")).toString() == QStringLiteral("parser")) {
                    for (const QVariant& iv : gm.value(QStringLiteral("items")).toList()) {
                        const QVariantMap im = iv.toMap();
                        if (im.value(QStringLiteral("key")).toString() == QStringLiteral("PointCloudBinParser") &&
                            !im.value(QStringLiteral("value")).toBool()) {
                            still_present_false = true;
                        }
                    }
                }
            }
            vm_load.setWorkspaceConfigValue(
                QStringLiteral("parser"), QStringLiteral("PointCloudBinParser"), true);
            if (!still_present_false ||
                !robot_replay::IsParserEnabledInConfig(c_load.GetState().workspace_config, "PointCloudBinParser")) {
                std::cerr << "[FAIL] Unchecking a config checkbox must keep it visible and allow re-checking\n";
                return 1;
            }

            QQmlApplicationEngine engine2;
            engine2.loadFromModule(QStringLiteral("RobotReplay"), QStringLiteral("Main"));
            if (engine2.rootObjects().isEmpty()) {
                std::cerr << "[FAIL] Failed to load Main.qml for persistence restore verification\n";
                return 1;
            }
            auto* win2 = qobject_cast<QQuickWindow*>(engine2.rootObjects().first());
            if (win2 == nullptr) {
                std::cerr << "[FAIL] Restored root object is not a QQuickWindow\n";
                return 1;
            }
            QTest::qWait(80);

            auto* status2 = FindItemByObjectName(win2->contentItem(), QStringLiteral("statusStrip"));
            auto* left2 = FindItemByObjectName(win2->contentItem(), QStringLiteral("leftPanel"));
            auto* sel2 = FindItemByObjectName(win2->contentItem(), QStringLiteral("selectionPanel"));
            auto* dbg2 = FindItemByObjectName(win2->contentItem(), QStringLiteral("debugPanel"));
            auto* tracks2 = win2->findChild<QQuickWindow*>(QStringLiteral("tracksWindow"));
            if (status2 == nullptr || left2 == nullptr || sel2 == nullptr ||
                dbg2 == nullptr || tracks2 == nullptr) {
                std::cerr << "[FAIL] Missing expected panel/window items in restored Main.qml window\n";
                return 1;
            }

            if (!status2->isVisible()) {
                std::cerr << "[FAIL] Restored Main Status Bar must always be visible\n";
                return 1;
            }
            if (!tracks2->isVisible() ||
                !FindQmlMenuItemData(win2, QStringLiteral("view"), QStringLiteral("view_toggle_tracks"))
                     .value(QStringLiteral("checked"))
                     .toBool()) {
                std::cerr << "[FAIL] Restored Tracks Window must be visible and checked in View -> Layout menu\n";
                return 1;
            }
            if (!ClickQmlMenuItem(win2, QStringLiteral("view"), QStringLiteral("view_toggle_tracks")) ||
                tracks2->isVisible() || c_load.GetState().tracks_window_open) {
                std::cerr << "[FAIL] Clicking View -> Tracks Window must toggle TracksWindow closed\n";
                return 1;
            }
            if (!dbg2->property("detached").toBool()) {
                std::cerr << "[FAIL] Restored Debug Panel must open in floating mode\n";
                return 1;
            }
            const double sel_y = sel2->mapToScene(QPointF(0, 0)).y();
            const double left_y = left2->mapToScene(QPointF(0, 0)).y();
            if (!(sel_y < left_y && left2->height() > sel2->height() * 1.5)) {
                std::cerr << "[FAIL] Restored left sidebar must preserve [selection(0.3), displays(0.7)] order and height ratio "
                          << "(sel_y=" << sel_y << ", left_y=" << left_y
                          << ", sel_h=" << sel2->height() << ", left_h=" << left2->height() << ")\n";
                return 1;
            }
            // 验证 SettingsWindow 打开与语言切换热更新
            {
                auto* settings2 = win2->findChild<QQuickWindow*>(QStringLiteral("settingsWindow"));
                if (settings2 == nullptr) {
                    std::cerr << "[FAIL] Missing settingsWindow for settings check\n";
                    return 1;
                }
                vm_load.setSettingsWindowOpen(true);
                QTest::qWait(50);

                // 验证 SettingsWindow 切换界面语言（English <-> 简体中文）热更新、专有名词与 Debug 保持英文
                auto* lang_row = FindItemByObjectName(
                    settings2->contentItem(), QStringLiteral("settingsRowLanguage"));
                auto* lang_en_btn = FindItemByObjectName(
                    settings2->contentItem(), QStringLiteral("prefLanguageEn"));
                auto* lang_zh_btn = FindItemByObjectName(
                    settings2->contentItem(), QStringLiteral("prefLanguageZhCn"));
                if (lang_row == nullptr || lang_en_btn == nullptr || lang_zh_btn == nullptr) {
                    std::cerr << "[FAIL] Missing Language controls in SettingsWindow\n";
                    return 1;
                }

                vm_load.setLanguage(QStringLiteral("zh_CN"));
                QTest::qWait(60);
                const QVariantMap zh_catalog = vm_load.TooltipsCatalog();
                const QString zh_debug_close =
                    zh_catalog.value(QStringLiteral("debug")).toMap().value(QStringLiteral("panel_close")).toString();
                const QString zh_pref_hint =
                    zh_catalog.value(QStringLiteral("preferences")).toMap().value(QStringLiteral("default_hint")).toString();
                if (c_load.GetState().language != robot_replay::UiLanguage::ZhCn ||
                    settings2->title() != QStringLiteral("偏好设置") ||
                    left2->property("title").toString() != QStringLiteral("显示面板") ||
                    dbg2->property("title").toString() != QStringLiteral("调试面板") ||
                    !vm_load.StatusRightInfo().contains(QStringLiteral("内存:")) ||
                    zh_debug_close != QStringLiteral("Hide Debug Panel") ||
                    !zh_pref_hint.contains(QStringLiteral("偏好设置"))) {
                    std::cerr << "[FAIL] Switching to zh_CN did not localize UI/tooltips or improperly modified Debug Panel\n";
                    return 1;
                }

                vm_load.setLanguage(QStringLiteral("en"));
                QTest::qWait(60);
                if (c_load.GetState().language != robot_replay::UiLanguage::En ||
                    settings2->title() != QStringLiteral("Preferences") ||
                    left2->property("title").toString() != QStringLiteral("Displays Panel") ||
                    !vm_load.StatusRightInfo().contains(QStringLiteral("Mem:"))) {
                    std::cerr << "[FAIL] Switching back to en did not restore English UI labels\n";
                    return 1;
                }

                vm_load.setSettingsWindowOpen(false);
                QTest::qWait(30);
            }

            // 验证所有可拖拽分隔线悬停/按下时视觉加宽至 3px 蓝色高亮、拖拽时跨区域甩动不断开，以及弹出菜单滚轮不穿透到 3D 视口
            {
                auto* left_splitter_mouse = FindItemByObjectName(
                    win2->contentItem(), QStringLiteral("leftSidebarSplitterMouse"));
                auto* left_splitter_hl = FindItemByObjectName(
                    win2->contentItem(), QStringLiteral("leftSidebarSplitterHighlight"));
                auto* left_dock_mouse = FindItemByObjectName(
                    win2->contentItem(), QStringLiteral("leftDockSplitterMouse"));
                auto* left_dock_hl = FindItemByObjectName(
                    win2->contentItem(), QStringLiteral("leftDockSplitterHighlight"));
                if (left_splitter_mouse == nullptr || left_splitter_hl == nullptr ||
                    left_dock_mouse == nullptr || left_dock_hl == nullptr) {
                    std::cerr << "[FAIL] Missing sidebar/dock splitter items for resize regression check\n";
                    return 1;
                }

                // 1) 侧边栏外侧分隔线与内部圆角卡片间分割线常态均隐藏；悬浮/按下左侧边栏分隔线后显示 3px 蓝色高亮，跨视口大幅甩动鼠标不松开时始终保持拖拽态并实时调宽
                QTest::mouseMove(win2, QPoint(10, 10));
                QTest::qWait(30);
                auto* vp_border = FindItemByObjectName(win2->contentItem(), QStringLiteral("viewportBorder"));
                auto* top_div_hl = FindItemByObjectName(win2->contentItem(), QStringLiteral("topBarWorkspaceDividerHighlight"));
                if (left_splitter_hl->isVisible() || left_dock_hl->isVisible() ||
                    (top_div_hl != nullptr && top_div_hl->isVisible()) ||
                    vp_border == nullptr || !vp_border->isVisible() ||
                    vp_border->property("radius").toDouble() <= 0.0) {
                    std::cerr << "[FAIL] Sidebar/dock/topbar splitters must be hidden when idle and rounded viewportBorder must be visible\n";
                    return 1;
                }

                const int start_left_w = win2->property("leftPanelWidth").toInt();
                const QPoint left_spl_pt = left_splitter_mouse->mapToScene(
                    QPointF(left_splitter_mouse->width() * 0.5, left_splitter_mouse->height() * 0.5)).toPoint();
                QTest::mouseMove(win2, left_spl_pt);
                QTest::qWait(30);
                if (std::abs(left_splitter_hl->width() - 3.0) > 0.5) {
                    std::cerr << "[FAIL] Left sidebar splitter highlight must widen to 3px on hover (got "
                              << left_splitter_hl->width() << ")\n";
                    return 1;
                }

                QTest::mousePress(win2, Qt::LeftButton, Qt::NoModifier, left_spl_pt);
                QTest::qWait(20);
                const QPoint whip_pt1(left_spl_pt.x() + 90, std::min(win2->height() - 20, left_spl_pt.y() + 180));
                const QPoint whip_pt2(left_spl_pt.x() - 40, std::max(20, left_spl_pt.y() - 150));
                const QPoint whip_pt3(left_spl_pt.x() + 60, left_spl_pt.y() + 120);
                QTest::mouseMove(win2, whip_pt1);
                QTest::qWait(20);
                const int w_after_1 = win2->property("leftPanelWidth").toInt();
                QTest::mouseMove(win2, whip_pt2);
                QTest::qWait(20);
                const int w_after_2 = win2->property("leftPanelWidth").toInt();
                QTest::mouseMove(win2, whip_pt3);
                QTest::qWait(20);
                const int w_after_3 = win2->property("leftPanelWidth").toInt();
                const bool still_pressed = left_splitter_mouse->property("pressed").toBool();
                const qreal pressed_hl_w = left_splitter_hl->width();
                QTest::mouseRelease(win2, Qt::LeftButton, Qt::NoModifier, whip_pt3);
                QTest::qWait(30);

                if (!still_pressed || std::abs(pressed_hl_w - 3.0) > 0.5 ||
                    !(w_after_1 > start_left_w + 40 &&
                      w_after_2 <= std::max(280, start_left_w - 15) &&
                      w_after_2 < w_after_1 - 40 &&
                      w_after_3 > start_left_w + 30)) {
                    std::cerr << "[FAIL] Left sidebar splitter drag must remain active when whipping mouse across widgets "
                              << "(still_pressed=" << still_pressed << ", hl_w=" << pressed_hl_w
                              << ", widths=" << start_left_w << "->" << w_after_1 << "->" << w_after_2 << "->" << w_after_3 << ")\n";
                    return 1;
                }

                // 2) 左侧上下停靠分隔线按下时加高至 3px，水平大幅甩出左侧栏外也不中断调高
                const QPoint dock_spl_pt = left_dock_mouse->mapToScene(
                    QPointF(left_dock_mouse->width() * 0.5, left_dock_mouse->height() * 0.5)).toPoint();
                const qreal start_sel_h = sel2->height();
                QTest::mousePress(win2, Qt::LeftButton, Qt::NoModifier, dock_spl_pt);
                QTest::qWait(20);
                const QPoint dock_whip_pt(std::min(win2->width() - 40, dock_spl_pt.x() + 320), dock_spl_pt.y() + 60);
                QTest::mouseMove(win2, dock_whip_pt);
                QTest::qWait(20);
                const bool dock_still_pressed = left_dock_mouse->property("pressed").toBool();
                const qreal dock_hl_h = left_dock_hl->height();
                const qreal after_sel_h = sel2->height();
                QTest::mouseRelease(win2, Qt::LeftButton, Qt::NoModifier, dock_whip_pt);
                QTest::qWait(30);
                if (!dock_still_pressed || std::abs(dock_hl_h - 3.0) > 0.5 || after_sel_h <= start_sel_h + 25.0) {
                    std::cerr << "[FAIL] Left dock splitter drag must remain active and widen to 3px when whipping mouse "
                              << "(pressed=" << dock_still_pressed << ", hl_h=" << dock_hl_h
                              << ", sel_h=" << start_sel_h << "->" << after_sel_h << ")\n";
                    return 1;
                }

                // 3) 点击 Add Renderer 弹出列表覆盖在视口上时，在重叠区域滚动鼠标滚轮不得改变 3D 视口缩放
                auto* add_renderer_btn = FindItemByObjectName(
                    win2->contentItem(), QStringLiteral("addRendererButton"));
                auto* popup_menu = FindItemByObjectName(
                    win2->contentItem(), QStringLiteral("framePopupMenu"));
                auto* viewport_item = FindItemByObjectName(
                    win2->contentItem(), QStringLiteral("glViewport"));
                if (add_renderer_btn == nullptr || popup_menu == nullptr || viewport_item == nullptr) {
                    std::cerr << "[FAIL] Missing addRendererButton/framePopupMenu/glViewport for popup wheel check\n";
                    return 1;
                }

                if (!ClickQmlItem(win2, add_renderer_btn)) {
                    return 1;
                }
                QTest::qWait(40);
                if (!popup_menu->isVisible()) {
                    std::cerr << "[FAIL] Clicking addRendererButton must open framePopupMenu\n";
                    return 1;
                }

                const QRectF popup_rect(
                    popup_menu->mapToScene(QPointF(0, 0)),
                    QSizeF(popup_menu->width(), popup_menu->height()));
                const QRectF vp_rect(
                    viewport_item->mapToScene(QPointF(0, 0)),
                    QSizeF(viewport_item->width(), viewport_item->height()));
                const QRectF overlap_rect = popup_rect.intersected(vp_rect);
                const QPoint wheel_pt = overlap_rect.isValid()
                    ? overlap_rect.center().toPoint()
                    : popup_rect.center().toPoint();
                const double dist_before_popup_wheel = vm_load.CameraDistance();
                for (int dy : {-120, 120, -240}) {
                    QWheelEvent popup_wheel_evt(
                        QPointF(wheel_pt),
                        QPointF(win2->mapToGlobal(wheel_pt)),
                        QPoint(0, 0),
                        QPoint(0, dy),
                        Qt::NoButton,
                        Qt::NoModifier,
                        Qt::NoScrollPhase,
                        false
                    );
                    QCoreApplication::sendEvent(win2, &popup_wheel_evt);
                    QTest::qWait(20);
                }
                if (std::abs(vm_load.CameraDistance() - dist_before_popup_wheel) > 1e-6) {
                    std::cerr << "[FAIL] Scrolling mouse wheel over Add Renderer popup must not zoom 3D viewport "
                              << "(dist: " << dist_before_popup_wheel << " -> " << vm_load.CameraDistance() << ")\n";
                    return 1;
                }

                // 收起弹出列表后，同一重叠坐标处的滚轮应恢复正常缩放 3D 视口
                QMetaObject::invokeMethod(win2, "closePopup");
                QTest::qWait(30);
                if (overlap_rect.isValid()) {
                    QWheelEvent vp_wheel_evt(
                        QPointF(wheel_pt),
                        QPointF(win2->mapToGlobal(wheel_pt)),
                        QPoint(0, 0),
                        QPoint(0, 120),
                        Qt::NoButton,
                        Qt::NoModifier,
                        Qt::NoScrollPhase,
                        false
                    );
                    QCoreApplication::sendEvent(win2, &vp_wheel_evt);
                    QTest::qWait(30);
                    if (std::abs(vm_load.CameraDistance() - dist_before_popup_wheel) < 1e-6) {
                        std::cerr << "[FAIL] After closing popup, wheel at viewport overlap point must resume zooming\n";
                        return 1;
                    }
                }
            }

            win2->close();
            QTest::qWait(40);
        }

        std::filesystem::remove_all(persist_cfg_dir, persist_ec);
    }

    std::cout << "All ui_menu_test checks passed.\n";
    return 0;
}
