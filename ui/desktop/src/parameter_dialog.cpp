#include "parameter_dialog.hpp"

#include "parameter_dialog_parts.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/touch/finger_lists.hpp"
#include "theme.hpp"
#include "touch_keys.hpp"
#include "whole_value_clicks.hpp"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QEventLoop>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;

namespace {

constexpr int kTouchWidth = 330;

/// Letters and keys such as Home find an entry in a list. Without this, they would run the command
/// that has the letter as its shortcut.
bool IsPlain(const QKeyEvent& key) {
    return !(key.modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
}

/// The open list of a drop-down box handles these itself, and as early as this event.
bool EndsList(const QKeyEvent& key) {
    return key.key() == Qt::Key_Return || key.key() == Qt::Key_Enter || key.key() == Qt::Key_Escape;
}

/// The unit of the document that the panel belongs to.
document::LengthUnit UnitOf(const QWidget* widget) {
    const auto* workspace = WorkspaceOf(widget);
    return workspace ? workspace->Unit() : document::LengthUnit::Millimeter;
}

} // namespace

void ParameterDialog::MakeHeader(const QString& title, bool byTouch, QVBoxLayout* column) {
    header_ = new QWidget(this);
    header_->setObjectName(QStringLiteral("panelHeader"));
    header_->setCursor(Qt::SizeAllCursor);
    header_->installEventFilter(this);
    auto* headerRow = new QHBoxLayout(header_);
    headerRow->setContentsMargins(8, 3, 3, 3);
    auto* caption = new QLabel(title, header_);
    caption->setObjectName(QStringLiteral("panelTitle"));
    caption->setAttribute(Qt::WA_TransparentForMouseEvents);
    headerRow->addWidget(caption, 1);
    if (!byTouch && workspace_ && parentWidget() == workspace_) {
        placeButton_ = new QToolButton(header_);
        placeButton_->setObjectName(QStringLiteral("panelPlace"));
        placeButton_->setText(QStringLiteral("\u22ee"));
        placeButton_->setCursor(Qt::ArrowCursor);
        placeButton_->setFocusPolicy(Qt::NoFocus);
        placeButton_->setPopupMode(QToolButton::InstantPopup);
        placeButton_->setToolTip(tr("Dock this panel, or give it a window of its own"));
        placeButton_->setMenu(MakePanelPlaceMenu(placeButton_, [this](PanelPlace place) { GoTo(place, std::nullopt); }));
        headerRow->addWidget(placeButton_);
        header_->setToolTip(tr("Drag it to an edge of the 3D view to dock it, or out of the window"));
    }
    auto* close = new QToolButton(header_);
    close->setText(QStringLiteral("\u00d7"));
    close->setObjectName(QStringLiteral("panelClose"));
    close->setCursor(Qt::ArrowCursor);
    close->setToolTip(tr("Cancel (Esc)"));
    connect(close, &QToolButton::clicked, this, &QDialog::reject);
    headerRow->addWidget(close);
    column->addWidget(header_);
}

void ParameterDialog::MakeFooter(QVBoxLayout* column, bool byTouch) {
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("panelMessage"));
    message_->setWordWrap(true);
    message_->hide();
    auto* footer = new QHBoxLayout();
    footer->setContentsMargins(8, 8, 8, 8);
    footer->addStretch(1);
    ok_ = new QPushButton(tr("OK"), this);
    ok_->setObjectName(QStringLiteral("okButton"));
    ok_->setDefault(true);
    cancel_ = new QPushButton(tr("Cancel"), this);
    cancel_->setObjectName(QStringLiteral("cancelButton"));
    repeat_ = new QPushButton(QStringLiteral("+"), this);
    repeat_->setObjectName(QStringLiteral("repeatButton"));
    repeat_->setToolTip(tr("Apply and start the same command again"));
    for (auto* button : {cancel_, repeat_}) {
        button->setAutoDefault(false);
    }
    connect(ok_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    connect(repeat_, &QPushButton::clicked, this, &ParameterDialog::ApplyAndRepeat);
    footer->addWidget(ok_);
    footer->addWidget(cancel_);
    footer->addWidget(repeat_);
    column->addLayout(footer);
    column->addWidget(message_); // Below the buttons and the fields, so that none of them moves when it comes and goes
    if (byTouch) {
        ui::touch::ScrollByFinger(*scroll_);
        keys_ = new TouchKeys(this); // Below the buttons, which stay where they are
        keys_->hide();
        column->addWidget(keys_);
    }
    column->addStretch(1);
}

ParameterDialog::ParameterDialog(const QString& title, QWidget* parent)
    : QDialog(HostOr(parent)), unit_(UnitOf(parent)), workspace_(const_cast<DesktopWorkspace*>(WorkspaceOf(parent))) {
    setObjectName(QStringLiteral("commandPanel"));
    setWindowTitle(title);
    setWindowFlags(Qt::Widget); // Part of the window, not a window of its own
    setAttribute(Qt::WA_StyledBackground);
    const bool byTouch = State().host != nullptr;
    setStyleSheet(PanelStyle(CurrentTheme()) + (byTouch ? TouchPanelStyle() : QString()));
    width_ = byTouch ? kTouchWidth : kWidth;
    setFixedWidth(width_);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(1, 1, 1, 1);
    column->setSpacing(0);

    MakeHeader(title, byTouch, column);

    // The inputs scroll when the panel would be taller than the view. The buttons stay in sight.
    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("panelScroll"));
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setFocusPolicy(Qt::NoFocus);
    scroll_->setFixedHeight(0);
    auto* inputs = new QWidget(scroll_);
    inputs->setObjectName(QStringLiteral("panelInputs"));
    auto* inputColumn = new QVBoxLayout(inputs);
    inputColumn->setContentsMargins(0, 0, 0, 0);
    inputColumn->setSpacing(0);
    for (auto*& slot : slots_) {
        slot = new QWidget(inputs);
        slot->hide();
        inputColumn->addWidget(slot);
    }
    inputColumn->addStretch(1);
    scroll_->setWidget(inputs);
    column->addWidget(scroll_);

    MakeFooter(column, byTouch);
}

ParameterDialog::~ParameterDialog() = default;

void ParameterDialog::SetOnlyButton(const QString& text, std::function<void()> action) {
    ok_->setText(text);
    disconnect(ok_, &QPushButton::clicked, this, nullptr);
    connect(ok_, &QPushButton::clicked, this, [action = std::move(action)]() { action(); });
    cancel_->hide();
    repeat_->hide();
}

void ParameterDialog::SetHint(const QString& hint) {
    const bool isWrong = !message_->text().isEmpty() && !message_->property("hint").toBool();
    hint_ = hint;
    if (!isWrong) {
        SetMessage({});
    }
}

void ParameterDialog::SetMessage(const QString& problem) {
    const QString& message = problem.isEmpty() ? hint_ : problem;
    if (const bool isHint = problem.isEmpty(); message_->property("hint").toBool() != isHint) {
        message_->setProperty("hint", isHint);
        message_->style()->unpolish(message_);
        message_->style()->polish(message_);
    }
    if (message_->text() == message) {
        return;
    }
    // Where the fields scroll, giving the room of the message back to them would move them under the mouse.
    const bool keepsRoom = message.isEmpty() && message_->isVisible() && scroll_->verticalScrollBarPolicy() != Qt::ScrollBarAlwaysOff;
    message_->setMinimumHeight(keepsRoom ? message_->height() : 0);
    QSizePolicy policy = message_->sizePolicy();
    policy.setRetainSizeWhenHidden(keepsRoom);
    message_->setSizePolicy(policy);
    message_->setText(message);
    message_->setVisible(!message.isEmpty());
    QTimer::singleShot(0, this, &ParameterDialog::PlaceInHost);
}

void ParameterDialog::FitSoon() {
    QTimer::singleShot(0, this, &ParameterDialog::PlaceInHost);
}

QString ParameterDialog::Message() const {
    return message_->text();
}

std::pair<QAbstractSpinBox*, QString> ParameterDialog::WrongNumber() const {
    for (auto* input : scroll_->widget()->findChildren<QAbstractSpinBox*>()) {
        const auto* value = qobject_cast<const ValueBox*>(input);
        const auto* count = qobject_cast<const CountBox*>(input);
        QString problem = value ? value->Problem() : count ? count->Problem()
                                                           : QString();
        if (problem.isEmpty() || input->isHidden() || !input->isEnabled()) {
            continue;
        }
        for (const auto* form : forms_) {
            if (const auto* label = form ? qobject_cast<QLabel*>(form->labelForField(input)) : nullptr; label && !label->text().isEmpty()) {
                const QString name = label->text().trimmed();
                problem = tr("%1 %2").arg(name.endsWith(QLatin1Char(':')) ? name : name + QLatin1Char(':'), problem);
            }
        }
        return {input, problem};
    }
    return {nullptr, QString()};
}

void ParameterDialog::TellWrongNumber() {
    // A click on a button is about to be handled. The panel must not grow under the mouse.
    if (qobject_cast<QAbstractButton*>(QApplication::focusWidget())) {
        return;
    }
    if (const auto [input, wrong] = WrongNumber(); input) {
        numberMessage_ = wrong;
        SetMessage(wrong);
    }
}

void ParameterDialog::WatchNumber(QAbstractSpinBox* input) {
    connect(input->findChild<QLineEdit*>(), &QLineEdit::textChanged, this, [this]() {
        if (!numberMessage_.isEmpty() && WrongNumber().second != numberMessage_) {
            if (Message() == numberMessage_) {
                SetMessage({});
            }
            numberMessage_.clear();
        }
    });
}

bool ParameterDialog::MayAccept() {
    if (!IsComplete()) {
        return false;
    }
    if (const auto [input, wrong] = WrongNumber(); input) {
        numberMessage_ = wrong;
        SetMessage(wrong);
        input->setFocus();
        input->selectAll();
        return false;
    }
    const QString problem = check_ ? check_() : QString();
    SetMessage(problem);
    return problem.isEmpty();
}

void ParameterDialog::accept() {
    if (MayAccept()) {
        QDialog::accept();
    }
}

void ParameterDialog::ApplyAndRepeat() {
    if (MayAccept()) {
        State().repeat = true;
        QDialog::accept();
    }
}

bool ParameterDialog::Run() {
    if (auto* other = State().open.data()) {
        other->reject(); // Commands started through RunCommand have closed it already.
    }
    State().open = this;
    State().repeat = false;
    if (!active_) {
        const auto next = std::find_if(fields_.begin(), fields_.end(), [](const auto& field) { return field->shown; });
        Activate(next == fields_.end() ? nullptr : next->get());
    } else if (!borrowed_) {
        emit FieldActivated(); // The command may have begun to listen only after the field was added.
    }
    parentWidget()->installEventFilter(this);
    for (auto* input : scroll_->widget()->findChildren<QWidget*>()) {
        if (qobject_cast<QAbstractSpinBox*>(input) || qobject_cast<QComboBox*>(input)) {
            input->setFocusPolicy(Qt::StrongFocus); // The wheel alone gives no focus.
            input->installEventFilter(this);
        }
    }
    for (auto* choice : findChildren<QComboBox*>()) {
        choice->view()->installEventFilter(this);
    }
    const auto numbers = scroll_->widget()->findChildren<QAbstractSpinBox*>();
    if (keys_ && !numbers.isEmpty()) {
        keys_->show();
        for (auto* number : numbers) {
            WholeValueClicks::AlwaysSelect(*number); // Its keys replace the whole value.
        }
    }
    if (placeButton_) {
        GoTo(SavedPanelPlace(), std::nullopt);
    }
    show();
    PlaceInHost();
    raise();
    if (auto* text = qobject_cast<QPlainTextEdit*>(focusWidget())) {
        text->setFocus(); // The command asked for it.
    } else if (auto* first = findChild<QAbstractSpinBox*>()) {
        first->setFocus();
        first->selectAll();
    } else {
        ok_->setFocus();
    }
    if (workspace_) {
        emit workspace_->PanelStateChanged();
    }
    QEventLoop loop;
    connect(this, &QDialog::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (State().open == this) {
        State().open = nullptr;
    }
    if (workspace_) {
        emit workspace_->PanelStateChanged();
    }
    const bool accepted = result() == Accepted;
    const bool hadKeyboard = isWindow() && isActiveWindow();
    hide();
    if (hadKeyboard) {
        parentWidget()->activateWindow();
    }
    parentWidget()->setFocus();
    return accepted;
}

bool ParameterDialog::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        // Esc and Enter belong to the panel, not to a command with the same shortcut.
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter ||
            (IsPlain(*static_cast<QKeyEvent*>(event)) && (qobject_cast<QComboBox*>(focusWidget()) || qobject_cast<QAbstractItemView*>(focusWidget())))) {
            event->accept();
            return true;
        }
    }
    return QDialog::event(event);
}

bool ParameterDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize) {
        PlaceInHost();
    } else if (event->type() == QEvent::ShortcutOverride && qobject_cast<QAbstractItemView*>(watched) &&
               IsPlain(*static_cast<QKeyEvent*>(event)) && !EndsList(*static_cast<QKeyEvent*>(event))) {
        event->accept(); // The open list of a drop-down box is a window of its own.
        return true;
    } else if (event->type() == QEvent::Wheel && watched != header_ && watched != parentWidget()) {
        if (const auto* input = qobject_cast<QWidget*>(watched); input && !input->hasFocus()) {
            event->ignore(); // Scrolls the panel instead of changing a value on the way
            return true;
        }
    } else if (placeButton_ && Column() && watched == Column()->parentWidget() && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        QTimer::singleShot(0, this, &ParameterDialog::PlaceInHost); // The window has not moved its columns yet.
    } else if (watched == header_ && event->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
        pressedAt_ = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
        dragFrom_ = mapFromGlobal(pressedAt_);
        if (isWindow() && QGuiApplication::platformName().startsWith(QLatin1String("wayland")) && windowHandle()->startSystemMove()) {
            dragFrom_.reset(); // Programs may not move their own windows there.
        }
    } else if (dragFrom_ && watched == header_ && event->type() == QEvent::MouseMove) {
        Drag(static_cast<QMouseEvent*>(event)->globalPosition().toPoint());
    } else if (dragFrom_ && watched == header_ && event->type() == QEvent::MouseButtonRelease) {
        EndDrag(static_cast<QMouseEvent*>(event)->globalPosition().toPoint());
    }
    return QDialog::eventFilter(watched, event);
}

ParameterDialog* ParameterDialog::Current() {
    return State().open.data();
}

bool ParameterDialog::GiveWay() {
    if (!unsaved_ || !unsaved_()) {
        reject();
        return true;
    }
    const auto answer = QMessageBox::question(this, tr("Keep the Changes?"),
                                              tr("The panel \"%1\" has changes that are not in the model yet. Save keeps them.").arg(windowTitle()),
                                              QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel) {
        return false;
    }
    if (answer == QMessageBox::Discard) {
        reject();
        return true;
    }
    accept();
    return result() == Accepted; // A wrong value keeps it open, with the reason.
}

void ParameterDialog::RunCommand(QObject* context, const std::function<void()>& command) {
    if (QPointer<ParameterDialog> open = Current()) {
        if (open->GiveWay()) {
            // The command that opened the panel must return first.
            QTimer::singleShot(0, context, [context, command]() { RunCommand(context, command); });
        }
        return;
    }
    if (QApplication::activeModalWidget()) { // The command before this one still asks something.
        QTimer::singleShot(100, context, [context, command]() { RunCommand(context, command); });
        return;
    }
    State().repeat = false;
    command();
    if (std::exchange(State().repeat, false)) {
        QTimer::singleShot(0, context, [context, command]() { RunCommand(context, command); });
    }
}

bool ParameterDialog::WillRepeat() {
    return State().repeat;
}

QWidget* ParameterDialog::HostOr(QWidget* usual) {
    return State().host ? State().host.data() : usual;
}

void ParameterDialog::SetHost(QWidget* host, bool atRightEdge) {
    if (auto* open = Current()) {
        open->reject();
    }
    State().host = host;
    State().atRightEdge = atRightEdge;
}

} // namespace spark3d::ui::desktop
