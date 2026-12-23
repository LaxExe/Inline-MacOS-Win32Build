#include "gui/settings_dialog.h"
#include "gui/settings_binding.h"
#include "gui/permission_dialog.h"
#include "core/config/config_json.h"
#include "core/engine/typing_engine.h"
#include "gui/platform_text.h"
#include "platform/platform_system.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFrame>
#include <QScrollArea>
#include <QAbstractItemView>
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QDesktopServices>
#include <QUrl>
#include <QDateTime>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QCheckBox>
#include <QLocale>
#include <QMessageBox>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStyleOptionComboBox>
#include <QDir>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_set>

// Headless Qt platforms hand out ids that are not real windows.
static void applyTitleBarTheme(WId id, bool dark) {
    const QString platform = QGuiApplication::platformName();
    if (platform == "cocoa" || platform == "windows") setNativeWindowAppearance(reinterpret_cast<void*>(id), dark);
}

static bool isSandboxed() { return qEnvironmentVariableIsSet("INLINE_DATA_DIR"); }

static bool isAncestorDarkTheme(const QWidget* w) {
    for (const QWidget* w2 = w; w2; w2 = w2->parentWidget()) { // onboarding announces its theme this way
        const QVariant dark = w2->property("inlineDark");
        if (dark.isValid()) return dark.toBool();
    }
    for (const QWidget* cur = w; cur; cur = cur->parentWidget()) {
        if (auto* dlg = qobject_cast<const SettingsDialog*>(cur)) {
            return dlg->isDarkTheme();
        }
    }
    return false;
}

static std::string toLowerStd(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

static bool containsCaseInsensitive(const std::vector<std::string>& list, const std::string& needle) {
    std::string lowerNeedle = toLowerStd(needle);
    for (const auto& item : list) {
        if (toLowerStd(item) == lowerNeedle) {
            return true;
        }
    }
    return false;
}

static void setEntryInList(std::vector<std::string>& list, const std::string& value, bool present) {
    std::string lowerVal = toLowerStd(value);
    auto it = std::remove_if(list.begin(), list.end(), [&](const std::string& s) {
        return toLowerStd(s) == lowerVal;
    });
    list.erase(it, list.end());
    if (present && !value.empty()) {
        list.push_back(value);
    }
}

// ============================================================================
// 1. Vector Icon Drawing Helper (100% Native Vector Graphics, NO Emojis)
// ============================================================================
static void paintVectorGlyph(QPainter& p, IconType type, const QRectF& r, const QColor& color) {
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);

    const qreal cx = r.center().x();
    const qreal cy = r.center().y();
    const qreal sz = std::min(r.width(), r.height());

    switch (type) {
        case IconType::Gear: {
            p.drawEllipse(QPointF(cx, cy), sz * 0.22, sz * 0.22);
            for (int i = 0; i < 8; ++i) {
                p.save();
                p.translate(cx, cy);
                p.rotate(i * 45);
                p.drawLine(QPointF(0, -sz * 0.32), QPointF(0, -sz * 0.44));
                p.restore();
            }
            break;
        }
        case IconType::Grid: {
            qreal b = sz * 0.35;
            p.drawRoundedRect(QRectF(cx - b - 1, cy - b - 1, b, b), 2, 2);
            p.drawRoundedRect(QRectF(cx + 1,     cy - b - 1, b, b), 2, 2);
            p.drawRoundedRect(QRectF(cx - b - 1, cy + 1,     b, b), 2, 2);
            p.drawRoundedRect(QRectF(cx + 1,     cy + 1,     b, b), 2, 2);
            break;
        }
        case IconType::Display: {
            QRectF scr(cx - sz * 0.42, cy - sz * 0.35, sz * 0.84, sz * 0.55);
            p.drawRoundedRect(scr, 3, 3);
            p.drawLine(QPointF(cx, scr.bottom()), QPointF(cx, cy + sz * 0.38));
            p.drawLine(QPointF(cx - sz * 0.22, cy + sz * 0.38), QPointF(cx + sz * 0.22, cy + sz * 0.38));
            break;
        }
        case IconType::Book: {
            p.drawArc(QRectF(cx - sz * 0.4, cy - sz * 0.25, sz * 0.4, sz * 0.3), 0, 180 * 16);
            p.drawArc(QRectF(cx,           cy - sz * 0.25, sz * 0.4, sz * 0.3), 0, 180 * 16);
            p.drawLine(QPointF(cx, cy - sz * 0.1), QPointF(cx, cy + sz * 0.35));
            p.drawLine(QPointF(cx - sz * 0.4, cy - sz * 0.1), QPointF(cx - sz * 0.4, cy + sz * 0.35));
            p.drawLine(QPointF(cx + sz * 0.4, cy - sz * 0.1), QPointF(cx + sz * 0.4, cy + sz * 0.35));
            p.drawLine(QPointF(cx - sz * 0.4, cy + sz * 0.35), QPointF(cx, cy + sz * 0.35));
            p.drawLine(QPointF(cx, cy + sz * 0.35), QPointF(cx + sz * 0.4, cy + sz * 0.35));
            break;
        }
        case IconType::Shield: {
            QPainterPath path;
            path.moveTo(cx, cy - sz * 0.42);
            path.lineTo(cx + sz * 0.36, cy - sz * 0.28);
            path.quadTo(cx + sz * 0.36, cy + sz * 0.18, cx, cy + sz * 0.42);
            path.quadTo(cx - sz * 0.36, cy + sz * 0.18, cx - sz * 0.36, cy - sz * 0.28);
            path.closeSubpath();
            p.drawPath(path);
            break;
        }
        case IconType::Terminal: {
            QRectF box(cx - sz * 0.42, cy - sz * 0.35, sz * 0.84, sz * 0.7);
            p.drawRoundedRect(box, 3, 3);
            p.drawLine(QPointF(cx - sz * 0.24, cy - sz * 0.14), QPointF(cx - sz * 0.1, cy));
            p.drawLine(QPointF(cx - sz * 0.1, cy), QPointF(cx - sz * 0.24, cy + sz * 0.14));
            p.drawLine(QPointF(cx, cy + sz * 0.14), QPointF(cx + sz * 0.2, cy + sz * 0.14));
            break;
        }
        case IconType::Lock: {
            p.drawArc(QRectF(cx - sz * 0.2, cy - sz * 0.4, sz * 0.4, sz * 0.4), 0, 180 * 16);
            p.drawRoundedRect(QRectF(cx - sz * 0.28, cy - sz * 0.15, sz * 0.56, sz * 0.48), 3, 3);
            p.drawEllipse(QPointF(cx, cy + sz * 0.05), 1.5, 1.5);
            break;
        }
        case IconType::Laptop: {
            QRectF lid(cx - sz * 0.34, cy - sz * 0.34, sz * 0.68, sz * 0.46);
            p.drawRoundedRect(lid, 2, 2);
            p.drawLine(QPointF(cx - sz * 0.45, cy + sz * 0.22), QPointF(cx + sz * 0.45, cy + sz * 0.22));
            p.drawLine(QPointF(cx - sz * 0.45, cy + sz * 0.22), QPointF(cx - sz * 0.38, cy + sz * 0.3));
            p.drawLine(QPointF(cx - sz * 0.38, cy + sz * 0.3),  QPointF(cx + sz * 0.38, cy + sz * 0.3));
            p.drawLine(QPointF(cx + sz * 0.38, cy + sz * 0.3),  QPointF(cx + sz * 0.45, cy + sz * 0.22));
            break;
        }
        case IconType::Globe: {
            p.drawEllipse(QPointF(cx, cy), sz * 0.38, sz * 0.38);
            p.drawLine(QPointF(cx - sz * 0.38, cy), QPointF(cx + sz * 0.38, cy));
            p.drawEllipse(QPointF(cx, cy), sz * 0.18, sz * 0.38);
            break;
        }
        case IconType::Bolt: {
            QPainterPath path;
            path.moveTo(cx + sz * 0.05, cy - sz * 0.42);
            path.lineTo(cx - sz * 0.28, cy);
            path.lineTo(cx - sz * 0.02, cy);
            path.lineTo(cx - sz * 0.12, cy + sz * 0.42);
            path.lineTo(cx + sz * 0.28, cy - sz * 0.02);
            path.lineTo(cx + sz * 0.02, cy - sz * 0.02);
            path.closeSubpath();
            p.drawPath(path);
            break;
        }
        case IconType::Undo: {
            QPainterPath path;
            path.moveTo(cx + sz * 0.28, cy + sz * 0.24);
            path.quadTo(cx + sz * 0.28, cy - sz * 0.22, cx - sz * 0.05, cy - sz * 0.22);
            p.drawPath(path);
            p.drawLine(QPointF(cx - sz * 0.25, cy - sz * 0.22), QPointF(cx - sz * 0.05, cy - sz * 0.22));
            p.drawLine(QPointF(cx - sz * 0.25, cy - sz * 0.22), QPointF(cx - sz * 0.1, cy - sz * 0.36));
            p.drawLine(QPointF(cx - sz * 0.25, cy - sz * 0.22), QPointF(cx - sz * 0.1, cy - sz * 0.08));
            break;
        }
        case IconType::Message: {
            QPainterPath path;
            path.addRoundedRect(QRectF(cx - sz * 0.38, cy - sz * 0.32, sz * 0.76, sz * 0.52), 4, 4);
            path.moveTo(cx - sz * 0.15, cy + sz * 0.2);
            path.lineTo(cx - sz * 0.28, cy + sz * 0.38);
            path.lineTo(cx - sz * 0.02, cy + sz * 0.2);
            p.drawPath(path);
            break;
        }
        case IconType::TextCase: {
            QFont f = p.font();
            f.setPointSize(static_cast<int>(sz * 0.55));
            f.setWeight(QFont::Bold);
            p.setFont(f);
            p.setPen(color);
            p.drawText(r, Qt::AlignCenter, "Aa");
            break;
        }
        case IconType::WordSplit: {
            p.drawRoundedRect(QRectF(cx - sz * 0.42, cy - sz * 0.24, sz * 0.36, sz * 0.48), 2, 2);
            p.drawRoundedRect(QRectF(cx + sz * 0.06, cy - sz * 0.24, sz * 0.36, sz * 0.48), 2, 2);
            p.setPen(QPen(color, 1.4, Qt::DashLine));
            p.drawLine(QPointF(cx, cy - sz * 0.32), QPointF(cx, cy + sz * 0.32));
            break;
        }
        case IconType::Tag: {
            QPainterPath path;
            path.moveTo(cx - sz * 0.35, cy - sz * 0.2);
            path.lineTo(cx, cy - sz * 0.38);
            path.lineTo(cx + sz * 0.35, cy);
            path.lineTo(cx, cy + sz * 0.38);
            path.lineTo(cx - sz * 0.35, cy + sz * 0.2);
            path.closeSubpath();
            p.drawPath(path);
            p.drawEllipse(QPointF(cx - sz * 0.15, cy), 1.5, 1.5);
            break;
        }
        case IconType::Gauge: {
            p.drawArc(QRectF(cx - sz * 0.38, cy - sz * 0.38, sz * 0.76, sz * 0.76), 0, 180 * 16);
            p.drawLine(QPointF(cx, cy), QPointF(cx + sz * 0.2, cy - sz * 0.2));
            break;
        }
        case IconType::Ruler: {
            QRectF box(cx - sz * 0.45, cy - sz * 0.2, sz * 0.9, sz * 0.4);
            p.drawRoundedRect(box, 2, 2);
            p.drawLine(QPointF(cx - sz * 0.22, box.top()), QPointF(cx - sz * 0.22, box.top() + 4));
            p.drawLine(QPointF(cx,             box.top()), QPointF(cx,             box.top() + 6));
            p.drawLine(QPointF(cx + sz * 0.22, box.top()), QPointF(cx + sz * 0.22, box.top() + 4));
            break;
        }
        case IconType::MenuBar: {
            QRectF bar(cx - sz * 0.45, cy - sz * 0.25, sz * 0.9, sz * 0.5);
            p.drawRoundedRect(bar, 2, 2);
            p.drawLine(QPointF(bar.left(), cy - sz * 0.08), QPointF(bar.right(), cy - sz * 0.08));
            p.drawEllipse(QPointF(cx + sz * 0.28, cy - sz * 0.16), 1.5, 1.5);
            break;
        }
        case IconType::Accessibility: {
            p.drawEllipse(QPointF(cx, cy), sz * 0.4, sz * 0.4);
            p.drawEllipse(QPointF(cx, cy - sz * 0.2), 1.5, 1.5);
            p.drawLine(QPointF(cx - sz * 0.25, cy - sz * 0.08), QPointF(cx + sz * 0.25, cy - sz * 0.08));
            p.drawLine(QPointF(cx, cy - sz * 0.12), QPointF(cx, cy + sz * 0.16));
            p.drawLine(QPointF(cx, cy + sz * 0.16), QPointF(cx - sz * 0.15, cy + sz * 0.32));
            p.drawLine(QPointF(cx, cy + sz * 0.16), QPointF(cx + sz * 0.15, cy + sz * 0.32));
            break;
        }
        case IconType::Keyboard: {
            QRectF kb(cx - sz * 0.42, cy - sz * 0.25, sz * 0.84, sz * 0.5);
            p.drawRoundedRect(kb, 3, 3);
            p.drawLine(QPointF(cx - sz * 0.2, kb.bottom() - 3), QPointF(cx + sz * 0.2, kb.bottom() - 3));
            break;
        }
        case IconType::Activity: {
            QPainterPath path;
            path.moveTo(cx - sz * 0.4, cy);
            path.lineTo(cx - sz * 0.18, cy);
            path.lineTo(cx - sz * 0.08, cy - sz * 0.32);
            path.lineTo(cx + sz * 0.05, cy + sz * 0.32);
            path.lineTo(cx + sz * 0.15, cy);
            path.lineTo(cx + sz * 0.4, cy);
            p.drawPath(path);
            break;
        }
        case IconType::Database: {
            p.drawEllipse(QPointF(cx, cy - sz * 0.25), sz * 0.38, sz * 0.14);
            p.drawArc(QRectF(cx - sz * 0.38, cy - sz * 0.12, sz * 0.76, sz * 0.28), 180 * 16, 180 * 16);
            p.drawArc(QRectF(cx - sz * 0.38, cy + sz * 0.08,  sz * 0.76, sz * 0.28), 180 * 16, 180 * 16);
            p.drawLine(QPointF(cx - sz * 0.38, cy - sz * 0.25), QPointF(cx - sz * 0.38, cy + sz * 0.22));
            p.drawLine(QPointF(cx + sz * 0.38, cy - sz * 0.25), QPointF(cx + sz * 0.38, cy + sz * 0.22));
            break;
        }
        case IconType::GhostText: {
            p.setPen(QPen(color, 2.0, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(cx - sz * 0.36, cy - sz * 0.34), QPointF(cx - sz * 0.36, cy + sz * 0.34));
            p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(cx - sz * 0.18, cy - sz * 0.14), QPointF(cx + sz * 0.16, cy - sz * 0.14));
            QColor faded = color;
            faded.setAlphaF(0.55);
            p.setPen(QPen(faded, 1.8, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(cx + sz * 0.26, cy - sz * 0.14), QPointF(cx + sz * 0.40, cy - sz * 0.14));
            p.drawLine(QPointF(cx - sz * 0.18, cy + sz * 0.14), QPointF(cx + sz * 0.24, cy + sz * 0.14));
            break;
        }
    }
}

QPixmap SettingsDialog::renderInlineLogoPixmap(int size, bool dark) {
    QPixmap px(size * 2, size * 2);
    px.fill(Qt::transparent);
    px.setDevicePixelRatio(2.0);

    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);

    const qreal s = static_cast<qreal>(size);
    const qreal radius = s * 0.25;
    QRectF box(0.6, 0.6, s - 1.2, s - 1.2);

    p.setBrush(dark ? QColor(34, 34, 40) : QColor(20, 21, 27));
    p.setPen(QPen(dark ? QColor(68, 68, 78) : QColor(42, 44, 52), 0.9));
    p.drawRoundedRect(box, radius, radius);

    // Signature vertical bar + green baseline square dot
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255));
    p.drawRoundedRect(QRectF(s * 0.31, s * 0.22, s * 0.10, s * 0.56), s * 0.045, s * 0.045);

    p.setBrush(QColor(34, 197, 94));
    p.drawRoundedRect(QRectF(s * 0.52, s * 0.57, s * 0.18, s * 0.18), s * 0.05, s * 0.05);

    return px;
}

QIcon SettingsDialog::renderVectorIcon(IconType type, const QColor& color, int size) {
    QPixmap px(size * 2, size * 2);
    px.fill(Qt::transparent);
    px.setDevicePixelRatio(2.0);

    QPainter p(&px);
    paintVectorGlyph(p, type, QRectF(0, 0, size, size), color);

    return QIcon(px);
}

QWidget* SettingsDialog::createIconBadge(IconType type) {
    class BadgeWidget : public QWidget {
        IconType type_;
    public:
        BadgeWidget(IconType t, QWidget* parent = nullptr) : QWidget(parent), type_(t) {
            setFixedSize(34, 34);
            setAttribute(Qt::WA_TransparentForMouseEvents);
        }
    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);

            const bool isDark = isAncestorDarkTheme(this);
            QColor bg     = isDark ? QColor(36, 36, 42) : QColor(243, 244, 246);
            QColor border = isDark ? QColor(52, 52, 60) : QColor(229, 231, 235);
            QColor stroke = isDark ? QColor(228, 228, 231) : QColor(17, 24, 39);

            p.setBrush(bg);
            p.setPen(QPen(border, 1.0));
            p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 8, 8);

            paintVectorGlyph(p, type_, QRectF(7, 7, 20, 20), stroke);
        }
    };

    return new BadgeWidget(type);
}

// ============================================================================
// 2. ToggleSwitch Implementation
// ============================================================================
ToggleSwitch::ToggleSwitch(QWidget* parent, bool compact) : QAbstractButton(parent), compact_(compact) {
    setCheckable(true);
    setChecked(false);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    anim_ = new QPropertyAnimation(this, "offset", this);
    anim_->setDuration(150);
    anim_->setEasingCurve(QEasingCurve::InOutQuad);
}

void ToggleSwitch::nextCheckState() {
    QAbstractButton::nextCheckState();
    bool checked = isChecked();
    anim_->stop();
    anim_->setStartValue(offset_);
    anim_->setEndValue(checked ? 1.0 : 0.0);
    anim_->start();
}

void ToggleSwitch::checkStateSet() {
    QAbstractButton::checkStateSet();
    offset_ = isChecked() ? 1.0 : 0.0;
    update();
}

void ToggleSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const bool isDark = isAncestorDarkTheme(this);
    const int w = compact_ ? 36 : 42;
    const int h = compact_ ? 20 : 24;
    const int yOff = (height() - h) / 2;
    const int radius = h / 2;

    QColor trackOff = isDark ? QColor(63, 63, 70) : QColor(209, 213, 219);
    QColor trackOn(34, 197, 94); // #22C55E Inline signature green
    QColor currentTrack(
        static_cast<int>(trackOff.red()   + offset_ * (trackOn.red()   - trackOff.red())),
        static_cast<int>(trackOff.green() + offset_ * (trackOn.green() - trackOff.green())),
        static_cast<int>(trackOff.blue()  + offset_ * (trackOn.blue()  - trackOff.blue()))
    );

    p.setPen(Qt::NoPen);
    p.setBrush(currentTrack);
    p.drawRoundedRect(0, yOff, w, h, radius, radius);

    const int knobMargin = 2;
    const int knobDiameter = h - (knobMargin * 2);
    const qreal minX = knobMargin;
    const qreal maxX = w - knobDiameter - knobMargin;
    const qreal currentX = minX + offset_ * (maxX - minX);

    p.setBrush(QColor(0, 0, 0, isDark ? 48 : 22));
    p.drawEllipse(QPointF(currentX + knobDiameter / 2.0, yOff + knobMargin + knobDiameter / 2.0 + 0.8),
                  knobDiameter / 2.0, knobDiameter / 2.0);

    p.setBrush(Qt::white);
    p.drawEllipse(QPointF(currentX + knobDiameter / 2.0, yOff + knobMargin + knobDiameter / 2.0),
                  knobDiameter / 2.0, knobDiameter / 2.0);
}

// ============================================================================
// 3. InlineComboBox Implementation (Custom Chevron + Clean Frameless Popup)
// ============================================================================
InlineComboBox::InlineComboBox(QWidget* parent) : QComboBox(parent) {
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(32);
    if (view()) {
        view()->setTextElideMode(Qt::ElideNone);
        view()->setFrameShape(QFrame::NoFrame);
        view()->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        view()->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
}

void InlineComboBox::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const bool isDark = isAncestorDarkTheme(this);
    const bool hovered = underMouse();
    const bool focused = hasFocus() || (view() && view()->isVisible());

    QColor bg     = isDark ? QColor(24, 24, 28) : QColor(255, 255, 255);
    QColor border = focused ? QColor(34, 197, 94)
                  : hovered ? (isDark ? QColor(82, 82, 91) : QColor(180, 186, 196))
                            : (isDark ? QColor(50, 50, 58) : QColor(214, 219, 226));
    QColor textCol = isDark ? QColor(244, 244, 245) : QColor(17, 24, 39);
    QColor chevCol = isDark ? QColor(161, 161, 170) : QColor(107, 114, 128);

    QRectF boxRect = rect().adjusted(1, 1, -1, -1);
    p.setBrush(bg);
    p.setPen(QPen(border, focused ? 1.4 : 1.0));
    p.drawRoundedRect(boxRect, 8, 8);

    // Current item text
    QFont f = font();
    f.setPointSize(13);
    f.setWeight(QFont::Medium);
    p.setFont(f);
    p.setPen(textCol);

    QRect textRect = rect().adjusted(11, 0, -28, 0);
    QFontMetrics fm(f);
    QString elided = fm.elidedText(currentText(), Qt::ElideRight, textRect.width());
    p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, elided);

    // Crisp vector downward chevron (replaces Qt CSS box artifact)
    const qreal cx = width() - 15.0;
    const qreal cy = height() / 2.0 + 0.5;
    QPainterPath chevron;
    chevron.moveTo(cx - 4.0, cy - 2.0);
    chevron.lineTo(cx,       cy + 2.2);
    chevron.lineTo(cx + 4.0, cy - 2.0);
    p.setPen(QPen(chevCol, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(chevron);
}

void InlineComboBox::showPopup() {
    const bool isDark = isAncestorDarkTheme(this);
    if (QAbstractItemView* v = view()) {
        if (QWidget* container = v->parentWidget()) {
            container->setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
            container->setAttribute(Qt::WA_TranslucentBackground, true);
            container->setStyleSheet("background: transparent; border: none;");
        }
        v->setFrameShape(QFrame::NoFrame);
        v->setStyleSheet(QString(
            "QAbstractItemView {"
            "  background-color: %1;"
            "  border: 1px solid %2;"
            "  border-radius: 10px;"
            "  padding: 4px;"
            "  color: %3;"
            "  outline: none;"
            "  font-size: 13px;"
            "}"
            "QAbstractItemView::item {"
            "  min-height: 28px;"
            "  padding: 4px 10px;"
            "  border-radius: 6px;"
            "  color: %3;"
            "}"
            "QAbstractItemView::item:hover {"
            "  background-color: %4;"
            "  color: %3;"
            "}"
            "QAbstractItemView::item:selected {"
            "  background-color: #16A34A;"
            "  color: #FFFFFF;"
            "}"
        ).arg(
            isDark ? "#222228" : "#FFFFFF",
            isDark ? "#383842" : "#D6DBE2",
            isDark ? "#F4F4F5" : "#111827",
            isDark ? "#2E2E36" : "#F3F4F6"
        ));
    }

    QComboBox::showPopup();

    if (view() && view()->window()) {
        applyTitleBarTheme(view()->window()->winId(), isDark);
    }
}

// ============================================================================
// 4. InlineFlowLayout Implementation (Responsive Vocabulary Tag Grid)
// ============================================================================
InlineFlowLayout::InlineFlowLayout(QWidget* parent, int margin, int hSpacing, int vSpacing)
    : QLayout(parent), hSpace_(hSpacing), vSpace_(vSpacing) {
    setContentsMargins(margin, margin, margin, margin);
}

InlineFlowLayout::~InlineFlowLayout() {
    while (QLayoutItem* item = takeAt(0)) {
        delete item;
    }
}

void InlineFlowLayout::addItem(QLayoutItem* item) {
    itemList_.push_back(item);
}

QLayoutItem* InlineFlowLayout::itemAt(int index) const {
    if (index < 0 || index >= static_cast<int>(itemList_.size())) return nullptr;
    return itemList_[static_cast<size_t>(index)];
}

QLayoutItem* InlineFlowLayout::takeAt(int index) {
    if (index < 0 || index >= static_cast<int>(itemList_.size())) return nullptr;
    QLayoutItem* item = itemList_[static_cast<size_t>(index)];
    itemList_.erase(itemList_.begin() + index);
    return item;
}

int InlineFlowLayout::heightForWidth(int width) const {
    return doLayout(QRect(0, 0, width, 0), true);
}

void InlineFlowLayout::setGeometry(const QRect& rect) {
    QLayout::setGeometry(rect);
    doLayout(rect, false);
}

QSize InlineFlowLayout::sizeHint() const {
    return minimumSize();
}

QSize InlineFlowLayout::minimumSize() const {
    QSize size;
    for (const QLayoutItem* item : itemList_) {
        size = size.expandedTo(item->minimumSize());
    }
    const QMargins m = contentsMargins();
    size += QSize(m.left() + m.right(), m.top() + m.bottom());
    return size;
}

int InlineFlowLayout::doLayout(const QRect& rect, bool testOnly) const {
    const QMargins m = contentsMargins();
    const QRect effectiveRect = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
    int x = effectiveRect.x();
    int y = effectiveRect.y();
    int lineHeight = 0;

    for (QLayoutItem* item : itemList_) {
        const QSize hint = item->sizeHint();
        int nextX = x + hint.width() + hSpace_;
        if (nextX - hSpace_ > effectiveRect.right() && lineHeight > 0) {
            x = effectiveRect.x();
            y = y + lineHeight + vSpace_;
            nextX = x + hint.width() + hSpace_;
            lineHeight = 0;
        }
        if (!testOnly) {
            item->setGeometry(QRect(QPoint(x, y), hint));
        }
        x = nextX;
        lineHeight = std::max(lineHeight, hint.height());
    }
    return y + lineHeight - rect.y() + m.bottom();
}

// ============================================================================
// 5. ThemePreviewCard Implementation
// ============================================================================
ThemePreviewCard::ThemePreviewCard(ThemeMode mode, const QString& label, QWidget* parent)
    : QWidget(parent), mode_(mode), label_(label) {
    setFixedSize(144, 112);
    setCursor(Qt::PointingHandCursor);
}

void ThemePreviewCard::setSelected(bool s) {
    if (selected_ != s) {
        selected_ = s;
        update();
    }
}

void ThemePreviewCard::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit clicked();
    }
    QWidget::mousePressEvent(event);
}

void ThemePreviewCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    QRect previewRect(4, 4, width() - 8, 74);
    QPainterPath path;
    path.addRoundedRect(previewRect, 9, 9);

    if (mode_ == ThemeMode::Light) {
        p.fillPath(path, QColor(245, 246, 248));
        p.setPen(QColor(226, 229, 235));
        p.drawPath(path);

        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 95, 86));  p.drawEllipse(13, 13, 6, 6);
        p.setBrush(QColor(255, 189, 46)); p.drawEllipse(23, 13, 6, 6);
        p.setBrush(QColor(39, 201, 63));  p.drawEllipse(33, 13, 6, 6);

        p.setBrush(QColor(255, 255, 255));
        p.drawRoundedRect(13, 26, 40, 42, 4, 4);
        p.drawRoundedRect(59, 26, 68, 42, 4, 4);
        p.setBrush(QColor(209, 213, 219));
        p.drawRoundedRect(66, 34, 42, 5, 2.5, 2.5);
        p.drawRoundedRect(66, 44, 52, 5, 2.5, 2.5);
    } else if (mode_ == ThemeMode::Dark) {
        p.fillPath(path, QColor(22, 22, 26));
        p.setPen(QColor(46, 46, 54));
        p.drawPath(path);

        p.setPen(Qt::NoPen);
        p.setBrush(QColor(239, 68, 68));  p.drawEllipse(13, 13, 6, 6);
        p.setBrush(QColor(234, 179, 8));  p.drawEllipse(23, 13, 6, 6);
        p.setBrush(QColor(34, 197, 94));  p.drawEllipse(33, 13, 6, 6);

        p.setBrush(QColor(32, 32, 38));
        p.drawRoundedRect(13, 26, 40, 42, 4, 4);
        p.drawRoundedRect(59, 26, 68, 42, 4, 4);
        p.setBrush(QColor(72, 72, 82));
        p.drawRoundedRect(66, 34, 42, 5, 2.5, 2.5);
        p.drawRoundedRect(66, 44, 52, 5, 2.5, 2.5);
    } else {
        p.fillPath(path, QColor(245, 246, 248));
        p.save();
        p.setClipPath(path);
        QPainterPath darkHalf;
        darkHalf.moveTo(previewRect.topLeft());
        darkHalf.lineTo(previewRect.bottomRight());
        darkHalf.lineTo(previewRect.bottomLeft());
        darkHalf.closeSubpath();
        p.fillPath(darkHalf, QColor(22, 22, 26));
        p.restore();

        p.setPen(QColor(209, 213, 219));
        p.drawPath(path);

        p.setPen(Qt::NoPen);
        p.setBrush(QColor(239, 68, 68)); p.drawEllipse(13, 13, 6, 6);
        p.setBrush(QColor(234, 179, 8)); p.drawEllipse(23, 13, 6, 6);
        p.setBrush(QColor(34, 197, 94)); p.drawEllipse(33, 13, 6, 6);
    }

    if (selected_) {
        p.setPen(QPen(QColor(34, 197, 94), 2.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(previewRect.adjusted(-1, -1, 1, 1), 10, 10);
    }

    const bool isDark = isAncestorDarkTheme(this);
    QColor labelColor = selected_
        ? (isDark ? QColor(74, 222, 128) : QColor(22, 163, 74))
        : (isDark ? QColor(228, 228, 231) : QColor(31, 41, 55));
    p.setPen(labelColor);
    QFont font = p.font();
    font.setPointSize(11);
    font.setWeight(selected_ ? QFont::DemiBold : QFont::Medium);
    p.setFont(font);
    p.drawText(QRect(0, 86, width(), 22), Qt::AlignCenter, label_);
}

// ============================================================================
// 6. SettingsDialog Implementation
// ============================================================================
SettingsDialog::SettingsDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Inline Settings"));
    resize(880, 640);
    setMinimumSize(780, 560);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);

    setupUi();
    loadFromConfig();

    refreshTimer_ = new QTimer(this);
    connect(refreshTimer_, &QTimer::timeout, this, &SettingsDialog::refreshPermissions);
    refreshTimer_->start(1500);
}

void SettingsDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    applyTitleBarTheme(winId(), isDarkTheme_);
}

void SettingsDialog::applyStatusBadgeStyle(QLabel* label, BadgeTone tone) {
    if (!label) return;
    QString bg;
    QString fg;
    switch (tone) {
        case BadgeTone::Success:
            bg = isDarkTheme_ ? "#143524" : "#DCFCE7";
            fg = isDarkTheme_ ? "#86EFAC" : "#166534";
            break;
        case BadgeTone::Info:
            bg = isDarkTheme_ ? "#1B2E4B" : "#DBEAFE";
            fg = isDarkTheme_ ? "#93C5FD" : "#1E40AF";
            break;
        case BadgeTone::Danger:
            bg = isDarkTheme_ ? "#3F1D20" : "#FEE2E2";
            fg = isDarkTheme_ ? "#FCA5A5" : "#991B1B";
            break;
        case BadgeTone::Neutral:
        default:
            bg = isDarkTheme_ ? "#27272D" : "#F3F4F6";
            fg = isDarkTheme_ ? "#D4D4D8" : "#374151";
            break;
    }
    label->setStyleSheet(QString(
        "background-color: %1; color: %2; font-size: 11px; font-weight: 600; "
        "border-radius: 6px; padding: 4px 9px;"
    ).arg(bg, fg));
}

void SettingsDialog::refreshDynamicBadgeStyles() {
    applyStatusBadgeStyle(engineArchBadge_, BadgeTone::Success);
    applyStatusBadgeStyle(slangProtectedBadge_, BadgeTone::Success);
    applyStatusBadgeStyle(llmStatusBadge_, llmStatusTone_);
    applyStatusBadgeStyle(predictorHealthBadge_, llmStatusTone_);
    applyStatusBadgeStyle(llmLatencyBadge_, BadgeTone::Info);
    applyStatusBadgeStyle(dictCountBadge_, BadgeTone::Info);
    if (statusInfoInitialized_) {
        applyStatusBadgeStyle(engineStatusBadge_, hookRunning_ ? BadgeTone::Success : BadgeTone::Danger);
    } else {
        applyStatusBadgeStyle(engineStatusBadge_, BadgeTone::Success);
    }
    applyStatusBadgeStyle(axStatusBadge_, axGranted_ ? BadgeTone::Success : BadgeTone::Danger);
    applyStatusBadgeStyle(imStatusBadge_, imGranted_ ? BadgeTone::Success : BadgeTone::Danger);
    applyStatusBadgeStyle(vocabCountBadge_, BadgeTone::Neutral);
    applyStatusBadgeStyle(conflictBadge_, systemAutocorrectIsOn() ? BadgeTone::Info : BadgeTone::Success);
    applyStatusBadgeStyle(excludedSummaryBadge_, BadgeTone::Neutral);
}

void SettingsDialog::applyTheme(ThemePreviewCard::ThemeMode mode) {
    currentTheme_ = mode;
    bool isDark = (mode == ThemePreviewCard::ThemeMode::Dark);
    if (mode == ThemePreviewCard::ThemeMode::System) {
        isDark = isAppsThemeDark();
    }
    isDarkTheme_ = isDark;

    if (systemThemeCard_) systemThemeCard_->setSelected(mode == ThemePreviewCard::ThemeMode::System);
    if (lightThemeCard_)  lightThemeCard_->setSelected(mode == ThemePreviewCard::ThemeMode::Light);
    if (darkThemeCard_)   darkThemeCard_->setSelected(mode == ThemePreviewCard::ThemeMode::Dark);

    if (testAttribute(Qt::WA_WState_Created)) {
        applyTitleBarTheme(winId(), isDark);
    }

    // Refined Apple-inspired neutral palette (crisp depth in Light Mode, balanced charcoal in Dark Mode)
    const QString mainBg        = isDark ? "#141416" : "#F5F6F8";
    const QString sidebarBg     = isDark ? "#1B1B1F" : "#EFEFF2";
    const QString sidebarBorder = isDark ? "#2A2A30" : "#E2E4E9";
    const QString searchBg      = isDark ? "#24242A" : "#FFFFFF";
    const QString searchBorder  = isDark ? "#33333C" : "#D9DDE4";
    const QString cardBg        = isDark ? "#1E1E22" : "#FFFFFF";
    const QString cardBorder    = isDark ? "#2C2C33" : "#E4E7EC";
    const QString textColor     = isDark ? "#F4F4F5" : "#111827";
    const QString subtextColor  = isDark ? "#9CA3AF" : "#5C6470";
    const QString dividerColor  = isDark ? "#2A2A30" : "#EEF0F4";
    const QString inputBg       = isDark ? "#161619" : "#FFFFFF";
    const QString inputBorder   = isDark ? "#33333C" : "#D6DBE2";
    const QString btnBg         = isDark ? "#26262C" : "#FFFFFF";
    const QString btnBorder     = isDark ? "#3A3A44" : "#D5D9E0";
    const QString btnHover      = isDark ? "#303038" : "#F3F4F6";
    const QString itemHover     = isDark ? "#24242B" : "#E5E7EB";
    const QString itemSelected  = isDark ? "#2B2B33" : "#FFFFFF";
    const QString scrollHandle  = isDark ? "rgba(255, 255, 255, 0.22)" : "rgba(17, 24, 39, 0.18)";
    const QString scrollHover   = isDark ? "rgba(255, 255, 255, 0.36)" : "rgba(17, 24, 39, 0.32)";
    const QString chipBg        = isDark ? "#25252B" : "#F3F4F6";
    const QString chipBorder    = isDark ? "#363640" : "#E2E5EB";
    const QString chipHover     = isDark ? "#2E2E36" : "#EAECEF";
    const QString tableHeaderBg = isDark ? "#1A1A1F" : "#F9FAFB";
    const QString pillInactive  = isDark ? "#232329" : "#FFFFFF";
    const QString pillActiveBg  = isDark ? "#143524" : "#DCFCE7";
    const QString pillActiveFg  = isDark ? "#86EFAC" : "#166534";

    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(mainBg));
    pal.setColor(QPalette::WindowText, QColor(textColor));
    pal.setColor(QPalette::Base, QColor(inputBg));
    pal.setColor(QPalette::AlternateBase, QColor(cardBg));
    pal.setColor(QPalette::Text, QColor(textColor));
    pal.setColor(QPalette::Button, QColor(btnBg));
    pal.setColor(QPalette::ButtonText, QColor(textColor));
    pal.setColor(QPalette::PlaceholderText, QColor(subtextColor));
    setPalette(pal);

    QString qss;
    qss += QString(
        "SettingsDialog, QStackedWidget#pageStack, QScrollArea#pageScrollArea, QWidget#pageContentWidget, QWidget#pageScrollViewport {"
        "  background-color: %1;"
        "  color: %2;"
        "}"
        "#sidebarContainer {"
        "  background-color: %3;"
        "  border-right: 1px solid %4;"
        "}"
        "#sidebarBrandTitle {"
        "  font-size: 15px;"
        "  font-weight: 700;"
        "  color: %2;"
        "  letter-spacing: -0.2px;"
        "}"
        "#sidebarVersionPill {"
        "  background-color: %5;"
        "  border: 1px solid %6;"
        "  border-radius: 5px;"
        "  padding: 1px 6px;"
        "  font-size: 10px;"
        "  font-weight: 600;"
        "  color: %7;"
        "}"
        "#searchEdit {"
        "  background-color: %5;"
        "  border: 1px solid %6;"
        "  border-radius: 8px;"
        "  padding: 6px 10px;"
        "  font-size: 13px;"
        "  color: %2;"
        "}"
        "#searchEdit:focus {"
        "  border: 1.5px solid #22C55E;"
        "}"
    ).arg(mainBg, textColor, sidebarBg, sidebarBorder, searchBg, searchBorder, subtextColor);

    qss += QString(
        "#settingCard {"
        "  background-color: %1;"
        "  border: 1px solid %2;"
        "  border-radius: 12px;"
        "}"
        "#settingRowTitle {"
        "  font-size: 13.5px;"
        "  font-weight: 600;"
        "  color: %3;"
        "}"
        "#settingRowSubtitle {"
        "  font-size: 12px;"
        "  font-weight: 400;"
        "  color: %4;"
        "}"
        "#settingRowDivider {"
        "  background-color: %5;"
        "  height: 1px;"
        "  border: none;"
        "}"
        "#statNumber {"
        "  font-size: 24px;"
        "  font-weight: 700;"
        "  color: %3;"
        "}"
        "#pageHeader {"
        "  font-size: 22px;"
        "  font-weight: 700;"
        "  color: %3;"
        "  letter-spacing: -0.3px;"
        "}"
        "#pageSubtitle {"
        "  font-size: 12.5px;"
        "  font-weight: 400;"
        "  color: %4;"
        "}"
        "#sectionHeader {"
        "  font-size: 11px;"
        "  font-weight: 700;"
        "  color: %4;"
        "  letter-spacing: 0.06em;"
        "  padding-left: 2px;"
        "}"
    ).arg(cardBg, cardBorder, textColor, subtextColor, dividerColor);

    qss += QString(
        "QScrollArea {"
        "  border: none;"
        "  background-color: transparent;"
        "}"
        "QScrollArea#pageScrollArea, QScrollArea#pageScrollArea > QWidget, QScrollArea#pageScrollArea > QWidget > QWidget {"
        "  background-color: %1;"
        "}"
        "QScrollBar:vertical {"
        "  background: transparent;"
        "  width: 8px;"
        "  margin: 4px 2px 4px 2px;"
        "  border: none;"
        "}"
        "QScrollBar::handle:vertical {"
        "  background: %2;"
        "  min-height: 36px;"
        "  border-radius: 4px;"
        "  border: none;"
        "}"
        "QScrollBar::handle:vertical:hover {"
        "  background: %3;"
        "}"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,"
        "QScrollBar::up-arrow:vertical, QScrollBar::down-arrow:vertical,"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {"
        "  height: 0px;"
        "  width: 0px;"
        "  background: transparent;"
        "  border: none;"
        "}"
        "QScrollBar:horizontal {"
        "  background: transparent;"
        "  height: 8px;"
        "  margin: 2px 4px 2px 4px;"
        "  border: none;"
        "}"
        "QScrollBar::handle:horizontal {"
        "  background: %2;"
        "  min-width: 36px;"
        "  border-radius: 4px;"
        "  border: none;"
        "}"
        "QScrollBar::handle:horizontal:hover {"
        "  background: %3;"
        "}"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal,"
        "QScrollBar::left-arrow:horizontal, QScrollBar::right-arrow:horizontal,"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {"
        "  height: 0px;"
        "  width: 0px;"
        "  background: transparent;"
        "  border: none;"
        "}"
    ).arg(mainBg, scrollHandle, scrollHover);

    qss += QString(
        "QLineEdit, QPlainTextEdit {"
        "  background-color: %1;"
        "  border: 1px solid %2;"
        "  border-radius: 8px;"
        "  padding: 7px 11px;"
        "  font-size: 13px;"
        "  color: %3;"
        "}"
        "QLineEdit:focus, QPlainTextEdit:focus {"
        "  border: 1.5px solid #22C55E;"
        "}"
        "QPushButton {"
        "  background-color: %4;"
        "  border: 1px solid %5;"
        "  border-radius: 8px;"
        "  padding: 6px 14px;"
        "  font-size: 12.5px;"
        "  font-weight: 600;"
        "  color: %3;"
        "}"
        "QPushButton:hover {"
        "  background-color: %6;"
        "}"
        "QPushButton#dangerBtn {"
        "  color: #DC2626;"
        "}"
        "QPushButton#primaryBtn {"
        "  background-color: #16A34A;"
        "  border: 1px solid #15803D;"
        "  color: #FFFFFF;"
        "}"
        "QPushButton#primaryBtn:hover {"
        "  background-color: #15803D;"
        "}"
        "QPushButton#subtleLinkBtn {"
        "  background-color: transparent;"
        "  border: none;"
        "  color: %7;"
        "  font-size: 12px;"
        "  font-weight: 600;"
        "  padding: 4px 6px;"
        "}"
        "QPushButton#subtleLinkBtn:hover {"
        "  color: %3;"
        "}"
    ).arg(inputBg, inputBorder, textColor, btnBg, btnBorder, btnHover, subtextColor);

    qss += QString(
        "QListWidget {"
        "  background-color: transparent;"
        "  border: none;"
        "  outline: none;"
        "}"
        "QListWidget::item {"
        "  padding: 7px 10px;"
        "  border-radius: 8px;"
        "  margin: 1px 2px;"
        "  font-size: 13px;"
        "  color: %1;"
        "  font-weight: 500;"
        "}"
        "QListWidget::item:hover {"
        "  background-color: %2;"
        "  color: %3;"
        "}"
        "QListWidget::item:selected {"
        "  background-color: %4;"
        "  color: %3;"
        "  font-weight: 600;"
        "}"
        "#vocabChip {"
        "  background-color: %5;"
        "  border: 1px solid %6;"
        "  border-radius: 14px;"
        "}"
        "#vocabChip:hover {"
        "  background-color: %7;"
        "}"
        "#vocabChipLabel {"
        "  font-size: 12.5px;"
        "  font-weight: 500;"
        "  color: %3;"
        "  background: transparent;"
        "}"
        "#vocabChipRemoveBtn {"
        "  background: transparent;"
        "  border: none;"
        "  border-radius: 8px;"
        "  color: %1;"
        "  font-size: 13px;"
        "  font-weight: 700;"
        "  padding: 0px;"
        "}"
        "#vocabChipRemoveBtn:hover {"
        "  background-color: %6;"
        "  color: %3;"
        "}"
    ).arg(subtextColor, itemHover, textColor, itemSelected, chipBg, chipBorder, chipHover);

    qss += QString(
        "#appTableHeader {"
        "  background-color: %1;"
        "  border-bottom: 1px solid %2;"
        "  border-top-left-radius: 11px;"
        "  border-top-right-radius: 11px;"
        "}"
        "#appTableColLabel {"
        "  font-size: 11px;"
        "  font-weight: 700;"
        "  color: %3;"
        "  letter-spacing: 0.04em;"
        "  background: transparent;"
        "}"
        "#appRowBundleId {"
        "  font-size: 11px;"
        "  color: %3;"
        "  font-family: 'Cascadia Mono', Consolas, Menlo, Monaco, monospace;"
        "}"
        "QPushButton#filterPill {"
        "  background-color: %4;"
        "  border: 1px solid %2;"
        "  border-radius: 10px;"
        "  min-height: 22px;"
        "  padding: 2px 11px;"
        "  font-size: 12px;"
        "  font-weight: 600;"
        "  color: %3;"
        "}"
        "QPushButton#filterPill:hover {"
        "  color: %5;"
        "}"
        "QPushButton#filterPillActive {"
        "  background-color: %6;"
        "  border: 1px solid %7;"
        "  border-radius: 10px;"
        "  min-height: 22px;"
        "  padding: 2px 11px;"
        "  font-size: 12px;"
        "  font-weight: 700;"
        "  color: %7;"
        "}"
    ).arg(tableHeaderBg, cardBorder, subtextColor, pillInactive, textColor, pillActiveBg, pillActiveFg);

    setStyleSheet(qss);

    if (sidebarLogoLabel_) {
        sidebarLogoLabel_->setPixmap(renderInlineLogoPixmap(26, isDarkTheme_));
    }
    if (typingEngineLogoLabel_) {
        typingEngineLogoLabel_->setPixmap(renderInlineLogoPixmap(30, isDarkTheme_));
    }

    refreshDynamicBadgeStyles();
    buildSidebar();
    updateAppFilterButtonStates();

    for (auto* child : findChildren<QWidget*>()) {
        child->update();
    }
    update();
}

void SettingsDialog::setupUi() {
    auto* mainLayout = new QHBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    // ==========================================
    // Left Sidebar Pane
    // ==========================================
    auto* sidebarContainer = new QWidget(this);
    sidebarContainer->setObjectName("sidebarContainer");
    sidebarContainer->setFixedWidth(238);
    auto* sidebarLayout = new QVBoxLayout(sidebarContainer);
    sidebarLayout->setContentsMargins(12, 16, 12, 14);
    sidebarLayout->setSpacing(10);

    // Inline Brand Logo Header
    auto* brandRow = new QHBoxLayout();
    brandRow->setContentsMargins(4, 0, 4, 2);
    brandRow->setSpacing(9);

    sidebarLogoLabel_ = new QLabel(sidebarContainer);
    sidebarLogoLabel_->setFixedSize(26, 26);
    sidebarLogoLabel_->setPixmap(renderInlineLogoPixmap(26, false));
    brandRow->addWidget(sidebarLogoLabel_);

    auto* brandTitle = new QLabel(tr("Inline"), sidebarContainer);
    brandTitle->setObjectName("sidebarBrandTitle");
    brandRow->addWidget(brandTitle);

    brandRow->addStretch();

    auto* verPill = new QLabel(QString("v" INLINE_VERSION), sidebarContainer);
    verPill->setObjectName("sidebarVersionPill");
    brandRow->addWidget(verPill);

    sidebarLayout->addLayout(brandRow);

    // Search bar
    searchEdit_ = new QLineEdit(sidebarContainer);
    searchEdit_->setObjectName("searchEdit");
    searchEdit_->setPlaceholderText(tr("Search settings..."));
    connect(searchEdit_, &QLineEdit::textChanged, this, &SettingsDialog::onSearchFilterChanged);
    sidebarLayout->addWidget(searchEdit_);

    // Sidebar navigation list
    sidebarList_ = new QListWidget(sidebarContainer);
    sidebarList_->setIconSize(QSize(16, 16));
    sidebarList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    buildSidebar();
    connect(sidebarList_, &QListWidget::currentRowChanged, this, &SettingsDialog::onSidebarItemChanged);
    sidebarLayout->addWidget(sidebarList_, 1);

    // Footer caption at bottom of sidebar
    auto* versionLabel = new QLabel(tr("Inline %1 \u2022 v%2").arg(ptext::kPlatform, INLINE_VERSION), sidebarContainer);
    versionLabel->setStyleSheet("font-size: 11px; color: #9CA3AF; padding: 2px 6px; font-weight: 500;");
    sidebarLayout->addWidget(versionLabel);

    mainLayout->addWidget(sidebarContainer);

    // ==========================================
    // Right Content Area (Stacked Pages)
    // ==========================================
    pageStack_ = new QStackedWidget(this);
    pageStack_->setObjectName("pageStack");
    pageStack_->addWidget(createGeneralPage());        // 0
    pageStack_->addWidget(createTypingEnginePage());   // 1 (Typing Engine)
    pageStack_->addWidget(createGhostTextPage());      // 2
    pageStack_->addWidget(createAppearancePage());     // 3
    pageStack_->addWidget(createVocabularyPage());     // 4
    pageStack_->addWidget(createExcludedAppsPage());   // 5
    pageStack_->addWidget(createPlaygroundPage());     // 6
    pageStack_->addWidget(createPermissionsPage());    // 7
    pageStack_->addWidget(createShortcutsPage());      // 8

    mainLayout->addWidget(pageStack_, 1);
    sidebarList_->setCurrentRow(1);
}

// Sidebar rows in order; -1 marks a section heading. Page numbers are fixed, so new pages can go anywhere.
static constexpr int kRowToPage[] = {-1, 0, 1, 2, 3, -1, 4, 8, 5, -1, 6, 7};

static int sidebarRowForPage(int page) {
    for (int row = 0; row < static_cast<int>(std::size(kRowToPage)); ++row) if (kRowToPage[row] == page) return row;
    return -1;
}

bool SettingsDialog::pageMatchesSearch(int page, const QString& query) const {
    if (!pageStack_ || page < 0 || page >= pageStack_->count()) return false;
    // Search what is actually written on the page, so every setting can be found by its own name or description.
    for (const QLabel* label : pageStack_->widget(page)->findChildren<QLabel*>()) {
        const QString name = label->objectName();
        const bool isText = name == "settingRowTitle" || name == "settingRowSubtitle" || name == "pageHeader" ||
                            name == "pageSubtitle" || name == "sectionHeader";
        if (isText && label->text().contains(query, Qt::CaseInsensitive)) return true;
    }
    return false;
}

void SettingsDialog::buildSidebar() {
    int prevRow = sidebarList_ ? sidebarList_->currentRow() : 1;
    if (prevRow < 0) prevRow = 1;
    QSignalBlocker blocker(sidebarList_);
    sidebarList_->clear();

    struct NavItem {
        IconType icon;
        QString title;
        bool isHeader;
    };

    const std::vector<NavItem> items = {
        {IconType::Gear,      tr("ESSENTIALS"), true},
        {IconType::Gear,      tr("General"), false},
        {IconType::Bolt,      tr("Typing Engine"), false},
        {IconType::GhostText, tr("Ghost Text (Beta)"), false},
        {IconType::Display,   tr("Appearance"), false},
        {IconType::Book,      tr("CUSTOMIZATION"), true},
        {IconType::Book,      tr("Vocabulary & Slang"), false},
        {IconType::TextCase,  tr("Text Shortcuts"), false},
        {IconType::Shield,    tr("Excluded Apps"), false},
        {IconType::Terminal,  tr("UTILITIES"), true},
        {IconType::Terminal,  tr("Playground"), false},
        {IconType::Lock,      tr("Permissions & Health"), false}
    };

    const QColor iconCol       = isDarkTheme_ ? QColor(161, 161, 170) : QColor(82, 92, 106);
    const QColor activeIconCol = isDarkTheme_ ? QColor(74, 222, 128)  : QColor(22, 163, 74);

    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const auto& item = items[static_cast<size_t>(i)];
        auto* listItem = new QListWidgetItem(sidebarList_);
        if (item.isHeader) {
            listItem->setText(item.title);
            listItem->setFlags(Qt::NoItemFlags);
            QFont f = listItem->font();
            f.setPointSize(9);
            f.setWeight(QFont::Bold);
            listItem->setFont(f);
            listItem->setForeground(isDarkTheme_ ? QColor(113, 113, 122) : QColor(107, 114, 128));
            listItem->setSizeHint(QSize(204, 26));
        } else {
            listItem->setText(item.title);
            listItem->setIcon(renderVectorIcon(item.icon, i == prevRow ? activeIconCol : iconCol, 16));
            listItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            listItem->setSizeHint(QSize(204, 34));
        }
        sidebarList_->addItem(listItem);
    }
    sidebarList_->setCurrentRow(prevRow);
}

void SettingsDialog::setPage(int index) {
    if (!pageStack_) return;
    pageStack_->setCurrentIndex(index);
    if (sidebarList_) {
        const int row = sidebarRowForPage(index);
        if (row >= 0) {
            QSignalBlocker b(sidebarList_);
            sidebarList_->setCurrentRow(row);
            buildSidebar();
        }
    }
}

void SettingsDialog::onSidebarItemChanged(int index) {
    if (index < 0 || index >= static_cast<int>(std::size(kRowToPage)) || kRowToPage[index] < 0) return;
    const int targetPage = kRowToPage[index];

    pageStack_->setCurrentIndex(targetPage);
    buildSidebar();
    if (searchEdit_ && !searchEdit_->text().isEmpty()) onSearchFilterChanged(searchEdit_->text());
}

void SettingsDialog::onSearchFilterChanged(const QString& query) {
    QString q = query.trimmed().toLower();
    int firstMatch = -1;
    for (int i = 0; i < sidebarList_->count(); ++i) {
        auto* item = sidebarList_->item(i);
        if (item->flags() == Qt::NoItemFlags) {
            item->setHidden(!q.isEmpty());
            continue;
        }
        const bool match = q.isEmpty() || item->text().toLower().contains(q) || pageMatchesSearch(kRowToPage[i], q);
        item->setHidden(!match);
        if (match && firstMatch < 0) firstMatch = i;
    }
    if (!q.isEmpty() && firstMatch >= 0 && sidebarList_->currentItem() && sidebarList_->currentItem()->isHidden()) {
        QSignalBlocker b(sidebarList_); // show the best page at once, keeping focus in the search box
        sidebarList_->setCurrentRow(firstMatch);
        pageStack_->setCurrentIndex(kRowToPage[firstMatch]);
    }
}

static QScrollArea* wrapInPageScrollArea(QWidget* content) {
    auto* scroll = new QScrollArea();
    scroll->setObjectName("pageScrollArea");
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    if (scroll->viewport()) {
        scroll->viewport()->setObjectName("pageScrollViewport");
    }
    content->setObjectName("pageContentWidget");
    content->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    scroll->setWidget(content);
    return scroll;
}

QWidget* SettingsDialog::createSettingCard() {
    auto* card = new QWidget(this);
    card->setObjectName("settingCard");
    card->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    return card;
}

QWidget* SettingsDialog::createSettingRow(IconType icon, const QString& title, const QString& subtitle, QWidget* controlWidget, bool isLast) {
    auto* row = new QWidget();
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(16, 13, 16, 13);
    rowLayout->setSpacing(13);

    rowLayout->addWidget(createIconBadge(icon));

    auto* textLayout = new QVBoxLayout();
    textLayout->setSpacing(2);
    auto* titleLabel = new QLabel(title, row);
    titleLabel->setObjectName("settingRowTitle");
    titleLabel->setWordWrap(true);
    titleLabel->setMinimumWidth(0);
    titleLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    textLayout->addWidget(titleLabel);

    if (!subtitle.isEmpty()) {
        auto* subLabel = new QLabel(subtitle, row);
        subLabel->setObjectName("settingRowSubtitle");
        subLabel->setWordWrap(true);
        subLabel->setMinimumWidth(0);
        subLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        textLayout->addWidget(subLabel);
    }
    rowLayout->addLayout(textLayout, 1);

    if (controlWidget) {
        rowLayout->addWidget(controlWidget, 0, Qt::AlignRight | Qt::AlignVCenter);
    }

    if (!isLast) {
        auto* container = new QWidget();
        auto* containerLayout = new QVBoxLayout(container);
        containerLayout->setContentsMargins(0, 0, 0, 0);
        containerLayout->setSpacing(0);
        containerLayout->addWidget(row);

        auto* dividerWrap = new QWidget(container);
        auto* divLayout = new QHBoxLayout(dividerWrap);
        divLayout->setContentsMargins(16, 0, 16, 0);
        auto* divider = new QFrame(dividerWrap);
        divider->setObjectName("settingRowDivider");
        divider->setFrameShape(QFrame::HLine);
        divider->setFrameShadow(QFrame::Plain);
        divLayout->addWidget(divider);
        containerLayout->addWidget(dividerWrap);
        return container;
    }

    return row;
}

// ============================================================================
// Page 0: General
// ============================================================================
QWidget* SettingsDialog::createGeneralPage() {
    auto* content = new QWidget();
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(28, 26, 28, 28);
    layout->setSpacing(16);

    auto* header = new QLabel(tr("General"), content);
    header->setObjectName("pageHeader");
    layout->addWidget(header);

    auto* statsCard = createSettingCard();
    auto* statsRow = new QHBoxLayout(statsCard);
    statsRow->setContentsMargins(18, 14, 18, 14);
    auto addStat = [&](const QString& caption) {
        auto* column = new QVBoxLayout();
        column->setSpacing(1);
        auto* number = new QLabel("0", statsCard);
        number->setObjectName("statNumber");
        auto* label = new QLabel(caption, statsCard);
        label->setObjectName("settingRowSubtitle");
        column->addWidget(number);
        column->addWidget(label);
        statsRow->addLayout(column, 1);
        return number;
    };
    statTodayLabel_ = addStat(tr("Typos fixed today"));
    statWeekLabel_ = addStat(tr("Last 7 days"));
    statTotalLabel_ = addStat(tr("All time"));
    layout->addWidget(statsCard);

    auto* card1 = createSettingCard();
    auto* card1Layout = new QVBoxLayout(card1);
    card1Layout->setContentsMargins(0, 0, 0, 0);
    card1Layout->setSpacing(0);

    launchAtLoginToggle_ = new ToggleSwitch(card1);
    launchAtLoginToggle_->setChecked(true);
    connect(launchAtLoginToggle_, &QAbstractButton::toggled, this, &SettingsDialog::saveToConfig);
    card1Layout->addWidget(createSettingRow(IconType::Laptop, tr("Launch at login"), tr("Opens automatically in the %1 every time you start your %2.").arg(ptext::kTray, ptext::kDevice), launchAtLoginToggle_, false));

    languageCombo_ = new InlineComboBox(card1);
    languageCombo_->addItem("English (US)");
    languageCombo_->setMinimumWidth(180);
    card1Layout->addWidget(createSettingRow(IconType::Globe, tr("Language"), tr("Active autocorrection vocabulary rules and dictionary."), languageCombo_, true));
    layout->addWidget(card1);

    auto* card2 = createSettingCard();
    auto* card2Layout = new QVBoxLayout(card2);
    card2Layout->setContentsMargins(0, 0, 0, 0);
    card2Layout->setSpacing(0);

    masterEnabledToggle_ = new ToggleSwitch(card2);
    masterEnabledToggle_->setChecked(true);
    connect(masterEnabledToggle_, &QAbstractButton::toggled, this, &SettingsDialog::saveToConfig);
    card2Layout->addWidget(createSettingRow(IconType::Bolt, tr("Autocorrect Engine"), tr("Instantly fix typos and misspellings across all your %1 apps.").arg(ptext::kPlatform), masterEnabledToggle_, false));

    singleKeyUndoToggle_ = new ToggleSwitch(card2);
    singleKeyUndoToggle_->setChecked(true);
    connect(singleKeyUndoToggle_, &QAbstractButton::toggled, this, &SettingsDialog::saveToConfig);
    card2Layout->addWidget(createSettingRow(IconType::Undo, tr("Single-Key Undo on Backspace"), tr("Pressing Backspace right after a correction reverts the word back to your exact input."), singleKeyUndoToggle_, true));
    layout->addWidget(card2);

    auto* card3 = createSettingCard();
    auto* card3Layout = new QVBoxLayout(card3);
    card3Layout->setContentsMargins(0, 0, 0, 0);
    card3Layout->setSpacing(0);

    auto* walkthroughBtn = new QPushButton(tr("Open Guide"), card3);
    walkthroughBtn->setCursor(Qt::PointingHandCursor);
    connect(walkthroughBtn, &QPushButton::clicked, this, &SettingsDialog::openWizard);
    card3Layout->addWidget(createSettingRow(IconType::Book, tr("Setup Guide"), tr("Go through the short first-run setup again."), walkthroughBtn, false));

    auto* backup = new QWidget(card3);
    auto* backupRow = new QHBoxLayout(backup);
    backupRow->setContentsMargins(0, 0, 0, 0);
    backupRow->setSpacing(8);
    auto* exportBtn = new QPushButton(tr("Export..."), backup);
    auto* importBtn = new QPushButton(tr("Import..."), backup);
    for (QPushButton* b : {exportBtn, importBtn}) {
        b->setCursor(Qt::PointingHandCursor);
        backupRow->addWidget(b);
    }
    connect(exportBtn, &QPushButton::clicked, this, &SettingsDialog::onExportSettings);
    connect(importBtn, &QPushButton::clicked, this, &SettingsDialog::onImportSettings);
    card3Layout->addWidget(createSettingRow(IconType::Database, tr("Back Up Settings"), tr("Save your words, shortcuts and settings to a file, or load them on another computer."), backup, false));

    auto* feedbackBtn = new QPushButton(tr("Send feedback"), card3);
    feedbackBtn->setCursor(Qt::PointingHandCursor);
    connect(feedbackBtn, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl("https://github.com/LaxExe/Inline-MacOS-Win32Build/issues"));
    });
    card3Layout->addWidget(createSettingRow(IconType::Message, tr("Feedback"), tr("Send a bug report or feature idea directly to the person who maintains Inline."), feedbackBtn, true));
    layout->addWidget(card3);

    auto* removeCard = createSettingCard();
    auto* removeLayout = new QVBoxLayout(removeCard);
    removeLayout->setContentsMargins(0, 0, 0, 0);
    removeLayout->setSpacing(0);
    auto* deleteBtn = new QPushButton(tr("Delete Data..."), removeCard);
    auto* uninstallBtn = new QPushButton(tr("Uninstall..."), removeCard);
    for (QPushButton* b : {deleteBtn, uninstallBtn}) {
        b->setObjectName("dangerBtn");
        b->setCursor(Qt::PointingHandCursor);
    }
    connect(deleteBtn, &QPushButton::clicked, this, &SettingsDialog::onDeleteDataClicked);
    connect(uninstallBtn, &QPushButton::clicked, this, &SettingsDialog::onUninstallClicked);
    removeLayout->addWidget(createSettingRow(IconType::Shield, tr("Delete My Data"), tr("Erase your saved words, shortcuts, settings, statistics and logs, then start fresh."), deleteBtn, false));
    removeLayout->addWidget(createSettingRow(IconType::Laptop, tr("Uninstall Inline"), tr("Remove Inline from this %1. You choose whether to keep your words and settings.").arg(ptext::kDevice), uninstallBtn, true));
    layout->addWidget(removeCard);

    layout->addStretch();
    return wrapInPageScrollArea(content);
}

// ============================================================================
// Page 1: Typing Engine (Inline Logo + Global Shortcuts on Top)
// ============================================================================
QWidget* SettingsDialog::createTypingEnginePage() {
    auto* content = new QWidget();
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(28, 26, 28, 28);
    layout->setSpacing(15);

    // Header with Inline Brand Logo
    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(12);

    typingEngineLogoLabel_ = new QLabel(content);
    typingEngineLogoLabel_->setFixedSize(30, 30);
    typingEngineLogoLabel_->setPixmap(renderInlineLogoPixmap(30, false));
    headerRow->addWidget(typingEngineLogoLabel_, 0, Qt::AlignVCenter);

    auto* headerTextCol = new QVBoxLayout();
    headerTextCol->setSpacing(1);
    auto* header = new QLabel(tr("Typing Engine"), content);
    header->setObjectName("pageHeader");
    headerTextCol->addWidget(header);

    auto* headerSub = new QLabel(tr("Global shortcuts, confidence thresholds, and deterministic writing rules."), content);
    headerSub->setObjectName("pageSubtitle");
    headerTextCol->addWidget(headerSub);

    headerRow->addLayout(headerTextCol, 1);
    layout->addLayout(headerRow);

    // 1. GLOBAL SHORTCUTS (Promoted to the very top)
    auto* secShortcuts = new QLabel(tr("GLOBAL SHORTCUTS"), content);
    secShortcuts->setObjectName("sectionHeader");
    layout->addWidget(secShortcuts);

    auto* shortcutsCard = createSettingCard();
    auto* shortcutsCardLayout = new QVBoxLayout(shortcutsCard);
    shortcutsCardLayout->setContentsMargins(0, 0, 0, 0);
    shortcutsCardLayout->setSpacing(0);

    addWordHotkeyCombo_ = new InlineComboBox(shortcutsCard);
    for (int i = 0; i < ptext::kShortcutCount; ++i) {
        addWordHotkeyCombo_->addItem(ptext::longLabel(ptext::addWordShortcut(i)));
    }
    addWordHotkeyCombo_->setMinimumWidth(256);
    connect(addWordHotkeyCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        saveToConfig();
        rebuildVocabularyChips();
    });
    shortcutsCardLayout->addWidget(createSettingRow(
        IconType::Keyboard,
        tr("Add to Known Words Shortcut"),
        tr("Highlight any word in any app and press this shortcut to save it and revert the correction."),
        addWordHotkeyCombo_,
        true
    ));
    layout->addWidget(shortcutsCard);

    // 2. ENGINE ARCHITECTURE & SENSITIVITY
    auto* sec1 = new QLabel(tr("ENGINE ARCHITECTURE & SENSITIVITY"), content);
    sec1->setObjectName("sectionHeader");
    layout->addWidget(sec1);

    auto* card1 = createSettingCard();
    auto* card1Layout = new QVBoxLayout(card1);
    card1Layout->setContentsMargins(0, 0, 0, 0);
    card1Layout->setSpacing(0);

    engineArchBadge_ = new QLabel(tr("Active (< 2 µs)"), card1);
    card1Layout->addWidget(createSettingRow(
        IconType::Bolt,
        tr("Tier-1 Hybrid SymSpell + 243K Bigrams"),
        tr("Sub-microsecond deterministic typo correction with contextual n-gram probability."),
        engineArchBadge_,
        false
    ));

    sensitivityCombo_ = new InlineComboBox(card1);
    sensitivityCombo_->addItem(tr("Conservative"));
    sensitivityCombo_->addItem(tr("Balanced"));
    sensitivityCombo_->addItem(tr("Aggressive"));
    sensitivityCombo_->setMinimumWidth(180);
    connect(sensitivityCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SettingsDialog::saveToConfig);
    card1Layout->addWidget(createSettingRow(
        IconType::Gauge,
        tr("Correction Confidence"),
        tr("Determines how confident the bigram and frequency model must be before replacing text."),
        sensitivityCombo_,
        false
    ));

    editDistanceCombo_ = new InlineComboBox(card1);
    editDistanceCombo_->addItem(tr("1 letter mistake"));
    editDistanceCombo_->addItem(tr("2 letter mistakes"));
    editDistanceCombo_->setMinimumWidth(180);
    connect(editDistanceCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SettingsDialog::saveToConfig);
    card1Layout->addWidget(createSettingRow(
        IconType::Ruler,
        tr("Maximum Typo Distance"),
        tr("Allows correcting typos that are up to 1 or 2 letters apart from the target word."),
        editDistanceCombo_,
        true
    ));
    layout->addWidget(card1);

    // 3. TEXT TRANSFORMATION RULES
    auto* sec2 = new QLabel(tr("TEXT TRANSFORMATION RULES"), content);
    sec2->setObjectName("sectionHeader");
    layout->addWidget(sec2);

    auto* card2 = createSettingCard();
    auto* card2Layout = new QVBoxLayout(card2);
    card2Layout->setContentsMargins(0, 0, 0, 0);
    card2Layout->setSpacing(0);

    sentenceCorrectionToggle_ = new ToggleSwitch(card2);
    sentenceCorrectionToggle_->setChecked(true);
    connect(sentenceCorrectionToggle_, &QAbstractButton::toggled, this, &SettingsDialog::saveToConfig);
    card2Layout->addWidget(createSettingRow(
        IconType::TextCase,
        tr("Sentence & Proper Noun Capitalization"),
        tr("Capitalizes sentences, days, months, states, and countries while skipping domains like gmail.com."),
        sentenceCorrectionToggle_,
        false
    ));

    learnFromUndoToggle_ = new ToggleSwitch(card2);
    learnFromUndoToggle_->setChecked(true);
    connect(learnFromUndoToggle_, &QAbstractButton::toggled, this, &SettingsDialog::saveToConfig);
    card2Layout->addWidget(createSettingRow(IconType::Undo, tr("Learn From Your Undos"),
        tr("Undo the same correction twice and Inline saves your spelling as a known word."), learnFromUndoToggle_, false));

    runTogetherToggle_ = new ToggleSwitch(card2);
    runTogetherToggle_->setChecked(true);
    connect(runTogetherToggle_, &QAbstractButton::toggled, this, &SettingsDialog::saveToConfig);
    card2Layout->addWidget(createSettingRow(
        IconType::WordSplit,
        tr("Run-Together Word Splitting"),
        tr("Detects concatenated words (e.g. 'whenI', 'twowords') and cleanly adds spaces."),
        runTogetherToggle_,
        false
    ));

    slangProtectedBadge_ = new QLabel(tr("Protected"), card2);
    card2Layout->addWidget(createSettingRow(
        IconType::Tag,
        tr("Slang, Acronyms & Brands"),
        tr("Preserves acronyms (IBM, BMO), major brands (Ford, Cofactor), names, and short forms without corruption."),
        slangProtectedBadge_,
        true
    ));
    layout->addWidget(card2);

    layout->addStretch();
    return wrapInPageScrollArea(content);
}

// ============================================================================
// Page 2: Ghost Text
// ============================================================================
QWidget* SettingsDialog::createGhostTextPage() {
    auto* content = new QWidget();
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(28, 26, 28, 28);
    layout->setSpacing(15);

    auto* header = new QLabel(tr("Ghost Text (Beta)"), content);
    header->setObjectName("pageHeader");
    layout->addWidget(header);

    auto* betaNoticeCard = createSettingCard();
    auto* betaNoticeLayout = new QHBoxLayout(betaNoticeCard);
    betaNoticeLayout->setContentsMargins(16, 13, 16, 13);
    betaNoticeLayout->setSpacing(13);
    betaNoticeLayout->addWidget(createIconBadge(IconType::GhostText));

    auto* betaNoticeText = new QVBoxLayout();
    betaNoticeText->setSpacing(2);
    auto* betaNoticeTitle = new QLabel(tr("Beta Feature Under Testing"), betaNoticeCard);
    betaNoticeTitle->setObjectName("settingRowTitle");
    betaNoticeTitle->setWordWrap(true);
    betaNoticeTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    betaNoticeText->addWidget(betaNoticeTitle);

    auto* betaNoticeDesc = new QLabel(tr("Ghost Text predictive writing is currently an experimental beta feature under active testing and won't work on all Macs. It is disabled by default."), betaNoticeCard);
    betaNoticeDesc->setObjectName("settingRowSubtitle");
    betaNoticeDesc->setWordWrap(true);
    betaNoticeDesc->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    betaNoticeText->addWidget(betaNoticeDesc);

    betaNoticeLayout->addLayout(betaNoticeText, 1);
    layout->addWidget(betaNoticeCard);

    auto* sec1 = new QLabel(tr("PREDICTIVE CONTINUATIONS"), content);
    sec1->setObjectName("sectionHeader");
    layout->addWidget(sec1);

    auto* card1 = createSettingCard();
    auto* card1Layout = new QVBoxLayout(card1);
    card1Layout->setContentsMargins(0, 0, 0, 0);
    card1Layout->setSpacing(0);

    ghostEnabledToggle_ = new ToggleSwitch(card1);
    ghostEnabledToggle_->setChecked(false);
    connect(ghostEnabledToggle_, &QAbstractButton::toggled, this, &SettingsDialog::saveToConfig);
    card1Layout->addWidget(createSettingRow(IconType::GhostText, tr("Ghost Text Predictions (Beta)"), tr("Predicts the next words beside your cursor across native and browser apps. Experimental beta: it may not appear in every app on every %1.").arg(ptext::kDevice), ghostEnabledToggle_, false));

    acceptKeyCombo_ = new InlineComboBox(card1);
    acceptKeyCombo_->addItem(tr("Tab"));
    acceptKeyCombo_->addItem(tr("Right Arrow"));
    acceptKeyCombo_->setMinimumWidth(180);
    connect(acceptKeyCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SettingsDialog::saveToConfig);
    card1Layout->addWidget(createSettingRow(IconType::Keyboard, tr("Accept Prediction Key"), tr("Key used to insert the inline gray suggestion into your active text field."), acceptKeyCombo_, false));

    acceptModeCombo_ = new InlineComboBox(card1);
    acceptModeCombo_->addItem(tr("Whole suggestion"));
    acceptModeCombo_->addItem(tr("One word (Current word only)"));
    acceptModeCombo_->setMinimumWidth(235);
    connect(acceptModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SettingsDialog::saveToConfig);
    card1Layout->addWidget(createSettingRow(IconType::WordSplit, tr("Accept Granularity"), tr("Insert the full predicted phrase at once or only finish the active word when you hit Tab."), acceptModeCombo_, false));

    predictionLengthCombo_ = new InlineComboBox(card1);
    predictionLengthCombo_->addItem(tr("Short (1-2 words)"));
    predictionLengthCombo_->addItem(tr("Balanced (2-3 words)"));
    predictionLengthCombo_->addItem(tr("Long (up to 5 words)"));
    predictionLengthCombo_->addItem(tr("One word only (current word)"));
    predictionLengthCombo_->setMinimumWidth(245);
    connect(predictionLengthCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SettingsDialog::saveToConfig);
    card1Layout->addWidget(createSettingRow(IconType::Ruler, tr("Suggestion Length"), tr("Maximum number of words predicted ahead of your cursor."), predictionLengthCombo_, false));

    ghostStyleCombo_ = new InlineComboBox(card1);
    ghostStyleCombo_->addItem(tr("Subtle"));
    ghostStyleCombo_->addItem(tr("Standard"));
    ghostStyleCombo_->addItem(tr("High contrast"));
    ghostStyleCombo_->setMinimumWidth(180);
    connect(ghostStyleCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SettingsDialog::saveToConfig);
    card1Layout->addWidget(createSettingRow(IconType::Display, tr("Overlay Contrast"), tr("Controls the opacity of inline gray ghost text beside your cursor."), ghostStyleCombo_, true));
    layout->addWidget(card1);

    auto* sec2 = new QLabel(tr("ON-DEVICE AI ENGINE"), content);
    sec2->setObjectName("sectionHeader");
    layout->addWidget(sec2);

    auto* card2 = createSettingCard();
    auto* card2Layout = new QVBoxLayout(card2);
    card2Layout->setContentsMargins(0, 0, 0, 0);
    card2Layout->setSpacing(0);

    smartPredictionsToggle_ = new ToggleSwitch(card2);
    smartPredictionsToggle_->setChecked(true);
    connect(smartPredictionsToggle_, &QAbstractButton::toggled, this, &SettingsDialog::saveToConfig);
    card2Layout->addWidget(createSettingRow(IconType::Bolt, tr("Smart Context Model"), tr("Uses the bundled SmolLM2-135M neural model locally on-device with zero network access."), smartPredictionsToggle_, false));

    llmStatusBadge_ = new QLabel(tr("Ready (Standby)"), card2);
    card2Layout->addWidget(createSettingRow(IconType::Activity, tr("Model Status"), tr("Out-of-process helper state and automatic thermal/memory protection."), llmStatusBadge_, false));

    llmLatencyBadge_ = new QLabel(tr("~15 ms (SmolLM2-135M)"), card2);
    card2Layout->addWidget(createSettingRow(IconType::Gauge, tr("Inference Latency"), tr("Latest multi-word continuation latency on 2 Apple Silicon efficiency cores."), llmLatencyBadge_, true));
    layout->addWidget(card2);

    layout->addStretch();
    return wrapInPageScrollArea(content);
}

// ============================================================================
// Page 3: Appearance (Defaults to Light Mode)
// ============================================================================
QWidget* SettingsDialog::createAppearancePage() {
    auto* content = new QWidget();
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(28, 26, 28, 28);
    layout->setSpacing(15);

    auto* header = new QLabel(tr("Appearance"), content);
    header->setObjectName("pageHeader");
    layout->addWidget(header);

    auto* themeCard = createSettingCard();
    auto* themeLayout = new QVBoxLayout(themeCard);
    themeLayout->setContentsMargins(18, 18, 18, 18);
    themeLayout->setSpacing(14);

    auto* themeTitle = new QLabel(tr("Interface Theme"), themeCard);
    themeTitle->setObjectName("settingRowTitle");
    themeTitle->setWordWrap(true);
    themeTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    themeLayout->addWidget(themeTitle);

    auto* cardRow = new QHBoxLayout();
    cardRow->setSpacing(16);

    lightThemeCard_  = new ThemePreviewCard(ThemePreviewCard::ThemeMode::Light,  tr("Light"),  themeCard);
    darkThemeCard_   = new ThemePreviewCard(ThemePreviewCard::ThemeMode::Dark,   tr("Dark"),   themeCard);
    systemThemeCard_ = new ThemePreviewCard(ThemePreviewCard::ThemeMode::System, tr("System"), themeCard);

    lightThemeCard_->setSelected(true);

    connect(lightThemeCard_,  &ThemePreviewCard::clicked, this, [this]() { onThemeSelected(ThemePreviewCard::ThemeMode::Light); });
    connect(darkThemeCard_,   &ThemePreviewCard::clicked, this, [this]() { onThemeSelected(ThemePreviewCard::ThemeMode::Dark); });
    connect(systemThemeCard_, &ThemePreviewCard::clicked, this, [this]() { onThemeSelected(ThemePreviewCard::ThemeMode::System); });

    cardRow->addWidget(lightThemeCard_);
    cardRow->addWidget(darkThemeCard_);
    cardRow->addWidget(systemThemeCard_);
    cardRow->addStretch();
    themeLayout->addLayout(cardRow);

    auto* themeSub = new QLabel(tr("Defaults to Light mode. Applies to Inline's settings and onboarding windows, while the %1 icon adapts automatically to your %2 theme.").arg(ptext::kTray, ptext::kPlatform), themeCard);
    themeSub->setObjectName("settingRowSubtitle");
    themeSub->setWordWrap(true);
    themeSub->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    themeLayout->addWidget(themeSub);
    layout->addWidget(themeCard);

    layout->addStretch();
    return wrapInPageScrollArea(content);
}

void SettingsDialog::onThemeSelected(ThemePreviewCard::ThemeMode mode) {
    currentTheme_ = mode;
    applyTheme(mode);
    saveToConfig();
}

// ============================================================================
// Page 4: Custom Vocabulary (Interactive Tag/Chip Presentation)
// ============================================================================
QWidget* SettingsDialog::createVocabularyPage() {
    auto* content = new QWidget();
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(28, 26, 28, 28);
    layout->setSpacing(15);

    auto* headerCol = new QVBoxLayout();
    headerCol->setSpacing(2);
    auto* header = new QLabel(tr("Custom Vocabulary"), content);
    header->setObjectName("pageHeader");
    headerCol->addWidget(header);

    auto* subHeader = new QLabel(tr("Words saved here are never altered, split, or autocorrected by Inline."), content);
    subHeader->setObjectName("pageSubtitle");
    headerCol->addWidget(subHeader);
    layout->addLayout(headerCol);

    // Card 1: Quick Add Word Bar
    auto* addCard = createSettingCard();
    auto* addCardLayout = new QVBoxLayout(addCard);
    addCardLayout->setContentsMargins(16, 15, 16, 15);
    addCardLayout->setSpacing(10);

    auto* addTitle = new QLabel(tr("Add Protected Words"), addCard);
    addTitle->setObjectName("settingRowTitle");
    addCardLayout->addWidget(addTitle);

    auto* addRow = new QHBoxLayout();
    addRow->setSpacing(10);

    vocabInputEdit_ = new QLineEdit(addCard);
    vocabInputEdit_->setPlaceholderText(tr("Enter a word, name, or acronym (comma-separated supported)..."));
    connect(vocabInputEdit_, &QLineEdit::returnPressed, this, &SettingsDialog::onAddVocabularyClicked);
    addRow->addWidget(vocabInputEdit_, 1);

    auto* addBtn = new QPushButton(tr("Add Word"), addCard);
    addBtn->setObjectName("primaryBtn");
    addBtn->setCursor(Qt::PointingHandCursor);
    addBtn->setMinimumHeight(34);
    connect(addBtn, &QPushButton::clicked, this, &SettingsDialog::onAddVocabularyClicked);
    addRow->addWidget(addBtn);

    addCardLayout->addLayout(addRow);
    layout->addWidget(addCard);

    // Card 2: Saved Words Chip Cloud
    auto* wordsCard = createSettingCard();
    wordsCard->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    auto* wordsCardLayout = new QVBoxLayout(wordsCard);
    wordsCardLayout->setContentsMargins(16, 15, 16, 16);
    wordsCardLayout->setSpacing(12);

    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(10);

    auto* savedTitle = new QLabel(tr("Saved Words"), wordsCard);
    savedTitle->setObjectName("settingRowTitle");
    topBar->addWidget(savedTitle);

    vocabCountBadge_ = new QLabel(tr("0 words"), wordsCard);
    topBar->addWidget(vocabCountBadge_);

    topBar->addStretch(1);

    vocabFilterEdit_ = new QLineEdit(wordsCard);
    vocabFilterEdit_->setPlaceholderText(tr("Filter words..."));
    vocabFilterEdit_->setFixedWidth(180);
    connect(vocabFilterEdit_, &QLineEdit::textChanged, this, [this]() {
        rebuildVocabularyChips();
    });
    topBar->addWidget(vocabFilterEdit_);

    vocabClearBtn_ = new QPushButton(tr("Clear All"), wordsCard);
    vocabClearBtn_->setObjectName("subtleLinkBtn");
    vocabClearBtn_->setCursor(Qt::PointingHandCursor);
    connect(vocabClearBtn_, &QPushButton::clicked, this, &SettingsDialog::onClearVocabularyClicked);
    topBar->addWidget(vocabClearBtn_);

    wordsCardLayout->addLayout(topBar);

    auto* divider = new QFrame(wordsCard);
    divider->setObjectName("settingRowDivider");
    divider->setFrameShape(QFrame::HLine);
    divider->setFrameShadow(QFrame::Plain);
    wordsCardLayout->addWidget(divider);

    vocabChipsHost_ = new QWidget(wordsCard);
    vocabChipsHost_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    vocabFlowLayout_ = new InlineFlowLayout(vocabChipsHost_, 2, 8, 8);
    vocabChipsHost_->setLayout(vocabFlowLayout_);
    wordsCardLayout->addWidget(vocabChipsHost_);

    vocabEmptyLabel_ = new QLabel(wordsCard);
    vocabEmptyLabel_->setObjectName("settingRowSubtitle");
    vocabEmptyLabel_->setAlignment(Qt::AlignCenter);
    vocabEmptyLabel_->setWordWrap(true);
    vocabEmptyLabel_->setContentsMargins(16, 28, 16, 28);
    wordsCardLayout->addWidget(vocabEmptyLabel_);

    wordsCardLayout->addStretch(1);
    layout->addWidget(wordsCard, 1);

    // Card 3: Built-in Dictionary Summary Strip
    auto* infoCard = createSettingCard();
    auto* infoRow = new QHBoxLayout(infoCard);
    infoRow->setContentsMargins(16, 12, 16, 12);
    infoRow->setSpacing(12);
    infoRow->addWidget(createIconBadge(IconType::Book));

    auto* infoText = new QLabel(tr("82,900+ English words, 243K contextual bigrams, 250+ brands & acronyms, and 180+ slang terms are already built in."), infoCard);
    infoText->setObjectName("settingRowSubtitle");
    infoText->setWordWrap(true);
    infoText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    infoRow->addWidget(infoText, 1);
    layout->addWidget(infoCard);

    rebuildVocabularyChips();
    return wrapInPageScrollArea(content);
}

void SettingsDialog::addVocabularyWords(const QString& rawInput) {
    QStringList parts = rawInput.split(QRegularExpression("[,\\n]+"), Qt::SkipEmptyParts);
    bool changed = false;
    for (const QString& raw : parts) {
        QString cleaned = raw.trimmed();
        if (cleaned.isEmpty()) continue;
        bool exists = false;
        for (const QString& existing : vocabularyWords_) {
            if (existing.compare(cleaned, Qt::CaseInsensitive) == 0) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            vocabularyWords_.push_back(cleaned);
            changed = true;
        }
    }
    if (changed) {
        rebuildVocabularyChips();
        saveToConfig();
    }
}

void SettingsDialog::removeVocabularyWord(const QString& word) {
    int removed = 0;
    for (int i = vocabularyWords_.size() - 1; i >= 0; --i) {
        if (vocabularyWords_[i].compare(word, Qt::CaseInsensitive) == 0) {
            vocabularyWords_.removeAt(i);
            ++removed;
        }
    }
    if (removed > 0) {
        rebuildVocabularyChips();
        saveToConfig();
    }
}

void SettingsDialog::onAddVocabularyClicked() {
    if (!vocabInputEdit_) return;
    QString raw = vocabInputEdit_->text();
    if (raw.trimmed().isEmpty()) return;
    addVocabularyWords(raw);
    vocabInputEdit_->clear();
}

void SettingsDialog::onClearVocabularyClicked() {
    if (vocabularyWords_.isEmpty()) return;
    if (QMessageBox::question(this, tr("Clear saved words?"),
                              tr("This removes all %n saved word(s). It cannot be undone.", nullptr, static_cast<int>(vocabularyWords_.size())),
                              QMessageBox::Cancel | QMessageBox::Yes, QMessageBox::Cancel) != QMessageBox::Yes) return;
    vocabularyWords_.clear();
    rebuildVocabularyChips();
    saveToConfig();
}

void SettingsDialog::rebuildVocabularyChips() {
    if (!vocabFlowLayout_ || !vocabChipsHost_) return;

    while (QLayoutItem* item = vocabFlowLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    const QString filter = vocabFilterEdit_ ? vocabFilterEdit_->text().trimmed().toLower() : QString();
    int visibleCount = 0;

    for (const QString& word : vocabularyWords_) {
        if (!filter.isEmpty() && !word.toLower().contains(filter)) {
            continue;
        }
        auto* chip = new QFrame(vocabChipsHost_);
        chip->setObjectName("vocabChip");
        auto* chipLayout = new QHBoxLayout(chip);
        chipLayout->setContentsMargins(11, 5, 6, 5);
        chipLayout->setSpacing(6);

        auto* lbl = new QLabel(word, chip);
        lbl->setObjectName("vocabChipLabel");
        chipLayout->addWidget(lbl);

        auto* removeBtn = new QPushButton(QString::fromUtf8("\xC3\x97"), chip);
        removeBtn->setObjectName("vocabChipRemoveBtn");
        removeBtn->setFixedSize(18, 18);
        removeBtn->setCursor(Qt::PointingHandCursor);
        removeBtn->setToolTip(tr("Remove '%1'").arg(word));
        connect(removeBtn, &QPushButton::clicked, this, [this, word]() {
            removeVocabularyWord(word);
        });
        chipLayout->addWidget(removeBtn);

        vocabFlowLayout_->addWidget(chip);
        ++visibleCount;
    }

    if (vocabCountBadge_) {
        const int total = vocabularyWords_.size();
        vocabCountBadge_->setText(total == 1 ? tr("1 word") : tr("%1 words").arg(total));
    }
    if (vocabClearBtn_) {
        vocabClearBtn_->setVisible(!vocabularyWords_.isEmpty());
    }
    if (vocabEmptyLabel_) {
        if (vocabularyWords_.isEmpty()) {
            int idx = addWordHotkeyCombo_ ? std::clamp(addWordHotkeyCombo_->currentIndex(), 0, 5) : 0;
            vocabEmptyLabel_->setText(
                tr("No custom words added yet.\nType a word above, or highlight any word in any app and press %1.")
                    .arg(ptext::shortLabel(ptext::addWordShortcut(idx)))
            );
            vocabEmptyLabel_->setVisible(true);
            vocabChipsHost_->setVisible(false);
        } else if (visibleCount == 0) {
            vocabEmptyLabel_->setText(tr("No saved words match your filter."));
            vocabEmptyLabel_->setVisible(true);
            vocabChipsHost_->setVisible(false);
        } else {
            vocabEmptyLabel_->setVisible(false);
            vocabChipsHost_->setVisible(true);
        }
    }
    vocabChipsHost_->adjustSize();
}

// ============================================================================
// Page 5: Excluded Applications (Interactive App List + Toggle Switches)
// ============================================================================
QWidget* SettingsDialog::createExcludedAppsPage() {
    auto* content = new QWidget();
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(28, 26, 28, 28);
    layout->setSpacing(14);

    auto* headerCol = new QVBoxLayout();
    headerCol->setSpacing(2);
    auto* headerRow = new QHBoxLayout();
    auto* header = new QLabel(tr("Excluded Apps"), content);
    header->setObjectName("pageHeader");
    headerRow->addWidget(header);
    headerRow->addSpacing(8);

    excludedSummaryBadge_ = new QLabel(tr("0 excluded"), content);
    headerRow->addWidget(excludedSummaryBadge_, 0, Qt::AlignVCenter);
    headerRow->addStretch();
    headerCol->addLayout(headerRow);

    auto* subHeader = new QLabel(tr("Turn on a switch to pause Autocorrect or hide Ghost Text inside that application."), content);
    subHeader->setObjectName("pageSubtitle");
    headerCol->addWidget(subHeader);
    layout->addLayout(headerCol);

    // Row 1: Search bar + Add App button (always fits cleanly at any width)
    auto* searchRow = new QHBoxLayout();
    searchRow->setSpacing(10);

    appSearchEdit_ = new QLineEdit(content);
    appSearchEdit_->setPlaceholderText(tr("Search installed %1 apps...").arg(ptext::kPlatform));
    appSearchEdit_->setMinimumWidth(140);
    connect(appSearchEdit_, &QLineEdit::textChanged, this, [this]() {
        rebuildExcludedAppsRows();
    });
    searchRow->addWidget(appSearchEdit_, 1);

    auto* browseBtn = new QPushButton(tr("Add App..."), content);
    browseBtn->setObjectName("primaryBtn");
    browseBtn->setCursor(Qt::PointingHandCursor);
    browseBtn->setMinimumHeight(34);
    connect(browseBtn, &QPushButton::clicked, this, &SettingsDialog::onBrowseAppToExclude);
    searchRow->addWidget(browseBtn);
    layout->addLayout(searchRow);

    // Row 2: Filter Pills
    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);

    appFilterAllBtn_ = new QPushButton(tr("All Apps"), content);
    appFilterAllBtn_->setCursor(Qt::PointingHandCursor);
    connect(appFilterAllBtn_, &QPushButton::clicked, this, [this]() {
        appFilterMode_ = AppFilterMode::All;
        updateAppFilterButtonStates();
        rebuildExcludedAppsRows();
    });
    filterRow->addWidget(appFilterAllBtn_);

    appFilterExcludedBtn_ = new QPushButton(tr("Excluded"), content);
    appFilterExcludedBtn_->setCursor(Qt::PointingHandCursor);
    connect(appFilterExcludedBtn_, &QPushButton::clicked, this, [this]() {
        appFilterMode_ = AppFilterMode::Excluded;
        updateAppFilterButtonStates();
        rebuildExcludedAppsRows();
    });
    filterRow->addWidget(appFilterExcludedBtn_);

    appFilterDevBtn_ = new QPushButton(tr("Developer"), content);
    appFilterDevBtn_->setCursor(Qt::PointingHandCursor);
    connect(appFilterDevBtn_, &QPushButton::clicked, this, [this]() {
        appFilterMode_ = AppFilterMode::Developer;
        updateAppFilterButtonStates();
        rebuildExcludedAppsRows();
    });
    filterRow->addWidget(appFilterDevBtn_);
    filterRow->addStretch(1);

    layout->addLayout(filterRow);

    // Main Interactive Apps Card
    auto* appsCard = createSettingCard();
    appsCard->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    auto* appsCardLayout = new QVBoxLayout(appsCard);
    appsCardLayout->setContentsMargins(0, 0, 0, 0);
    appsCardLayout->setSpacing(0);

    // Column Header Strip
    auto* colHeader = new QFrame(appsCard);
    colHeader->setObjectName("appTableHeader");
    auto* colHeaderLayout = new QHBoxLayout(colHeader);
    colHeaderLayout->setContentsMargins(16, 10, 16, 10);
    colHeaderLayout->setSpacing(8);

    auto* colApp = new QLabel(tr("APPLICATION"), colHeader);
    colApp->setObjectName("appTableColLabel");
    colHeaderLayout->addWidget(colApp, 1);

    auto* colAuto = new QLabel(tr("SKIP AUTOCORRECT"), colHeader);
    colAuto->setObjectName("appTableColLabel");
    colAuto->setFixedWidth(130);
    colAuto->setAlignment(Qt::AlignCenter);
    colHeaderLayout->addWidget(colAuto);

    auto* colGhost = new QLabel(tr("HIDE GHOST TEXT"), colHeader);
    colGhost->setObjectName("appTableColLabel");
    colGhost->setFixedWidth(120);
    colGhost->setAlignment(Qt::AlignCenter);
    colHeaderLayout->addWidget(colGhost);

    appsCardLayout->addWidget(colHeader);

    // Container for app toggle rows
    appListContainer_ = new QWidget(appsCard);
    auto* listVBox = new QVBoxLayout(appListContainer_);
    listVBox->setContentsMargins(0, 0, 0, 0);
    listVBox->setSpacing(0);
    appsCardLayout->addWidget(appListContainer_);

    layout->addWidget(appsCard);

    // Collapsible Advanced Manual Bundle IDs Drawer
    auto* drawerBar = new QHBoxLayout();
    manualAppsToggleBtn_ = new QPushButton(tr("Show manual %1").arg(ptext::kAppIds), content);
    manualAppsToggleBtn_->setObjectName("subtleLinkBtn");
    manualAppsToggleBtn_->setCursor(Qt::PointingHandCursor);
    connect(manualAppsToggleBtn_, &QPushButton::clicked, this, [this]() {
        if (!manualAppsDrawer_) return;
        bool nextVisible = !manualAppsDrawer_->isVisible();
        manualAppsDrawer_->setVisible(nextVisible);
        manualAppsToggleBtn_->setText(nextVisible
            ? tr("Hide manual %1").arg(ptext::kAppIds)
            : tr("Show manual %1").arg(ptext::kAppIds));
    });
    drawerBar->addWidget(manualAppsToggleBtn_);
    drawerBar->addStretch();
    layout->addLayout(drawerBar);

    manualAppsDrawer_ = createSettingCard();
    manualAppsDrawer_->setVisible(false);
    auto* drawerLayout = new QVBoxLayout(manualAppsDrawer_);
    drawerLayout->setContentsMargins(16, 14, 16, 14);
    drawerLayout->setSpacing(10);

    auto* autoManualTitle = new QLabel(tr("Autocorrect Disabled %1 (one per line)").arg(ptext::kAppIdsTitle), manualAppsDrawer_);
    autoManualTitle->setObjectName("settingRowTitle");
    drawerLayout->addWidget(autoManualTitle);

    disabledAppsEdit_ = new QPlainTextEdit(manualAppsDrawer_);
    disabledAppsEdit_->setPlaceholderText(QString(ptext::kAppIdExamples));
    disabledAppsEdit_->setFixedHeight(86);
    connect(disabledAppsEdit_, &QPlainTextEdit::textChanged, this, [this]() {
        if (!isSyncingManualApps_ && !isLoadingConfig_) {
            syncExcludedStateFromManualEditors();
        }
    });
    drawerLayout->addWidget(disabledAppsEdit_);

    auto* ghostManualTitle = new QLabel(tr("Ghost Text Disabled %1 (one per line)").arg(ptext::kAppIdsTitle), manualAppsDrawer_);
    ghostManualTitle->setObjectName("settingRowTitle");
    drawerLayout->addWidget(ghostManualTitle);

    ghostDisabledAppsEdit_ = new QPlainTextEdit(manualAppsDrawer_);
    ghostDisabledAppsEdit_->setPlaceholderText(QString(ptext::kGhostAppIdExamples));
    ghostDisabledAppsEdit_->setFixedHeight(86);
    connect(ghostDisabledAppsEdit_, &QPlainTextEdit::textChanged, this, [this]() {
        if (!isSyncingManualApps_ && !isLoadingConfig_) {
            syncExcludedStateFromManualEditors();
        }
    });
    drawerLayout->addWidget(ghostDisabledAppsEdit_);

    layout->addWidget(manualAppsDrawer_);
    layout->addStretch(1);

    refreshInstalledAppsList();
    updateAppFilterButtonStates();
    return wrapInPageScrollArea(content);
}

void SettingsDialog::updateAppFilterButtonStates() {
    auto applyPill = [](QPushButton* btn, bool active) {
        if (!btn) return;
        btn->setObjectName(active ? "filterPillActive" : "filterPill");
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
        btn->update();
    };
    applyPill(appFilterAllBtn_,      appFilterMode_ == AppFilterMode::All);
    applyPill(appFilterExcludedBtn_, appFilterMode_ == AppFilterMode::Excluded);
    applyPill(appFilterDevBtn_,      appFilterMode_ == AppFilterMode::Developer);
}

void SettingsDialog::refreshInstalledAppsList() {
    discoveredApps_.clear();
    for (const auto& app : enumerateInstalledApps()) {
        AppListEntry entry;
        entry.displayName = QString::fromStdString(app.displayName);
        entry.bundleId = QString::fromStdString(app.bundleId);
        entry.appPath = QString::fromStdString(app.appPath);
        entry.isDeveloperApp = app.isDeveloperApp;
        discoveredApps_.push_back(std::move(entry));
    }
}

void SettingsDialog::setAppExcluded(const QString& bundleId, bool excludeAutocorrect, bool excludeGhostText) {
    const std::string bid = bundleId.trimmed().toStdString();
    if (bid.empty()) return;
    setEntryInList(disabledAppsList_, bid, excludeAutocorrect);
    setEntryInList(ghostDisabledAppsList_, bid, excludeGhostText);
    syncManualExcludedEditorsFromState();
    updateExcludedSummaryLabel();
    rebuildExcludedAppsRows();
    saveToConfig();
}

void SettingsDialog::onBrowseAppToExclude() {
    QString selected = QFileDialog::getOpenFileName(
        this,
        tr("Select an Application"),
#ifdef _WIN32
        QString::fromLocal8Bit(qgetenv("ProgramFiles")),
        tr("Applications (*.exe)")
#else
        "/Applications",
        tr("Applications (*.app)")
#endif
    );
    if (selected.isEmpty()) return;

    InstalledAppInfo info;
    if (resolveAppBundleInfo(selected.toStdString(), info)) {
        bool alreadyKnown = false;
        for (const auto& existing : discoveredApps_) {
            if (existing.bundleId.compare(QString::fromStdString(info.bundleId), Qt::CaseInsensitive) == 0) {
                alreadyKnown = true;
                break;
            }
        }
        if (!alreadyKnown) {
            AppListEntry entry;
            entry.displayName = QString::fromStdString(info.displayName);
            entry.bundleId = QString::fromStdString(info.bundleId);
            entry.appPath = QString::fromStdString(info.appPath);
            entry.isDeveloperApp = info.isDeveloperApp;
            discoveredApps_.push_back(std::move(entry));
        }
        bool ghostAlready = containsCaseInsensitive(ghostDisabledAppsList_, info.bundleId);
        setAppExcluded(QString::fromStdString(info.bundleId), true, ghostAlready);
    }
}

void SettingsDialog::updateExcludedSummaryLabel() {
    if (!excludedSummaryBadge_) return;
    std::unordered_set<std::string> uniqueExcluded;
    for (const auto& s : disabledAppsList_) uniqueExcluded.insert(toLowerStd(s));
    for (const auto& s : ghostDisabledAppsList_) uniqueExcluded.insert(toLowerStd(s));
    const int count = static_cast<int>(uniqueExcluded.size());
    excludedSummaryBadge_->setText(count == 1 ? tr("1 app configured") : tr("%1 apps configured").arg(count));
}

void SettingsDialog::syncManualExcludedEditorsFromState() {
    isSyncingManualApps_ = true;
    if (disabledAppsEdit_) {
        QSignalBlocker b(disabledAppsEdit_);
        QString text;
        for (const auto& app : disabledAppsList_) {
            text += QString::fromStdString(app) + "\n";
        }
        disabledAppsEdit_->setPlainText(text.trimmed());
    }
    if (ghostDisabledAppsEdit_) {
        QSignalBlocker b(ghostDisabledAppsEdit_);
        QString text;
        for (const auto& app : ghostDisabledAppsList_) {
            text += QString::fromStdString(app) + "\n";
        }
        ghostDisabledAppsEdit_->setPlainText(text.trimmed());
    }
    isSyncingManualApps_ = false;
}

void SettingsDialog::syncExcludedStateFromManualEditors() {
    disabledAppsList_.clear();
    if (disabledAppsEdit_) {
        QStringList lines = disabledAppsEdit_->toPlainText().split('\n', Qt::SkipEmptyParts);
        for (const QString& l : lines) {
            QString t = l.trimmed();
            if (!t.isEmpty()) setEntryInList(disabledAppsList_, t.toStdString(), true);
        }
    }
    ghostDisabledAppsList_.clear();
    if (ghostDisabledAppsEdit_) {
        QStringList lines = ghostDisabledAppsEdit_->toPlainText().split('\n', Qt::SkipEmptyParts);
        for (const QString& l : lines) {
            QString t = l.trimmed();
            if (!t.isEmpty()) setEntryInList(ghostDisabledAppsList_, t.toStdString(), true);
        }
    }
    updateExcludedSummaryLabel();
    rebuildExcludedAppsRows();
    saveToConfig();
}

void SettingsDialog::rebuildExcludedAppsRows() {
    if (!appListContainer_) return;
    auto* listLayout = qobject_cast<QVBoxLayout*>(appListContainer_->layout());
    if (!listLayout) return;

    while (QLayoutItem* item = listLayout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    // Build combined list: discovered macOS apps + any custom configured bundle IDs not found on disk
    std::vector<AppListEntry> merged = discoveredApps_;
    std::unordered_set<std::string> knownLower;
    for (const auto& e : merged) {
        knownLower.insert(toLowerStd(e.bundleId.toStdString()));
    }

    auto ensureConfiguredEntry = [&](const std::string& rawId) {
        std::string low = toLowerStd(rawId);
        if (low.empty() || knownLower.count(low)) return;
        knownLower.insert(low);
        AppListEntry synth;
        synth.bundleId = QString::fromStdString(rawId);
        QStringList parts = synth.bundleId.split('.', Qt::SkipEmptyParts);
        synth.displayName = parts.isEmpty() ? synth.bundleId
                          : synth.bundleId.endsWith(".exe", Qt::CaseInsensitive) ? synth.bundleId.chopped(4) : parts.last();
        synth.isDeveloperApp = (low.find("terminal") != std::string::npos ||
                                low.find("iterm") != std::string::npos ||
                                low.find("warp") != std::string::npos ||
                                low.find("ghostty") != std::string::npos ||
                                low.find("vscode") != std::string::npos ||
                                low.find("xcode") != std::string::npos ||
                                low.find("cursor") != std::string::npos);
        merged.push_back(std::move(synth));
    };
    for (const auto& s : disabledAppsList_) ensureConfiguredEntry(s);
    for (const auto& s : ghostDisabledAppsList_) ensureConfiguredEntry(s);

    // Filter by query + filter pill
    const QString query = appSearchEdit_ ? appSearchEdit_->text().trimmed().toLower() : QString();
    std::vector<AppListEntry> filtered;
    filtered.reserve(merged.size());
    for (const auto& e : merged) {
        const std::string bid = e.bundleId.toStdString();
        const bool autoOff  = containsCaseInsensitive(disabledAppsList_, bid);
        const bool ghostOff = containsCaseInsensitive(ghostDisabledAppsList_, bid);

        if (appFilterMode_ == AppFilterMode::Excluded && !autoOff && !ghostOff) continue;
        if (appFilterMode_ == AppFilterMode::Developer && !e.isDeveloperApp) continue;
        if (!query.isEmpty() &&
            !e.displayName.toLower().contains(query) &&
            !e.bundleId.toLower().contains(query)) {
            continue;
        }
        filtered.push_back(e);
    }

    // Sort: currently excluded apps first, then developer apps, then alphabetical
    std::stable_sort(filtered.begin(), filtered.end(), [&](const AppListEntry& a, const AppListEntry& b) {
        const bool aExcl = containsCaseInsensitive(disabledAppsList_, a.bundleId.toStdString()) ||
                           containsCaseInsensitive(ghostDisabledAppsList_, a.bundleId.toStdString());
        const bool bExcl = containsCaseInsensitive(disabledAppsList_, b.bundleId.toStdString()) ||
                           containsCaseInsensitive(ghostDisabledAppsList_, b.bundleId.toStdString());
        if (aExcl != bExcl) return aExcl > bExcl;
        if (a.isDeveloperApp != b.isDeveloperApp) return a.isDeveloperApp > b.isDeveloperApp;
        return a.displayName.compare(b.displayName, Qt::CaseInsensitive) < 0;
    });

    if (filtered.empty()) {
        auto* emptyLbl = new QLabel(
            appFilterMode_ == AppFilterMode::Excluded
                ? tr("No apps are currently excluded. Switch to 'All' or click 'Add App...' to choose apps.")
                : tr("No matching applications found."),
            appListContainer_
        );
        emptyLbl->setObjectName("settingRowSubtitle");
        emptyLbl->setAlignment(Qt::AlignCenter);
        emptyLbl->setWordWrap(true);
        emptyLbl->setContentsMargins(20, 28, 20, 28);
        listLayout->addWidget(emptyLbl);
        updateExcludedSummaryLabel();
        return;
    }

    QFileIconProvider iconProvider; // not static: it must not outlive QApplication

    for (size_t i = 0; i < filtered.size(); ++i) {
        const auto& app = filtered[i];
        const std::string bidStd = app.bundleId.toStdString();
        const bool autoExcluded  = containsCaseInsensitive(disabledAppsList_, bidStd);
        const bool ghostExcluded = containsCaseInsensitive(ghostDisabledAppsList_, bidStd);

        auto* row = new QWidget(appListContainer_);
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(16, 10, 16, 10);
        rowLayout->setSpacing(8);

        // Native macOS app icon (with clean vector fallback if app is not on disk)
        if (!app.appPath.isEmpty() && QFileInfo::exists(app.appPath)) {
            QIcon nativeIcon = iconProvider.icon(QFileInfo(app.appPath));
            auto* iconLabel = new QLabel(row);
            iconLabel->setFixedSize(30, 30);
            iconLabel->setPixmap(nativeIcon.pixmap(30, 30));
            rowLayout->addWidget(iconLabel);
        } else {
            rowLayout->addWidget(createIconBadge(app.isDeveloperApp ? IconType::Terminal : IconType::Laptop));
        }

        rowLayout->addSpacing(4);

        // Display name + bundle ID (shrinkable so long bundle IDs never overflow horizontally)
        auto* infoCol = new QVBoxLayout();
        infoCol->setSpacing(1);
        auto* nameLbl = new QLabel(app.displayName, row);
        nameLbl->setObjectName("settingRowTitle");
        nameLbl->setMinimumWidth(0);
        nameLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        infoCol->addWidget(nameLbl);

        auto* idLbl = new QLabel(app.bundleId, row);
        idLbl->setObjectName("appRowBundleId");
        idLbl->setMinimumWidth(0);
        idLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        infoCol->addWidget(idLbl);
        rowLayout->addLayout(infoCol, 1);

        // Toggle 1: Skip Autocorrect
        auto* autoWrap = new QWidget(row);
        autoWrap->setFixedWidth(130);
        auto* autoWrapLayout = new QHBoxLayout(autoWrap);
        autoWrapLayout->setContentsMargins(0, 0, 0, 0);
        autoWrapLayout->setAlignment(Qt::AlignCenter);
        auto* autoToggle = new ToggleSwitch(autoWrap, true);
        autoToggle->setChecked(autoExcluded);
        connect(autoToggle, &QAbstractButton::toggled, this, [this, bidStd](bool checked) {
            setEntryInList(disabledAppsList_, bidStd, checked);
            syncManualExcludedEditorsFromState();
            updateExcludedSummaryLabel();
            saveToConfig();
        });
        autoWrapLayout->addWidget(autoToggle);
        rowLayout->addWidget(autoWrap);

        // Toggle 2: Hide Ghost Text
        auto* ghostWrap = new QWidget(row);
        ghostWrap->setFixedWidth(120);
        auto* ghostWrapLayout = new QHBoxLayout(ghostWrap);
        ghostWrapLayout->setContentsMargins(0, 0, 0, 0);
        ghostWrapLayout->setAlignment(Qt::AlignCenter);
        auto* ghostToggle = new ToggleSwitch(ghostWrap, true);
        ghostToggle->setChecked(ghostExcluded);
        connect(ghostToggle, &QAbstractButton::toggled, this, [this, bidStd](bool checked) {
            setEntryInList(ghostDisabledAppsList_, bidStd, checked);
            syncManualExcludedEditorsFromState();
            updateExcludedSummaryLabel();
            saveToConfig();
        });
        ghostWrapLayout->addWidget(ghostToggle);
        rowLayout->addWidget(ghostWrap);

        listLayout->addWidget(row);

        if (i + 1 < filtered.size()) {
            auto* divWrap = new QWidget(appListContainer_);
            auto* divLayout = new QHBoxLayout(divWrap);
            divLayout->setContentsMargins(16, 0, 16, 0);
            auto* div = new QFrame(divWrap);
            div->setObjectName("settingRowDivider");
            div->setFrameShape(QFrame::HLine);
            div->setFrameShadow(QFrame::Plain);
            divLayout->addWidget(div);
            listLayout->addWidget(divWrap);
        }
    }

    updateExcludedSummaryLabel();
}

// ============================================================================
// Page 6: Playground
// ============================================================================
QWidget* SettingsDialog::createPlaygroundPage() {
    auto* content = new QWidget();
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(28, 26, 28, 28);
    layout->setSpacing(15);

    auto* header = new QLabel(tr("Playground"), content);
    header->setObjectName("pageHeader");
    layout->addWidget(header);

    auto* card1 = createSettingCard();
    card1->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    auto* card1Layout = new QVBoxLayout(card1);
    card1Layout->setContentsMargins(16, 16, 16, 16);
    card1Layout->setSpacing(10);

    auto* testTitle = new QLabel(tr("Live Typing Sandbox"), card1);
    testTitle->setObjectName("settingRowTitle");
    testTitle->setWordWrap(true);
    testTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    card1Layout->addWidget(testTitle);

    auto* testSub = new QLabel(tr("Try typing 'monday', 'ontario', 'IBM', 'Cofactor', 'gmail.com', 'whenI', or 'teh' to test live corrections."), card1);
    testSub->setObjectName("settingRowSubtitle");
    testSub->setWordWrap(true);
    testSub->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    card1Layout->addWidget(testSub);

    testInputEdit_ = new QLineEdit(card1);
    testInputEdit_->setPlaceholderText(tr("Type here to test live autocorrection..."));
    card1Layout->addWidget(testInputEdit_);
    layout->addWidget(card1);

    auto* card2 = createSettingCard();
    card2->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    auto* card2Layout = new QVBoxLayout(card2);
    card2Layout->setContentsMargins(16, 16, 16, 16);
    card2Layout->setSpacing(10);

    auto* logHeaderLayout = new QHBoxLayout();
    auto* logTitle = new QLabel(tr("Live Correction Feed"), card2);
    logTitle->setObjectName("settingRowTitle");
    logTitle->setWordWrap(true);
    logTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    logHeaderLayout->addWidget(logTitle);
    logHeaderLayout->addStretch();

    auto* clearBtn = new QPushButton(tr("Clear"), card2);
    clearBtn->setCursor(Qt::PointingHandCursor);
    clearBtn->setFixedWidth(68);
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        if (liveLogEdit_) liveLogEdit_->clear();
    });
    logHeaderLayout->addWidget(clearBtn);
    card2Layout->addLayout(logHeaderLayout);

    liveLogEdit_ = new QPlainTextEdit(card2);
    liveLogEdit_->setReadOnly(true);
    liveLogEdit_->setMaximumBlockCount(500); // an open window must not grow without limit
    liveLogEdit_->setMinimumHeight(190);
    liveLogEdit_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    liveLogEdit_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    liveLogEdit_->setStyleSheet("background-color: #111827; color: #4ADE80; font-family: 'Cascadia Mono', Consolas, Menlo, Monaco, monospace; font-size: 11.5px; border: 1px solid #1F2937; border-radius: 8px; padding: 10px;");
    card2Layout->addWidget(liveLogEdit_, 1);
    layout->addWidget(card2, 1);

    return wrapInPageScrollArea(content);
}

// ============================================================================
// Page 7: Permissions & Health
// ============================================================================
QWidget* SettingsDialog::createPermissionsPage() {
    auto* content = new QWidget();
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(28, 26, 28, 28);
    layout->setSpacing(15);

    auto* header = new QLabel(tr("Permissions & Health"), content);
    header->setObjectName("pageHeader");
    layout->addWidget(header);

    auto* sec1 = new QLabel(QString(ptext::kPermissionsSection), content);
    sec1->setObjectName("sectionHeader");
    layout->addWidget(sec1);

    auto* card1 = createSettingCard();
    auto* card1Layout = new QVBoxLayout(card1);
    card1Layout->setContentsMargins(0, 0, 0, 0);
    card1Layout->setSpacing(0);

    auto* axRight = new QWidget();
    auto* axRightLayout = new QHBoxLayout(axRight);
    axRightLayout->setContentsMargins(0, 0, 0, 0);
    axRightLayout->setSpacing(8);
    axStatusBadge_ = new QLabel(tr("Checking..."), axRight);
    axActionBtn_ = new QPushButton(tr("Open Settings"), axRight);
    axActionBtn_->setCursor(Qt::PointingHandCursor);
    connect(axActionBtn_, &QPushButton::clicked, this, &SettingsDialog::onOpenAccessibilitySettings);
    axRightLayout->addWidget(axStatusBadge_);
    axRightLayout->addWidget(axActionBtn_);
    card1Layout->addWidget(createSettingRow(IconType::Accessibility, QString(ptext::kTextAccessTitle), QString(ptext::kTextAccessDetail), axRight, false));

    auto* imRight = new QWidget();
    auto* imRightLayout = new QHBoxLayout(imRight);
    imRightLayout->setContentsMargins(0, 0, 0, 0);
    imRightLayout->setSpacing(8);
    imStatusBadge_ = new QLabel(tr("Checking..."), imRight);
    imActionBtn_ = new QPushButton(tr("Open Settings"), imRight);
    imActionBtn_->setCursor(Qt::PointingHandCursor);
    connect(imActionBtn_, &QPushButton::clicked, this, &SettingsDialog::onOpenInputMonitoringSettings);
    imRightLayout->addWidget(imStatusBadge_);
    imRightLayout->addWidget(imActionBtn_);
    card1Layout->addWidget(createSettingRow(IconType::Keyboard, QString(ptext::kKeyAccessTitle), QString(ptext::kKeyAccessDetail), imRight, true));
    layout->addWidget(card1);

    auto* sec2 = new QLabel(tr("ENGINE STATUS"), content);
    sec2->setObjectName("sectionHeader");
    layout->addWidget(sec2);

    auto* card2 = createSettingCard();
    auto* card2Layout = new QVBoxLayout(card2);
    card2Layout->setContentsMargins(0, 0, 0, 0);
    card2Layout->setSpacing(0);

    engineStatusBadge_ = new QLabel(tr("Active"), card2);
    card2Layout->addWidget(createSettingRow(IconType::Activity, tr("Background Event Hook"), QString(ptext::kHookDescription), engineStatusBadge_, false));

    dictCountBadge_ = new QLabel(tr("82,946 terms"), card2);
    card2Layout->addWidget(createSettingRow(IconType::Database, tr("Active Dictionary"), tr("Total indexed unigrams and contextual bigrams in memory."), dictCountBadge_, false));

    auto* conflict = new QWidget(card2);
    auto* conflictRow = new QHBoxLayout(conflict);
    conflictRow->setContentsMargins(0, 0, 0, 0);
    conflictRow->setSpacing(8);
    conflictBadge_ = new QLabel(conflict);
    conflictBtn_ = new QPushButton(tr("Turn Off..."), conflict);
    conflictBtn_->setCursor(Qt::PointingHandCursor);
    connect(conflictBtn_, &QPushButton::clicked, this, []() { openSystemAutocorrectSettings(); });
    conflictRow->addWidget(conflictBadge_);
    conflictRow->addWidget(conflictBtn_);
    card2Layout->addWidget(createSettingRow(IconType::TextCase, tr("%1 Autocorrect").arg(ptext::kPlatform),
        tr("When this is also on, the system can change words that Inline left alone on purpose."), conflict, false));

    predictorHealthBadge_ = new QLabel(tr("Ready"), card2);
    card2Layout->addWidget(createSettingRow(IconType::GhostText, tr("Ghost Text AI Helper"), tr("Bundled SmolLM2-135M neural language model health."), predictorHealthBadge_, true));
    layout->addWidget(card2);

    layout->addStretch();
    return wrapInPageScrollArea(content);
}

void SettingsDialog::onOpenAccessibilitySettings() {
    openAccessibilitySettings();
}

void SettingsDialog::onOpenInputMonitoringSettings() {
    openInputMonitoringSettings();
}

void SettingsDialog::refreshPermissions() {
    if (conflictBadge_) {
        const bool on = systemAutocorrectIsOn();
        conflictBadge_->setText(on ? tr("Also on") : tr("Off"));
        applyStatusBadgeStyle(conflictBadge_, on ? BadgeTone::Info : BadgeTone::Success);
        conflictBtn_->setVisible(on);
    }
    axGranted_ = checkAccessibilityPermission(false);
    imGranted_ = checkInputMonitoringPermission();

    if (axStatusBadge_) {
        axStatusBadge_->setText(axGranted_ ? QString(ptext::kPermissionGood) : QString(ptext::kPermissionBad));
        applyStatusBadgeStyle(axStatusBadge_, axGranted_ ? BadgeTone::Success : BadgeTone::Danger);
    }
    if (axActionBtn_) axActionBtn_->setVisible(!axGranted_ && ptext::kHasPermissionPrompts);

    if (imStatusBadge_) {
        imStatusBadge_->setText(imGranted_ ? QString(ptext::kPermissionGood) : QString(ptext::kPermissionBad));
        applyStatusBadgeStyle(imStatusBadge_, imGranted_ ? BadgeTone::Success : BadgeTone::Danger);
    }
    if (imActionBtn_) imActionBtn_->setVisible(!imGranted_ && ptext::kHasPermissionPrompts);
}

void SettingsDialog::openWizard() {
    auto* dlg = new PermissionDialog(this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
}

void SettingsDialog::updateStatusInfo(bool hookRunning, size_t dictWords) {
    statusInfoInitialized_ = true;
    hookRunning_ = hookRunning;
    dictWords_ = dictWords;

    if (engineStatusBadge_) {
        engineStatusBadge_->setText(hookRunning_ ? tr("Running") : tr("Stopped"));
        applyStatusBadgeStyle(engineStatusBadge_, hookRunning_ ? BadgeTone::Success : BadgeTone::Danger);
    }
    if (dictCountBadge_) {
        dictCountBadge_->setText(QString("%1 words").arg(dictWords));
        applyStatusBadgeStyle(dictCountBadge_, BadgeTone::Info);
    }
}

void SettingsDialog::updatePredictorInfo(bool modelAvailable, bool helperRunning, bool circuitTripped, bool lowPower, int64_t latencyMs) {
    QString statusText;
    if (!modelAvailable) {
        statusText = tr("N-Gram Mode (Model Not Bundled)");
        llmStatusTone_ = BadgeTone::Neutral;
    } else if (circuitTripped) {
        statusText = tr("Cooldown (N-Gram Fallback)");
        llmStatusTone_ = BadgeTone::Danger;
    } else if (lowPower) {
        statusText = tr("Paused (Battery Saver)");
        llmStatusTone_ = BadgeTone::Info;
    } else if (helperRunning) {
        statusText = tr("Active (SmolLM2-135M)");
        llmStatusTone_ = BadgeTone::Success;
    } else {
        statusText = tr("Ready (Standby)");
        llmStatusTone_ = BadgeTone::Success;
    }

    if (llmStatusBadge_) {
        llmStatusBadge_->setText(statusText);
        applyStatusBadgeStyle(llmStatusBadge_, llmStatusTone_);
    }
    if (predictorHealthBadge_) {
        predictorHealthBadge_->setText(statusText);
        applyStatusBadgeStyle(predictorHealthBadge_, llmStatusTone_);
    }
    if (llmLatencyBadge_) {
        if (latencyMs > 0) {
            llmLatencyBadge_->setText(QString("%1 ms (SmolLM2-135M)").arg(latencyMs));
        } else {
            llmLatencyBadge_->setText(tr("< 1 ms (N-Gram) / ~15 ms (Neural)"));
        }
        applyStatusBadgeStyle(llmLatencyBadge_, BadgeTone::Info);
    }
}

void SettingsDialog::updateStats(quint64 today, quint64 week, quint64 total) {
    const QLocale locale;
    if (statTodayLabel_) statTodayLabel_->setText(locale.toString(today));
    if (statWeekLabel_) statWeekLabel_->setText(locale.toString(week));
    if (statTotalLabel_) statTotalLabel_->setText(locale.toString(total));
}

void SettingsDialog::followSystemTheme() {
    if (currentTheme_ == ThemePreviewCard::ThemeMode::System) applyTheme(currentTheme_);
}

// ============================================================================
// Text Shortcuts
// ============================================================================
QWidget* SettingsDialog::createShortcutsPage() {
    auto* content = new QWidget();
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(28, 26, 28, 28);
    layout->setSpacing(15);

    auto* headerCol = new QVBoxLayout();
    headerCol->setSpacing(2);
    auto* header = new QLabel(tr("Text Shortcuts"), content);
    header->setObjectName("pageHeader");
    headerCol->addWidget(header);
    auto* sub = new QLabel(tr("Type a short code and a space to insert longer text. Backspace undoes it."), content);
    sub->setObjectName("pageSubtitle");
    sub->setWordWrap(true);
    headerCol->addWidget(sub);
    layout->addLayout(headerCol);

    auto* addCard = createSettingCard();
    auto* addLayout = new QVBoxLayout(addCard);
    addLayout->setContentsMargins(16, 15, 16, 15);
    addLayout->setSpacing(10);
    auto* addTitle = new QLabel(tr("New Shortcut"), addCard);
    addTitle->setObjectName("settingRowTitle");
    addLayout->addWidget(addTitle);

    auto* row = new QHBoxLayout();
    row->setSpacing(10);
    shortcutTriggerEdit_ = new QLineEdit(addCard);
    shortcutTriggerEdit_->setPlaceholderText(tr("Code, e.g. omw"));
    shortcutTriggerEdit_->setFixedWidth(150);
    shortcutTextEdit_ = new QLineEdit(addCard);
    shortcutTextEdit_->setPlaceholderText(tr("Text to insert, e.g. on my way"));
    auto* addBtn = new QPushButton(tr("Add"), addCard);
    addBtn->setObjectName("primaryBtn");
    addBtn->setCursor(Qt::PointingHandCursor);
    addBtn->setMinimumHeight(34);
    connect(addBtn, &QPushButton::clicked, this, &SettingsDialog::onAddShortcutClicked);
    connect(shortcutTextEdit_, &QLineEdit::returnPressed, this, &SettingsDialog::onAddShortcutClicked);
    connect(shortcutTriggerEdit_, &QLineEdit::returnPressed, shortcutTextEdit_, qOverload<>(&QWidget::setFocus));
    row->addWidget(shortcutTriggerEdit_);
    row->addWidget(shortcutTextEdit_, 1);
    row->addWidget(addBtn);
    addLayout->addLayout(row);

    shortcutHintLabel_ = new QLabel(addCard);
    shortcutHintLabel_->setObjectName("settingRowSubtitle");
    shortcutHintLabel_->setWordWrap(true);
    addLayout->addWidget(shortcutHintLabel_);
    layout->addWidget(addCard);

    auto* listCard = createSettingCard();
    auto* listLayout = new QVBoxLayout(listCard);
    listLayout->setContentsMargins(16, 8, 16, 8);
    shortcutListHost_ = new QWidget(listCard);
    auto* rows = new QVBoxLayout(shortcutListHost_);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    listLayout->addWidget(shortcutListHost_);
    layout->addWidget(listCard);
    layout->addStretch(1);

    rebuildShortcutRows();
    return wrapInPageScrollArea(content);
}

bool SettingsDialog::addTextShortcut(const QString& trigger, const QString& text) {
    const QString from = trigger.trimmed(), to = text.trimmed();
    if (to.isEmpty() || !isUsableTrigger(from.toLower().toStdWString())) return false;
    const std::string key = from.toStdString();
    const auto same = [&](const TextReplacement& r) { return QString::fromStdString(r.from).compare(from, Qt::CaseInsensitive) == 0; };
    const auto it = std::find_if(replacements_.begin(), replacements_.end(), same);
    if (it != replacements_.end()) it->to = to.toStdString();
    else replacements_.push_back({key, to.toStdString()});
    rebuildShortcutRows();
    saveToConfig();
    return true;
}

void SettingsDialog::removeTextShortcut(const QString& trigger) {
    const std::string key = trigger.toStdString();
    replacements_.erase(std::remove_if(replacements_.begin(), replacements_.end(), [&](const TextReplacement& r) { return r.from == key; }), replacements_.end());
    rebuildShortcutRows();
    saveToConfig();
}

void SettingsDialog::onAddShortcutClicked() {
    if (shortcutTriggerEdit_->text().trimmed().isEmpty()) { shortcutTriggerEdit_->setFocus(); return; }
    if (shortcutTextEdit_->text().trimmed().isEmpty()) { shortcutTextEdit_->setFocus(); return; }
    if (!addTextShortcut(shortcutTriggerEdit_->text(), shortcutTextEdit_->text())) {
        shortcutHintLabel_->setText(tr("That code will not work. Use letters or numbers with no spaces, periods, commas or slashes."));
        shortcutTriggerEdit_->setFocus();
        shortcutTriggerEdit_->selectAll();
        return;
    }
    shortcutTriggerEdit_->clear();
    shortcutTextEdit_->clear();
    shortcutTriggerEdit_->setFocus();
}

void SettingsDialog::rebuildShortcutRows() {
    if (!shortcutListHost_) return;
    auto* rows = static_cast<QVBoxLayout*>(shortcutListHost_->layout());
    while (QLayoutItem* item = rows->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide(); // deletion waits for the event loop, and it must not show through the new rows until then
            w->deleteLater();
        }
        delete item;
    }
    shortcutHintLabel_->setText(tr("Start a code with a capital to capitalize the text. Click a shortcut below to edit it."));
    if (replacements_.empty()) {
        auto* empty = new QLabel(tr("No shortcuts yet. Good first ones: omw, your email address, or your full name."), shortcutListHost_);
        empty->setObjectName("settingRowSubtitle");
        empty->setAlignment(Qt::AlignCenter);
        empty->setWordWrap(true);
        empty->setContentsMargins(16, 24, 16, 24);
        rows->addWidget(empty);
        return;
    }
    for (size_t i = 0; i < replacements_.size(); ++i) {
        const QString from = QString::fromStdString(replacements_[i].from), to = QString::fromStdString(replacements_[i].to);
        auto* row = new QWidget(shortcutListHost_);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 8, 0, 8);
        line->setSpacing(12);
        auto* code = new QPushButton(from, row);
        code->setObjectName("subtleLinkBtn");
        code->setCursor(Qt::PointingHandCursor);
        code->setMinimumWidth(110);
        code->setStyleSheet("text-align: left;");
        code->setToolTip(tr("Edit this shortcut"));
        connect(code, &QPushButton::clicked, this, [this, from, to]() {
            shortcutTriggerEdit_->setText(from);
            shortcutTextEdit_->setText(to);
            shortcutTextEdit_->setFocus();
        });
        auto* label = new QLabel(row);
        label->setObjectName("settingRowTitle");
        label->setTextFormat(Qt::PlainText);
        label->setText(label->fontMetrics().elidedText(to, Qt::ElideRight, 380));
        label->setToolTip(to);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto* remove = new QPushButton(tr("Remove"), row);
        remove->setObjectName("subtleLinkBtn");
        remove->setCursor(Qt::PointingHandCursor);
        connect(remove, &QPushButton::clicked, this, [this, from]() { removeTextShortcut(from); });
        line->addWidget(code);
        line->addWidget(label, 1);
        line->addWidget(remove);
        rows->addWidget(row);
        if (i + 1 < replacements_.size()) {
            auto* divider = new QFrame(shortcutListHost_);
            divider->setObjectName("settingRowDivider");
            divider->setFrameShape(QFrame::HLine);
            rows->addWidget(divider);
        }
    }
}

// ============================================================================
// Back up and restore
// ============================================================================
void SettingsDialog::onExportSettings() {
    const QString path = QFileDialog::getSaveFileName(this, tr("Export Inline Settings"),
                                                      QDir::homePath() + "/Inline Settings.json", tr("Inline settings (*.json)"));
    if (path.isEmpty()) return;
    AppConfig cfg;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        cfg = sharedConfig;
    }
    if (!saveConfigToFile(cfg, path.toStdString())) {
        QMessageBox::warning(this, tr("Export failed"), tr("Inline could not write to that location. Try another folder."));
    }
}

void SettingsDialog::onImportSettings() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Import Inline Settings"), QDir::homePath(), tr("Inline settings (*.json)"));
    if (path.isEmpty()) return;
    std::ifstream in(path.toStdString(), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    bool ok = false;
    AppConfig imported = deserializeConfig(text, ok);
    if (!ok || text.find("\"masterEnabled\"") == std::string::npos) {
        QMessageBox::warning(this, tr("Import failed"), tr("That file does not contain Inline settings."));
        return;
    }
    if (QMessageBox::question(this, tr("Replace your settings?"),
                              tr("Your current words, shortcuts and settings will be replaced by the ones in this file."),
                              QMessageBox::Cancel | QMessageBox::Yes, QMessageBox::Cancel) != QMessageBox::Yes) return;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        // Excluded apps are named differently on each platform, so they stay as they are on this computer.
        imported.disabledApps = sharedConfig.disabledApps;
        imported.ghostDisabledApps = sharedConfig.ghostDisabledApps;
        imported.onboardingVersion = sharedConfig.onboardingVersion;
        sharedConfig = imported;
    }
    saveConfigToFile(imported);
    loadFromConfig();
    emit configChanged();
}

void SettingsDialog::onDeleteDataClicked() {
    QMessageBox box(QMessageBox::Warning, tr("Delete your Inline data?"),
                    tr("This erases your saved words, text shortcuts, settings, statistics and logs from this %1.").arg(ptext::kDevice),
                    QMessageBox::Cancel, this);
    box.setInformativeText(tr("It cannot be undone. Use Export first if you may want them back. Inline will restart as if newly installed."));
    QPushButton* erase = box.addButton(tr("Delete Data"), QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() == erase) emit deleteDataRequested();
}

void SettingsDialog::onUninstallClicked() {
    std::string whyNot;
    if (!canUninstall(whyNot)) {
        QMessageBox::information(this, tr("Uninstall Inline"), QString::fromStdString(whyNot));
        return;
    }
#ifdef _WIN32
    const QString what = tr("Inline will close and be removed from this PC.");
#else
    const QString what = tr("Inline will close, move to the Trash, and give up its permissions.");
#endif
    QMessageBox box(QMessageBox::Question, tr("Uninstall Inline?"), what, QMessageBox::Cancel, this);
    auto* alsoData = new QCheckBox(tr("Also delete my words, shortcuts and settings"), &box);
    box.setCheckBox(alsoData);
    QPushButton* go = box.addButton(tr("Uninstall"), QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() == go) emit uninstallRequested(alsoData->isChecked());
}

void SettingsDialog::appendLog(const QString& msg) {
    if (liveLogEdit_) {
        QString timestamp = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
        liveLogEdit_->appendPlainText(QString("[%1] %2").arg(timestamp, msg));
        liveLogEdit_->ensureCursorVisible();
    }
}

void SettingsDialog::loadFromConfig() {
    isLoadingConfig_ = true;
    AppConfig cfg;
    bool loadedOk = false;
    std::string configPath = getDefaultConfigPath();
    std::ifstream file(configPath);
    if (file.is_open()) {
        std::string jsonStr((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        cfg = deserializeConfig(jsonStr, loadedOk);
    }
    if (!loadedOk) {
        std::lock_guard<std::mutex> lock(configMutex);
        cfg = sharedConfig;
    }

    if (!isSandboxed() && cfg.launchAtLogin && !isLaunchAtLoginEnabled()) {
        setLaunchAtLogin(true);
    }

    if (masterEnabledToggle_) masterEnabledToggle_->setChecked(cfg.masterEnabled);
    if (launchAtLoginToggle_) launchAtLoginToggle_->setChecked(cfg.launchAtLogin);
    if (singleKeyUndoToggle_) singleKeyUndoToggle_->setChecked(cfg.singleKeyUndoEnabled);
    if (sentenceCorrectionToggle_) sentenceCorrectionToggle_->setChecked(cfg.sentenceCorrectionEnabled);
    if (learnFromUndoToggle_) learnFromUndoToggle_->setChecked(cfg.learnFromUndo);
    replacements_ = cfg.replacements;
    rebuildShortcutRows();
    if (runTogetherToggle_) runTogetherToggle_->setChecked(cfg.splitRunTogetherWords);
    if (ghostEnabledToggle_) ghostEnabledToggle_->setChecked(cfg.ghostTextEnabled);
    if (smartPredictionsToggle_) smartPredictionsToggle_->setChecked(cfg.smartPredictionsEnabled);
    if (acceptKeyCombo_) acceptKeyCombo_->setCurrentIndex(acceptKeyToIndex(cfg.acceptKey));
    if (acceptModeCombo_) acceptModeCombo_->setCurrentIndex(ghostAcceptModeToIndex(cfg.ghostAcceptMode));
    if (predictionLengthCombo_) predictionLengthCombo_->setCurrentIndex(predictionLengthToIndex(cfg.predictionLength));
    if (ghostStyleCombo_) ghostStyleCombo_->setCurrentIndex(ghostStyleToIndex(cfg.ghostStyle));

    auto themeMode = (cfg.appTheme == 2) ? ThemePreviewCard::ThemeMode::Dark
                   : (cfg.appTheme == 0) ? ThemePreviewCard::ThemeMode::System
                   : ThemePreviewCard::ThemeMode::Light;
    applyTheme(themeMode);

    if (sensitivityCombo_) {
        int idx = aggressivenessToSliderPosition(cfg.correctionAggressiveness);
        sensitivityCombo_->setCurrentIndex(idx < 33 ? 0 : (idx < 66 ? 1 : 2));
    }

    if (editDistanceCombo_) {
        editDistanceCombo_->setCurrentIndex(cfg.maxDictionaryEditDistance <= 1 ? 0 : 1);
    }

    if (addWordHotkeyCombo_) {
        addWordHotkeyCombo_->setCurrentIndex(std::clamp(cfg.addWordHotkeyIndex, 0, 5));
    }

    vocabularyWords_.clear();
    for (const auto& w : cfg.ignoreWords) {
        QString qw = QString::fromStdString(w).trimmed();
        if (!qw.isEmpty()) vocabularyWords_.push_back(qw);
    }
    rebuildVocabularyChips();

    disabledAppsList_ = cfg.disabledApps;
    ghostDisabledAppsList_ = cfg.ghostDisabledApps;
    syncManualExcludedEditorsFromState();
    rebuildExcludedAppsRows();

    isLoadingConfig_ = false;
    refreshPermissions();
}

void SettingsDialog::saveToConfig() {
    if (isLoadingConfig_) return;
    AppConfig cfg;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        cfg = sharedConfig;
    }

    if (masterEnabledToggle_) cfg.masterEnabled = masterEnabledToggle_->isChecked();
    if (launchAtLoginToggle_) cfg.launchAtLogin = launchAtLoginToggle_->isChecked();
    if (singleKeyUndoToggle_) cfg.singleKeyUndoEnabled = singleKeyUndoToggle_->isChecked();
    if (sentenceCorrectionToggle_) cfg.sentenceCorrectionEnabled = sentenceCorrectionToggle_->isChecked();
    if (runTogetherToggle_) cfg.splitRunTogetherWords = runTogetherToggle_->isChecked();
    if (learnFromUndoToggle_) cfg.learnFromUndo = learnFromUndoToggle_->isChecked();
    cfg.replacements = replacements_;
    if (ghostEnabledToggle_) cfg.ghostTextEnabled = ghostEnabledToggle_->isChecked();
    if (smartPredictionsToggle_) cfg.smartPredictionsEnabled = smartPredictionsToggle_->isChecked();
    if (acceptKeyCombo_) cfg.acceptKey = acceptKeyFromIndex(acceptKeyCombo_->currentIndex());
    if (acceptModeCombo_) cfg.ghostAcceptMode = ghostAcceptModeFromIndex(acceptModeCombo_->currentIndex());
    if (predictionLengthCombo_) cfg.predictionLength = predictionLengthFromIndex(predictionLengthCombo_->currentIndex());
    if (ghostStyleCombo_) cfg.ghostStyle = ghostStyleFromIndex(ghostStyleCombo_->currentIndex());
    if (addWordHotkeyCombo_) cfg.addWordHotkeyIndex = addWordHotkeyCombo_->currentIndex();
    cfg.appTheme = static_cast<int>(currentTheme_);

    if (sensitivityCombo_) {
        int idx = sensitivityCombo_->currentIndex();
        cfg.correctionAggressiveness = sliderPositionToAggressiveness(idx == 0 ? 20 : (idx == 1 ? 50 : 80));
    }

    if (editDistanceCombo_) {
        cfg.maxDictionaryEditDistance = (editDistanceCombo_->currentIndex() == 0) ? 1 : 2;
    }

    cfg.ignoreWords.clear();
    for (const QString& w : vocabularyWords_) {
        QString trimmed = w.trimmed();
        if (!trimmed.isEmpty()) {
            cfg.ignoreWords.push_back(trimmed.toStdString());
        }
    }

    cfg.disabledApps = disabledAppsList_;
    cfg.ghostDisabledApps = ghostDisabledAppsList_;

    if (!isSandboxed()) setLaunchAtLogin(cfg.launchAtLogin);

    {
        std::lock_guard<std::mutex> lock(configMutex);
        sharedConfig = cfg;
    }

    saveConfigToFile(cfg);

    emit configChanged();
}
