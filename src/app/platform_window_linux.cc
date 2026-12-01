#include "app/platform_window.h"

#include <unordered_map>

#include <QGuiApplication>
#include <QIcon>
#include <QVariantMap>
#include <QWindow>

#include "app/app_icon_renderer.h"

namespace robot_replay {

namespace {

QIcon g_current_app_icon;
QVariantList g_native_menu_model;
std::function<void(const QString&)> g_on_menu_item_triggered;
std::function<void()> g_on_menu_about_to_open;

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

const PlatformCapabilities& GetPlatformCapabilities() {
    static constexpr PlatformCapabilities kCaps{
        /*needs_post_theme_window_repaint=*/false,
        /*supports_dynamic_icon_style=*/true,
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

void ApplyApplicationIconStyle(const QString& icon_resource_path, bool rounded_rect) {
    const QImage styled = RenderStyledIconImage(icon_resource_path, rounded_rect);
    if (styled.isNull()) {
        return;
    }

    const QIcon icon = BuildMultiSizeAppIcon(styled);
    if (icon.isNull()) {
        return;
    }

    g_current_app_icon = icon;
    if (qGuiApp != nullptr) {
        qGuiApp->setWindowIcon(icon);
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win != nullptr) {
                win->setIcon(icon);
            }
        }
    }
}

void ApplyPlatformThemeMode(ThemeMode /*mode*/) {}

void SyncNativeMenuBar(const QVariantList& menus,
                       std::function<void(const QString&)> on_item_triggered,
                       std::function<void()> on_about_to_open) {
    g_native_menu_model = menus;
    g_on_menu_item_triggered = std::move(on_item_triggered);
    g_on_menu_about_to_open = std::move(on_about_to_open);
}

void ClearNativeMenuBar() {
    g_native_menu_model.clear();
    g_on_menu_item_triggered = nullptr;
    g_on_menu_about_to_open = nullptr;
}

QVariantList GetNativeMenuBarModel() {
    return g_native_menu_model;
}

bool TriggerNativeMenuItem(const QString& item_id) {
    if (item_id.isEmpty() || !g_on_menu_item_triggered ||
        !IsNativeMenuItemEnabled(g_native_menu_model, item_id)) {
        return false;
    }
    auto cb = g_on_menu_item_triggered;
    cb(item_id);
    return true;
}

}  // namespace robot_replay
