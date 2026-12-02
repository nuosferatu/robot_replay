#include "app/platform_window.h"

#include <unordered_map>

#include <QGuiApplication>
#include <QVariantMap>
#include <QWindow>

namespace robot_replay {

namespace {
QVariantList g_stub_native_menu_model;
std::function<void(const QString&)> g_stub_on_menu_item_triggered;
std::function<void()> g_stub_on_menu_about_to_open;

bool FindEnabledMenuItemInList(const QVariantList& items, const QString& item_id) {
    for (const QVariant& iv : items) {
        const QVariantMap item = iv.toMap();
        const QString type = item.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("separator") || type == QStringLiteral("section")) {
            continue;
        }
        const bool enabled = !item.contains(QStringLiteral("enabled")) ||
                             item.value(QStringLiteral("enabled")).toBool();
        if (item.value(QStringLiteral("id")).toString() == item_id) {
            return enabled;
        }
        const QVariantList sub = item.value(QStringLiteral("submenu")).toList();
        if (!sub.isEmpty() && enabled && FindEnabledMenuItemInList(sub, item_id)) {
            return true;
        }
    }
    return false;
}

bool IsNativeMenuItemEnabled(const QVariantList& menus, const QString& item_id) {
    for (const QVariant& mv : menus) {
        if (FindEnabledMenuItemInList(mv.toMap().value(QStringLiteral("items")).toList(), item_id)) {
            return true;
        }
    }
    return false;
}
}  // namespace

// 仅供无头单元测试（offscreen QPA）使用的平台桩实现
const PlatformCapabilities& GetPlatformCapabilities() {
    static constexpr PlatformCapabilities kCaps{
        /*needs_post_theme_window_repaint=*/false,
        /*supports_dynamic_icon_style=*/false,
        /*supports_native_titlebar_theme=*/false,
    };
    return kCaps;
}

void ConfigurePlatformEnglishLocale() {}

void BringAllWindowsToFront(QWindow* main_window) {
    if (main_window != nullptr) {
        if (main_window->windowState() & Qt::WindowMinimized) {
            main_window->showNormal();
        }
        main_window->raise();
        main_window->requestActivate();
    }
    if (qGuiApp != nullptr) {
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win == nullptr || win == main_window || !win->isVisible()) {
                continue;
            }
            if (win->windowState() & Qt::WindowMinimized) {
                win->showNormal();
            }
            win->raise();
            win->requestActivate();
        }
    }
}

void ActivateNativeWindow(QWindow* window) {
    if (window == nullptr) {
        return;
    }
    if (window->windowState() & Qt::WindowMinimized) {
        window->showNormal();
    }
    window->raise();
    window->requestActivate();
}

void ApplyApplicationIconStyle(const QString& /*icon_resource_path*/, bool /*rounded_rect*/) {}

void ApplyPlatformThemeMode(ThemeMode /*mode*/) {}

void SyncNativeMenuBar(const QVariantList& menus,
                       std::function<void(const QString&)> on_item_triggered,
                       std::function<void()> on_about_to_open) {
    g_stub_native_menu_model = menus;
    g_stub_on_menu_item_triggered = std::move(on_item_triggered);
    g_stub_on_menu_about_to_open = std::move(on_about_to_open);
}

void ClearNativeMenuBar() {
    g_stub_native_menu_model.clear();
    g_stub_on_menu_item_triggered = nullptr;
    g_stub_on_menu_about_to_open = nullptr;
}

QVariantList GetNativeMenuBarModel() {
    return g_stub_native_menu_model;
}

bool TriggerNativeMenuItem(const QString& item_id) {
    if (item_id.isEmpty() || !g_stub_on_menu_item_triggered ||
        !IsNativeMenuItemEnabled(g_stub_native_menu_model, item_id)) {
        return false;
    }
    auto cb = g_stub_on_menu_item_triggered;
    cb(item_id);
    return true;
}

void AttachNativeMainWindow(QWindow* /*main_window*/) {}

void DetachNativeMainWindow() {}

QPointF GetNativeWindowGlobalOrigin(QWindow* window) {
    if (window == nullptr) {
        return QPointF();
    }
    return QPointF(window->x(), window->y());
}

}  // namespace robot_replay
