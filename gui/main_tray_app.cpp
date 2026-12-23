#include "gui/main_tray_app.h"
#include "core/config/config_json.h"
#include "core/reliability/privacy_logger.h"
#include "core/text/utf.h"
#include "gui/permission_dialog.h"
#include "gui/platform_text.h"
#include "gui/tray_state.h"
#include "platform/platform_system.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QStyleHints>
#include <QTextEdit>
#include <QTimer>
#include <cctype>
#include <condition_variable>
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

    setupTray();

    housekeepingTimer_ = new QTimer(this);
    housekeepingTimer_->setInterval(1000);
    connect(housekeepingTimer_, &QTimer::timeout, this, &MainTrayApp::onHousekeeping);
    housekeepingTimer_->start();
}

MainTrayApp::~MainTrayApp() {
    runtime_->engine().setLogSink(nullptr);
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
    }

    // The onboarding dialog edits the shared config directly; make sure the engine always has the latest.
    std::string current;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        current = serializeConfig(sharedConfig);
    }
    if (current != pushedConfig_) pushConfig();

    const bool visible = settingsDialog_ && settingsDialog_->isVisible();
    runtime_->engine().setLogEnabled(visible); // typed text is only ever formatted while someone is looking at it
    if (visible) {
        const auto p = runtime_->predictorInfo();
        settingsDialog_->updatePredictorInfo(p.modelAvailable, p.helperRunning, p.circuitTripped, p.lowPower, p.latencyMs);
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
    trayIcon_->setToolTip("Inline");
    trayMenu_ = new QMenu();

    statusAction_ = trayMenu_->addAction(tr("Inline: Active"));
    statusAction_->setEnabled(false);
    trayMenu_->addSeparator();
    pauseAction_ = trayMenu_->addAction(tr("Pause Autocorrection"), this, &MainTrayApp::toggleMasterEnabled);
    sentenceToggleAction_ = trayMenu_->addAction(tr("Sentence Capitalization: Active"), this, &MainTrayApp::toggleSentenceCorrection);
    ghostToggleAction_ = trayMenu_->addAction(tr("Ghost Text Predictions (Beta): Inactive"), this, &MainTrayApp::toggleGhostText);
    addWordAction_ = trayMenu_->addAction(tr("Add Highlighted Word to Known Words"), this, &MainTrayApp::addSelectedWordToKnownWords);
    trayMenu_->addAction(tr("Purge Keystroke Buffer"), this, &MainTrayApp::clearAllBuffers);
    trayMenu_->addSeparator();
    trayMenu_->addAction(tr("Feature Walkthrough..."), this, &MainTrayApp::openWalkthrough);
#ifdef _WIN32
    trayMenu_->addAction(tr("System Status..."), this, &MainTrayApp::openPermissions);
#else
    trayMenu_->addAction(tr("System Permissions..."), this, &MainTrayApp::openPermissions);
#endif
    trayMenu_->addAction(tr("Inline Settings..."), this, &MainTrayApp::openPreferences);
    trayMenu_->addAction(tr("Quit Inline"), this, &MainTrayApp::quitApp);

    trayIcon_->setContextMenu(trayMenu_);
    connect(trayIcon_, &QSystemTrayIcon::activated, this, &MainTrayApp::onTrayActivated);
    connect(trayMenu_, &QMenu::aboutToShow, this, &MainTrayApp::clearAllBuffers);
    if (QGuiApplication::styleHints()) {
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme) { updateTrayIcon(); });
    }
    updateTrayIcon();
    trayIcon_->show();
#ifdef __APPLE__
    QTimer::singleShot(50, this, [this]() { updateTrayIcon(); }); // once the native status item exists
#endif
}

void MainTrayApp::updateTrayIcon() {
    bool enabled, sentence, ghost;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        enabled = sharedConfig.masterEnabled;
        sentence = sharedConfig.sentenceCorrectionEnabled;
        ghost = sharedConfig.ghostTextEnabled;
    }
    if (!enabled || !ghost) runtime_->engine().dismissGhost();

    const bool active = iconStateFor(enabled) == TrayIconState::Active;
    trayIcon_->setIcon(createStatusIcon(active, isSystemInDarkMode()));
    trayIcon_->setVisible(true);
#ifdef __APPLE__
    updateNativeStatusBarIcon(active);
#endif
    trayIcon_->setToolTip(enabled ? tr("Inline: Active") : tr("Inline: Paused"));
    statusAction_->setText(enabled ? tr("Inline: Active") : tr("Inline: Paused"));
    pauseAction_->setText(enabled ? tr("Pause Autocorrection") : tr("Resume Autocorrection"));
    sentenceToggleAction_->setText(sentence ? tr("Sentence Capitalization: Active") : tr("Sentence Capitalization: Inactive"));
    ghostToggleAction_->setText(ghost ? tr("Ghost Text Predictions (Beta): Active") : tr("Ghost Text Predictions (Beta): Inactive"));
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

void MainTrayApp::toggleMasterEnabled() { toggleSetting(&AppConfig::masterEnabled); }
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

    std::vector<std::string> added;
    AppConfig copy;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        const QStringList tokens = QString::fromStdString(word).split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts);
        for (const QString& token : tokens) {
            const std::string w = token.trimmed().toStdString();
            bool known = false;
            for (const auto& existing : sharedConfig.ignoreWords) known = known || lowered(existing) == lowered(w);
            if (w.empty() || known) continue;
            sharedConfig.ignoreWords.push_back(w);
            added.push_back(w);
        }
        copy = sharedConfig;
    }
    if (!added.empty()) {
        saveConfigToFile(copy);
        pushConfig(); // before reverting, so the word is already protected when it reappears
        for (const auto& w : added) runtime_->engine().learnWord(utf8ToWide(w));
    }

    if (revertSelection || revertLast) {
        std::thread([this, revertSelection, word]() {
            if (revertSelection) runtime_->replaceSelection(word);
            else runtime_->engine().undoLastCorrection();
        }).detach();
    }

    if (settingsDialog_ && settingsDialog_->isVisible()) settingsDialog_->loadFromConfig();
    if (added.empty()) {
        const QString q = QString::fromStdString(word);
        appendLog(QString("[KNOWN_WORDS] \"%1\" is already in the known words list.").arg(q));
        notify(tr("Known Words"), tr("\"%1\" is already in your known words dictionary.").arg(q));
        return;
    }
    QStringList names;
    for (const auto& w : added) names << QString("\"%1\"").arg(QString::fromStdString(w));
    appendLog(QString("[KNOWN_WORDS] Added %1 to known words list. Autocorrection stopped.").arg(names.join(", ")));
    notify(tr("Added to Known Words"), tr("%1 added to known words. Inline will no longer autocorrect this.").arg(names.join(", ")));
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
    addWordAction_->setText(tr("Add Highlighted Word to Known Words (%1)").arg(ptext::shortLabel(ptext::addWordShortcut(idx))));
}

void MainTrayApp::openWalkthrough() {
    runtime_->engine().dismissGhost();
    bringAppToFront();
    PermissionDialog dlg(nullptr, PermissionDialog::kHowItWorksSlide);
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
    PermissionDialog dlg(nullptr, PermissionDialog::kPermissionSlide);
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
    settingsDialog_->updateStatusInfo(runtime_->hookRunning(), runtime_->engine().wordCount());
    const auto p = runtime_->predictorInfo();
    settingsDialog_->updatePredictorInfo(p.modelAvailable, p.helperRunning, p.circuitTripped, p.lowPower, p.latencyMs);
    settingsDialog_->loadFromConfig();
    settingsDialog_->show();
    settingsDialog_->raise();
    settingsDialog_->activateWindow();
    runtime_->engine().setLogEnabled(true);
}

void MainTrayApp::quitApp() {
    runtime_->stop();
    QApplication::quit();
}
