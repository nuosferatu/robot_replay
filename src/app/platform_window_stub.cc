#include "app/platform_window.h"

#include <QGuiApplication>
#include <QStyleHints>

namespace robot_replay {

void ConfigurePlatformEnglishLocale() {}

void InstallPlatformMenuSanitizer() {}

void UninstallPlatformMenuSanitizer() {}

void BindMainWindowCloseToQuit(QWindow* /*main_window*/,
                               std::function<void()> /*on_main_window_closed*/) {}

void UnbindMainWindowCloseToQuit() {}

void WakePlatformEventLoop() {}

void ConfigureNativeWindow(QWindow* /*window*/, bool /*only_close_button*/) {}

void ApplyApplicationIconStyle(const QString& /*icon_resource_path*/, bool /*rounded_rect*/) {}

bool IsPlatformDarkTheme() {
    if (qGuiApp != nullptr && qGuiApp->styleHints() != nullptr) {
        return qGuiApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    }
    return true;
}

void ApplyPlatformThemeMode(ThemeMode /*mode*/) {}

void* RegisterPlatformThemeObserver(std::function<void()> /*on_changed*/) {
    return nullptr;
}

void UnregisterPlatformThemeObserver(void* /*observer_handle*/) {}

}  // namespace robot_replay
