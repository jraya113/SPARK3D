// Where a panel lies, and how the user moves it.
#include "parameter_dialog.hpp"

#include "parameter_dialog_parts.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QApplication>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLayout>
#include <QMainWindow>
#include <QPointer>
#include <QRubberBand>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;

namespace {

constexpr int kMargin = 10; // Between the panel and the edge of the view
constexpr int kDockEdge = 14; // How close to the edge of the 3D view the cursor docks a panel
constexpr int kMessagePadding = 8; // Below the text, from the theme
constexpr int kLeastInputs = 80; // Height of the inputs in a very low window

/// Room for a message of up to two lines, less what it takes now. So it finds its place without taking any from the
/// inputs, which would then move.
int KeptFor(const QLabel& message, int across) {
    return std::max(0, 2 * message.fontMetrics().lineSpacing() + kMessagePadding - (message.isHidden() ? 0 : message.heightForWidth(across)));
}

/// The 3D view, not the ribbon or the other documents
QRect ViewArea(const QWidget& host) {
    const auto* window = qobject_cast<const QMainWindow*>(&host);
    if (!window || !window->centralWidget()) {
        return host.rect();
    }
    const auto* view = window->findChild<QWidget*>(QStringLiteral("viewArea"));
    return view ? QRect(view->mapTo(window, QPoint()), view->size()) : window->centralWidget()->geometry();
}

/// The heights of a panel that is `width` wide.
struct PanelHeights {
    int around; // Header, buttons and all else beside the inputs
    int inputs; // Without a scroll bar
};

PanelHeights HeightsAt(QLayout& rows, const QScrollArea& scroll, int width) {
    // Long labels wrap, so the height follows from the width.
    const auto heightOf = [](QLayout& of, int across) {
        of.activate();
        const int wrapped = of.totalHeightForWidth(across);
        return wrapped > 0 ? wrapped : of.totalSizeHint().height();
    };
    return {heightOf(rows, width) - scroll.minimumHeight(), heightOf(*scroll.widget()->layout(), width - 2)};
}

} // namespace

void ParameterDialog::PlaceInHost() {
    auto* column = Column();
    QRect area = ViewArea(*parentWidget());
    if (column) {
        area = QRect(column->mapTo(parentWidget(), QPoint()), column->size());
    } else if (isWindow()) {
        area = screen()->availableGeometry();
    }
    for (std::size_t i = 0; i < forms_.size(); ++i) {
        const auto* form = forms_[i];
        bool used = false;
        for (int row = 0; form && !used && row < form->rowCount(); ++row) {
            used = form->isRowVisible(row);
        }
        slots_[i]->setVisible(used); // No heading over nothing
    }
    if (fitsWidth_) {
        ensurePolished();
        width_ = std::max(width_, scroll_->widget()->minimumSizeHint().width() + scroll_->verticalScrollBar()->sizeHint().width() + 2);
    }
    int across = width_;
    if (fitsWidth_ && !column) {
        if (!isWindow()) {
            // Beside other panels the view can be narrower than the inputs, which then move sideways.
            across = std::clamp(area.width() - 2 * kMargin, std::min(kWidth, width_), width_);
        }
        setFixedWidth(across);
    }
    const bool isNarrow = across < width_;
    scroll_->setHorizontalScrollBarPolicy(isNarrow ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    if (column) {
        if (column->minimumWidth() < width_) {
            column->setMinimumWidth(width_); // Its new size brings the panel here again.
        }
        across = std::max(width_, area.width());
        setFixedWidth(across);
    }
    // Each layout remembers the sizes in it, so tell all of them about a text that has just changed.
    for (std::size_t i = 0; i < forms_.size(); ++i) {
        if (forms_[i]) {
            forms_[i]->invalidate();
            forms_[i]->parentWidget()->updateGeometry();
            slots_[i]->layout()->invalidate();
            slots_[i]->updateGeometry();
        }
    }
    const auto [around, rows] = HeightsAt(*layout(), *scroll_, across);
    const int inputs = rows + (isNarrow ? scroll_->horizontalScrollBar()->sizeHint().height() : 0);
    const int room = std::max(kLeastInputs, area.height() - (column ? 0 : 2 * kMargin) - around - KeptFor(*message_, across));
    // Without the room that a bar takes, a long label may need one line more, and that would bring the bar.
    scroll_->setVerticalScrollBarPolicy(inputs > room ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    scroll_->setFixedHeight(column ? room : std::min(inputs, room));
    resize(across, column ? std::max(area.height(), around + scroll_->minimumHeight()) : around + scroll_->minimumHeight());
    if (column) {
        move(area.topLeft());
    } else if (isWindow()) {
        return; // It stays where the user put it.
    } else if (!moved_) {
        const bool right = State().host && State().atRightEdge;
        move(std::max(0, right ? area.right() + 1 - width() - kMargin : area.left() + kMargin), area.top() + kMargin);
    }
}

QWidget* ParameterDialog::Column() const {
    const auto* window = qobject_cast<const QMainWindow*>(parentWidget());
    const bool docked = placeButton_ && (place_ == PanelPlace::Left || place_ == PanelPlace::Right);
    return docked && window ? PanelColumn(*window) : nullptr;
}

void ParameterDialog::GoTo(PanelPlace place, std::optional<QPoint> at) {
    place_ = place;
    const bool wasShown = isVisible();
    const QPointer<QWidget> hadKeyboard = focusWidget();
    if (auto* column = Column()) {
        column->parentWidget()->removeEventFilter(this);
    }
    const bool alone = place == PanelPlace::Window;
    if (alone != isWindow()) {
        // A window that belongs to the program's window: it stays in front of it and is minimized with it.
        setWindowFlags(alone ? Qt::Tool | Qt::FramelessWindowHint : Qt::Widget);
    }
    workspace_->ShowPanelColumn();
    if (auto* column = Column()) {
        column->parentWidget()->installEventFilter(this); // It changes sides, and the user can make it wider.
    }
    setFixedWidth(width_);
    if (alone) {
        const QRect area = ViewArea(*parentWidget());
        const auto to = at ? at : SavedPanelPosition();
        move(to.value_or(parentWidget()->mapToGlobal(area.topLeft() + QPoint(kMargin, kMargin))));
        if (at) {
            SavePanelPosition(*at);
        }
    } else if (at && place == PanelPlace::OverModel) {
        const QPoint to = parentWidget()->mapFromGlobal(*at);
        move(std::clamp(to.x(), 0, std::max(0, parentWidget()->width() - width())),
             std::clamp(to.y(), 0, std::max(0, parentWidget()->height() - header_->height())));
    }
    moved_ = at && place == PanelPlace::OverModel;
    if (!wasShown) {
        return;
    }
    show();
    PlaceInHost();
    raise();
    if (alone) {
        activateWindow();
    }
    if (hadKeyboard) {
        hadKeyboard->setFocus();
    }
}

PanelPlace ParameterDialog::PlaceUnder(const QPoint& cursor) const {
    const auto* host = parentWidget();
    const QPoint here = host->mapFromGlobal(cursor);
    if (!host->rect().contains(here)) {
        return PanelPlace::Window;
    }
    const QRect area = ViewArea(*host);
    if (here.y() >= area.top() && here.y() <= area.bottom()) {
        // A column that is there already takes the panel too.
        const auto* column = PanelColumn(*workspace_);
        const bool inColumn = column && column->rect().contains(column->mapFromGlobal(cursor));
        if (inColumn) {
            return SavedPanelPlace();
        }
        if (std::abs(here.x() - area.left()) <= kDockEdge) {
            return PanelPlace::Left;
        }
        if (std::abs(here.x() - area.right()) <= kDockEdge) {
            return PanelPlace::Right;
        }
    }
    return isWindow() ? PanelPlace::Window : PanelPlace::OverModel;
}

QRect ParameterDialog::LandingAt(PanelPlace next, const QPoint& cursor, const QPoint& grabbed) const {
    const auto* host = parentWidget();
    const QRect area = ViewArea(*host);
    const QPoint start = host->mapToGlobal(area.topLeft());
    const int across = std::min(width_, area.width());
    if (next == PanelPlace::Left) {
        return {start, QSize(across, area.height())};
    }
    if (next == PanelPlace::Right) {
        return {start + QPoint(area.width() - across, 0), QSize(across, area.height())};
    }
    // A docked panel is as high as its column, and gets shorter when it leaves it.
    const auto* under = next == PanelPlace::Window ? QGuiApplication::screenAt(cursor) : nullptr;
    const int most = under ? under->availableGeometry().height() : area.height();
    const auto [around, inputs] = HeightsAt(*layout(), *scroll_, width_);
    QRect landing(cursor - grabbed, QSize(width_, around + std::min(inputs, std::max(kLeastInputs, most - 2 * kMargin - around - KeptFor(*message_, width_)))));
    // Moves up as far as needed to keep the buttons at its bottom in sight.
    const QRect room = next == PanelPlace::OverModel ? QRect(host->mapToGlobal(QPoint()), host->size()) : under ? under->availableGeometry() : landing;
    landing.moveTop(std::max(room.top(), std::min(landing.top(), room.bottom() + 1 - landing.height())));
    return landing;
}

void ParameterDialog::Drag(const QPoint& cursor) {
    const QPoint corner = cursor - *dragFrom_;
    if (!isWindow() && !Column()) {
        QPoint to = parentWidget()->mapFromGlobal(corner);
        to.setX(std::clamp(to.x(), 0, std::max(0, parentWidget()->width() - width())));
        to.setY(std::clamp(to.y(), 0, std::max(0, parentWidget()->height() - header_->height())));
        move(to);
        moved_ = true;
    } else if (isWindow()) {
        move(corner);
    }
    if (!placeButton_) {
        return;
    }
    // The frame says what letting go does, except where the panel only stays under the cursor.
    const auto next = PlaceUnder(cursor);
    if (next == place_ && !Column()) {
        landing_.reset();
        return;
    }
    if (!landing_) {
        landing_ = std::make_unique<QRubberBand>(QRubberBand::Rectangle);
        landing_->setObjectName(QStringLiteral("panelLanding"));
        landing_->setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint); // On Windows it would get a title bar.
    }
    landing_->setGeometry(LandingAt(next, cursor, *dragFrom_));
    landing_->show();
}

void ParameterDialog::EndDrag(const QPoint& cursor) {
    landing_.reset();
    const QPoint grabbed = *std::exchange(dragFrom_, std::nullopt);
    if (!placeButton_ || (cursor - pressedAt_).manhattanLength() < QApplication::startDragDistance()) {
        return;
    }
    const auto next = PlaceUnder(cursor);
    if (next != place_) {
        SavePanelPlace(next);
        GoTo(next, LandingAt(next, cursor, grabbed).topLeft());
    } else if (isWindow()) {
        SavePanelPosition(pos());
    }
}

} // namespace spark3d::ui::desktop
