#include "gui/permission_dialog.h"
#include "core/config/app_config.h"
#include "core/config/config_json.h"
#include "core/tier1/corrector.h"
#include "core/reliability/privacy_logger.h"
#include "gui/platform_text.h"
#include "platform/platform_system.h"

#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QFrame>
#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QAbstractButton>
#include <algorithm>
#include <cmath>

// ============================================================================
// 1. Step Progress Widget (3 Segmented Pill Dashes)
// ============================================================================
StepProgressWidget::StepProgressWidget(QWidget* parent) : QWidget(parent) {
    setFixedHeight(10);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void StepProgressWidget::setStep(int step) {
    currentStep_ = step;
    update();
}

void StepProgressWidget::setDarkMode(bool dark) {
    isDark_ = dark;
    update();
}

QSize StepProgressWidget::sizeHint() const {
    return QSize(120, 10);
}

void StepProgressWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const int count = 3;
    const qreal segWidth = 32.0;
    const qreal segHeight = 4.0;
    const qreal spacing = 8.0;
    const qreal radius = 2.0;

    QColor activeColor(34, 197, 94); // #22C55E Inline signature green
    QColor inactiveColor = isDark_ ? QColor(46, 46, 52) : QColor(226, 221, 216);

    for (int i = 0; i < count; ++i) {
        QRectF r(i * (segWidth + spacing), (height() - segHeight) / 2.0, segWidth, segHeight);
        p.setBrush(i <= currentStep_ ? activeColor : inactiveColor);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(r, radius, radius);
    }
}

// ============================================================================
// 2. Laptop Mockup Widget (Slide 2: Teaching Words with Shortcut)
// ============================================================================
LaptopMockupWidget::LaptopMockupWidget(bool isDark, QWidget* parent)
    : QWidget(parent), isDark_(isDark) {
    setFixedHeight(165);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void LaptopMockupWidget::setDarkMode(bool dark) {
    isDark_ = dark;
    update();
}

void LaptopMockupWidget::setShortcutText(const QString& shortcut) {
    shortcutText_ = shortcut;
    update();
}

void LaptopMockupWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    qreal totalW = width();
    qreal laptopW = std::min(totalW - 60, 480.0);
    qreal laptopH = 155.0;
    qreal laptopX = (totalW - laptopW) / 2.0;
    qreal laptopY = 4.0;

    // 1. Laptop Outer Bezel
    QRectF lidRect(laptopX + 16, laptopY, laptopW - 32, laptopH);
    p.setBrush(isDark_ ? QColor(24, 24, 27) : QColor(230, 226, 222));
    p.setPen(QPen(isDark_ ? QColor(46, 46, 52) : QColor(200, 195, 190), 1.2));
    p.drawRoundedRect(lidRect, 12, 12);

    // 2. Screen Area
    QRectF screenRect = lidRect.adjusted(7, 7, -7, -7);
    p.setBrush(isDark_ ? QColor(18, 18, 20) : QColor(246, 244, 241));
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(screenRect, 8, 8);

    // The strip that holds Inline's icon: menu bar on top on macOS, taskbar at the bottom on Windows
#ifdef _WIN32
    const qreal barTop = screenRect.bottom() - 16;
#else
    const qreal barTop = screenRect.top();
#endif
    QRectF miniMenuBar(screenRect.left(), barTop, screenRect.width(), 16);
    p.setBrush(isDark_ ? QColor(28, 28, 32) : QColor(236, 233, 229));
    p.drawRoundedRect(miniMenuBar, 8, 8);

    // Menu bar status icon: vertical bar and green pulse dot
    p.setPen(QPen(isDark_ ? QColor(255, 255, 255) : QColor(30, 30, 30), 1.2));
    p.drawLine(QPointF(screenRect.right() - 48, barTop + 4), QPointF(screenRect.right() - 48, barTop + 12));
    p.setBrush(QColor(34, 197, 94));
    p.setPen(Qt::NoPen);
    p.drawEllipse(QRectF(screenRect.right() - 44, barTop + 6, 4, 4));

    // Time label 9:41
    QFont timeFont = p.font();
    timeFont.setPixelSize(9);
    timeFont.setWeight(QFont::Medium);
    p.setFont(timeFont);
    p.setPen(isDark_ ? QColor(161, 161, 170) : QColor(110, 105, 100));
    p.drawText(QRectF(screenRect.right() - 36, barTop + 1, 30, 14), Qt::AlignCenter, "9:41");

    // 3. Simulated Application Window (Notes app)
#ifdef _WIN32
    QRectF winRect(screenRect.left() + 20, screenRect.top() + 8, screenRect.width() - 40, screenRect.height() - 32);
#else
    QRectF winRect(screenRect.left() + 20, screenRect.top() + 24, screenRect.width() - 40, screenRect.height() - 32);
#endif
    p.setBrush(isDark_ ? QColor(32, 32, 36) : QColor(255, 255, 255));
    p.setPen(QPen(isDark_ ? QColor(50, 50, 56) : QColor(222, 217, 212), 1.0));
    p.drawRoundedRect(winRect, 8, 8);

#ifdef _WIN32
    // Minimize, maximize, close
    p.setPen(QPen(isDark_ ? QColor(160, 155, 150) : QColor(120, 115, 110), 1.0));
    p.setBrush(Qt::NoBrush);
    const qreal by = winRect.top() + 7, bx = winRect.right() - 46;
    p.drawLine(QPointF(bx, by + 3), QPointF(bx + 6, by + 3));
    p.drawRect(QRectF(bx + 16, by, 6, 6));
    p.drawLine(QPointF(bx + 32, by), QPointF(bx + 38, by + 6));
    p.drawLine(QPointF(bx + 38, by), QPointF(bx + 32, by + 6));
#else
    // Traffic lights in window
    p.setBrush(QColor(255, 95, 86)); p.drawEllipse(QRectF(winRect.left() + 8, winRect.top() + 7, 5, 5));
    p.setBrush(QColor(255, 189, 46)); p.drawEllipse(QRectF(winRect.left() + 16, winRect.top() + 7, 5, 5));
    p.setBrush(QColor(39, 201, 63)); p.drawEllipse(QRectF(winRect.left() + 24, winRect.top() + 7, 5, 5));
#endif

    // Window Title
    QFont titleFont = p.font();
    titleFont.setPixelSize(10);
    titleFont.setWeight(QFont::Medium);
    p.setFont(titleFont);
    p.setPen(isDark_ ? QColor(160, 155, 150) : QColor(120, 115, 110));
    p.drawText(QRectF(winRect.left(), winRect.top() + 4, winRect.width(), 12), Qt::AlignCenter, "Notes");

    // Window Content Text
    QFont bodyFont = p.font();
    bodyFont.setPixelSize(12);
    bodyFont.setWeight(QFont::Normal);
    p.setFont(bodyFont);

    // Single focused line: "Meeting with Sarah tomorrow at 10 AM" with "Sarah" highlighted
    qreal lineY = winRect.top() + 54;
    QString prefixText = "Meeting with ";
    QFontMetrics fm(bodyFont);
    int prefixW = fm.horizontalAdvance(prefixText);

    p.setPen(isDark_ ? QColor(240, 235, 230) : QColor(28, 25, 23));
    p.drawText(QPointF(winRect.left() + 24, lineY + 12), prefixText);

    // Selected Word "Sarah"
    QString targetWord = "Sarah";
    int wordW = fm.horizontalAdvance(targetWord);
    qreal wordX = winRect.left() + 24 + prefixW;
    QRectF highlightRect(wordX - 3, lineY, wordW + 6, 18);

    // Selection highlight background (subtle brand green glow)
    p.setBrush(isDark_ ? QColor(34, 197, 94, 65) : QColor(34, 197, 94, 40));
    p.setPen(QPen(QColor(34, 197, 94), 1.0));
    p.drawRoundedRect(highlightRect, 4, 4);

    // Highlighted text in bold
    QFont boldFont = bodyFont;
    boldFont.setWeight(QFont::Bold);
    p.setFont(boldFont);
    p.setPen(isDark_ ? QColor(255, 255, 255) : QColor(20, 83, 45));
    p.drawText(QPointF(wordX, lineY + 12), targetWord);

    // Suffix text after "Sarah": " tomorrow at 10 AM"
    QString suffixText = " tomorrow at 10 AM";
    p.setFont(bodyFont);
    p.setPen(isDark_ ? QColor(240, 235, 230) : QColor(28, 25, 23));
    p.drawText(QPointF(wordX + wordW + 3, lineY + 12), suffixText);

    // Callout tooltip badge above "Sarah"
    QFont badgeFont = p.font();
    badgeFont.setPixelSize(10);
    badgeFont.setWeight(QFont::Bold);
    const qreal badgeW = std::max(135.0, QFontMetricsF(badgeFont).horizontalAdvance(shortcutText_ + " to remember") + 22.0);
    qreal badgeH = 20.0;
    qreal badgeX = wordX + (wordW / 2.0) - (badgeW / 2.0);
    qreal badgeY = lineY - badgeH - 6.0;

    QRectF badgeRect(badgeX, badgeY, badgeW, badgeH);
    p.setBrush(QColor(34, 197, 94)); // vibrant green badge #22C55E
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(badgeRect, 5, 5);

    // Tiny pointer triangle towards highlight
    QPainterPath triangle;
    triangle.moveTo(wordX + (wordW / 2.0) - 4, badgeY + badgeH);
    triangle.lineTo(wordX + (wordW / 2.0) + 4, badgeY + badgeH);
    triangle.lineTo(wordX + (wordW / 2.0), badgeY + badgeH + 4);
    triangle.closeSubpath();
    p.drawPath(triangle);

    // Badge text: "[Shortcut] to remember"
    p.setFont(badgeFont);
    p.setPen(Qt::white);
    p.drawText(badgeRect, Qt::AlignCenter, QString("%1 to remember").arg(shortcutText_));

    // 4. Laptop Base & Hinge
    QRectF baseRect(laptopX, laptopY + laptopH - 6, laptopW, 7);
    p.setBrush(isDark_ ? QColor(32, 32, 36) : QColor(212, 207, 202));
    p.setPen(QPen(isDark_ ? QColor(48, 48, 54) : QColor(190, 185, 180), 1.0));
    p.drawRoundedRect(baseRect, 3, 3);

    // Trackpad notch cut
    QRectF notchRect(totalW / 2.0 - 20, laptopY + laptopH - 6, 40, 3);
    p.setBrush(isDark_ ? QColor(20, 20, 24) : QColor(180, 175, 170));
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(notchRect, 1.5, 1.5);
}

// ============================================================================
// Vector Inline Brand Mark (Matches Website Navbar & v1.10 App Icon)
// ============================================================================
static QPixmap renderBrandMarkPixmap() {
    QPixmap px(44, 44);
    px.fill(Qt::transparent);
    px.setDevicePixelRatio(2.0);

    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);

    QRectF box(0.5, 0.5, 21.0, 21.0);
    p.setBrush(QColor(20, 21, 27));
    p.setPen(QPen(QColor(66, 68, 78), 0.9));
    p.drawRoundedRect(box, 5.2, 5.2);

    // White pill bar + baseline green dot (exact demo video proportions)
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255));
    p.drawRoundedRect(QRectF(7.0, 4.8, 2.2, 12.4), 1.0, 1.0);

    p.setBrush(QColor(34, 197, 94));
    p.drawRoundedRect(QRectF(11.4, 12.6, 3.8, 3.8), 1.1, 1.1);

    return px;
}

// ============================================================================
// Vector Theme Mode Icon (Sun in light mode, Moon in dark mode)
// ============================================================================
static QIcon renderThemeIcon(bool isDark) {
    QPixmap px(28, 28);
    px.fill(Qt::transparent);
    px.setDevicePixelRatio(2.0);

    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);

    QColor stroke = isDark ? QColor(255, 255, 255) : QColor(28, 25, 23);
    p.setPen(QPen(stroke, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);

    if (isDark) {
        // Crescent moon
        QPainterPath moon;
        moon.moveTo(9.5, 3.0);
        moon.cubicTo(6.0, 4.0, 4.0, 7.5, 4.0, 10.5);
        moon.cubicTo(4.0, 14.0, 7.0, 17.0, 10.5, 17.0);
        moon.cubicTo(12.5, 17.0, 14.5, 16.0, 15.5, 14.5);
        moon.cubicTo(11.5, 14.5, 9.0, 11.5, 9.5, 3.0);
        moon.closeSubpath();
        p.drawPath(moon);
    } else {
        // Sun: center circle + 8 rays
        p.drawEllipse(QPointF(9.0, 9.0), 3.5, 3.5);
        for (int i = 0; i < 8; ++i) {
            qreal angle = i * (3.14159265 / 4.0);
            qreal x1 = 9.0 + 5.0 * std::cos(angle);
            qreal y1 = 9.0 + 5.0 * std::sin(angle);
            qreal x2 = 9.0 + 6.8 * std::cos(angle);
            qreal y2 = 9.0 + 6.8 * std::sin(angle);
            p.drawLine(QPointF(x1, y1), QPointF(x2, y2));
        }
    }
    return QIcon(px);
}

// ============================================================================
// PermissionDialog Implementation
// ============================================================================

bool PermissionDialog::areAllPermissionsGranted() {
    bool im = checkInputMonitoringPermission();
    bool ax = checkAccessibilityPermission(false);
    return im && ax;
}

QString PermissionDialog::currentShortcutString() const {
    int hotkeyIdx = 0;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        hotkeyIdx = sharedConfig.addWordHotkeyIndex;
    }
    return ptext::shortLabel(ptext::addWordShortcut(hotkeyIdx));
}

PermissionDialog::PermissionDialog(QWidget* parent, int initialSlide) : QDialog(parent) {
    setWindowTitle(tr("Inline"));
    setFixedSize(720, 600);
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);

    isDarkMode_ = false;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        if (sharedConfig.appTheme == 1) {
            isDarkMode_ = false; // Light (default)
        } else if (sharedConfig.appTheme == 2) {
            isDarkMode_ = true;  // Dark
        } else {
            isDarkMode_ = isAppsThemeDark();
        }
    }

    setupUi();
    applyTheme();
    setCurrentSlide(std::clamp(initialSlide, 0, kSlideCount - 1));
    checkPermissions();

    pollTimer_ = new QTimer(this);
    connect(pollTimer_, &QTimer::timeout, this, &PermissionDialog::checkPermissions);
    pollTimer_->start(500);

    bringAppToFront();
}

void PermissionDialog::setupUi() {
    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);

    auto* mainContainer = new QFrame(this);
    mainContainer->setObjectName("dialogWindow");
    outerLayout->addWidget(mainContainer);

    auto* mainLayout = new QVBoxLayout(mainContainer);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    // 1. Website-Style Editorial Header Bar (Brand Mark + Inline on Left, Progress Center, On-Device + Theme Toggle Right)
    auto* headerFrame = new QFrame(mainContainer);
    headerFrame->setObjectName("siteHeaderBar");
    auto* topBar = new QHBoxLayout(headerFrame);
    topBar->setContentsMargins(24, 14, 24, 14);
    topBar->setSpacing(10);

    brandIconLabel_ = new QLabel(headerFrame);
    brandIconLabel_->setPixmap(renderBrandMarkPixmap());
    brandIconLabel_->setFixedSize(22, 22);
    topBar->addWidget(brandIconLabel_);

    auto* brandText = new QLabel(tr("Inline"), headerFrame);
    brandText->setObjectName("brandWordmark");
    topBar->addWidget(brandText);

    topBar->addStretch(1);

    progressWidget_ = new StepProgressWidget(headerFrame);
    progressWidget_->setDarkMode(isDarkMode_);
    topBar->addWidget(progressWidget_);

    topBar->addStretch(1);

    privacyLabel_ = new QLabel(tr("100% On-Device"), headerFrame);
    privacyLabel_->setObjectName("headerPrivacyText");
    topBar->addWidget(privacyLabel_);

    themeToggleBtn_ = new QPushButton(headerFrame);
    themeToggleBtn_->setObjectName("themeToggleBtn");
    themeToggleBtn_->setFixedHeight(26);
    themeToggleBtn_->setCursor(Qt::PointingHandCursor);
    connect(themeToggleBtn_, &QPushButton::clicked, this, &PermissionDialog::toggleTheme);
    topBar->addWidget(themeToggleBtn_);

    mainLayout->addWidget(headerFrame);

    // 2. Body Content Container
    auto* contentContainer = new QWidget(mainContainer);
    auto* contentLayout = new QVBoxLayout(contentContainer);
    contentLayout->setContentsMargins(32, 20, 32, 14);
    contentLayout->setSpacing(12);

    // Header Title & Subtitle (Editorial tight-tracking style)
    auto* headerBox = new QVBoxLayout();
    headerBox->setContentsMargins(0, 0, 0, 2);
    headerBox->setSpacing(4);
    headerBox->setAlignment(Qt::AlignCenter);

    titleLabel_ = new QLabel(contentContainer);
    titleLabel_->setObjectName("dialogTitle");
    titleLabel_->setAlignment(Qt::AlignCenter);
    titleLabel_->setMinimumHeight(34);
    headerBox->addWidget(titleLabel_);

    descriptionLabel_ = new QLabel(contentContainer);
    descriptionLabel_->setObjectName("dialogSubtitle");
    descriptionLabel_->setAlignment(Qt::AlignCenter);
    descriptionLabel_->setMinimumHeight(20);
    headerBox->addWidget(descriptionLabel_);

    contentLayout->addLayout(headerBox);

    // 3. Stacked Slides (3 Steps: Live Engine, Teaching Words, Permissions)
    slideStack_ = new QStackedWidget(contentContainer);
    slideStack_->addWidget(createAutocorrectSlide());  // 0: Fix typos as you type
    slideStack_->addWidget(createShortcutsSlide());    // 1: Teach Inline your words
    slideStack_->addWidget(createPermissionsSlide());  // 2: System Permissions & Beta Opt-In
    contentLayout->addWidget(slideStack_, 1);

    mainLayout->addWidget(contentContainer, 1);

    // 4. Website-Style Footer Bar with Hairline Divider
    auto* footerFrame = new QFrame(mainContainer);
    footerFrame->setObjectName("siteFooterBar");
    auto* footerLayout = new QHBoxLayout(footerFrame);
    footerLayout->setContentsMargins(28, 12, 28, 14);

    backButton_ = new QPushButton(tr("Back"), footerFrame);
    backButton_->setObjectName("secondaryTextBtn");
    backButton_->setFixedHeight(36);
    backButton_->setCursor(Qt::PointingHandCursor);
    connect(backButton_, &QPushButton::clicked, this, &PermissionDialog::onPrevSlideClicked);
    footerLayout->addWidget(backButton_);

    footerLayout->addStretch();

    nextButton_ = new QPushButton(tr("Continue"), footerFrame);
    nextButton_->setObjectName("primaryAccentBtn");
    nextButton_->setFixedHeight(36);
    nextButton_->setCursor(Qt::PointingHandCursor);
    connect(nextButton_, &QPushButton::clicked, this, &PermissionDialog::onNextSlideClicked);
    footerLayout->addWidget(nextButton_);

    mainLayout->addWidget(footerFrame);
}

// ============================================================================
// Slide 1: How Autocorrect Works & Interactive Demo (Step 1)
// ============================================================================
QWidget* PermissionDialog::createAutocorrectSlide() {
    auto* slide = new QWidget(this);
    auto* layout = new QVBoxLayout(slide);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(12);

    auto* card = new QFrame(slide);
    card->setObjectName("mainCard");
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(18, 16, 18, 16);
    cardLayout->setSpacing(14);

    // Row 1: Visual Typo Transformations (4 clear everyday examples matching website style)
    auto* examplesLayout = new QHBoxLayout();
    examplesLayout->setSpacing(8);

    auto makeExampleCard = [card](const QString& typo, const QString& fix) {
        auto* box = new QFrame(card);
        box->setObjectName("typoExampleBox");
        auto* l = new QHBoxLayout(box);
        l->setContentsMargins(10, 7, 10, 7);
        l->setSpacing(6);

        auto* typoLbl = new QLabel(typo, box);
        typoLbl->setObjectName("typoBeforeLabel");
        l->addWidget(typoLbl);

        auto* arrow = new QLabel("→", box);
        arrow->setObjectName("typoArrowLabel");
        l->addWidget(arrow);

        auto* fixLbl = new QLabel(fix, box);
        fixLbl->setObjectName("typoAfterLabel");
        l->addWidget(fixLbl);

        return box;
    };

    examplesLayout->addWidget(makeExampleCard("teh", "the"));
    examplesLayout->addWidget(makeExampleCard("dont", "don't"));
    examplesLayout->addWidget(makeExampleCard("whenI", "when I"));
    examplesLayout->addWidget(makeExampleCard("THis", "This"));
    cardLayout->addLayout(examplesLayout);

    // Row 2: Single-Key Undo Bar
    auto* undoBar = new QFrame(card);
    undoBar->setObjectName("undoBannerBox");
    auto* undoLayout = new QHBoxLayout(undoBar);
    undoLayout->setContentsMargins(12, 8, 12, 8);
    undoLayout->setSpacing(10);

    auto* backspaceKey = new QLabel("Backspace", undoBar);
    backspaceKey->setObjectName("keycapBadge");
    undoLayout->addWidget(backspaceKey);

    auto* undoText = new QLabel(tr("Single-Key Undo: Press Backspace immediately to revert any correction."), undoBar);
    undoText->setObjectName("undoTextLabel");
    undoLayout->addWidget(undoText, 1);
    cardLayout->addWidget(undoBar);

    // Row 3: Website-Style Live Stage Editor Shell
    auto* tryItContainer = new QFrame(card);
    tryItContainer->setObjectName("tryItBox");
    auto* tryLayout = new QVBoxLayout(tryItContainer);
    tryLayout->setContentsMargins(0, 0, 0, 0);
    tryLayout->setSpacing(0);

    // Mini window rail (matches website .video-top-rail / .stage-editor-shell)
    auto* railFrame = new QFrame(tryItContainer);
    railFrame->setObjectName("stageTopRail");
    auto* railLayout = new QHBoxLayout(railFrame);
    railLayout->setContentsMargins(12, 7, 12, 7);
    railLayout->setSpacing(6);

    for (int d = 0; d < 3; ++d) {
        auto* dot = new QFrame(railFrame);
        dot->setObjectName("windowRailDot");
        dot->setFixedSize(8, 8);
        railLayout->addWidget(dot);
    }
    auto* railTitle = new QLabel(tr("Live Engine Sandbox"), railFrame);
    railTitle->setObjectName("railMonoLabel");
    railLayout->addSpacing(4);
    railLayout->addWidget(railTitle);
    railLayout->addStretch();
    auto* railLatency = new QLabel(tr("< 2 us · On-Device"), railFrame);
    railLatency->setObjectName("railMonoLabel");
    railLayout->addWidget(railLatency);
    tryLayout->addWidget(railFrame);

    auto* innerTry = new QWidget(tryItContainer);
    auto* innerTryLayout = new QVBoxLayout(innerTry);
    innerTryLayout->setContentsMargins(14, 10, 14, 10);
    innerTryLayout->setSpacing(6);

    demoInput_ = new QLineEdit(innerTry);
    demoInput_->setObjectName("demoInputField");
    demoInput_->setMinimumHeight(34);
    demoInput_->setPlaceholderText(tr("Try typing 'teh ', 'dont ', 'whenI ', 'THis ', or 'hellooo '..."));
    demoInput_->installEventFilter(this);
    innerTryLayout->addWidget(demoInput_);

    demoFeedbackLabel_ = new QLabel(tr("Press space after a typo to see it correct instantly."), innerTry);
    demoFeedbackLabel_->setObjectName("demoFeedbackLabel");
    innerTryLayout->addWidget(demoFeedbackLabel_);

    tryLayout->addWidget(innerTry);

    // Connect real-time autocorrect for the demo field (matches our 8-layer Tier-1 rules)
    connect(demoInput_, &QLineEdit::textEdited, this, [this](const QString& text) {
        struct DemoRule {
            QString typo;
            QString fix;
        };
        static const DemoRule rules[] = {
            {"teh ", "the "},
            {"dont ", "don't "},
            {"cant ", "can't "},
            {"wont ", "won't "},
            {"becuase ", "because "},
            {"whenI ", "when I "},
            {"idont ", "I don't "},
            {"ithink ", "I think "},
            {"THis ", "This "},
            {"HEllo ", "Hello "},
            {"hellooo ", "hello "},
            {"realllly ", "really "},
            {"woudl ", "would "},
            {"recieve ", "receive "},
            {"i'm ", "I'm "}
        };

        for (const auto& r : rules) {
            if (text.endsWith(r.typo)) {
                QString corrected = text.left(text.length() - r.typo.length()) + r.fix;
                lastDemoOriginal_ = text;
                lastDemoCorrected_ = corrected;

                demoInput_->setText(corrected);
                demoFeedbackLabel_->setText(tr("Corrected \"%1\" → \"%2\"  (Press Backspace to undo)")
                                            .arg(r.typo.trimmed(), r.fix.trimmed()));
                demoFeedbackLabel_->setStyleSheet("color: #22C55E; font-weight: 600; font-size: 11px;");
                return;
            }
        }
    });

    cardLayout->addWidget(tryItContainer);

    layout->addWidget(card);
    layout->addStretch();
    return slide;
}

// ============================================================================
// Slide 2: Teaching Words & Shortcuts (Step 2)
// ============================================================================
QWidget* PermissionDialog::createShortcutsSlide() {
    auto* slide = new QWidget(this);
    auto* layout = new QVBoxLayout(slide);
    layout->setContentsMargins(0, 2, 0, 0);
    layout->setSpacing(10);

    laptopMockup_ = new LaptopMockupWidget(isDarkMode_, slide);
    laptopMockup_->setShortcutText(currentShortcutString());
    layout->addWidget(laptopMockup_);

    auto* banner = new QFrame(slide);
    banner->setObjectName("shortcutBanner");
    auto* bLayout = new QVBoxLayout(banner);
    bLayout->setContentsMargins(16, 12, 16, 12);
    bLayout->setSpacing(10);

    // Row 1: Shortcut Keycaps & Explanation
    auto* r1 = new QHBoxLayout();
    r1->setSpacing(8);

    auto* lbl = new QLabel(tr("Shortcut:"), banner);
    lbl->setObjectName("shortcutBannerText");
    r1->addWidget(lbl);

    auto makeKeycap = [banner](const QString& key) {
        auto* k = new QLabel(key, banner);
        k->setObjectName("keycapBadge");
        k->setAlignment(Qt::AlignCenter);
        return k;
    };

    int hotkeyIdx = 0;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        hotkeyIdx = sharedConfig.addWordHotkeyIndex;
    }

    const QStringList keys = ptext::keycaps(ptext::addWordShortcut(hotkeyIdx));
    for (const auto& k : keys) {
        r1->addWidget(makeKeycap(k));
    }

    auto* expLbl = new QLabel(tr("Highlight any word in any app to save it to your dictionary."), banner);
    expLbl->setObjectName("shortcutHintText");
    r1->addWidget(expLbl, 1);

    bLayout->addLayout(r1);

    // Divider
    auto* div = new QFrame(banner);
    div->setObjectName("permDivider");
    div->setFrameShape(QFrame::HLine);
    bLayout->addWidget(div);

    // Row 2: Add Custom Word Input (Generous width, no clipping)
    auto* r2 = new QHBoxLayout();
    r2->setSpacing(8);

    addWordInput_ = new QLineEdit(banner);
    addWordInput_->setObjectName("addWordInputField");
    addWordInput_->setMinimumHeight(32);
    addWordInput_->setPlaceholderText(tr("Add custom name or word (e.g. Sarah, Maya)..."));
    r2->addWidget(addWordInput_, 1);

    auto* addBtn = new QPushButton(tr("Add Word"), banner);
    addBtn->setObjectName("addWordBtn");
    addBtn->setFixedHeight(32);
    r2->addWidget(addBtn);

    bLayout->addLayout(r2);

    addWordStatusLabel_ = new QLabel(tr("Names and custom words saved here will never be autocorrected."), banner);
    addWordStatusLabel_->setObjectName("addWordStatusLabel");
    bLayout->addWidget(addWordStatusLabel_);

    auto handleAddWord = [this]() {
        if (!addWordInput_) return;
        QString word = addWordInput_->text().trimmed();
        if (!word.isEmpty()) {
            {
                std::lock_guard<std::mutex> lock(configMutex);
                if (std::find(sharedConfig.ignoreWords.begin(), sharedConfig.ignoreWords.end(), word.toStdString()) == sharedConfig.ignoreWords.end()) {
                    sharedConfig.ignoreWords.push_back(word.toStdString());
                    saveConfigToFile(sharedConfig);
                }
            }
            addWordInput_->clear();
            addWordStatusLabel_->setText(tr("Added \"%1\" to known dictionary.").arg(word));
            addWordStatusLabel_->setStyleSheet("color: #16A34A; font-weight: 600; font-size: 11px;");
        }
    };

    connect(addBtn, &QPushButton::clicked, this, handleAddWord);
    connect(addWordInput_, &QLineEdit::returnPressed, this, handleAddWord);

    layout->addWidget(banner);
    layout->addStretch();
    return slide;
}

// ============================================================================
// Slide 3: System Permissions (Step 3)
// ============================================================================
QWidget* PermissionDialog::createPermissionsSlide() {
    auto* slide = new QWidget(this);
    auto* layout = new QVBoxLayout(slide);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(10);

    auto* permCard = new QFrame(slide);
    permCard->setObjectName("permCard");
    permCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* pLayout = new QVBoxLayout(permCard);
    pLayout->setContentsMargins(18, 14, 18, 14);
    pLayout->setSpacing(12);

    // Row 1: Input Monitoring
    auto* r1 = new QHBoxLayout();
    r1->setSpacing(10);
    r1->setAlignment(Qt::AlignVCenter);

    auto* imText = new QVBoxLayout();
    imText->setContentsMargins(0, 0, 0, 0);
    imText->setSpacing(3);
    auto* imTitle = new QLabel(QString(ptext::kKeyAccessTitle), permCard);
    imTitle->setObjectName("permRowTitle");
    imTitle->setMinimumHeight(18);
    auto* imSub = new QLabel(QString(ptext::kKeyAccessDetail), permCard);
    imSub->setObjectName("permRowSubtitle");
    imSub->setMinimumHeight(16);
    imText->addWidget(imTitle);
    imText->addWidget(imSub);
    r1->addLayout(imText, 1);

    imStatusLabel_ = new QLabel(tr("Checking..."), permCard);
    imStatusLabel_->setObjectName("permStatusLabel");
    imStatusLabel_->setFixedHeight(24);
    imStatusLabel_->setAlignment(Qt::AlignCenter);
    imStatusLabel_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    r1->addWidget(imStatusLabel_, 0, Qt::AlignVCenter);

    imActionButton_ = new QPushButton(tr("Grant Access"), permCard);
    imActionButton_->setObjectName("permActionBtn");
    imActionButton_->setFixedHeight(28);
    imActionButton_->setCursor(Qt::PointingHandCursor);
    imActionButton_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(imActionButton_, &QPushButton::clicked, this, &PermissionDialog::onOpenInputMonitoringClicked);
    r1->addWidget(imActionButton_, 0, Qt::AlignVCenter);
    pLayout->addLayout(r1);

    auto* div = new QFrame(permCard);
    div->setObjectName("permDivider");
    div->setFrameShape(QFrame::HLine);
    div->setFixedHeight(1);
    pLayout->addWidget(div);

    // Row 2: Accessibility
    auto* r2 = new QHBoxLayout();
    r2->setSpacing(10);
    r2->setAlignment(Qt::AlignVCenter);

    auto* axText = new QVBoxLayout();
    axText->setContentsMargins(0, 0, 0, 0);
    axText->setSpacing(3);
    auto* axTitle = new QLabel(QString(ptext::kTextAccessTitle), permCard);
    axTitle->setObjectName("permRowTitle");
    axTitle->setMinimumHeight(18);
    auto* axSub = new QLabel(QString(ptext::kTextAccessDetail), permCard);
    axSub->setObjectName("permRowSubtitle");
    axSub->setMinimumHeight(16);
    axText->addWidget(axTitle);
    axText->addWidget(axSub);
    r2->addLayout(axText, 1);

    axStatusLabel_ = new QLabel(tr("Checking..."), permCard);
    axStatusLabel_->setObjectName("permStatusLabel");
    axStatusLabel_->setFixedHeight(24);
    axStatusLabel_->setAlignment(Qt::AlignCenter);
    axStatusLabel_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    r2->addWidget(axStatusLabel_, 0, Qt::AlignVCenter);

    axActionButton_ = new QPushButton(tr("Grant Access"), permCard);
    axActionButton_->setObjectName("permActionBtn");
    axActionButton_->setFixedHeight(28);
    axActionButton_->setCursor(Qt::PointingHandCursor);
    axActionButton_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(axActionButton_, &QPushButton::clicked, this, &PermissionDialog::onOpenAccessibilityClicked);
    r2->addWidget(axActionButton_, 0, Qt::AlignVCenter);
    pLayout->addLayout(r2);

    layout->addWidget(permCard);

    // Ghost Text (Beta / In Development) Interactive Opt-In Card
    auto* ghostCard = new QFrame(slide);
    ghostCard->setObjectName("ghostInfoCard");
    ghostCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* ghLayout = new QVBoxLayout(ghostCard);
    ghLayout->setContentsMargins(16, 12, 16, 12);
    ghLayout->setSpacing(6);

    auto* ghHeaderLayout = new QHBoxLayout();
    ghHeaderLayout->setSpacing(8);

    auto* ghTitle = new QLabel(tr("Try Ghost Text Predictions?"), ghostCard);
    ghTitle->setObjectName("ghostCardTitle");
    ghHeaderLayout->addWidget(ghTitle);

    ghostOptInBadge_ = new QLabel(tr("IN DEVELOPMENT"), ghostCard);
    ghostOptInBadge_->setObjectName("betaBadge");
    ghostOptInBadge_->setFixedHeight(22);
    ghostOptInBadge_->setAlignment(Qt::AlignCenter);
    ghHeaderLayout->addWidget(ghostOptInBadge_);
    ghHeaderLayout->addStretch();

    bool ghostCurrentlyOn = false;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        ghostCurrentlyOn = sharedConfig.ghostTextEnabled;
    }

    ghostOptInBtn_ = new QPushButton(ghostCard);
    ghostOptInBtn_->setObjectName("ghostOptInBtn");
    ghostOptInBtn_->setFixedHeight(28);
    ghostOptInBtn_->setCheckable(true);
    ghostOptInBtn_->setChecked(ghostCurrentlyOn);
    ghostOptInBtn_->setCursor(Qt::PointingHandCursor);
    connect(ghostOptInBtn_, &QPushButton::clicked, this, &PermissionDialog::onGhostOptInToggled);
    ghHeaderLayout->addWidget(ghostOptInBtn_);
    ghLayout->addLayout(ghHeaderLayout);

    auto* ghSub = new QLabel(
        tr("Context-aware AI completions that predict what comes next. "
           "Still in active development and off by default — toggle anytime in Settings or the %1.").arg(ptext::kTray),
        ghostCard
    );
    ghSub->setObjectName("ghostCardSubtitle");
    ghSub->setWordWrap(true);
    ghLayout->addWidget(ghSub);

    layout->addWidget(ghostCard);

    // Sync initial button & badge label state
    if (ghostCurrentlyOn) {
        ghostOptInBtn_->setText(tr("Enabled (Beta)"));
        ghostOptInBadge_->setText(tr("IN DEVELOPMENT · ON"));
    } else {
        ghostOptInBtn_->setText(tr("Enable Beta"));
        ghostOptInBadge_->setText(tr("IN DEVELOPMENT · OFF"));
    }

    // Privacy & Ready Information Card
    auto* privCard = new QFrame(slide);
    privCard->setObjectName("privacyInfoCard");
    privCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* prLayout = new QVBoxLayout(privCard);
    prLayout->setContentsMargins(16, 10, 16, 10);
    prLayout->setSpacing(4);

    auto* privTitle = new QLabel(tr("100% On-Device & Private"), privCard);
    privTitle->setObjectName("privCardTitle");
    prLayout->addWidget(privTitle);

    auto* privSub = new QLabel(tr("Inline runs entirely on your %1. Zero network requests, zero telemetry, and your typing never leaves your device.").arg(ptext::kDevice), privCard);
    privSub->setObjectName("privCardSubtitle");
    privSub->setWordWrap(true);
    prLayout->addWidget(privSub);

    layout->addWidget(privCard);

    permNoteLabel_ = new QLabel(this);
    permNoteLabel_->setObjectName("permNoteLabel");
    permNoteLabel_->setAlignment(Qt::AlignCenter);
    permNoteLabel_->setMinimumHeight(20);
    layout->addWidget(permNoteLabel_);

    layout->addStretch();
    return slide;
}

// ============================================================================
// Event Filter for Interactive Backspace Single-Key Undo in Demo Field
// ============================================================================
bool PermissionDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == demoInput_ && event->type() == QEvent::KeyPress) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Backspace) {
            if (!lastDemoOriginal_.isEmpty() && demoInput_->text() == lastDemoCorrected_) {
                demoInput_->setText(lastDemoOriginal_);
                demoFeedbackLabel_->setText(tr("Single-Key Undo! Restored original text."));
                demoFeedbackLabel_->setStyleSheet(isDarkMode_ ? "color: #A8A29E; font-size: 11px;" : "color: #78716C; font-size: 11px;");
                lastDemoOriginal_.clear();
                lastDemoCorrected_.clear();
                return true;
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

// ============================================================================
// Frameless Window Drag Support (Drag anywhere outside buttons & text fields)
// ============================================================================
void PermissionDialog::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        QWidget* target = childAt(event->pos());
        bool isInteractive = false;
        for (QWidget* w = target; w && w != this; w = w->parentWidget()) {
            if (qobject_cast<QAbstractButton*>(w) || qobject_cast<QLineEdit*>(w)) {
                isInteractive = true;
                break;
            }
        }
        if (!isInteractive) {
            isDragging_ = true;
            dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
            setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
    }
    QDialog::mousePressEvent(event);
}

void PermissionDialog::mouseMoveEvent(QMouseEvent* event) {
    if (isDragging_ && (event->buttons() & Qt::LeftButton)) {
        move(event->globalPosition().toPoint() - dragOffset_);
        event->accept();
        return;
    }
    QDialog::mouseMoveEvent(event);
}

void PermissionDialog::mouseReleaseEvent(QMouseEvent* event) {
    if (isDragging_ && event->button() == Qt::LeftButton) {
        isDragging_ = false;
        unsetCursor();
        event->accept();
        return;
    }
    QDialog::mouseReleaseEvent(event);
}

void PermissionDialog::onGhostOptInToggled() {
    if (!ghostOptInBtn_) return;
    bool enabled = ghostOptInBtn_->isChecked();
    AppConfig cfgCopy;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        sharedConfig.ghostTextEnabled = enabled;
        cfgCopy = sharedConfig;
    }
    saveConfigToFile(cfgCopy);

    if (enabled) {
        ghostOptInBtn_->setText(tr("Enabled (Beta)"));
        if (ghostOptInBadge_) ghostOptInBadge_->setText(tr("IN DEVELOPMENT · ON"));
    } else {
        ghostOptInBtn_->setText(tr("Enable Beta"));
        if (ghostOptInBadge_) ghostOptInBadge_->setText(tr("IN DEVELOPMENT · OFF"));
    }
}

// ============================================================================
// Slide Navigation & State Management
// ============================================================================

void PermissionDialog::setCurrentSlide(int index) {
    if (!slideStack_) return;
    int clamped = std::clamp(index, 0, kSlideCount - 1);
    slideStack_->setCurrentIndex(clamped);

    if (progressWidget_) {
        progressWidget_->setStep(clamped);
    }
    updateSlideHeader();
}

void PermissionDialog::updateSlideHeader() {
    int cur = slideStack_ ? slideStack_->currentIndex() : 0;
    if (backButton_) {
        backButton_->setVisible(cur > 0);
    }

    switch (cur) {
        case kAutocorrectSlide:
            titleLabel_->setText(tr("Fix typos as you type"));
            descriptionLabel_->setText(tr("Inline silently corrects mistakes the instant you press space."));
            nextButton_->setText(tr("Continue"));
            break;
        case kShortcutsSlide:
            titleLabel_->setText(tr("Teach Inline your words"));
            descriptionLabel_->setText(tr("Highlight any word in any app and press your shortcut to save it."));
            nextButton_->setText(tr("Continue"));
            break;
        case kPermissionsSlide:
            titleLabel_->setText(QString(ptext::kPermissionsHeading));
            descriptionLabel_->setText(QString(ptext::kPermissionsIntro));
            nextButton_->setText(areAllPermissionsGranted() ? tr("Finish Setup") : tr("Done"));
            break;
    }
}

void PermissionDialog::onNextSlideClicked() {
    int cur = slideStack_->currentIndex();
    if (cur < kSlideCount - 1) {
        setCurrentSlide(cur + 1);
    } else {
        accept();
    }
}

void PermissionDialog::onPrevSlideClicked() {
    int cur = slideStack_->currentIndex();
    if (cur > 0) {
        setCurrentSlide(cur - 1);
    }
}

void PermissionDialog::toggleTheme() {
    isDarkMode_ = !isDarkMode_;
    applyTheme();
    checkPermissions();

    if (progressWidget_) progressWidget_->setDarkMode(isDarkMode_);
    if (laptopMockup_) laptopMockup_->setDarkMode(isDarkMode_);
    for (auto* child : findChildren<QWidget*>()) {
        child->update();
    }
    update();
}

// ============================================================================
// Stylesheet & Theme Switching (Both Light and Dark Mode)
// ============================================================================

void PermissionDialog::applyTheme() {
    // Exact design tokens from docs/index.html (:root light / [data-theme="dark"] dark)
    QString bgPage       = isDarkMode_ ? "#0B0B0B" : "#FCFCFC"; // --bg-page
    QString surface      = isDarkMode_ ? "#161618" : "#FFFFFF"; // --surface
    QString surfaceElev  = isDarkMode_ ? "#1D1D20" : "#F6F7F8"; // --surface-elevated
    QString line         = isDarkMode_ ? "#28282C" : "#E4E6E9"; // --line
    QString lineStrong   = isDarkMode_ ? "#3E3E44" : "#CFD2D7"; // --line-strong
    QString ink          = isDarkMode_ ? "#F2F2F3" : "#111112"; // --ink
    QString inkSecondary = isDarkMode_ ? "#A8ABB0" : "#5C5F64"; // --ink-secondary
    QString surfacePill  = isDarkMode_ ? "#202024" : "#EEEFF0"; // --surface-pill
    QString ctaBg        = isDarkMode_ ? "#F0F0F2" : "#111112"; // --cta-bg
    QString ctaInk       = isDarkMode_ ? "#111112" : "#FCFCFC"; // --cta-ink
    QString ctaHover     = isDarkMode_ ? "#FFFFFF" : "#262629";
    QString accentGreen  = "#22C55E";                           // --accent-green

    themeToggleBtn_->setIcon(renderThemeIcon(isDarkMode_));
    themeToggleBtn_->setIconSize(QSize(13, 13));
    themeToggleBtn_->setText(isDarkMode_ ? tr("Dark") : tr("Light"));

    QString css = QString(
        "QDialog {"
        "  background: transparent;"
        "}"
        "#dialogWindow {"
        "  background-color: __BG_PAGE__;"
        "  border: 1px solid __LINE__;"
        "  border-radius: 16px;"
        "  color: __INK__;"
        "  font-family: 'Geist', -apple-system, 'SF Pro Display', 'SF Pro Text', 'Segoe UI Variable Text', 'Segoe UI', sans-serif;"
        "}"
        "#siteHeaderBar {"
        "  background-color: __BG_PAGE__;"
        "  border-top-left-radius: 16px;"
        "  border-top-right-radius: 16px;"
        "  border-bottom: 1px solid __LINE__;"
        "}"
        "#siteFooterBar {"
        "  background-color: __BG_PAGE__;"
        "  border-bottom-left-radius: 16px;"
        "  border-bottom-right-radius: 16px;"
        "  border-top: 1px solid __LINE__;"
        "}"
        "#brandWordmark {"
        "  font-size: 15px;"
        "  font-weight: 700;"
        "  color: __INK__;"
        "}"
        "#dialogTitle {"
        "  font-size: 25px;"
        "  font-weight: 700;"
        "  letter-spacing: -0.5px;"
        "  color: __INK__;"
        "}"
        "#dialogSubtitle {"
        "  font-size: 13.5px;"
        "  color: __INK_SEC__;"
        "  font-weight: 400;"
        "}"
        "#headerPrivacyText {"
        "  background: transparent;"
        "  border: none;"
        "  font-family: 'Geist Mono', 'SFMono-Regular', Menlo, 'Cascadia Mono', Consolas, monospace;"
        "  font-size: 11px;"
        "  font-weight: 500;"
        "  color: __INK_SEC__;"
        "  padding: 4px 4px;"
        "}"
        "#themeToggleBtn {"
        "  background-color: __PILL__;"
        "  border: 1px solid __LINE__;"
        "  border-radius: 13px;"
        "  padding: 2px 11px;"
        "  font-size: 11px;"
        "  font-weight: 500;"
        "  color: __INK_SEC__;"
        "}"
        "#themeToggleBtn:hover {"
        "  color: __INK__;"
        "  border-color: __LINE_STRONG__;"
        "}"
        "#mainCard, #permCard, #shortcutBanner {"
        "  background-color: __SURFACE__;"
        "  border: 1px solid __LINE__;"
        "  border-radius: 14px;"
        "}"
        "#typoExampleBox {"
        "  background-color: __ELEV__;"
        "  border: 1px solid __LINE__;"
        "  border-radius: 8px;"
        "}"
        "#typoBeforeLabel {"
        "  font-family: 'Geist Mono', 'SFMono-Regular', Menlo, 'Cascadia Mono', Consolas, monospace;"
        "  font-size: 12px;"
        "  font-weight: 500;"
        "  color: __INK_SEC__;"
        "}"
        "#typoArrowLabel {"
        "  font-size: 12px;"
        "  font-weight: 600;"
        "  color: __INK_SEC__;"
        "}"
        "#typoAfterLabel {"
        "  font-family: 'Geist Mono', 'SFMono-Regular', Menlo, 'Cascadia Mono', Consolas, monospace;"
        "  font-size: 12px;"
        "  font-weight: 700;"
        "  color: __GREEN__;"
        "}"
        "#undoBannerBox {"
        "  background-color: __ELEV__;"
        "  border: 1px solid __LINE__;"
        "  border-radius: 10px;"
        "}"
        "#undoTextLabel {"
        "  font-size: 12px;"
        "  font-weight: 500;"
        "  color: __INK_SEC__;"
        "}"
        "#tryItBox {"
        "  background-color: __SURFACE__;"
        "  border: 1px solid __LINE__;"
        "  border-radius: 12px;"
        "}"
        "#stageTopRail {"
        "  background-color: __ELEV__;"
        "  border-top-left-radius: 11px;"
        "  border-top-right-radius: 11px;"
        "  border-bottom: 1px solid __LINE__;"
        "}"
        "#windowRailDot {"
        "  background-color: __LINE_STRONG__;"
        "  border-radius: 4px;"
        "}"
        "#railMonoLabel {"
        "  font-family: 'Geist Mono', 'SFMono-Regular', Menlo, 'Cascadia Mono', Consolas, monospace;"
        "  font-size: 11px;"
        "  font-weight: 500;"
        "  color: __INK_SEC__;"
        "}"
        "#demoInputField, #addWordInputField {"
        "  background-color: __ELEV__;"
        "  border: 1px solid __LINE__;"
        "  border-radius: 8px;"
        "  padding: 7px 11px;"
        "  font-size: 13px;"
        "  color: __INK__;"
        "}"
        "#demoInputField:focus, #addWordInputField:focus {"
        "  border: 1.5px solid __INK__;"
        "}"
        "#demoFeedbackLabel, #addWordStatusLabel {"
        "  font-size: 11px;"
        "  color: __INK_SEC__;"
        "}"
        "#shortcutBannerText {"
        "  font-size: 13px;"
        "  color: __INK__;"
        "  font-weight: 600;"
        "}"
        "#shortcutHintText {"
        "  font-size: 12px;"
        "  color: __INK_SEC__;"
        "  font-weight: 400;"
        "}"
        "#keycapBadge {"
        "  background-color: __PILL__;"
        "  border: 1px solid __LINE_STRONG__;"
        "  border-radius: 6px;"
        "  font-family: 'Geist Mono', 'SFMono-Regular', Menlo, 'Cascadia Mono', Consolas, monospace;"
        "  color: __INK__;"
        "  font-size: 11px;"
        "  font-weight: 600;"
        "  padding: 3px 8px;"
        "  min-width: 22px;"
        "}"
        "#addWordBtn {"
        "  background-color: __PILL__;"
        "  border: 1px solid __LINE_STRONG__;"
        "  border-radius: 8px;"
        "  color: __INK__;"
        "  font-size: 12px;"
        "  font-weight: 600;"
        "  padding: 4px 14px;"
        "}"
        "#addWordBtn:hover {"
        "  border-color: __INK__;"
        "}"
        "#permRowTitle {"
        "  font-size: 13px;"
        "  color: __INK__;"
        "  font-weight: 600;"
        "}"
        "#permRowSubtitle {"
        "  font-size: 11px;"
        "  color: __INK_SEC__;"
        "  font-weight: 400;"
        "}"
        "#permDivider {"
        "  background-color: __LINE__;"
        "  height: 1px;"
        "  border: none;"
        "}"
        "#permStatusLabel {"
        "  font-size: 11px;"
        "  font-weight: 600;"
        "}"
        "#permActionBtn {"
        "  background-color: __PILL__;"
        "  border: 1px solid __LINE_STRONG__;"
        "  border-radius: 14px;"
        "  padding: 0px 14px;"
        "  font-size: 11px;"
        "  font-weight: 600;"
        "  color: __INK__;"
        "}"
        "#permActionBtn:hover {"
        "  border-color: __INK__;"
        "}"
        "#ghostInfoCard, #privacyInfoCard {"
        "  background-color: __ELEV__;"
        "  border: 1px solid __LINE__;"
        "  border-radius: 12px;"
        "}"
        "#ghostCardTitle, #privCardTitle {"
        "  font-size: 12.5px;"
        "  font-weight: 600;"
        "  color: __INK__;"
        "}"
        "#betaBadge {"
        "  background-color: __PILL__;"
        "  border: 1px solid __LINE_STRONG__;"
        "  border-radius: 11px;"
        "  font-family: 'Geist Mono', 'SFMono-Regular', Menlo, 'Cascadia Mono', Consolas, monospace;"
        "  color: __INK_SEC__;"
        "  font-size: 10px;"
        "  font-weight: 600;"
        "  padding: 0px 9px;"
        "}"
        "#ghostOptInBtn {"
        "  background-color: __PILL__;"
        "  border: 1px solid __LINE_STRONG__;"
        "  border-radius: 14px;"
        "  padding: 0px 14px;"
        "  font-size: 11px;"
        "  font-weight: 600;"
        "  color: __INK__;"
        "}"
        "#ghostOptInBtn:hover {"
        "  border-color: __INK__;"
        "}"
        "#ghostOptInBtn:checked {"
        "  background-color: __GREEN__;"
        "  border: 1px solid __GREEN__;"
        "  color: #FFFFFF;"
        "}"
        "#ghostCardSubtitle, #privCardSubtitle {"
        "  font-size: 11px;"
        "  color: __INK_SEC__;"
        "  line-height: 1.45;"
        "}"
        "#permNoteLabel {"
        "  font-size: 12px;"
        "  font-weight: 500;"
        "  color: __INK_SEC__;"
        "  padding: 2px 0;"
        "}"
        "#secondaryTextBtn {"
        "  background: transparent;"
        "  border: 1px solid __LINE__;"
        "  border-radius: 18px;"
        "  color: __INK_SEC__;"
        "  font-size: 13px;"
        "  font-weight: 500;"
        "  padding: 0px 18px;"
        "}"
        "#secondaryTextBtn:hover {"
        "  color: __INK__;"
        "  border-color: __LINE_STRONG__;"
        "}"
        "#primaryAccentBtn {"
        "  background-color: __CTA_BG__;"
        "  color: __CTA_INK__;"
        "  border: none;"
        "  border-radius: 18px;"
        "  padding: 0px 24px;"
        "  font-size: 13px;"
        "  font-weight: 600;"
        "}"
        "#primaryAccentBtn:hover {"
        "  background-color: __CTA_HOVER__;"
        "}"
    );
    css.replace("__BG_PAGE__", bgPage);
    css.replace("__SURFACE__", surface);
    css.replace("__ELEV__", surfaceElev);
    css.replace("__LINE_STRONG__", lineStrong);
    css.replace("__LINE__", line);
    css.replace("__INK_SEC__", inkSecondary);
    css.replace("__INK__", ink);
    css.replace("__PILL__", surfacePill);
    css.replace("__CTA_BG__", ctaBg);
    css.replace("__CTA_INK__", ctaInk);
    css.replace("__CTA_HOVER__", ctaHover);
    css.replace("__GREEN__", accentGreen);
    setStyleSheet(css);
}

// ============================================================================
// Real-time Permission Verification
// ============================================================================

void PermissionDialog::checkPermissions() {
    bool im = checkInputMonitoringPermission();
    bool ax = checkAccessibilityPermission(false);

    QString grantedStyle = isDarkMode_
        ? "color: #22C55E; background: #142B1D; font-weight: 600; padding: 0px 10px; border-radius: 12px; font-size: 11px;"
        : "color: #16A34A; background: #DCFCE7; font-weight: 600; padding: 0px 10px; border-radius: 12px; font-size: 11px;";
    QString requiredStyle = isDarkMode_
        ? "color: #A8ABB0; background: #202024; font-weight: 500; padding: 0px 10px; border-radius: 12px; font-size: 11px;"
        : "color: #5C5F64; background: #EEEFF0; font-weight: 500; padding: 0px 10px; border-radius: 12px; font-size: 11px;";

    if (imStatusLabel_ && imActionButton_) {
        if (im) {
            imStatusLabel_->setText(QString(ptext::kPermissionGood));
            imStatusLabel_->setStyleSheet(grantedStyle);
            imActionButton_->setVisible(false);
        } else {
            imStatusLabel_->setText(QString(ptext::kPermissionBad));
            imStatusLabel_->setStyleSheet(requiredStyle);
            imActionButton_->setVisible(ptext::kHasPermissionPrompts);
        }
    }

    if (axStatusLabel_ && axActionButton_) {
        if (ax) {
            axStatusLabel_->setText(QString(ptext::kPermissionGood));
            axStatusLabel_->setStyleSheet(grantedStyle);
            axActionButton_->setVisible(false);
        } else {
            axStatusLabel_->setText(QString(ptext::kPermissionBad));
            axStatusLabel_->setStyleSheet(requiredStyle);
            axActionButton_->setVisible(ptext::kHasPermissionPrompts);
        }
    }

    if (permNoteLabel_) {
        if (im && ax) {
            permNoteLabel_->setText(QString(ptext::kPermissionsOk));
            permNoteLabel_->setStyleSheet("color: #16A34A; font-weight: 600; font-size: 12px;");
        } else {
            permNoteLabel_->setText(QString(ptext::kPermissionsMissing));
            permNoteLabel_->setStyleSheet(isDarkMode_ ? "color: #A8A29E; font-size: 12px;" : "color: #78716C; font-size: 12px;");
        }
    }

    if (slideStack_ && slideStack_->currentIndex() == kPermissionsSlide) {
        if (nextButton_) {
            nextButton_->setText((im && ax) ? tr("Finish Setup") : tr("Done"));
        }
    }
}

void PermissionDialog::onOpenInputMonitoringClicked() {
    openInputMonitoringSettings();
}

void PermissionDialog::onOpenAccessibilityClicked() {
    openAccessibilitySettings();
}
