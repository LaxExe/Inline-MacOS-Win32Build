#include "gui/permission_dialog.h"
#include "core/config/config_json.h"
#include "gui/platform_text.h"
#include "gui/settings_dialog.h"
#include "platform/platform_system.h"
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace {

PermissionDialog::EngineHooks gHooks;

struct Palette { QColor window, panel, card, text, muted, line, green; };
Palette paletteFor(bool dark) {
    return dark ? Palette{{27, 27, 31}, {35, 35, 41}, {43, 43, 50}, {244, 244, 245}, {161, 161, 170}, {58, 58, 66}, {74, 222, 128}}
                : Palette{{255, 255, 255}, {244, 245, 247}, {255, 255, 255}, {17, 24, 39}, {91, 100, 114}, {222, 226, 231}, {22, 163, 74}};
}

QLabel* makeLabel(const QString& text, const char* style, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setObjectName(style);
    l->setWordWrap(true);
    return l;
}

QPushButton* makeButton(const QString& text, const char* style, QWidget* parent) {
    auto* b = new QPushButton(text, parent);
    b->setObjectName(style);
    b->setCursor(Qt::PointingHandCursor);
    b->setAutoDefault(false);
    return b;
}

QPixmap tickPixmap(bool done, bool dark) {
    const Palette c = paletteFor(dark);
    QPixmap px(44, 44);
    px.setDevicePixelRatio(2.0);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    if (done) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(34, 197, 94));
        p.drawEllipse(QRectF(1, 1, 20, 20));
        p.setPen(QPen(Qt::white, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygonF({{6.5, 11.4}, {9.7, 14.5}, {15.6, 8.0}}));
    } else {
        p.setPen(QPen(c.line.darker(dark ? 60 : 118), 1.6));
        p.drawEllipse(QRectF(2, 2, 18, 18));
    }
    return px;
}

void drawBrandMark(QPainter& p, const QRectF& r, const QColor& bar) {
    const qreal u = r.height() / 18.0;
    p.setPen(Qt::NoPen);
    p.setBrush(bar);
    p.drawRoundedRect(QRectF(r.left() + 5 * u, r.top() + 2.5 * u, 2.4 * u, 13 * u), u, u);
    p.setBrush(QColor(34, 197, 94));
    p.drawRoundedRect(QRectF(r.left() + 9.6 * u, r.top() + 11.7 * u, 3.8 * u, 3.8 * u), u, u);
}

void editConfig(const std::function<void(AppConfig&)>& change) {
    AppConfig copy;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        change(sharedConfig);
        copy = sharedConfig;
    }
    saveConfigToFile(copy);
}

} // namespace

// The right half of the access screen: a drawing of the exact thing to look for.
class AccessPicture : public QWidget {
public:
    explicit AccessPicture(QWidget* parent) : QWidget(parent) {}
    void show(const QString& pane, bool dark) { pane_ = pane; dark_ = dark; update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        const Palette c = paletteFor(dark_);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), c.panel);
        QFont font = p.font();
        font.setPixelSize(13);
        p.setFont(font);
        if (pane_.isEmpty()) drawWhereToFindIt(p, c);
        else drawSwitchList(p, c);
    }

private:
    void drawSwitch(QPainter& p, const Palette& c, QPointF at, bool on) {
        p.setPen(Qt::NoPen);
        p.setBrush(on ? QColor(34, 197, 94) : c.line);
        p.drawRoundedRect(QRectF(at, QSizeF(34, 20)), 10, 10);
        p.setBrush(Qt::white);
        p.drawEllipse(QRectF(at.x() + (on ? 16 : 2), at.y() + 2, 16, 16));
    }

    void drawSwitchList(QPainter& p, const Palette& c) {
        const QRectF card(28, (height() - 214) / 2.0, width() - 56, 176);
        p.setPen(QPen(c.line, 1));
        p.setBrush(c.card);
        p.drawRoundedRect(card, 10, 10);
        QFont bold = p.font();
        bold.setWeight(QFont::DemiBold);
        p.save();
        p.setFont(bold);
        p.setPen(c.text);
        p.drawText(QRectF(card.left() + 16, card.top(), card.width(), 40), Qt::AlignVCenter, pane_);
        p.restore();

        const char* others[] = {"Finder", "Notes"};
        for (int i = 0; i < 3; ++i) {
            const bool ours = i == 1;
            const QRectF row(card.left(), card.top() + 40 + i * 45, card.width(), 45);
            p.setPen(QPen(c.line, 1));
            p.drawLine(row.topLeft() + QPointF(16, 0), row.topRight() - QPointF(16, 0));
            if (ours) {
                p.setPen(QPen(QColor(34, 197, 94), 2));
                p.setBrush(QColor(34, 197, 94, dark_ ? 34 : 20));
                p.drawRoundedRect(row.adjusted(7, 4, -7, -4), 7, 7);
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(20, 21, 27));
                p.drawRoundedRect(QRectF(row.left() + 16, row.center().y() - 10, 20, 20), 5, 5);
                drawBrandMark(p, QRectF(row.left() + 17, row.center().y() - 9, 18, 18), Qt::white);
            } else {
                p.setPen(Qt::NoPen);
                p.setBrush(c.line);
                p.drawRoundedRect(QRectF(row.left() + 16, row.center().y() - 10, 20, 20), 5, 5);
            }
            p.setPen(ours ? c.text : c.muted);
            p.drawText(row.adjusted(46, 0, 0, 0), Qt::AlignVCenter, ours ? "Inline" : others[i / 2]);
            drawSwitch(p, c, {row.right() - 52, row.center().y() - 10}, ours);
        }
        p.setPen(c.green);
        p.drawText(QRectF(card.left(), card.bottom() + 8, card.width(), 24), Qt::AlignCenter, QObject::tr("Turn this one on"));
    }

    void drawWhereToFindIt(QPainter& p, const Palette& c) {
#ifdef _WIN32
        const QRectF strip(24, height() / 2.0 - 22, width() - 48, 44);
#else
        const QRectF strip(24, height() / 2.0 - 16, width() - 48, 32);
#endif
        p.setPen(QPen(c.line, 1));
        p.setBrush(c.card);
        p.drawRoundedRect(strip, 8, 8);
        p.setPen(c.muted);
        p.drawText(strip.adjusted(0, 0, -14, 0), Qt::AlignVCenter | Qt::AlignRight, "9:41");
        // Neighbouring icons, deliberately faint
        p.setPen(Qt::NoPen);
        p.setBrush(c.line);
        for (int i = 0; i < 2; ++i) p.drawRoundedRect(QRectF(strip.right() - 80 - i * 24, strip.center().y() - 7, 14, 14), 4, 4);
        const QRectF mark(strip.right() - 142, strip.center().y() - 13, 26, 26);
        p.setPen(QPen(QColor(34, 197, 94), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(mark.adjusted(-3, -3, 3, 3), 7, 7);
        drawBrandMark(p, mark.adjusted(4, 4, -4, -4), c.text);
        p.setPen(c.green);
        const QRectF caption(strip.left(), strip.bottom() + 12, strip.width(), 24);
        p.drawText(caption, Qt::AlignCenter, QObject::tr("Inline lives here"));
    }

    QString pane_;
    bool dark_ = false;
};

// ---------------------------------------------------------------------------------------------------------
// Dialog
// ---------------------------------------------------------------------------------------------------------

void PermissionDialog::setEngineHooks(EngineHooks hooks) { gHooks = std::move(hooks); }

bool PermissionDialog::areAllPermissionsGranted() {
    return checkInputMonitoringPermission() && checkAccessibilityPermission(false);
}

PermissionDialog::PermissionDialog(QWidget* parent, int initialSlide) : QDialog(parent) {
    setWindowTitle("Inline");
    setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
    setFixedSize(720, 480);
    int theme;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        theme = sharedConfig.appTheme;
    }
    dark_ = theme == 2 || (theme == 0 && isAppsThemeDark());
    correctionsAtStart_ = gHooks.correctionsMade ? gHooks.correctionsMade() : 0;

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* top = new QHBoxLayout();
    top->setContentsMargins(22, 14, 22, 0);
    backButton_ = makeButton(tr("Back"), "link", this);
    connect(backButton_, &QPushButton::clicked, this, [this]() { setCurrentSlide(currentSlide() - 1); });
    stepLabel_ = makeLabel(QString(), "muted", this);
    stepLabel_->setWordWrap(false);
    top->addWidget(backButton_);
    top->addStretch();
    top->addWidget(stepLabel_);
    root->addLayout(top);

    slides_ = new QStackedWidget(this);
    slides_->addWidget(buildTypoSlide());
    slides_->addWidget(buildAccessSlide());
    slides_->addWidget(buildFinishSlide());
    root->addWidget(slides_, 1);

    applyTheme();
    checkPermissions();
    setCurrentSlide(initialSlide);

    pollTimer_ = new QTimer(this);
    connect(pollTimer_, &QTimer::timeout, this, &PermissionDialog::checkPermissions);
    pollTimer_->start(500);
    bringAppToFront();
}

int PermissionDialog::currentSlide() const { return slides_->currentIndex(); }

void PermissionDialog::setCurrentSlide(int index) {
    index = std::clamp(index, 0, kSlideCount - 1);
    slides_->setCurrentIndex(index);
    stepLabel_->setText(tr("%1 of %2").arg(index + 1).arg(kSlideCount));
    backButton_->setVisible(index > 0);
    refreshChecklist();
    if (index == kTypoSlide) {
        typoInput_->setFocus();
        // Windows and macOS select a field's text when its window opens; here the user continues the sentence.
        QTimer::singleShot(0, typoInput_, [this]() { typoInput_->end(false); });
    }
}

void PermissionDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    QTimer::singleShot(50, typoInput_, [this]() { if (typoInput_->hasSelectedText()) typoInput_->end(false); });
    const QString platform = QGuiApplication::platformName();
    if (platform == "cocoa" || platform == "windows") setNativeWindowAppearance(reinterpret_cast<void*>(winId()), dark_);
}

// ----- 1. Make a typo -------------------------------------------------------------------------------------

QWidget* PermissionDialog::buildTypoSlide() {
    auto* slide = new QWidget(this);
    auto* col = new QVBoxLayout(slide);
    col->setContentsMargins(60, 0, 60, 44);
    col->setSpacing(0);
    col->addStretch(3);
    auto* title = makeLabel(tr("Make a typo"), "hero", slide);
    title->setAlignment(Qt::AlignCenter);
    auto* sub = makeLabel(tr("Type \"teh\" and press space. Go on."), "sub", slide);
    sub->setAlignment(Qt::AlignCenter);
    col->addWidget(title);
    col->addSpacing(6);
    col->addWidget(sub);
    col->addSpacing(26);

    typoInput_ = new QLineEdit("See you at ", slide);
    typoInput_->setObjectName("typo");
    typoInput_->setFixedSize(440, 58);
    typoInput_->installEventFilter(this);
    connect(typoInput_, &QLineEdit::textEdited, this, &PermissionDialog::onTypoEdited);
    col->addWidget(typoInput_, 0, Qt::AlignCenter);
    col->addSpacing(12);
    typoResult_ = makeLabel(tr("Inline fixes it as you go, in every app."), "sub", slide);
    typoResult_->setAlignment(Qt::AlignCenter);
    typoResult_->setMinimumHeight(22);
    col->addWidget(typoResult_);
    col->addSpacing(22);
    auto* next = makeButton(tr("Turn it on for my %1").arg(ptext::kDevice), "primary", slide);
    connect(next, &QPushButton::clicked, this, [this]() { setCurrentSlide(kAccessSlide); });
    col->addWidget(next, 0, Qt::AlignCenter);
    col->addStretch(4);
    return slide;
}

void PermissionDialog::markTypoFixed(const QString& message) {
    typoFixed_ = true;
    typoResult_->setText(message);
    typoResult_->setObjectName("good");
    applyTheme();
    refreshChecklist();
}

void PermissionDialog::onTypoEdited(const QString& text) {
    if (!text.endsWith(' ')) return;
    // Once Inline is switched on, the real engine fixes this field like any other before we ever see the typo.
    if (gHooks.correctionsMade && gHooks.correctionsMade() > correctionsAtStart_) {
        correctionsAtStart_ = gHooks.correctionsMade();
        markTypoFixed(tr("Fixed. Press Backspace to undo it."));
        return;
    }
    if (!gHooks.preview) return;
    const QStringList words = text.split(' ', Qt::SkipEmptyParts);
    if (words.isEmpty()) return;
    const QString typed = words.last();
    const QString fixed = gHooks.preview(typed, words.size() > 1 ? words[words.size() - 2] : QString());
    if (fixed.isEmpty() || fixed == typed) return;
    typoBefore_ = text.chopped(1);
    typoAfter_ = text.chopped(typed.size() + 1) + fixed + ' ';
    typoInput_->setText(typoAfter_);
    markTypoFixed(tr("Fixed \"%1\". Press Backspace to undo it.").arg(typed));
}

bool PermissionDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == typoInput_ && event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Backspace && !typoAfter_.isEmpty() && typoInput_->text() == typoAfter_) {
        typoInput_->setText(typoBefore_);
        typoAfter_.clear();
        typoResult_->setText(tr("Back to what you typed. That is all there is to it."));
        return true;
    }
    if (watched == nameInput_ && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) { addName(nameInput_->text()); return true; }
    }
    return QDialog::eventFilter(watched, event);
}

// ----- 2. Turn it on --------------------------------------------------------------------------------------

QWidget* PermissionDialog::buildAccessSlide() {
    auto* slide = new QWidget(this);
    auto* row = new QHBoxLayout(slide);
    row->setContentsMargins(0, 14, 0, 0);
    row->setSpacing(0);

    auto* left = new QWidget(slide);
    left->setFixedWidth(340);
    auto* col = new QVBoxLayout(left);
    col->setContentsMargins(34, 30, 30, 34);
    col->setSpacing(10);
    accessTitle_ = makeLabel(QString(), "title", left);
    accessText_ = makeLabel(QString(), "sub", left);
    accessHint_ = makeLabel(tr("Turn the switch off and on again. If Inline still does not notice, select Inline in that list, press the minus "
                               "button, then press the button below once more."), "sub", left);
    accessHint_->setVisible(false);
    accessHelp_ = makeButton(tr("Already on, but nothing happens?"), "link", left);
    connect(accessHelp_, &QPushButton::clicked, this, [this]() { accessHint_->setVisible(!accessHint_->isVisible()); });
    col->addWidget(accessTitle_);
    col->addWidget(accessText_);
    col->addWidget(accessHelp_, 0, Qt::AlignLeft);
    col->addWidget(accessHint_);
    col->addStretch();
    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(10);
    accessButton_ = makeButton(QString(), "primary", left);
    connect(accessButton_, &QPushButton::clicked, this, &PermissionDialog::openMissingPermission);
    accessSkip_ = makeButton(tr("Later"), "secondary", left);
    connect(accessSkip_, &QPushButton::clicked, this, [this]() { setCurrentSlide(kFinishSlide); });
    buttons->addWidget(accessButton_);
    buttons->addWidget(accessSkip_);
    buttons->addStretch();
    col->addLayout(buttons);
    row->addWidget(left);

    accessPicture_ = new AccessPicture(slide);
    row->addWidget(accessPicture_, 1);
    return slide;
}

void PermissionDialog::openMissingPermission() {
    if (accessState_ == 0) openInputMonitoringSettings();
    else if (accessState_ == 1) openAccessibilitySettings();
    else setCurrentSlide(kFinishSlide);
}

void PermissionDialog::checkPermissions() {
    const bool canSee = checkInputMonitoringPermission(), canFix = checkAccessibilityPermission(false);
    const int state = canSee && canFix ? 2 : !canSee ? 0 : 1;
    if (state != accessState_) {
        const bool advanced = accessState_ >= 0 && state > accessState_;
        accessState_ = state;
        const bool asking = state < 2 && ptext::kHasPermissionPrompts;
        QString pane;
        if (state == 2) {
            accessTitle_->setText(tr("Inline is on"));
#ifdef _WIN32
            accessText_->setText(tr("It is already working in your other apps. Look for its icon beside the clock. If you do not see it, press the small arrow there."));
#else
            accessText_->setText(tr("It is already working in your other apps. Look for its icon in the menu bar."));
#endif
        } else if (!asking) {
            accessTitle_->setText(tr("Inline could not start"));
            accessText_->setText(QString(ptext::kPermissionsMissing));
        } else {
            pane = state == 0 ? tr("Input Monitoring") : tr("Accessibility");
            accessTitle_->setText(state == 0 ? tr("Let Inline notice typos") : advanced ? tr("One more switch") : tr("Let Inline fix typos"));
            accessText_->setText(tr("Open System Settings, find Inline in the list and turn it on. This window moves along by itself."));
        }
        accessButton_->setText(asking ? tr("Open System Settings") : tr("Continue"));
        accessSkip_->setVisible(asking);
        accessHelp_->setVisible(asking);
        if (!asking) accessHint_->setVisible(false);
        accessPicture_->show(pane, dark_);
        if (advanced && currentSlide() == kAccessSlide) { // come back in front of System Settings
            bringAppToFront();
            raise();
            activateWindow();
        }
    }
    if (gHooks.correctionsMade && !typoFixed_ && gHooks.correctionsMade() > correctionsAtStart_) {
        markTypoFixed(tr("Fixed. Press Backspace to undo it.")); // they tried it in another app
    }
    refreshChecklist();
}

// ----- 3. Checklist ---------------------------------------------------------------------------------------

PermissionDialog::ChecklistRow PermissionDialog::addChecklistRow(QWidget* list, const QString& title, const QString& detail, QWidget* control) {
    auto* line = new QWidget(list);
    line->setObjectName("row");
    line->setAttribute(Qt::WA_StyledBackground);
    auto* h = new QHBoxLayout(line);
    h->setContentsMargins(0, 11, 0, 11);
    h->setSpacing(14);
    ChecklistRow row;
    row.tick = new QLabel(line);
    row.tick->setFixedSize(22, 22);
    auto* text = new QVBoxLayout();
    text->setSpacing(1);
    text->addWidget(makeLabel(title, "rowTitle", line));
    row.detail = makeLabel(detail, "muted", line);
    text->addWidget(row.detail);
    row.control = control;
    h->addWidget(row.tick);
    h->addLayout(text, 1);
    if (control) h->addWidget(control);
    list->layout()->addWidget(line);
    return row;
}

QWidget* PermissionDialog::buildFinishSlide() {
    auto* slide = new QWidget(this);
    auto* col = new QVBoxLayout(slide);
    col->setContentsMargins(56, 8, 56, 26);
    col->setSpacing(0);
    col->addWidget(makeLabel(tr("Almost done"), "title", slide));
    col->addSpacing(3);
    col->addWidget(makeLabel(tr("Do these in any order. Each one ticks itself."), "sub", slide));
    col->addSpacing(12);

    auto* list = new QWidget(slide);
    auto* rows = new QVBoxLayout(list);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);

    auto* fixAccess = makeButton(tr("Turn on"), "secondary", list);
    connect(fixAccess, &QPushButton::clicked, this, [this]() { setCurrentSlide(kAccessSlide); });
    runningRow_ = addChecklistRow(list, tr("Turn Inline on"), QString(), fixAccess);

    auto* tryIt = makeButton(tr("Try it"), "secondary", list);
    connect(tryIt, &QPushButton::clicked, this, [this]() { setCurrentSlide(kTypoSlide); });
    typoRow_ = addChecklistRow(list, tr("Fix your first typo"), QString(), tryIt);

    auto* name = new QWidget(list);
    auto* nameLine = new QHBoxLayout(name);
    nameLine->setContentsMargins(0, 0, 0, 0);
    nameLine->setSpacing(8);
    nameInput_ = new QLineEdit(name);
    nameInput_->setObjectName("field");
    nameInput_->setPlaceholderText(tr("Your name"));
    nameInput_->setFixedWidth(170);
    nameInput_->installEventFilter(this);
    auto* addButton = makeButton(tr("Add"), "secondary", name);
    connect(addButton, &QPushButton::clicked, this, [this]() { addName(nameInput_->text()); });
    nameLine->addWidget(nameInput_);
    nameLine->addWidget(addButton);
    nameRow_ = addChecklistRow(list, tr("Add your name"), QString(), name);

    ghostToggle_ = new ToggleSwitch(list);
    {
        std::lock_guard<std::mutex> lock(configMutex);
        ghostToggle_->setChecked(sharedConfig.ghostTextEnabled);
    }
    connect(ghostToggle_, &QAbstractButton::toggled, this, [this](bool on) {
        editConfig([on](AppConfig& c) { c.ghostTextEnabled = on; });
        refreshChecklist();
    });
    ghostRow_ = addChecklistRow(list, tr("Suggest my next words"), QString(), ghostToggle_);
    col->addWidget(list);
    col->addStretch();

    auto* bottom = new QHBoxLayout();
    bottom->addWidget(makeLabel(tr("Everything stays on this %1. Change any of this later in Settings.").arg(ptext::kDevice), "muted", slide), 1);
    auto* done = makeButton(tr("Start typing"), "primary", slide);
    connect(done, &QPushButton::clicked, this, &QDialog::accept);
    bottom->addWidget(done);
    col->addLayout(bottom);
    return slide;
}

void PermissionDialog::setRowDone(ChecklistRow& row, bool done, const QString& detail) {
    row.tick->setPixmap(tickPixmap(done, dark_));
    row.detail->setText(detail);
    if (row.control && row.control != ghostToggle_) row.control->setVisible(!done);
}

void PermissionDialog::refreshChecklist() {
    if (!ghostToggle_) return;
    const bool on = accessState_ == 2;
    setRowDone(runningRow_, on, on ? tr("Working in all your apps") : tr("Inline cannot fix anything until this is done"));
    setRowDone(typoRow_, typoFixed_, typoFixed_ ? tr("Backspace right after a fix undoes it") : tr("Type \"teh\" and a space"));
    setRowDone(nameRow_, nameAdded_, nameAdded_ ? tr("Inline will never change it") : tr("So Inline never \"corrects\" it"));
    setRowDone(ghostRow_, ghostToggle_->isChecked(), tr("Optional, still in beta. Press Tab to accept a suggestion"));
}

bool PermissionDialog::addName(const QString& name) {
    const QStringList parts = name.split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts);
    if (parts.isEmpty()) { nameInput_->setFocus(); return false; }
    editConfig([&](AppConfig& c) {
        for (const QString& part : parts) {
            const bool known = std::any_of(c.ignoreWords.begin(), c.ignoreWords.end(), [&](const std::string& w) {
                return QString::fromStdString(w).compare(part, Qt::CaseInsensitive) == 0;
            });
            if (!known) c.ignoreWords.push_back(part.toStdString());
        }
    });
    nameAdded_ = true;
    refreshChecklist();
    return true;
}

// ----- Look -----------------------------------------------------------------------------------------------

void PermissionDialog::toggleTheme() {
    dark_ = !dark_;
    applyTheme();
    refreshChecklist();
    accessState_ = -1; // redraw the picture in the new colours
    checkPermissions();
}

void PermissionDialog::applyTheme() {
    setProperty("inlineDark", dark_); // for shared controls such as the switch
    const Palette c = paletteFor(dark_);
    auto n = [](const QColor& q) { return q.name(); };
    const QString ink = dark_ ? "#F4F4F5" : "#111827", onInk = dark_ ? "#18181B" : "#FFFFFF";
    setStyleSheet(QString(
        "PermissionDialog { background: %1; }"
        "QLabel { color: %3; background: transparent; font-size: 14px; }"
        "#hero { font-size: 30px; font-weight: 700; }"
        "#title { font-size: 23px; font-weight: 700; }"
        "#sub { font-size: 15px; color: %4; }"
        "#good { font-size: 15px; color: %6; }"
        "#muted { font-size: 13px; color: %4; }"
        "#rowTitle { font-size: 15px; font-weight: 600; }"
        "#row { border-top: 1px solid %5; background: transparent; }"
        "QLineEdit { color: %3; background: %2; border: 1px solid %5; border-radius: 8px; padding: 6px 10px; font-size: 14px; }"
        "QLineEdit:focus { border: 1px solid #22C55E; }"
        "QLineEdit#typo { font-size: 20px; border-radius: 12px; padding: 0 18px; background: %1; }"
        "QPushButton { font-size: 14px; font-weight: 600; border-radius: 9px; padding: 9px 18px; }"
        "QPushButton#primary { color: %8; background: %7; border: none; }"
        "QPushButton#primary:hover { background: #22C55E; color: #FFFFFF; }"
        "QPushButton#secondary { color: %3; background: %1; border: 1px solid %5; padding: 7px 14px; }"
        "QPushButton#secondary:hover { background: %2; }"
        "QPushButton#link { color: %4; background: transparent; border: none; padding: 2px 0; font-weight: 500; font-size: 13px; }"
        "QPushButton#link:hover { color: %3; }"
        "QPushButton:focus { outline: none; }"
        "QPushButton#primary:focus, QPushButton#secondary:focus { border: 2px solid #22C55E; }"
    ).arg(n(c.window), n(c.panel), n(c.text), n(c.muted), n(c.line), n(c.green), ink, onInk));
    if (isVisible()) {
        const QString platform = QGuiApplication::platformName();
        if (platform == "cocoa" || platform == "windows") setNativeWindowAppearance(reinterpret_cast<void*>(winId()), dark_);
    }
}
