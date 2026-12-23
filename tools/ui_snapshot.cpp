// Renders every settings page and onboarding slide to PNG, so the UI can be reviewed on a machine nobody sits at.
#include "core/config/app_config.h"
#include "gui/permission_dialog.h"
#include "gui/settings_dialog.h"
#include "platform/platform_system.h"
#include <QApplication>
#include <QDir>
#include <QThread>

int main(int argc, char** argv) {
    qputenv("INLINE_DATA_DIR", (QDir::tempPath() + "/inline_snapshot_data").toLocal8Bit());
    QApplication app(argc, argv);
#ifdef _WIN32
    setKeyboardHookHealthy(true); // show the screens as they look on a working computer
#endif
    const QString out = argc > 1 ? argv[1] : "ui";
    QDir().mkpath(out);
    for (int theme : {1, 2}) {
        sharedConfig.appTheme = theme;
        const QString tag = theme == 1 ? "light" : "dark";
        SettingsDialog settings;
        settings.setThemeMode(theme == 1 ? ThemePreviewCard::ThemeMode::Light : ThemePreviewCard::ThemeMode::Dark);
        settings.updateStats(23, 148, 2914);
        if (theme == 1) {
            settings.addTextShortcut("omw", "on my way");
            settings.addTextShortcut("addr", "12 King Street West, Toronto, ON M5H 1A1");
        }
        settings.show();
        for (int page = 0; page < 9; ++page) {
            settings.setPage(page);
            app.processEvents();
            settings.grab().save(QString("%1/settings-%2-%3.png").arg(out, tag).arg(page));
        }
        for (int slide = 0; slide < PermissionDialog::kSlideCount; ++slide) {
            PermissionDialog dlg(nullptr, slide);
            dlg.show();
            for (int i = 0; i < 8; ++i) { QThread::msleep(15); app.processEvents(); } // let zero-delay timers run
            dlg.grab().save(QString("%1/onboarding-%2-%3.png").arg(out, tag).arg(slide));
        }
    }
    return 0;
}
