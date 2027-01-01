#include "spark3d/ui/desktop/touch_dialogs.hpp"

#include "choice_search.hpp"
#include "theme.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QEvent>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QTextEdit>
#include <QTimer>
#include <QVariant>
#include <QWindow>

#include <algorithm>
#include <chrono>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kFrame = 2;
/// Until Android's keyboard is closed, as in text_input_pause.cpp
constexpr std::chrono::milliseconds kUntilClosed{700};

/// Lies over a dialog, so that no kind of dialog has to know about it.
class DialogFrame final : public QWidget {
public:
    explicit DialogFrame(QWidget* dialog) : QWidget(dialog) {
        setObjectName(QStringLiteral("touchDialogFrame"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
    }

    static void Fit(QWidget* dialog, bool make) {
        auto* frame = dialog->findChild<QWidget*>(QStringLiteral("touchDialogFrame"), Qt::FindDirectChildrenOnly);
        if (!frame && make) {
            frame = new DialogFrame(dialog);
            frame->show();
        }
        if (frame) {
            frame->setGeometry(dialog->rect());
            frame->raise();
        }
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setPen(QPen(CurrentTheme().border, kFrame));
        painter.drawRect(rect().adjusted(kFrame / 2, kFrame / 2, -kFrame / 2, -kFrame / 2));
    }
};

bool IsDialog(const QWidget* widget) { return widget && widget->isWindow() && qobject_cast<const QDialog*>(widget); }

bool TakesText(const QWidget* widget) {
    if (!widget || !widget->isEnabled() || !widget->testAttribute(Qt::WA_InputMethodEnabled)) {
        return false;
    }
    const QVariant takes = widget->inputMethodQuery(Qt::ImEnabled);
    return !takes.isValid() || takes.toBool(); // Fields with several lines give no answer, and Qt takes that as a yes.
}

/// Android marks the cursor of a text field with a drop. Once the field has lost the keyboard for good, Qt no longer
/// takes the drop away, so this does it when the finger touches anything else.
void HideCursorMark(const QWidget* touched) {
    const auto* field = QApplication::focusWidget();
    if (!touched || touched == field || !TakesText(field) || field->isAncestorOf(touched) || touched->isAncestorOf(field)) {
        return;
    }
    auto* method = QGuiApplication::inputMethod();
    method->reset();                         // Forgets the mark
    method->update(Qt::ImCursorRectangle); // Draws what is left of it
}

/// Whether a press can close a dialog or open another one. A button with a menu opens that at the press.
bool IsButtonOfDialog(const QPushButton& button) {
    const QWidget* above = &button;
    while (above && !qobject_cast<const QDialog*>(above)) {
        above = above->parentWidget();
    }
    return above && !button.menu();
}

/// Opens the list of a choice after this touch has ended for everyone. A list of its own is a window, and Android's
/// keyboard must not ask for the text while one opens, or Qt ends the program. So the keyboard goes away first.
void OpenSoon(QComboBox& choice) {
    QTimer::singleShot(0, &choice, [&choice]() {
        if (!choice.isVisible() || OpenInPanel(choice)) {
            return;
        }
        auto* method = QGuiApplication::inputMethod();
        const bool isTyping = method->isVisible();
        if (isTyping) {
            method->hide();
        }
        QTimer::singleShot(isTyping ? kUntilClosed : std::chrono::milliseconds{0}, &choice, [&choice]() {
            if (choice.isVisible() && !choice.view()->isVisible()) {
                choice.showPopup();
            }
        });
    });
}

/// Where the keyboard is, in the units of windows. Empty when it is closed, and sometimes also when Android does not tell.
QRect KeyboardPlace() {
    const QRectF place = QGuiApplication::inputMethod()->keyboardRectangle();
#ifdef Q_OS_ANDROID
    const auto* window = QGuiApplication::focusWindow();
    return FromPixels(place, window ? window->devicePixelRatio() : qGuiApp->devicePixelRatio());
#else
    return place.toRect();
#endif
}

/// Qt looks only at the text that is already in the field, so the hint would shine through a word that is still underlined.
void ShowHint(QPlainTextEdit& field, bool on) {
    constexpr const char* kHidden = "hiddenHint";
    if (!on && !field.placeholderText().isEmpty()) {
        field.setProperty(kHidden, field.placeholderText());
        field.setPlaceholderText({});
    } else if (const QVariant hint = field.property(kHidden); on && hint.isValid()) {
        field.setProperty(kHidden, {});
        field.setPlaceholderText(hint.toString());
    }
}

/// Shows the field again that someone types in, after its list or area has become lower.
void ShowField(QWidget* field) {
    for (auto* above = field ? field->parentWidget() : nullptr; above && !above->isWindow(); above = above->parentWidget()) {
        if (auto* list = qobject_cast<QAbstractItemView*>(above)) {
            list->scrollTo(list->currentIndex());
        } else if (auto* area = qobject_cast<QScrollArea*>(above)) {
            area->ensureWidgetVisible(field);
        }
    }
}

} // namespace

QRect AboveKeyboard(const QRect& dialog, int screenTop, int keyboardTop) {
    const int height = std::min(dialog.height(), std::max(keyboardTop - screenTop, 1));
    return {dialog.x(), std::min(dialog.y(), keyboardTop - height), dialog.width(), height};
}

QRect FromPixels(const QRectF& place, double scale) {
    return QRectF(place.topLeft() / scale, place.size() / scale).toRect();
}

bool PressBack() {
    if (auto* method = QGuiApplication::inputMethod(); method->isVisible()) {
        method->hide();
        return true;
    }
    QWindow* window = QGuiApplication::focusWindow();
    QWindow* dialog = QGuiApplication::modalWindow(); // It keeps every key from the windows below it.
    if (dialog && (!window || (window != dialog && !dialog->isAncestorOf(window, QWindow::IncludeTransients)))) {
        window = dialog;
    }
    if (!window) {
        return false;
    }
    const QPointer<QWindow> receiver = window;
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Back, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &press);
    if (!receiver) {
        return true;
    }
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Back, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &release);
    return release.isAccepted();
}

TouchDialogs::TouchDialogs(QApplication& app, std::function<bool()> goBack, std::function<bool()> isTyping, std::function<QRect()> keyboard)
    : QObject(&app), goBack_(std::move(goBack)), isTyping_(std::move(isTyping)), keyboard_(std::move(keyboard)) {
    if (!isTyping_) {
        isTyping_ = []() { return QGuiApplication::inputMethod()->isVisible(); };
    }
    if (!keyboard_) {
        keyboard_ = KeyboardPlace;
    }
    app.installEventFilter(this);
    connect(QGuiApplication::inputMethod(), &QInputMethod::keyboardRectangleChanged, this, [this]() {
        if (auto* window = QApplication::activeWindow(); IsDialog(window)) {
            MakeRoomSoon(window, false);
        }
        GoBackSoon();
    });
    connect(QGuiApplication::inputMethod(), &QInputMethod::visibleChanged, this, &TouchDialogs::GoBackSoon);
}

void TouchDialogs::MakeRoomSoon(QWidget* dialog, bool mayOpen) {
    const bool waits = !typing_.isNull();
    mayOpen_ = mayOpen || (mayOpen_ && typing_ == dialog);
    typing_ = dialog;
    if (!waits) {
        QTimer::singleShot(0, this, [this]() { // The dialog may be in the middle of its own layout.
            if (const QPointer<QWidget> now = std::exchange(typing_, nullptr)) {
                MakeRoom(now);
            }
        });
    }
}

void TouchDialogs::MakeRoom(QWidget* dialog) {
    if (!dialog->isVisible() || dialog->isMaximized() || dialog->isFullScreen() || !TakesText(dialog->focusWidget())) {
        return;
    }
    QRect place = dialog->geometry();
    const int top = dialog->screen()->availableGeometry().top() + place.top() - dialog->frameGeometry().top(); // Below a title bar
    if (const QRect keyboard = keyboard_(); !keyboard.isEmpty()) {
        if (moved_ == dialog) {
            place.setHeight(std::max(heightBefore_, place.height()));
        }
        place = AboveKeyboard(place, top, keyboard.top());
    } else if (mayOpen_ || isTyping_()) { // Without a word from Android, the top of the screen is the best guess.
        place.moveTop(std::min(place.top(), top));
    }
    if (const QRect before = dialog->geometry(); place != before) {
        if (moved_ != dialog) {
            moved_ = dialog;
            topBefore_ = before.top();
            heightBefore_ = 0;
        }
        heightBefore_ = std::max(heightBefore_, before.height());
        dialog->setGeometry(place);
        ShowField(dialog->focusWidget());
    }
}

void TouchDialogs::GoBackSoon() {
    if (moved_ && keyboard_().isEmpty() && !isTyping_()) {
        QTimer::singleShot(kUntilClosed, this, &TouchDialogs::GoBackToPlace); // It may only go from one field to the next.
    }
}

void TouchDialogs::GoBackToPlace() {
    if (!moved_ || !keyboard_().isEmpty() || isTyping_()) {
        return;
    }
    if (const QPointer<QWidget> dialog = std::exchange(moved_, nullptr); dialog->isVisible()) {
        const QRect now = dialog->geometry();
        dialog->setGeometry(now.x(), topBefore_, now.width(), std::max(heightBefore_, now.height()));
    }
}

bool TouchDialogs::GoBack(QWidget* receiver, QKeyEvent& event) {
    QWidget* popup = QApplication::activePopupWidget();
    QWidget* window = popup ? popup : receiver->window();
    if (event.type() == QEvent::KeyPress) {
        closing_ = window;
    } else if (closing_ != window) {
        // The press closed the window or opened another one.
    } else if (qobject_cast<QMainWindow*>(window)) {
        event.setAccepted(goBack_ && goBack_());
        return true;
    } else {
        // Later, because a window may ask something before it closes.
        QTimer::singleShot(0, window, [window]() { window->close(); });
    }
    event.accept();
    return true;
}

bool TouchDialogs::WaitsForKeyboard(QPushButton& button, const QEvent& event) {
    const auto& mouse = static_cast<const QMouseEvent&>(event);
    if (mouse.button() != Qt::LeftButton) {
        return false;
    }
    if (event.type() != QEvent::MouseButtonRelease) {
        if (!isTyping_() || !IsButtonOfDialog(button)) {
            return false;
        }
        pressed_ = &button;
        button.setDown(button.isEnabled());
        return true;
    }
    if (pressed_ != &button) {
        return false;
    }
    pressed_ = nullptr;
    button.setDown(false);
    if (button.isEnabled() && button.rect().contains(mouse.position().toPoint())) {
        QGuiApplication::inputMethod()->hide();
        QTimer::singleShot(kUntilClosed, &button, [&button]() {
            if (button.isVisible()) {
                button.click();
            }
        });
    }
    return true;
}

bool TouchDialogs::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
        HideCursorMark(qobject_cast<QWidget*>(watched));
        if (auto* list = qobject_cast<QComboBox*>(watched); list && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            pressed_ = list;
            return true;
        }
        if (auto* button = qobject_cast<QPushButton*>(watched); button && WaitsForKeyboard(*button, *event)) {
            return true;
        }
        break;
    case QEvent::MouseButtonRelease:
        if (auto* list = qobject_cast<QComboBox*>(watched); list && pressed_ == list) {
            pressed_ = nullptr;
            if (list->isEnabled() && list->rect().contains(static_cast<QMouseEvent*>(event)->position().toPoint())) {
                list->setFocus(Qt::MouseFocusReason);
                OpenSoon(*list);
            }
            return true;
        }
        if (auto* button = qobject_cast<QPushButton*>(watched); button && WaitsForKeyboard(*button, *event)) {
            return true;
        }
        break;
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
        if (auto* key = static_cast<QKeyEvent*>(event); key->key() == Qt::Key_Back) {
            if (auto* receiver = qobject_cast<QWidget*>(watched)) {
                return GoBack(receiver, *key);
            }
        }
        break;
    case QEvent::Show:
    case QEvent::Resize:
        if (auto* dialog = qobject_cast<QWidget*>(watched); IsDialog(dialog)) {
            DialogFrame::Fit(dialog, event->type() == QEvent::Show);
            MakeRoomSoon(dialog, event->type() == QEvent::Show);
        }
        break;
    case QEvent::FocusIn:
        // The drop in a field with several lines sometimes outlives its dialog, whatever is hidden later. So it never comes.
        if (auto* field = qobject_cast<QWidget*>(watched); qobject_cast<QPlainTextEdit*>(field) || qobject_cast<QTextEdit*>(field)) {
            field->setInputMethodHints(field->inputMethodHints() | Qt::ImhNoTextHandles);
        }
        if (auto* field = qobject_cast<QWidget*>(watched); field && IsDialog(field->window())) {
            MakeRoomSoon(field->window(), true);
        }
        break;
    case QEvent::InputMethod:
        if (auto* field = qobject_cast<QPlainTextEdit*>(watched)) {
            ShowHint(*field, static_cast<const QInputMethodEvent*>(event)->preeditString().isEmpty());
        }
        break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace spark3d::ui::desktop
