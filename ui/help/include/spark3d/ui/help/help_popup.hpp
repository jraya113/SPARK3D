#pragma once

#include <QFrame>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QStringList>

#include <functional>
#include <utility>

class QLabel;
class QTimer;

namespace spark3d::ui::help {

/// A button may hold a sentence in this property that says why it is grey. The pop-up adds it then.
inline constexpr const char* kHelpNote = "helpNote";

/// What an icon does, with a link to its section in the manual. Unlike a tooltip it stays while the
/// mouse moves from the icon to the link.
class HelpPopup : public QFrame {
    Q_OBJECT
public:
    /// From now on, resting the mouse on a widget or menu entry inside `root` shows its topic. The
    /// object name says which topic that is. Everything else keeps its ordinary tooltip.
    static HelpPopup* Install(QWidget* root);

    /// Pressing a button or menu entry for a moment shows its topic too, and does not run it. For fingers, which
    /// cannot rest on an icon.
    void ShowOnHold();

    /// Says which keys the pop-up shows for a topic with these names. Without it, they are those of the registry.
    void SetShortcuts(std::function<QString(const QStringList& ids)> shortcutOf) { shortcutOf_ = std::move(shortcutOf); }

    /// The topic on show, or an empty string.
    [[nodiscard]] QString CurrentTopic() const;

    /// Opens the manual at the topic on show, or at the start.
    void OpenManualHere();

    /// Listens to a question about the topic on show. Only where the program has a microphone.
    void AskHere();

    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    explicit HelpPopup(QWidget* root);

    /// Shows the topic for `name`. `source` is what the mouse rests on, and `edge` is what the
    /// pop-up may not cover, both on the screen.
    bool ShowFor(const QString& name, const QString& note, const QRect& source, const QRect& edge, bool beside);
    bool ShowForWidget(QWidget* widget, const QPoint& at);
    [[nodiscard]] bool BelongsToRoot(const QWidget* widget) const;
    void HideWhenLeft();
    /// Follows a press that may become a hold. Returns whether the event ends here.
    bool FollowHold(QObject* watched, QEvent* event);
    void Held();
    [[nodiscard]] int Scaled(int pixels) const { return static_cast<int>(pixels * scale_ + 0.5); }
    /// Hides the pop-up and any open menu, and returns the topic that was on show.
    QString Leave();
    void UpdateColors();

    QPointer<QWidget> root_;
    std::function<QString(const QStringList&)> shortcutOf_;
    QLabel* icon_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* shortcut_ = nullptr;
    QLabel* text_ = nullptr;
    QLabel* note_ = nullptr;
    QLabel* link_ = nullptr;
    QLabel* askIcon_ = nullptr;
    QLabel* ask_ = nullptr;
    QTimer* watch_ = nullptr;
    QString topic_;
    QRect stay_;     // The way from the icon to the pop-up
    int awayMs_ = 0; // How long the mouse has been somewhere else
    bool swallowRelease_ = false;
    QTimer* hold_ = nullptr;     // Only with ShowOnHold
    QPointer<QWidget> pressed_;  // What the finger is on
    QPoint pressedAt_;           // In `pressed_`
    bool opensMenu_ = false;     // `pressed_` opens its menu when the finger leaves, not at once as usual
    double scale_ = 1.0;         // Of texts and pictures. For fingers they are as large as in the window
    bool held_ = false;          // The finger is still down after the pop-up came
};

} // namespace spark3d::ui::help
