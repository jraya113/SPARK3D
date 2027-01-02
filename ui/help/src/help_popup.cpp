#include "spark3d/ui/help/help_popup.hpp"

#include "spark3d/ui/help/ask_window.hpp"
#include "spark3d/ui/help/manual.hpp"
#include "spark3d/ui/help/manual_window.hpp"
#include "spark3d/ui/icons/icon_library.hpp"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QDialog>
#include <QFontInfo>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QScreen>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::help {

namespace {

constexpr int kWidth = 300;
constexpr int kGap = 4;
constexpr int kTextPixels = 12;
constexpr int kPollMs = 80;
constexpr int kGraceMs = 450;
constexpr int kHoldMs = 700; // As on the tablet

QRect OnScreen(const QWidget& widget, const QRect& area) {
    return {widget.mapToGlobal(area.topLeft()), area.size()};
}

/// The space between two rectangles that lie below or beside each other, as wide as both together.
QRect Between(const QRect& a, const QRect& b) {
    const QRect both = a.united(b);
    if (a.bottom() < b.top()) {
        return {QPoint(both.left(), a.bottom()), QPoint(both.right(), b.top())};
    }
    if (b.bottom() < a.top()) {
        return {QPoint(both.left(), b.bottom()), QPoint(both.right(), a.top())};
    }
    if (a.right() < b.left()) {
        return {QPoint(a.right(), both.top()), QPoint(b.left(), both.bottom())};
    }
    return {QPoint(b.right(), both.top()), QPoint(a.left(), both.bottom())};
}

} // namespace

HelpPopup* HelpPopup::Install(QWidget* root) {
    auto* popup = new HelpPopup(root);
    qApp->installEventFilter(popup);
    return popup;
}

HelpPopup::HelpPopup(QWidget* root)
    : QFrame(root, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus),
      root_(root) {
    setObjectName(QStringLiteral("helpPopup"));
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFrameShape(QFrame::NoFrame);

    const auto label = [this](const char* name) {
        auto* out = new QLabel(this);
        out->setObjectName(QString::fromLatin1(name));
        out->setTextFormat(Qt::RichText);
        return out;
    };
    icon_ = label("helpIcon");
    title_ = label("helpTitle");
    shortcut_ = label("helpShortcut");
    text_ = label("helpText");
    note_ = label("helpNote");
    link_ = label("helpLink");
    for (auto* paragraph : {text_, note_}) {
        paragraph->setWordWrap(true);
        paragraph->setFixedWidth(kWidth);
    }
    askIcon_ = label("helpAskIcon");
    ask_ = label("helpAsk");
    // The event filter follows the links, because an open menu would keep the click from the labels.

    auto* head = new QHBoxLayout();
    head->setSpacing(8);
    head->addWidget(icon_);
    head->addWidget(title_, 1);
    head->addWidget(shortcut_);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(12, 10, 12, 10);
    column->setSpacing(7);
    column->setSizeConstraint(QLayout::SetFixedSize);
    column->addLayout(head);
    column->addWidget(text_);
    column->addWidget(note_);
    auto* foot = new QHBoxLayout();
    foot->setSpacing(5);
    foot->addWidget(link_);
    foot->addStretch(1);
    foot->addWidget(askIcon_);
    foot->addWidget(ask_);
    column->addLayout(foot);

    watch_ = new QTimer(this);
    watch_->setInterval(kPollMs);
    connect(watch_, &QTimer::timeout, this, &HelpPopup::HideWhenLeft);
}

void HelpPopup::ShowOnHold() {
    hold_ = new QTimer(this);
    hold_->setSingleShot(true);
    hold_->setInterval(kHoldMs);
    connect(hold_, &QTimer::timeout, this, &HelpPopup::Held);
    scale_ = std::max(1.0, static_cast<double>(QFontInfo(root_->font()).pixelSize()) / kTextPixels);
    for (auto* paragraph : {text_, note_}) {
        paragraph->setFixedWidth(Scaled(kWidth));
    }
}

void HelpPopup::Held() {
    if (!pressed_ || !ShowForWidget(pressed_, pressedAt_)) {
        return;
    }
    watch_->stop(); // The finger leaves, and the next tap elsewhere hides the pop-up.
    held_ = true;
    if (auto* button = qobject_cast<QAbstractButton*>(pressed_.data())) {
        button->setDown(false);
    }
}

bool HelpPopup::FollowHold(QObject* watched, QEvent* event) {
    auto* widget = qobject_cast<QWidget*>(watched); // Windows get the events first, and are none.
    if (!hold_ || !widget) {
        return false;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress:
        held_ = false;
        opensMenu_ = false;
        pressed_.clear();
        if ((qobject_cast<QAbstractButton*>(widget) || qobject_cast<QMenu*>(widget)) && BelongsToRoot(widget)) {
            pressed_ = widget;
            pressedAt_ = static_cast<QMouseEvent*>(event)->position().toPoint();
            hold_->start();
            const auto* button = qobject_cast<QToolButton*>(widget);
            opensMenu_ = button && button->isEnabled() && button->menu() && button->popupMode() == QToolButton::InstantPopup;
        }
        return opensMenu_; // Its menu would lie under the pop-up.
    case QEvent::MouseMove:
        if ((static_cast<QMouseEvent*>(event)->position().toPoint() - pressedAt_).manhattanLength() > QApplication::startDragDistance()) {
            hold_->stop();
        }
        return (held_ || opensMenu_) && widget == pressed_;
    case QEvent::MouseButtonRelease:
        hold_->stop();
        if (widget != pressed_) {
            return false;
        }
        if (std::exchange(opensMenu_, false)) {
            if (!std::exchange(held_, false) && widget->rect().contains(static_cast<QMouseEvent*>(event)->position().toPoint())) {
                // The menu waits for a choice, which must not happen inside this event.
                QTimer::singleShot(0, qobject_cast<QToolButton*>(widget), &QToolButton::showMenu);
            }
            return true;
        }
        return std::exchange(held_, false);
    default: return false;
    }
}

QString HelpPopup::CurrentTopic() const {
    return isVisible() ? topic_ : QString();
}

QString HelpPopup::Leave() {
    const QString topic = CurrentTopic();
    hide();
    while (QWidget* menu = QApplication::activePopupWidget()) {
        if (!menu->close()) {
            break;
        }
    }
    return topic;
}

void HelpPopup::OpenManualHere() {
    if (!hold_ || !isVisible()) {
        OpenManual(Leave());
        return;
    }
    // The first time takes seconds on a tablet, so the pop-up says that something happens.
    link_->setText(tr("Opening the manual..."));
    constexpr int kPaintMs = 60;
    QTimer::singleShot(kPaintMs, this, [this, topic = topic_]() {
        while (QWidget* menu = QApplication::activePopupWidget()) {
            if (!menu->close()) {
                break;
            }
        }
        OpenManual(topic);
        hide();
    });
}

void HelpPopup::AskHere() {
    AskManual(Leave(), root_->window());
}

bool HelpPopup::BelongsToRoot(const QWidget* widget) const {
    while (widget && widget != root_) {
        widget = widget->parentWidget();
    }
    return widget != nullptr;
}

bool HelpPopup::ShowForWidget(QWidget* widget, const QPoint& at) {
    if (auto* menu = qobject_cast<QMenu*>(widget)) {
        const auto* action = menu->actionAt(at);
        return action && ShowFor(action->objectName(), {},
                                 OnScreen(*menu, menu->actionGeometry(const_cast<QAction*>(action))),
                                 OnScreen(*menu, menu->rect()), true);
    }
    const QRect source = OnScreen(*widget, widget->rect());
    QRect edge = source;
    bool beside = false;
    bool inDialog = false;
    if (widget->window()->windowType() == Qt::Popup) {
        edge = OnScreen(*widget->window(), widget->window()->rect());
    } else {
        for (auto* parent = widget->parentWidget(); parent && parent != root_; parent = parent->parentWidget()) {
            if (qobject_cast<QToolBar*>(parent)) {
                const QRect bar = OnScreen(*parent, parent->rect());
                edge = QRect(source.left(), bar.top(), source.width(), bar.height());
                break;
            }
            if (qobject_cast<QDialog*>(parent)) { // Its OK and Cancel must stay free.
                edge = OnScreen(*parent, parent->rect());
                inDialog = true;
                break;
            }
        }
        // In a column of buttons, the pop-up must not cover the next ones.
        const QWidget* parent = widget->parentWidget();
        beside = inDialog || (parent && parent->height() > 2 * widget->height() && parent->width() < 2 * widget->width() &&
                              edge == source);
    }
    return ShowFor(widget->objectName(), widget->isEnabled() ? QString() : widget->property(kHelpNote).toString(), source, edge, beside);
}

bool HelpPopup::ShowFor(const QString& name, const QString& note, const QRect& source, const QRect& edge,
                        bool beside) {
    const auto* topic = name.isEmpty() ? nullptr : Manual::Instance().Find(name);
    if (!topic || topic->summary.isEmpty()) {
        return false;
    }
    QToolTip::hideText();
    UpdateColors();
    topic_ = topic->ids.first();
    const int iconPixels = Scaled(28);
    icon_->setPixmap(icons::MakeIcon(topic->icon, icons::DesktopIconTheme())
                         .pixmap(QSize(iconPixels, iconPixels), root_->devicePixelRatioF()));
    title_->setText(QStringLiteral("<b>%1</b>").arg(topic->title.toHtmlEscaped()));
    shortcut_->setText((shortcutOf_ ? shortcutOf_(topic->ids) : topic->shortcut).toHtmlEscaped());
    text_->setText(ToHtml(topic->summary));
    note_->setText(note.toHtmlEscaped());
    note_->setVisible(!note.isEmpty());
    const bool canAsk = QuestionListener::Current() != nullptr;
    const int askPixels = Scaled(20);
    askIcon_->setPixmap(icons::MakeIcon(QStringLiteral("voice"), icons::DesktopIconTheme())
                            .pixmap(QSize(askPixels, askPixels), root_->devicePixelRatioF()));
    askIcon_->setVisible(canAsk);
    ask_->setVisible(canAsk);
    for (auto* paragraph : {text_, note_}) {
        paragraph->ensurePolished();
        paragraph->setFixedHeight(std::max(0, paragraph->heightForWidth(Scaled(kWidth)))); // The layout does not ask for it
    }
    layout()->activate();
    adjustSize();

    const auto* screen = QGuiApplication::screenAt(source.center());
    const QRect room = (screen ? screen : root_->screen())->availableGeometry();
    QPoint place(source.left(), edge.bottom() + 1 + kGap);
    if (beside) {
        place = {edge.right() + 1 + kGap, source.top()};
        if (place.x() + width() > room.right()) {
            place.setX(edge.left() - kGap - width());
        }
    } else if (place.y() + height() > room.bottom()) {
        place.setY(edge.top() - kGap - height());
    }
    place.setX(std::clamp(place.x(), room.left(), std::max(room.left(), room.right() - width())));
    place.setY(std::clamp(place.y(), room.top(), std::max(room.top(), room.bottom() - height())));
    move(place);
    stay_ = Between(source, QRect(place, size())).united(source);
    awayMs_ = 0;
    watch_->start();
    show();
    raise();
    return true;
}

void HelpPopup::HideWhenLeft() {
    const QPoint mouse = QCursor::pos();
    if (geometry().adjusted(-kGap, -kGap, kGap, kGap).contains(mouse) || stay_.contains(mouse)) {
        awayMs_ = 0;
        return;
    }
    awayMs_ += kPollMs;
    if (awayMs_ >= kGraceMs || !isVisible()) {
        hide();
        watch_->stop();
    }
}

void HelpPopup::UpdateColors() {
    const auto theme = icons::DesktopIconTheme();
    const auto pick = [theme](const char* light, const char* dark, const char* blueprint) {
        return QString::fromLatin1(theme == icons::IconTheme::DesktopBlueprint ? blueprint : theme == icons::IconTheme::DesktopDark ? dark
                                                                                                                                    : light);
    };
    setStyleSheet(QStringLiteral("QFrame#helpPopup { background: %1; border: 1px solid %2; }"
                                 "QLabel { background: transparent; color: %3; font-size: %5px; border: none; }"
                                 "QLabel#helpTitle { font-size: %6px; }"
                                 "QLabel#helpShortcut, QLabel#helpNote { color: %4; }")
                      .arg(pick("#ffffff", "#2e3642", "#041468"), pick("#9aa3ae", "#6d7a8c", "#3f5fd0"), pick("#2b2f36", "#f0f2f5", "#f2f7ff"),
                           pick("#5b636e", "#b4bdc9", "#a9c3e6"))
                      .arg(Scaled(kTextPixels))
                      .arg(Scaled(kTextPixels + 1)));
    const QString link = QStringLiteral("<a href=\"%1\" style=\"color: %2\">%3</a>");
    const QString color = pick("#0067a8", "#6cb2ff", "#8fd0ff");
    link_->setText(link.arg(QStringLiteral("manual"), color, tr("Open in the manual")));
    ask_->setText(link.arg(QStringLiteral("ask"), color, tr("Ask")));
}

bool HelpPopup::eventFilter(QObject* watched, QEvent* event) {
    if (FollowHold(watched, event)) {
        return true;
    }
    switch (event->type()) {
    case QEvent::ToolTip: {
        auto* widget = qobject_cast<QWidget*>(watched);
        if (widget && root_ && BelongsToRoot(widget)) {
            return ShowForWidget(widget, static_cast<QHelpEvent*>(event)->pos());
        }
        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        if (!isVisible()) {
            break;
        }
        const QPoint at = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
        if (!geometry().contains(at)) {
            hide();
            break;
        }
        swallowRelease_ = true; // Otherwise an open menu takes a click beside it and closes.
        if (OnScreen(*link_, link_->rect()).contains(at)) {
            OpenManualHere();
        } else if (ask_->isVisible() && OnScreen(*askIcon_, askIcon_->rect()).united(OnScreen(*ask_, ask_->rect())).contains(at)) {
            AskHere();
        }
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (swallowRelease_ && watched->isWindowType()) {
            swallowRelease_ = false;
            return true;
        }
        break;
    case QEvent::Wheel:
        hide();
        break;
    case QEvent::KeyPress:
        if (isVisible()) {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_F1) {
                OpenManualHere(); // A menu has the keyboard, so the shortcut does not work there.
                return true;
            }
            if (key != Qt::Key_Shift && key != Qt::Key_Control && key != Qt::Key_Alt) {
                hide();
            }
        }
        break;
    case QEvent::ApplicationDeactivate:
        hide();
        break;
    default:
        break;
    }
    return QFrame::eventFilter(watched, event);
}

} // namespace spark3d::ui::help
