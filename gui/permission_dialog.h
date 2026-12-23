#pragma once

#include <QDialog>
#include <QString>
#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTimer;
class AccessPicture;
class ToggleSwitch;

// First-run setup, three screens that each ask for one thing:
//   1. Make a typo and watch it get fixed, by the real engine.
//   2. Turn Inline on, next to a picture of exactly what to click. Moves along by itself.
//   3. A short checklist that ticks itself.
class PermissionDialog : public QDialog {
    Q_OBJECT
public:
    static constexpr int kTypoSlide = 0;
    static constexpr int kAccessSlide = 1;
    static constexpr int kFinishSlide = 2;
    static constexpr int kSlideCount = 3;

    // Supplied once by the app. Both may be left empty.
    struct EngineHooks {
        std::function<QString(const QString& word, const QString& previousWord)> preview; // empty = no correction
        std::function<quint64()> correctionsMade; // rises when the running engine fixes something by itself
    };
    static void setEngineHooks(EngineHooks hooks);

    explicit PermissionDialog(QWidget* parent = nullptr, int initialSlide = kTypoSlide);

    static bool areAllPermissionsGranted();
    void setCurrentSlide(int index);
    int currentSlide() const;
    bool isDarkMode() const { return dark_; }
    bool addName(const QString& name);
    QLineEdit* typoField() const { return typoInput_; }
    bool typoFixed() const { return typoFixed_; }
    bool nameAdded() const { return nameAdded_; }

public slots:
    void checkPermissions();
    void toggleTheme();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    QWidget* buildTypoSlide();
    QWidget* buildAccessSlide();
    QWidget* buildFinishSlide();
    void applyTheme();
    void onTypoEdited(const QString& text);
    void markTypoFixed(const QString& message);
    void refreshChecklist();
    void openMissingPermission();

    struct ChecklistRow { QLabel* tick = nullptr; QLabel* detail = nullptr; QWidget* control = nullptr; };
    ChecklistRow addChecklistRow(QWidget* list, const QString& title, const QString& detail, QWidget* control);
    void setRowDone(ChecklistRow& row, bool done, const QString& detail);

    bool dark_ = false;
    bool typoFixed_ = false;
    bool nameAdded_ = false;
    int accessState_ = -1; // what the access screen currently shows

    QStackedWidget* slides_ = nullptr;
    QPushButton* backButton_ = nullptr;
    QLabel* stepLabel_ = nullptr;

    QLineEdit* typoInput_ = nullptr;
    QLabel* typoResult_ = nullptr;
    QString typoBefore_, typoAfter_;
    quint64 correctionsAtStart_ = 0;

    QLabel* accessTitle_ = nullptr;
    QLabel* accessText_ = nullptr;
    QLabel* accessHint_ = nullptr;
    QPushButton* accessButton_ = nullptr;
    QPushButton* accessHelp_ = nullptr;
    QPushButton* accessSkip_ = nullptr;
    AccessPicture* accessPicture_ = nullptr;

    ChecklistRow runningRow_, typoRow_, nameRow_, ghostRow_;
    QLineEdit* nameInput_ = nullptr;
    ToggleSwitch* ghostToggle_ = nullptr;
    QTimer* pollTimer_ = nullptr;
};
