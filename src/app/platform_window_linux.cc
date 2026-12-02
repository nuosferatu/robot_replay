#include "app/platform_window.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <QByteArray>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>
#include <QWindow>

#include "app/app_icon_renderer.h"

#ifdef ROBOT_REPLAY_HAS_GTK3
#pragma push_macro("signals")
#pragma push_macro("slots")
#pragma push_macro("emit")
#undef signals
#undef slots
#undef emit
#include <gdk/gdkx.h>
#include <gtk/gtk.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#pragma pop_macro("emit")
#pragma pop_macro("slots")
#pragma pop_macro("signals")

#ifdef None
#undef None
#endif
#ifdef Bool
#undef Bool
#endif
#ifdef Status
#undef Status
#endif
#ifdef KeyPress
#undef KeyPress
#endif
#ifdef KeyRelease
#undef KeyRelease
#endif
#ifdef FocusIn
#undef FocusIn
#endif
#ifdef FocusOut
#undef FocusOut
#endif
#ifdef CursorShape
#undef CursorShape
#endif
#ifdef Expose
#undef Expose
#endif
#endif  // ROBOT_REPLAY_HAS_GTK3

namespace robot_replay {

namespace {

QIcon g_current_app_icon;
QImage g_current_app_icon_image;
ThemeMode g_theme_mode = ThemeMode::Dark;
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

#ifdef ROBOT_REPLAY_HAS_GTK3

bool g_gtk_attempted = false;
bool g_gtk_available = false;

GtkWidget* g_gtk_window = nullptr;
GtkWidget* g_header_bar = nullptr;
GtkWidget* g_menu_button = nullptr;
GtkWidget* g_host_widget = nullptr;
GtkWidget* g_gtk_menu = nullptr;

QPointer<QWindow> g_hosted_main_window;
std::unique_ptr<QWindow> g_foreign_parent;
std::unique_ptr<QObject> g_main_event_filter;
std::unique_ptr<QObject> g_app_event_filter;
std::vector<QMetaObject::Connection> g_qt_connections;

bool g_main_window_blocked = false;
bool g_detaching = false;
bool g_menu_visible = false;

bool EnsureGtkInitialized() {
    if (g_gtk_attempted) {
        return g_gtk_available;
    }
    g_gtk_attempted = true;

    if (qGuiApp == nullptr || qGuiApp->platformName() != QStringLiteral("xcb") ||
        qEnvironmentVariableIsEmpty("DISPLAY")) {
        g_gtk_available = false;
        return false;
    }

    gdk_set_allowed_backends("x11");
    g_set_prgname("robot-replay");
    g_set_application_name("Robot Replay");

    int argc = 1;
    char arg0[] = "RobotReplay";
    char* argv_buf[] = {arg0, nullptr};
    char** argv = argv_buf;
    g_gtk_available = (gtk_init_check(&argc, &argv) == TRUE);
    return g_gtk_available;
}

void ApplyX11ThemeVariant(Window xid, ThemeMode mode) {
    if (xid == 0 || !EnsureGtkInitialized()) {
        return;
    }
    GdkDisplay* gdk_display = gdk_display_get_default();
    if (gdk_display == nullptr) {
        return;
    }
    Display* dpy = gdk_x11_display_get_xdisplay(gdk_display);
    if (dpy == nullptr) {
        return;
    }

    const char* variant = (mode == ThemeMode::Dark) ? "dark" : "light";
    gdk_x11_display_error_trap_push(gdk_display);
    const Atom atom = XInternAtom(dpy, "_GTK_THEME_VARIANT", False);
    const Atom utf8_atom = XInternAtom(dpy, "UTF8_STRING", False);
    XChangeProperty(dpy,
                    xid,
                    atom,
                    utf8_atom,
                    8,
                    PropModeReplace,
                    reinterpret_cast<const unsigned char*>(variant),
                    static_cast<int>(std::strlen(variant)));
    XFlush(dpy);
    gdk_x11_display_error_trap_pop_ignored(gdk_display);
}

void SetX11TransientFor(QWindow* child, Window parent_xid) {
    if (child == nullptr || parent_xid == 0 || !EnsureGtkInitialized()) {
        return;
    }
    const WId child_wid = child->winId();
    if (child_wid == 0) {
        return;
    }
    GdkDisplay* gdk_display = gdk_display_get_default();
    if (gdk_display == nullptr) {
        return;
    }
    Display* dpy = gdk_x11_display_get_xdisplay(gdk_display);
    if (dpy == nullptr) {
        return;
    }

    gdk_x11_display_error_trap_push(gdk_display);
    XSetTransientForHint(dpy, static_cast<Window>(child_wid), parent_xid);
    XFlush(dpy);
    gdk_x11_display_error_trap_pop_ignored(gdk_display);
}

Window GetGtkTopLevelXid() {
    if (g_gtk_window == nullptr) {
        return 0;
    }
    GdkWindow* gdk_win = gtk_widget_get_window(g_gtk_window);
    if (gdk_win == nullptr) {
        return 0;
    }
    return gdk_x11_window_get_xid(gdk_win);
}

void ApplyThemeToAllGtkAndQtWindows() {
    if (!EnsureGtkInitialized()) {
        return;
    }

    if (GtkSettings* settings = gtk_settings_get_default()) {
        g_object_set(settings,
                     "gtk-application-prefer-dark-theme",
                     (g_theme_mode == ThemeMode::Dark) ? TRUE : FALSE,
                     nullptr);
    }

    if (g_gtk_window != nullptr) {
        if (GdkWindow* gdk_win = gtk_widget_get_window(g_gtk_window)) {
            char variant_dark[] = "dark";
            char variant_light[] = "light";
            gdk_x11_window_set_theme_variant(
                gdk_win, (g_theme_mode == ThemeMode::Dark) ? variant_dark : variant_light);
            ApplyX11ThemeVariant(gdk_x11_window_get_xid(gdk_win), g_theme_mode);
        }
    }

    if (qGuiApp != nullptr) {
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win == nullptr || win == g_hosted_main_window || win == g_foreign_parent.get() ||
                win->parent() != nullptr || !win->isVisible()) {
                continue;
            }
            const WId wid = win->winId();
            if (wid != 0) {
                ApplyX11ThemeVariant(static_cast<Window>(wid), g_theme_mode);
            }
        }
    }
}

void ApplyIconToGtkWindow() {
    if (g_gtk_window == nullptr || g_current_app_icon_image.isNull()) {
        return;
    }
    const QImage rgba = g_current_app_icon_image.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull() || rgba.width() <= 0 || rgba.height() <= 0) {
        return;
    }
    GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, rgba.width(), rgba.height());
    if (pixbuf == nullptr) {
        return;
    }
    const int dst_stride = gdk_pixbuf_get_rowstride(pixbuf);
    guchar* dst_pixels = gdk_pixbuf_get_pixels(pixbuf);
    const int copy_bytes = std::min(dst_stride, static_cast<int>(rgba.bytesPerLine()));
    for (int y = 0; y < rgba.height(); ++y) {
        std::memcpy(dst_pixels + y * dst_stride, rgba.constScanLine(y), static_cast<size_t>(copy_bytes));
    }
    gtk_window_set_icon(GTK_WINDOW(g_gtk_window), pixbuf);
    g_object_unref(pixbuf);
}

void FocusHostedMainWindow() {
    if (g_hosted_main_window.isNull() || g_detaching || g_menu_visible) {
        return;
    }
    if (qGuiApp != nullptr && qGuiApp->modalWindow() != nullptr) {
        return;
    }
    g_hosted_main_window->requestActivate();
    const WId wid = g_hosted_main_window->winId();
    if (wid == 0) {
        return;
    }
    if (GdkDisplay* gdk_display = gdk_display_get_default()) {
        if (Display* dpy = gdk_x11_display_get_xdisplay(gdk_display)) {
            gdk_x11_display_error_trap_push(gdk_display);
            XSetInputFocus(dpy, static_cast<Window>(wid), RevertToParent, CurrentTime);
            XFlush(dpy);
            gdk_x11_display_error_trap_pop_ignored(gdk_display);
        }
    }
}

void UpdateHostedWindowSizeFromGtkAllocation(const GtkAllocation* alloc) {
    if (g_hosted_main_window.isNull() || g_detaching || alloc == nullptr) {
        return;
    }
    const double gtk_scale =
        (g_host_widget != nullptr) ? static_cast<double>(gtk_widget_get_scale_factor(g_host_widget)) : 1.0;
    const double qt_dpr =
        (g_hosted_main_window->devicePixelRatio() > 0.0) ? g_hosted_main_window->devicePixelRatio() : 1.0;
    const int qt_w = std::max(1, static_cast<int>(std::lround(alloc->width * gtk_scale / qt_dpr)));
    const int qt_h = std::max(1, static_cast<int>(std::lround(alloc->height * gtk_scale / qt_dpr)));
    g_hosted_main_window->setGeometry(0, 0, qt_w, qt_h);
}

void SyncMinimumSizeToGtk() {
    if (g_hosted_main_window.isNull() || g_host_widget == nullptr) {
        return;
    }
    const double gtk_scale = std::max(1, gtk_widget_get_scale_factor(g_host_widget));
    const double qt_dpr =
        (g_hosted_main_window->devicePixelRatio() > 0.0) ? g_hosted_main_window->devicePixelRatio() : 1.0;
    const int min_w =
        std::max(1, static_cast<int>(std::lround(g_hosted_main_window->minimumWidth() * qt_dpr / gtk_scale)));
    const int min_h =
        std::max(1, static_cast<int>(std::lround(g_hosted_main_window->minimumHeight() * qt_dpr / gtk_scale)));
    gtk_widget_set_size_request(g_host_widget, min_w, min_h);
}

gboolean OnHostDraw(GtkWidget* /*widget*/, cairo_t* /*cr*/, gpointer /*user_data*/) {
    return TRUE;
}

void OnHostSizeAllocate(GtkWidget* /*widget*/, GtkAllocation* allocation, gpointer /*user_data*/) {
    UpdateHostedWindowSizeFromGtkAllocation(allocation);
}

gboolean OnGtkWindowDeleteEvent(GtkWidget* /*widget*/, GdkEvent* /*event*/, gpointer /*user_data*/) {
    if (g_main_window_blocked || (qGuiApp != nullptr && qGuiApp->modalWindow() != nullptr)) {
        if (qGuiApp != nullptr && qGuiApp->modalWindow() != nullptr) {
            ActivateNativeWindow(qGuiApp->modalWindow());
        }
        return TRUE;
    }
    if (!g_hosted_main_window.isNull() && qGuiApp != nullptr) {
        QPointer<QWindow> target = g_hosted_main_window;
        QMetaObject::invokeMethod(
            qGuiApp,
            [target]() {
                if (target.isNull() || g_detaching) {
                    return;
                }
                if (QMetaObject::invokeMethod(
                        target.data(), "requestApplicationQuit", Qt::DirectConnection)) {
                    return;
                }
                QCloseEvent close_event;
                QCoreApplication::sendEvent(target.data(), &close_event);
                if (close_event.isAccepted()) {
                    DetachNativeMainWindow();
                    if (qGuiApp != nullptr) {
                        qGuiApp->quit();
                    }
                }
            },
            Qt::QueuedConnection);
    }
    return TRUE;
}

gboolean OnGtkWindowFocusIn(GtkWidget* /*widget*/, GdkEventFocus* /*event*/, gpointer /*user_data*/) {
    FocusHostedMainWindow();
    return FALSE;
}

void OnMenuMap(GtkWidget* /*widget*/, gpointer /*user_data*/) {
    g_menu_visible = true;
    if (g_on_menu_about_to_open) {
        auto cb = g_on_menu_about_to_open;
        cb();
    }
}

void OnMenuDeactivate(GtkWidget* /*widget*/, gpointer /*user_data*/) {
    g_menu_visible = false;
    QTimer::singleShot(0, []() { FocusHostedMainWindow(); });
}

void OnGtkMenuItemActivated(GtkMenuItem* /*item*/, gpointer user_data) {
    const auto* id_str = static_cast<const std::string*>(user_data);
    if (id_str == nullptr || id_str->empty() || qGuiApp == nullptr) {
        return;
    }
    const QString item_id = QString::fromUtf8(id_str->c_str(), static_cast<int>(id_str->size()));
    QMetaObject::invokeMethod(
        qGuiApp,
        [item_id]() {
            if (!g_on_menu_item_triggered) {
                return;
            }
            if (!IsNativeMenuItemEnabled(g_native_menu_model, item_id)) {
                return;
            }
            auto cb = g_on_menu_item_triggered;
            cb(item_id);
        },
        Qt::QueuedConnection);
}

void DestroyAllocatedMenuItemId(gpointer data, GClosure* /*closure*/) {
    delete static_cast<std::string*>(data);
}

void ApplyMenuItemAcceleratorLabel(GtkWidget* menu_item, const QString& item_id) {
    if (menu_item == nullptr) {
        return;
    }
    GtkWidget* child = gtk_bin_get_child(GTK_BIN(menu_item));
    if (child == nullptr || !GTK_IS_ACCEL_LABEL(child)) {
        return;
    }

    guint key = 0;
    if (item_id == QStringLiteral("app_preferences")) {
        key = GDK_KEY_comma;
    } else if (item_id == QStringLiteral("app_quit")) {
        key = GDK_KEY_q;
    } else if (item_id == QStringLiteral("file_open_log_dir")) {
        key = GDK_KEY_o;
    } else if (item_id == QStringLiteral("file_save_layout")) {
        key = GDK_KEY_s;
    }
    if (key != 0) {
        gtk_accel_label_set_accel(GTK_ACCEL_LABEL(child), key, GDK_CONTROL_MASK);
    }
}

void PopulateGtkMenuItems(GtkMenu* target_menu, const QVariantList& items) {
    for (const QVariant& iv : items) {
        const QVariantMap entry = iv.toMap();
        const QString type = entry.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("separator")) {
            GtkWidget* sep = gtk_separator_menu_item_new();
            gtk_widget_show(sep);
            gtk_menu_shell_append(GTK_MENU_SHELL(target_menu), sep);
            continue;
        }

        const QString label = entry.value(QStringLiteral("label")).toString();
        const QByteArray label_utf8 = label.toUtf8();

        if (type == QStringLiteral("section")) {
            GtkWidget* section_item = gtk_menu_item_new_with_label(label_utf8.constData());
            gtk_widget_set_sensitive(section_item, FALSE);
            gtk_widget_show(section_item);
            gtk_menu_shell_append(GTK_MENU_SHELL(target_menu), section_item);
            continue;
        }

        const QString item_id = entry.value(QStringLiteral("id")).toString();
        const bool enabled =
            !entry.contains(QStringLiteral("enabled")) || entry.value(QStringLiteral("enabled")).toBool();
        const bool checkable = entry.value(QStringLiteral("checkable")).toBool();
        const bool checked = entry.value(QStringLiteral("checked")).toBool();
        const QVariantList sub_items = entry.value(QStringLiteral("submenu")).toList();

        GtkWidget* item = nullptr;
        if (checkable) {
            item = gtk_check_menu_item_new_with_label(label_utf8.constData());
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), checked ? TRUE : FALSE);
        } else {
            item = gtk_menu_item_new_with_label(label_utf8.constData());
        }

        ApplyMenuItemAcceleratorLabel(item, item_id);
        gtk_widget_set_sensitive(item, enabled ? TRUE : FALSE);

        if (!sub_items.isEmpty()) {
            GtkWidget* sub_menu = gtk_menu_new();
            PopulateGtkMenuItems(GTK_MENU(sub_menu), sub_items);
            gtk_menu_item_set_submenu(GTK_MENU_ITEM(item), sub_menu);
        } else if (!item_id.isEmpty()) {
            auto* id_copy = new std::string(item_id.toStdString());
            g_signal_connect_data(item,
                                  "activate",
                                  G_CALLBACK(OnGtkMenuItemActivated),
                                  id_copy,
                                  DestroyAllocatedMenuItemId,
                                  static_cast<GConnectFlags>(0));
        }

        gtk_widget_show(item);
        gtk_menu_shell_append(GTK_MENU_SHELL(target_menu), item);
    }
}

void RebuildGtkMenu() {
    if (g_menu_button == nullptr || !EnsureGtkInitialized()) {
        return;
    }

    GtkMenu* root_menu = GTK_MENU(gtk_menu_new());
    QVariantList app_items;
    bool has_top_items = false;

    for (const QVariant& mv : g_native_menu_model) {
        const QVariantMap menu_map = mv.toMap();
        const QString menu_id = menu_map.value(QStringLiteral("id")).toString();
        const QVariantList items = menu_map.value(QStringLiteral("items")).toList();
        if (menu_id == QStringLiteral("app")) {
            app_items = items;
            continue;
        }
        QString title = menu_map.value(QStringLiteral("title")).toString();
        if (title.isEmpty()) {
            title = menu_id;
        }
        const QByteArray title_utf8 = title.toUtf8();
        GtkWidget* top_item = gtk_menu_item_new_with_label(title_utf8.constData());
        GtkWidget* sub_menu = gtk_menu_new();
        PopulateGtkMenuItems(GTK_MENU(sub_menu), items);
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(top_item), sub_menu);
        gtk_widget_show(top_item);
        gtk_menu_shell_append(GTK_MENU_SHELL(root_menu), top_item);
        has_top_items = true;
    }

    if (!app_items.isEmpty()) {
        if (has_top_items) {
            GtkWidget* sep = gtk_separator_menu_item_new();
            gtk_widget_show(sep);
            gtk_menu_shell_append(GTK_MENU_SHELL(root_menu), sep);
        }
        PopulateGtkMenuItems(root_menu, app_items);
    }

    g_signal_connect(root_menu, "map", G_CALLBACK(OnMenuMap), nullptr);
    g_signal_connect(root_menu, "deactivate", G_CALLBACK(OnMenuDeactivate), nullptr);

    g_menu_visible = false;
    g_gtk_menu = GTK_WIDGET(root_menu);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(g_menu_button), GTK_WIDGET(root_menu));
}

class MainWindowEventFilter final : public QObject {
public:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched != g_hosted_main_window.data() || event == nullptr) {
            return false;
        }

        switch (event->type()) {
            case QEvent::Close: {
                QTimer::singleShot(0, []() {
                    if (!g_detaching &&
                        (g_hosted_main_window.isNull() || !g_hosted_main_window->isVisible())) {
                        DetachNativeMainWindow();
                        if (qGuiApp != nullptr) {
                            qGuiApp->quit();
                        }
                    }
                });
                break;
            }
            case QEvent::WindowBlocked: {
                g_main_window_blocked = true;
                if (g_header_bar != nullptr) {
                    gtk_widget_set_sensitive(g_header_bar, FALSE);
                }
                break;
            }
            case QEvent::WindowUnblocked: {
                g_main_window_blocked = false;
                if (g_header_bar != nullptr) {
                    gtk_widget_set_sensitive(g_header_bar, TRUE);
                }
                if (g_gtk_window != nullptr && gtk_window_is_active(GTK_WINDOW(g_gtk_window))) {
                    QTimer::singleShot(0, []() { FocusHostedMainWindow(); });
                }
                break;
            }
            case QEvent::MouseButtonPress: {
                if (g_gtk_menu != nullptr && g_menu_visible) {
                    gtk_menu_popdown(GTK_MENU(g_gtk_menu));
                }
                FocusHostedMainWindow();
                break;
            }
            default:
                break;
        }
        return false;
    }
};

class AppWindowsEventFilter final : public QObject {
public:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event == nullptr ||
            (event->type() != QEvent::Show && event->type() != QEvent::Expose)) {
            return false;
        }
        auto* win = qobject_cast<QWindow*>(watched);
        if (win == nullptr || win == g_hosted_main_window.data() || win == g_foreign_parent.get() ||
            win->parent() != nullptr) {
            return false;
        }
        const WId wid = win->winId();
        if (wid != 0) {
            ApplyX11ThemeVariant(static_cast<Window>(wid), g_theme_mode);
        }
        if (!g_hosted_main_window.isNull() && win->transientParent() == g_hosted_main_window.data()) {
            const Window parent_xid = GetGtkTopLevelXid();
            if (parent_xid != 0) {
                SetX11TransientFor(win, parent_xid);
            }
        }
        return false;
    }
};

#endif  // ROBOT_REPLAY_HAS_GTK3

}  // namespace

const PlatformCapabilities& GetPlatformCapabilities() {
    static constexpr PlatformCapabilities kCaps{
        /*needs_post_theme_window_repaint=*/false,
        /*supports_dynamic_icon_style=*/true,
#ifdef ROBOT_REPLAY_HAS_GTK3
        /*supports_native_titlebar_theme=*/true,
#else
        /*supports_native_titlebar_theme=*/false,
#endif
    };
    return kCaps;
}

void ConfigurePlatformEnglishLocale() {}

void BringAllWindowsToFront(QWindow* main_window) {
#ifdef ROBOT_REPLAY_HAS_GTK3
    if (main_window != nullptr && main_window == g_hosted_main_window.data() &&
        g_gtk_window != nullptr) {
        gtk_window_deiconify(GTK_WINDOW(g_gtk_window));
        gtk_window_present(GTK_WINDOW(g_gtk_window));
        FocusHostedMainWindow();
    } else if (main_window != nullptr) {
        if (main_window->windowState() & Qt::WindowMinimized) {
            main_window->showNormal();
        }
        main_window->raise();
        main_window->requestActivate();
    }
#else
    if (main_window != nullptr) {
        if (main_window->windowState() & Qt::WindowMinimized) {
            main_window->showNormal();
        }
        main_window->raise();
        main_window->requestActivate();
    }
#endif
    if (qGuiApp != nullptr) {
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win == nullptr || win == main_window ||
#ifdef ROBOT_REPLAY_HAS_GTK3
                win == g_foreign_parent.get() ||
#endif
                !win->isVisible()) {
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
#ifdef ROBOT_REPLAY_HAS_GTK3
    if (window == g_hosted_main_window.data() && g_gtk_window != nullptr) {
        gtk_window_deiconify(GTK_WINDOW(g_gtk_window));
        gtk_window_present(GTK_WINDOW(g_gtk_window));
        FocusHostedMainWindow();
        return;
    }
#endif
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
    g_current_app_icon_image = styled;
    if (qGuiApp != nullptr) {
        qGuiApp->setWindowIcon(icon);
        for (QWindow* win : qGuiApp->topLevelWindows()) {
            if (win != nullptr) {
                win->setIcon(icon);
            }
        }
    }
#ifdef ROBOT_REPLAY_HAS_GTK3
    ApplyIconToGtkWindow();
#endif
}

void ApplyPlatformThemeMode(ThemeMode mode) {
    g_theme_mode = mode;
#ifdef ROBOT_REPLAY_HAS_GTK3
    ApplyThemeToAllGtkAndQtWindows();
#endif
}

void SyncNativeMenuBar(const QVariantList& menus,
                       std::function<void(const QString&)> on_item_triggered,
                       std::function<void()> on_about_to_open) {
    g_on_menu_item_triggered = std::move(on_item_triggered);
    g_on_menu_about_to_open = std::move(on_about_to_open);

#ifdef ROBOT_REPLAY_HAS_GTK3
    if (g_native_menu_model == menus && g_gtk_menu != nullptr) {
        return;
    }
    g_native_menu_model = menus;
    RebuildGtkMenu();
#else
    g_native_menu_model = menus;
#endif
}

void ClearNativeMenuBar() {
    g_native_menu_model.clear();
    g_on_menu_item_triggered = nullptr;
    g_on_menu_about_to_open = nullptr;
#ifdef ROBOT_REPLAY_HAS_GTK3
    g_menu_visible = false;
    g_gtk_menu = nullptr;
    if (g_menu_button != nullptr) {
        gtk_menu_button_set_popup(GTK_MENU_BUTTON(g_menu_button), nullptr);
    }
#endif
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

void AttachNativeMainWindow(QWindow* main_window) {
#ifdef ROBOT_REPLAY_HAS_GTK3
    if (main_window == nullptr || !EnsureGtkInitialized()) {
        return;
    }
    if (g_hosted_main_window.data() == main_window && g_gtk_window != nullptr) {
        return;
    }
    DetachNativeMainWindow();

    g_hosted_main_window = main_window;
    const int initial_w = std::max(1, main_window->width());
    const int initial_h = std::max(1, main_window->height());
    const QString initial_title =
        main_window->title().isEmpty() ? QStringLiteral("Robot Replay") : main_window->title();
    const QByteArray title_utf8 = initial_title.toUtf8();

    main_window->hide();

    g_gtk_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(g_gtk_window), title_utf8.constData());
    gtk_window_set_default_size(GTK_WINDOW(g_gtk_window), initial_w, initial_h);

    g_header_bar = gtk_header_bar_new();
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(g_header_bar), TRUE);
    gtk_header_bar_set_title(GTK_HEADER_BAR(g_header_bar), title_utf8.constData());

    g_menu_button = gtk_menu_button_new();
    gtk_menu_button_set_use_popover(GTK_MENU_BUTTON(g_menu_button), FALSE);
    gtk_widget_set_can_focus(g_menu_button, FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_menu_button), "image-button");
    GtkWidget* menu_icon = gtk_image_new_from_icon_name("open-menu-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_container_add(GTK_CONTAINER(g_menu_button), menu_icon);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(g_header_bar), g_menu_button);

    gtk_window_set_titlebar(GTK_WINDOW(g_gtk_window), g_header_bar);

    g_host_widget = gtk_drawing_area_new();
    gtk_widget_set_hexpand(g_host_widget, TRUE);
    gtk_widget_set_vexpand(g_host_widget, TRUE);
    gtk_widget_set_app_paintable(g_host_widget, TRUE);
    SyncMinimumSizeToGtk();
    gtk_container_add(GTK_CONTAINER(g_gtk_window), g_host_widget);

    g_signal_connect(g_host_widget, "draw", G_CALLBACK(OnHostDraw), nullptr);
    g_signal_connect(g_host_widget, "size-allocate", G_CALLBACK(OnHostSizeAllocate), nullptr);
    g_signal_connect(g_gtk_window, "delete-event", G_CALLBACK(OnGtkWindowDeleteEvent), nullptr);
    g_signal_connect(g_gtk_window, "focus-in-event", G_CALLBACK(OnGtkWindowFocusIn), nullptr);

    ApplyIconToGtkWindow();
    ApplyThemeToAllGtkAndQtWindows();
    RebuildGtkMenu();

    gtk_widget_show_all(g_gtk_window);

    GdkWindow* host_gdk = gtk_widget_get_window(g_host_widget);
    if (host_gdk == nullptr || gdk_window_ensure_native(host_gdk) == FALSE) {
        DetachNativeMainWindow();
        main_window->show();
        return;
    }

    const Window host_xid = gdk_x11_window_get_xid(host_gdk);
    if (GdkDisplay* gdk_display = gdk_display_get_default()) {
        gdk_display_sync(gdk_display);
    }
    if (host_xid == 0) {
        DetachNativeMainWindow();
        main_window->show();
        return;
    }

    g_foreign_parent.reset(QWindow::fromWinId(static_cast<WId>(host_xid)));
    if (!g_foreign_parent) {
        DetachNativeMainWindow();
        main_window->show();
        return;
    }

    main_window->setParent(g_foreign_parent.get());

    GtkAllocation alloc{};
    gtk_widget_get_allocation(g_host_widget, &alloc);
    if (alloc.width > 0 && alloc.height > 0) {
        UpdateHostedWindowSizeFromGtkAllocation(&alloc);
    } else {
        main_window->setGeometry(0, 0, initial_w, initial_h);
    }

    g_main_event_filter = std::make_unique<MainWindowEventFilter>();
    main_window->installEventFilter(g_main_event_filter.get());

    if (qGuiApp != nullptr) {
        g_app_event_filter = std::make_unique<AppWindowsEventFilter>();
        qGuiApp->installEventFilter(g_app_event_filter.get());
    }

    g_qt_connections.push_back(QObject::connect(
        main_window, &QWindow::windowTitleChanged, main_window, [](const QString& title) {
            const QByteArray utf8 = title.toUtf8();
            if (g_gtk_window != nullptr) {
                gtk_window_set_title(GTK_WINDOW(g_gtk_window), utf8.constData());
            }
            if (g_header_bar != nullptr) {
                gtk_header_bar_set_title(GTK_HEADER_BAR(g_header_bar), utf8.constData());
            }
        }));
    g_qt_connections.push_back(
        QObject::connect(main_window, &QWindow::minimumWidthChanged, main_window, [](int) {
            SyncMinimumSizeToGtk();
        }));
    g_qt_connections.push_back(
        QObject::connect(main_window, &QWindow::minimumHeightChanged, main_window, [](int) {
            SyncMinimumSizeToGtk();
        }));

    main_window->show();
    FocusHostedMainWindow();
#else
    (void)main_window;
#endif
}

void DetachNativeMainWindow() {
#ifdef ROBOT_REPLAY_HAS_GTK3
    if (g_detaching) {
        return;
    }
    g_detaching = true;

    for (const QMetaObject::Connection& conn : g_qt_connections) {
        QObject::disconnect(conn);
    }
    g_qt_connections.clear();

    if (!g_hosted_main_window.isNull() && g_main_event_filter) {
        g_hosted_main_window->removeEventFilter(g_main_event_filter.get());
    }
    g_main_event_filter.reset();

    if (qGuiApp != nullptr && g_app_event_filter) {
        qGuiApp->removeEventFilter(g_app_event_filter.get());
    }
    g_app_event_filter.reset();

    if (!g_hosted_main_window.isNull()) {
        g_hosted_main_window->setParent(nullptr);
    }
    g_foreign_parent.reset();
    g_hosted_main_window.clear();

    if (g_menu_button != nullptr) {
        gtk_menu_button_set_popup(GTK_MENU_BUTTON(g_menu_button), nullptr);
    }
    g_gtk_menu = nullptr;
    g_menu_button = nullptr;
    g_header_bar = nullptr;
    g_host_widget = nullptr;

    if (g_gtk_window != nullptr) {
        gtk_widget_destroy(g_gtk_window);
        g_gtk_window = nullptr;
    }

    g_main_window_blocked = false;
    g_menu_visible = false;
    g_detaching = false;
#endif
}

QPointF GetNativeWindowGlobalOrigin(QWindow* window) {
    if (window == nullptr) {
        return QPointF();
    }
#ifdef ROBOT_REPLAY_HAS_GTK3
    if (window == g_hosted_main_window.data() && g_host_widget != nullptr) {
        if (GdkWindow* host_gdk = gtk_widget_get_window(g_host_widget)) {
            gint gx = 0;
            gint gy = 0;
            gdk_window_get_origin(host_gdk, &gx, &gy);
            const double gtk_scale = static_cast<double>(gtk_widget_get_scale_factor(g_host_widget));
            const double qt_dpr =
                (window->devicePixelRatio() > 0.0) ? window->devicePixelRatio() : 1.0;
            return QPointF(gx * gtk_scale / qt_dpr, gy * gtk_scale / qt_dpr);
        }
    }
#endif
    return QPointF(window->x(), window->y());
}

}  // namespace robot_replay
