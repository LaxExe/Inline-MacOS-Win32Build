#include "gui/main_tray_app.h"
#include "core/config/config_json.h"
#include "core/platform/app_paths.h"
#include "core/platform/user_data.h"
#include "core/reliability/privacy_logger.h"
#include "core/text/utf.h"
#include "gui/permission_dialog.h"
#include "gui/platform_text.h"
#include "gui/tray_state.h"
#include "platform/platform_system.h"
#include <QDesktopServices>
#include <QUrl>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QStyleHints>
#include <QTextEdit>
#include <QTimer>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <condition_variable>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <thread>

namespace {

constexpr int64_t kIdlePurgeNs = 30LL * 1000000000LL;

void drawStatusGlyph(QPixmap& pixmap, qreal unit, bool active, bool isDark) {
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(unit, unit);
    painter.setPen(Qt::NoPen);
    painter.setBrush(isDark ? QColor(255, 255, 255) : QColor(24, 24, 27));
    const QColor dot = active ? QColor(34, 197, 94) : QColor(245, 158, 11);
#ifdef _WIN32
    // Tray icons are as small as 16 px, so the same mark is drawn bolder and fills the square.
    painter.drawRoundedRect(QRectF(4.5, 1.5, 3.0, 15.0), 1.0, 1.0);
    painter.setBrush(dot);
    painter.drawRoundedRect(QRectF(10.0, 11.5, 5.0, 5.0), 1.0, 1.0);
#else
    painter.drawRoundedRect(QRectF(5.5, 3.0, 1.4, 12.0), 0.5, 0.5);
    painter.setBrush(dot);
    painter.drawRoundedRect(QRectF(8.8, 9.8, 3.0, 3.0), 0.6, 0.6);
#endif
}

QIcon createStatusIcon(bool active, bool isDark) {
    QIcon icon;
#ifdef _WIN32
    for (int px : {16, 20, 24, 32, 40, 48}) {
        QPixmap p(px, px);
        drawStatusGlyph(p, px / 18.0, active, isDark);
        icon.addPixmap(p);
    }
#else
    QPixmap p(36, 36);
    drawStatusGlyph(p, 2.0, active, isDark);
    p.setDevicePixelRatio(2.0);
    icon.addPixmap(p);
#endif
    return icon;
}

std::string resourcePath(const std::string& relative) {
    const QString app = QCoreApplication::applicationDirPath();
    for (const QString& base : {app + "/../Resources/", app + "/", QString("./")}) {
        const QString p = base + QString::fromStdString(relative);
        if (QFileInfo::exists(p)) return QDir::toNativeSeparators(p).toStdString();
    }
    return relative;
}

int64_t today() { return QDate(1970, 1, 1).daysTo(QDate::currentDate()); }
std::string statsPath() { return appDataDirectory() + "/stats.txt"; }

std::string trimWord(const std::string& s) {
    static const std::string kEdges = " \t\r\n\"'`()[]{}<>.,;:!?";
    const size_t a = s.find_first_not_of(kEdges);
    if (a == std::string::npos) return "";
    return s.substr(a, s.find_last_not_of(kEdges) - a + 1);
}

QString lowered(const std::string& s) { return QString::fromStdString(s).toLower(); }

// Runs on the UI thread.
bool describeFocusedWidget(PlatformRuntime::OwnField& out) {
    QWidget* w = QApplication::focusWidget();
    if (auto* line = qobject_cast<QLineEdit*>(w)) {
        out.isPassword = line->echoMode() != QLineEdit::Normal;
        out.known = !out.isPassword;
        const int at = line->hasSelectedText() ? line->selectionStart() : line->cursorPosition();
        if (out.known) out.textBefore = line->text().left(at).right(400).toStdWString();
    } else if (auto* plain = qobject_cast<QPlainTextEdit*>(w)) {
        out.known = true;
        out.textBefore = plain->toPlainText().left(plain->textCursor().selectionStart()).right(400).toStdWString();
    } else if (auto* rich = qobject_cast<QTextEdit*>(w)) {
        out.known = true;
        out.textBefore = rich->toPlainText().left(rich->textCursor().selectionStart()).right(400).toStdWString();
    }
    return true;
}

} // namespace

QString MainTrayApp::showTriggerPath() {
#ifdef _WIN32
    return QDir::tempPath() + "/inline.show";
#else
    return "/tmp/com.inline.mac.show";
#endif
}

MainTrayApp::MainTrayApp(QObject* parent) : QObject(parent), runtime_(PlatformRuntime::create()) {
    runtime_->onAppearanceChanged = [this]() {
        QMetaObject::invokeMethod(this, [this]() { updateTrayIcon(); }, Qt::QueuedConnection);
    };
    runtime_->onReopenRequested = [this]() {
        QMetaObject::invokeMethod(this, [this]() { openPreferences(); }, Qt::QueuedConnection);
    };
    runtime_->setOwnFieldInspector([](PlatformRuntime::OwnField& out) {
        struct Shared {
            std::mutex m;
            std::condition_variable cv;
            bool done = false;
            PlatformRuntime::OwnField field;
        };
        auto shared = std::make_shared<Shared>();
        QMetaObject::invokeMethod(qApp, [shared]() {
            PlatformRuntime::OwnField f;
            describeFocusedWidget(f);
            std::lock_guard<std::mutex> lock(shared->m);
            shared->field = std::move(f);
            shared->done = true;
            shared->cv.notify_all();
        }, Qt::QueuedConnection);
        std::unique_lock<std::mutex> lock(shared->m);
        if (!shared->cv.wait_for(lock, std::chrono::milliseconds(250), [&] { return shared->done; })) return false;
        out = shared->field;
        return true;
    });
    runtime_->engine().setLogSink([this](const std::string& msg) {
        const QString text = QString::fromStdString(msg);
        QMetaObject::invokeMethod(this, [this, text]() { appendLog(text); }, Qt::QueuedConnection);
    });

    runtime_->engine().setRejectedTwiceHandler([this](const std::wstring& original) {
        const QString word = QString::fromStdWString(original);
        QMetaObject::invokeMethod(this, [this, word]() {
            if (addKnownWords({word}).isEmpty()) return;
            notify(tr("Got it"), tr("Inline will leave \"%1\" alone from now on. You can remove it in Vocabulary.").arg(word));
        }, Qt::QueuedConnection);
    });
    PermissionDialog::setEngineHooks({
        [this](const QString& word, const QString& previous) {
            return QString::fromStdWString(runtime_->engine().previewCorrection(word.toStdWString(), previous.toStdWString()));
        },
        [this]() -> quint64 { return runtime_->engine().stats().corrections; }});
    {
        std::ifstream in(statsPath(), std::ios::binary);
        stats_ = UsageStats::parse(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
    }

    setupTray();

    housekeepingTimer_ = new QTimer(this);
    housekeepingTimer_->setInterval(1000);
    connect(housekeepingTimer_, &QTimer::timeout, this, &MainTrayApp::onHousekeeping);
    housekeepingTimer_->start();
}

MainTrayApp::~MainTrayApp() {
    PermissionDialog::setEngineHooks({});
    runtime_->engine().setLogSink(nullptr);
    runtime_->engine().setRejectedTwiceHandler(nullptr);
    countCorrections(true);
    runtime_->stop();
}

bool MainTrayApp::initEngine() {
    TypingEngine& engine = runtime_->engine();
    if (!engine.loadDictionaries(resourcePath("dictionaries/frequency_dictionary_en_82_765.txt"),
                                 resourcePath("dictionaries/frequency_bigramdictionary_en_243_342.txt"))) {
        PrivacyLogger::instance().logEvent("DictionaryLoadFailed", 0, 1);
        std::cerr << "[Inline] Failed to load dictionaries" << std::endl;
    }
    pushConfig();
    const bool ok = runtime_->start();
#ifdef _WIN32
    { // keep "Start with Windows" in step with the setting, including after the app moves or is reinstalled
        std::lock_guard<std::mutex> lock(configMutex);
        if (sharedConfig.launchAtLogin != isLaunchAtLoginEnabled()) setLaunchAtLogin(sharedConfig.launchAtLogin);
    }
#endif

    const ModifierFlags mods = Mod::Cmd | Mod::Option | Mod::Shift;
    runtime_->registerHotkey(KeyCode::K, mods, [this]() {
        QMetaObject::invokeMethod(this, &MainTrayApp::toggleMasterEnabled, Qt::QueuedConnection);
    });
    runtime_->registerHotkey(KeyCode::G, mods, [this]() {
        QMetaObject::invokeMethod(this, &MainTrayApp::toggleGhostText, Qt::QueuedConnection);
    });
    rebindAddWordHotkey();

    bool warm;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        warm = sharedConfig.masterEnabled && sharedConfig.ghostTextEnabled && sharedConfig.smartPredictionsEnabled;
    }
    if (warm) engine.warmUpPredictor();
    return ok;
}

void MainTrayApp::pushConfig() {
    AppConfig cfg;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        cfg = sharedConfig;
    }
    pushedConfig_ = serializeConfig(cfg);
    if (isTimedPause()) cfg.masterEnabled = false; // the saved setting stays on, so a restart also resumes
    runtime_->engine().setConfig(cfg);
}

void MainTrayApp::appendLog(const QString& msg) {
    if (settingsDialog_ && settingsDialog_->isVisible()) settingsDialog_->appendLog(msg);
}

void MainTrayApp::notify(const QString& title, const QString& text) {
    if (trayIcon_) trayIcon_->showMessage(title, text, QSystemTrayIcon::Information, 3500);
}

void MainTrayApp::clearAllBuffers() {
    runtime_->engine().requestClear();
    appendLog("[BUFFER_PURGE] Keystroke buffers, history, and queues flushed.");
}

void MainTrayApp::onHousekeeping() {
    if (writingStopped_) return;
    if (QFile::exists(showTriggerPath())) {
        QFile::remove(showTriggerPath());
        openPreferences();
    }
#ifdef __APPLE__
    if (QFile::exists("/tmp/com.inline.mac.walkthrough")) {
        QFile::remove("/tmp/com.inline.mac.walkthrough");
        openWalkthrough();
    }
#endif
    runtime_->housekeeping();

    const bool isDark = isSystemInDarkMode();
    if (isDark != lastKnownDarkMode_) {
        lastKnownDarkMode_ = isDark;
        updateTrayIcon();
        if (settingsDialog_) settingsDialog_->followSystemTheme();
    }

    // The onboarding dialog edits the shared config directly; make sure the engine always has the latest.
    std::string current;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        current = serializeConfig(sharedConfig);
    }
    if (current != pushedConfig_) pushConfig();
    if (pausedUntil_.isValid() && !isTimedPause()) pauseFor(0);
    countCorrections(false);

    const bool visible = settingsDialog_ && settingsDialog_->isVisible();
    runtime_->engine().setLogEnabled(visible); // typed text is only ever formatted while someone is looking at it
    if (visible) {
        const auto p = runtime_->predictorInfo();
        settingsDialog_->updatePredictorInfo(p.modelAvailable, p.helperRunning, p.circuitTripped, p.lowPower, p.latencyMs);
        settingsDialog_->updateStats(stats_.onDay(today()), stats_.lastSevenDays(today()), stats_.total());
    }
    runtime_->engine().purgeIfIdle(kIdlePurgeNs);
}

void MainTrayApp::onTrayActivated(QSystemTrayIcon::ActivationReason reason) {
    clearAllBuffers();
#ifdef _WIN32
    if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) openPreferences();
#else
    (void)reason;
#endif
}

void MainTrayApp::setupTray() {
    trayIcon_ = new QSystemTrayIcon(this);
    trayMenu_ = new QMenu();

    statusAction_ = trayMenu_->addAction(QString());
    statusAction_->setEnabled(false);
    conflictAction_ = trayMenu_->addAction(tr("%1 Autocorrect Is Also On...").arg(ptext::kPlatform), this, []() { openSystemAutocorrectSettings(); });
    trayMenu_->addSeparator();

    resumeAction_ = trayMenu_->addAction(tr("Resume Autocorrect"), this, [this]() {
        const bool timed = isTimedPause();
        pauseFor(0);
        if (!timed) toggleMasterEnabled();
    });
    pauseMenu_ = trayMenu_->addMenu(tr("Pause Autocorrect"));
    pauseMenu_->addAction(tr("For 1 Hour"), this, [this]() { pauseFor(60 * 60); });
    pauseMenu_->addAction(tr("Until Tomorrow"), this, [this]() {
        const QDateTime now = QDateTime::currentDateTime();
        pauseFor(now.secsTo(QDateTime(now.date().addDays(1), QTime(5, 0))));
    });
    pauseMenu_->addAction(tr("Until I Resume"), this, &MainTrayApp::toggleMasterEnabled);
    currentAppAction_ = trayMenu_->addAction(QString(), this, &MainTrayApp::toggleCurrentApp);
    trayMenu_->addSeparator();

    recentMenu_ = trayMenu_->addMenu(tr("Recent Corrections"));
    addWordAction_ = trayMenu_->addAction(tr("Add Highlighted Word to Known Words"), this, &MainTrayApp::addSelectedWordToKnownWords);
    trayMenu_->addSeparator();

    sentenceToggleAction_ = trayMenu_->addAction(tr("Capitalize Sentences"), this, &MainTrayApp::toggleSentenceCorrection);
    sentenceToggleAction_->setCheckable(true);
    ghostToggleAction_ = trayMenu_->addAction(tr("Ghost Text (Beta)"), this, &MainTrayApp::toggleGhostText);
    ghostToggleAction_->setCheckable(true);
    trayMenu_->addSeparator();

    trayMenu_->addAction(tr("Inline Settings..."), this, &MainTrayApp::openPreferences);
    // Opens the download page. Inline itself never goes online, so it cannot check on its own.
    trayMenu_->addAction(tr("Check for Updates... (you have %1)").arg(INLINE_VERSION), this, []() {
        QDesktopServices::openUrl(QUrl("https://github.com/LaxExe/Inline-MacOS-Win32Build/releases/latest"));
    });
    QMenu* more = trayMenu_->addMenu(tr("Help"));
    more->addAction(tr("Setup Guide..."), this, [this]() { openWalkthrough(); });
#ifdef _WIN32
    more->addAction(tr("System Status..."), this, &MainTrayApp::openPermissions);
#else
    more->addAction(tr("System Permissions..."), this, &MainTrayApp::openPermissions);
#endif
    more->addAction(tr("Uninstall Inline..."), this, [this]() {
        openPreferences();
        settingsDialog_->setPage(0);
        QMetaObject::invokeMethod(settingsDialog_.get(), "onUninstallClicked", Qt::QueuedConnection);
    });
    more->addAction(tr("Forget Typing Buffer"), this, [this]() {
        clearAllBuffers();
        runtime_->engine().forgetRecentCorrections();
    });
    trayMenu_->addAction(tr("Quit Inline"), this, &MainTrayApp::quitApp);

    trayIcon_->setContextMenu(trayMenu_);
    connect(trayIcon_, &QSystemTrayIcon::activated, this, &MainTrayApp::onTrayActivated);
    connect(trayMenu_, &QMenu::aboutToShow, this, &MainTrayApp::refreshMenu);
    if (QGuiApplication::styleHints()) {
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme) { updateTrayIcon(); });
    }
    updateTrayIcon();
    trayIcon_->show();
#ifdef __APPLE__
    QTimer::singleShot(50, this, [this]() { updateTrayIcon(); }); // once the native status item exists
#endif
}

// Everything that depends on the moment the menu is opened.
void MainTrayApp::refreshMenu() {
    clearAllBuffers();
    countCorrections(false);
    updateTrayIcon();
    conflictAction_->setVisible(systemAutocorrectIsOn());

    const auto app = runtime_->currentApp();
    menuAppId_ = app.id;
    currentAppAction_->setVisible(!app.id.empty());
    if (!app.id.empty()) {
        std::lock_guard<std::mutex> lock(configMutex);
        const auto& list = sharedConfig.disabledApps;
        const bool off = std::any_of(list.begin(), list.end(), [&](const std::string& s) { return lowered(s) == lowered(app.id); });
        const QString name = QString::fromStdString(app.name).replace("&", "&&");
        currentAppAction_->setText(off ? tr("Turn On in %1").arg(name) : tr("Turn Off in %1").arg(name));
    }

    recentMenu_->clear();
    const auto recent = runtime_->engine().recentCorrections();
    recentMenu_->setEnabled(!recent.empty());
    if (!recent.empty()) {
        recentMenu_->addAction(tr("Click one to stop correcting it"))->setEnabled(false);
        recentMenu_->addSeparator();
    }
    for (const auto& r : recent) {
        const QString original = QString::fromStdWString(r.original);
        const QString label = QString("%1  \u2192  %2").arg(original, QString::fromStdWString(r.corrected)).replace("&", "&&");
        recentMenu_->addAction(label, this, [this, original]() {
            const bool added = !addKnownWords({original}).isEmpty();
            notify(tr("Known Words"), added ? tr("Inline will leave \"%1\" alone from now on.").arg(original)
                                            : tr("\"%1\" is already a known word.").arg(original));
        });
    }
}

void MainTrayApp::pauseFor(qint64 seconds) {
    pausedUntil_ = seconds > 0 ? QDateTime::currentDateTime().addSecs(seconds) : QDateTime();
    pushConfig();
    updateTrayIcon();
}

void MainTrayApp::toggleCurrentApp() {
    if (menuAppId_.empty()) return;
    AppConfig copy;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        auto& list = sharedConfig.disabledApps;
        const auto same = [&](const std::string& s) { return lowered(s) == lowered(menuAppId_); };
        if (std::any_of(list.begin(), list.end(), same)) list.erase(std::remove_if(list.begin(), list.end(), same), list.end());
        else list.push_back(menuAppId_);
        copy = sharedConfig;
    }
    saveConfigToFile(copy);
    pushConfig();
    if (settingsDialog_ && settingsDialog_->isVisible()) settingsDialog_->loadFromConfig();
}

void MainTrayApp::countCorrections(bool saveNow) {
    if (writingStopped_) return;
    const auto s = runtime_->engine().stats();
    // An undone correction was not a help, so it does not count.
    const uint64_t net = s.corrections > s.undos ? s.corrections - s.undos : 0;
    if (net > countedCorrections_) {
        stats_.add(today(), net - countedCorrections_);
        countedCorrections_ = net;
        statsDirty_ = true;
    }
    if (!statsDirty_ || (!saveNow && ++secondsSinceStatsSave_ < 60)) return;
    std::error_code ec;
    std::filesystem::create_directories(appDataDirectory(), ec);
    std::ofstream(statsPath(), std::ios::binary | std::ios::trunc) << stats_.serialize();
    statsDirty_ = false;
    secondsSinceStatsSave_ = 0;
}

void MainTrayApp::updateTrayIcon() {
    bool enabled, sentence, ghost;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        enabled = sharedConfig.masterEnabled;
        sentence = sharedConfig.sentenceCorrectionEnabled;
        ghost = sharedConfig.ghostTextEnabled;
    }
    const bool timed = isTimedPause();
    const bool running = enabled && !timed;
    if (!running || !ghost) runtime_->engine().dismissGhost();

    const bool active = iconStateFor(running) == TrayIconState::Active;
    trayIcon_->setIcon(createStatusIcon(active, isSystemInDarkMode()));
    trayIcon_->setVisible(true);
#ifdef __APPLE__
    updateNativeStatusBarIcon(active);
#endif
    const uint64_t fixed = stats_.onDay(today());
    const QString state = timed ? tr("Paused until %1").arg(QLocale().toString(pausedUntil_.time(), QLocale::ShortFormat))
                        : !enabled ? tr("Paused")
                        : fixed == 0 ? tr("Active") : fixed == 1 ? tr("1 typo fixed today") : tr("%1 typos fixed today").arg(fixed);
    trayIcon_->setToolTip("Inline: " + state);
    statusAction_->setText("Inline: " + state);
    resumeAction_->setVisible(!running);
    pauseMenu_->menuAction()->setVisible(running);
    sentenceToggleAction_->setChecked(sentence);
    ghostToggleAction_->setChecked(ghost);
}

void MainTrayApp::toggleSetting(bool AppConfig::*field) {
    AppConfig copy;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        sharedConfig.*field = !(sharedConfig.*field);
        copy = sharedConfig;
    }
    saveConfigToFile(copy);
    pushConfig();
    updateTrayIcon();
    if (settingsDialog_ && settingsDialog_->isVisible()) settingsDialog_->loadFromConfig();
}

void MainTrayApp::toggleMasterEnabled() {
    if (isTimedPause()) pauseFor(0); // the shortcut always flips what the user currently sees
    else toggleSetting(&AppConfig::masterEnabled);
}
void MainTrayApp::toggleSentenceCorrection() { toggleSetting(&AppConfig::sentenceCorrectionEnabled); }

void MainTrayApp::toggleGhostText() {
    toggleSetting(&AppConfig::ghostTextEnabled);
    bool warm;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        warm = sharedConfig.ghostTextEnabled && sharedConfig.smartPredictionsEnabled;
    }
    if (warm) runtime_->engine().warmUpPredictor();
}

// Reading the selection talks to another app and may take a moment, so it never happens on the UI thread.
void MainTrayApp::addSelectedWordToKnownWords() {
    if (addingWord_) return;
    addingWord_ = true;
    std::thread([this]() {
        const std::string selected = runtime_->selectedText();
        QMetaObject::invokeMethod(this, [this, selected]() {
            addingWord_ = false;
            finishAddingWord(selected);
        }, Qt::QueuedConnection);
    }).detach();
}

void MainTrayApp::finishAddingWord(const std::string& rawSelected) {
    const std::string selected = trimWord(rawSelected);
    const auto last = runtime_->engine().lastCorrection();
    const std::string original = wideToUtf8(last.original);
    const std::string corrected = wideToUtf8(last.corrected);

    // Highlighting the corrected word (or nothing, right after a correction) means "I wanted what I typed".
    std::string word = selected;
    bool revertSelection = false, revertLast = false;
    if (!selected.empty() && !original.empty() && lowered(selected) == lowered(corrected)) {
        word = original;
        revertSelection = true;
    } else if (selected.empty() && last.canUndo && !original.empty()) {
        word = original;
        revertLast = true;
    }
    if (word.empty()) {
        int idx;
        {
            std::lock_guard<std::mutex> lock(configMutex);
            idx = sharedConfig.addWordHotkeyIndex;
        }
        notify(tr("Add to Known Words"), tr("Please highlight a word first, then press %1.").arg(ptext::shortLabel(ptext::addWordShortcut(idx))));
        return;
    }

    const QStringList added = addKnownWords(QString::fromStdString(word).split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts));

    if (revertSelection || revertLast) {
        std::thread([this, revertSelection, word]() {
            if (revertSelection) runtime_->replaceSelection(word);
            else runtime_->engine().undoLastCorrection();
        }).detach();
    }

    if (added.isEmpty()) {
        notify(tr("Known Words"), tr("\"%1\" is already in your known words.").arg(QString::fromStdString(word)));
    } else {
        notify(tr("Added to Known Words"), tr("Inline will leave \"%1\" alone from now on.").arg(added.join("\", \"")));
    }
}

QStringList MainTrayApp::addKnownWords(const QStringList& words) {
    QStringList added;
    AppConfig copy;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        for (const QString& raw : words) {
            const std::string w = raw.trimmed().toStdString();
            const auto& list = sharedConfig.ignoreWords;
            if (w.empty() || std::any_of(list.begin(), list.end(), [&](const std::string& s) { return lowered(s) == lowered(w); })) continue;
            sharedConfig.ignoreWords.push_back(w);
            added << raw.trimmed();
        }
        copy = sharedConfig;
    }
    if (added.isEmpty()) return added;
    saveConfigToFile(copy);
    pushConfig(); // before any revert, so the word is already protected when it reappears
    for (const QString& w : added) runtime_->engine().learnWord(w.toStdWString());
    appendLog(QString("[KNOWN_WORDS] Added %1").arg(added.join(", ")));
    if (settingsDialog_ && settingsDialog_->isVisible()) settingsDialog_->loadFromConfig();
    return added;
}

void MainTrayApp::rebindAddWordHotkey() {
    for (uint32_t* id : {&addWordHotkeyId_, &addWordAliasHotkeyId_}) {
        if (*id) runtime_->unregisterHotkey(*id);
        *id = 0;
    }
    int idx;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        idx = sharedConfig.addWordHotkeyIndex;
    }
    auto bind = [this](ptext::Shortcut s) {
        return runtime_->registerHotkey(s.key, s.mods, [this]() {
            QMetaObject::invokeMethod(this, &MainTrayApp::addSelectedWordToKnownWords, Qt::QueuedConnection);
        });
    };
    addWordHotkeyId_ = bind(ptext::addWordShortcut(idx));
    if (idx == 0) addWordAliasHotkeyId_ = bind(ptext::addWordShortcut(1));
    addWordAction_->setText(tr("Add Highlighted Word (%1)").arg(ptext::shortLabel(ptext::addWordShortcut(idx))));
}

void MainTrayApp::openWalkthrough(bool straightToPermissions) {
    runtime_->engine().dismissGhost();
    bringAppToFront();
    PermissionDialog dlg(nullptr, straightToPermissions ? PermissionDialog::kAccessSlide : PermissionDialog::kTypoSlide);
    dlg.show();
    dlg.raise();
    dlg.activateWindow();
    dlg.exec();
    pushConfig();
    updateTrayIcon();
    if (settingsDialog_ && settingsDialog_->isVisible()) {
        settingsDialog_->loadFromConfig();
        settingsDialog_->refreshPermissions();
    }
}

void MainTrayApp::openPermissions() {
    runtime_->engine().dismissGhost();
    bringAppToFront();
    PermissionDialog dlg(nullptr, PermissionDialog::kAccessSlide);
    dlg.show();
    dlg.raise();
    dlg.activateWindow();
    dlg.exec();
    if (settingsDialog_ && settingsDialog_->isVisible()) settingsDialog_->refreshPermissions();
}

void MainTrayApp::openPreferences() {
    runtime_->engine().dismissGhost();
    bringAppToFront();
    if (!settingsDialog_) {
        settingsDialog_ = std::make_unique<SettingsDialog>();
        connect(settingsDialog_.get(), &SettingsDialog::deleteDataRequested, this, &MainTrayApp::deleteDataAndRestart, Qt::QueuedConnection);
        connect(settingsDialog_.get(), &SettingsDialog::uninstallRequested, this, &MainTrayApp::uninstall, Qt::QueuedConnection);
        connect(settingsDialog_.get(), &SettingsDialog::configChanged, this, [this]() {
            pushConfig();
            updateTrayIcon();
            rebindAddWordHotkey();
            bool smart;
            {
                std::lock_guard<std::mutex> lock(configMutex);
                smart = sharedConfig.smartPredictionsEnabled && sharedConfig.ghostTextEnabled && sharedConfig.masterEnabled;
            }
            if (!smart) runtime_->shutdownPredictor();
        });
    }
    settingsDialog_->updateStats(stats_.onDay(today()), stats_.lastSevenDays(today()), stats_.total());
    settingsDialog_->updateStatusInfo(runtime_->hookRunning(), runtime_->engine().wordCount());
    const auto p = runtime_->predictorInfo();
    settingsDialog_->updatePredictorInfo(p.modelAvailable, p.helperRunning, p.circuitTripped, p.lowPower, p.latencyMs);
    settingsDialog_->loadFromConfig();
    settingsDialog_->show();
    settingsDialog_->raise();
    settingsDialog_->activateWindow();
    runtime_->engine().setLogEnabled(true);
}

void MainTrayApp::stopWriting() {
    countCorrections(true);
    writingStopped_ = true;
    if (settingsDialog_) settingsDialog_->hide();
    runtime_->stop();
    PrivacyLogger::instance().close();
}

void MainTrayApp::deleteDataAndRestart() {
    stopWriting();
    const auto failed = deleteUserData();
    if (!failed.empty()) {
        QMessageBox::warning(nullptr, tr("Some data could not be deleted"),
                             tr("Another program may be using it. Delete this file yourself:\n%1").arg(QString::fromStdString(failed.front())));
    }
    restartApplication();
    QApplication::quit();
}

void MainTrayApp::uninstall(bool alsoDeleteData) {
    std::string problem;
    if (!canUninstall(problem)) {
        QMessageBox::warning(nullptr, tr("Uninstall Inline"), QString::fromStdString(problem));
        return;
    }
    stopWriting();
    if (!uninstallApplication(alsoDeleteData, problem)) {
        QMessageBox::warning(nullptr, tr("Inline was not uninstalled"), QString::fromStdString(problem));
        restartApplication(); // nothing was removed, so carry on as before
    }
    QApplication::quit();
}

void MainTrayApp::quitApp() {
    countCorrections(true);
    runtime_->stop();
    QApplication::quit();
}
