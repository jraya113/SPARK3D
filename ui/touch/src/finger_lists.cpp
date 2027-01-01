#include "spark3d/ui/touch/finger_lists.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QScrollBar>
#include <QScrollEvent>
#include <QScroller>
#include <QScrollerProperties>

#include <deque>
#include <memory>
#include <utility>

namespace spark3d::ui::touch {

namespace {

constexpr const char* kTaps = "tapsOnly";
/// In seconds. QScroller keeps a press back until the finger is lifted or scrolls, but no longer than this.
constexpr double kPressKeptBack = 60.0;
constexpr const char* kGlide = "glideWithFinger";
constexpr qint64 kLastMoment = 100; // In milliseconds. The way of the finger just before it was lifted
constexpr int kGlideTime = 400;     // In milliseconds
constexpr double kGlideFactor = 2;  // How far the area glides on, against its way in the last moment

/// Corrects QScroller where it glides against the finger.
///
/// QScroller takes the speed of the very last movement when it turns back, however short it was. Android reports a
/// moving finger slightly ahead of its place, so the report of the lifted finger often lies a pixel behind the one
/// before. That pixel, a moment later, counts as a fast flick the other way. An area that was pulled past its end
/// then runs to its other end, or stays where it is when the flick is too slow.
class GlideWithFinger final : public QObject {
public:
    explicit GlideWithFinger(QAbstractScrollArea& area)
        : QObject(area.viewport()),
          area_(area),
          scroller_(*QScroller::scroller(area.viewport())) {
        setObjectName(QLatin1String(kGlide));
        clock_.start();
        area.viewport()->installEventFilter(this);
        connect(&scroller_, &QScroller::stateChanged, this, &GlideWithFinger::Follow);
    }

    bool eventFilter(QObject* /*watched*/, QEvent* event) override {
        if (event->type() == QEvent::Scroll) {
            const auto& scroll = static_cast<const QScrollEvent&>(*event);
            isPastEnd_ = !scroll.overshootDistance().isNull();
            if (state_ == QScroller::Dragging) {
                way_.push_back({clock_.elapsed(), scroll.contentPos() + scroll.overshootDistance()});
            }
        }
        return false;
    }

private:
    struct Place {
        qint64 time;
        QPointF at;
    };

    void Follow(QScroller::State state) {
        const auto before = std::exchange(state_, state);
        if (state == QScroller::Dragging) {
            way_.assign({{clock_.elapsed(), QPointF(area_.horizontalScrollBar()->value(), area_.verticalScrollBar()->value())}});
        } else if (state == QScroller::Scrolling && before == QScroller::Dragging && way_.size() > 1) {
            Correct();
        } else if (state == QScroller::Inactive && isPastEnd_) {
            PutBackToEnd();
        }
    }

    void Correct() {
        const QPointF now = way_.back().at;
        const qint64 since = clock_.elapsed() - kLastMoment;
        // The place where the last moment began is the last one before it.
        while (way_.size() > 1 && way_[1].time <= since) {
            way_.pop_front();
        }
        const QPointF moved = now - way_.front().at;
        const QPointF glide = scroller_.finalPosition() - now;
        const auto isAgainst = [](double way, double finger) { return way * finger < 0 || (finger == 0 && way != 0); };
        if (!isAgainst(glide.x(), moved.x()) && !isAgainst(glide.y(), moved.y())) {
            return;
        }
        if (isPastEnd_) {
            scroller_.scrollTo(now, kGlideTime); // It goes no further than the end.
            return;
        }
        scroller_.stop();
        scroller_.scrollTo(now + kGlideFactor * moved, kGlideTime);
    }

    /// QScroller has come to rest and takes the area for being at its end already, so it cannot move it there.
    void PutBackToEnd() {
        const QPointF end(area_.horizontalScrollBar()->value(), area_.verticalScrollBar()->value());
        QScrollEvent atEnd(end, QPointF(), QScrollEvent::ScrollFinished);
        QCoreApplication::sendEvent(area_.viewport(), &atEnd);
    }

    QAbstractScrollArea& area_;
    QScroller& scroller_;
    QScroller::State state_ = QScroller::Inactive;
    QElapsedTimer clock_;
    std::deque<Place> way_;
    bool isPastEnd_ = false;
};

/// Lets a press through once the finger has been lifted at the same place, and no movement at all.
class TapsOnly final : public QObject {
public:
    explicit TapsOnly(QAbstractItemView& list)
        : QObject(list.viewport()),
          list_(list) {
        setObjectName(QLatin1String(kTaps));
        list.viewport()->installEventFilter(this);
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (isReplaying_) {
            return false;
        }
        switch (event->type()) {
        case QEvent::MouseButtonPress:
            press_.reset(static_cast<const QMouseEvent*>(event)->clone());
            return true;
        case QEvent::MouseMove: return static_cast<const QMouseEvent*>(event)->buttons() != Qt::NoButton;
        case QEvent::MouseButtonRelease: {
            if (!press_) {
                return false; // The end of a double click
            }
            const std::unique_ptr<QMouseEvent> press = std::move(press_);
            if (!IsTap(*press, static_cast<const QMouseEvent&>(*event))) {
                return true;
            }
            isReplaying_ = true;
            QCoreApplication::sendEvent(watched, press.get());
            isReplaying_ = false;
            return false;
        }
        default: return false;
        }
    }

private:
    [[nodiscard]] bool IsTap(const QMouseEvent& press, const QMouseEvent& release) const {
        const QPoint from = press.position().toPoint();
        const QPoint to = release.position().toPoint();
        return (to - from).manhattanLength() <= 2 * QApplication::startDragDistance() && list_.indexAt(from) == list_.indexAt(to);
    }

    QAbstractItemView& list_;
    std::unique_ptr<QMouseEvent> press_;
    bool isReplaying_ = false;
};

/// Keeps a text that nobody writes in as it is while a finger rests on it. Android marks the word under such a finger
/// by an event for text that is typed, and with each of these events the text jumps back to its cursor.
/// Movements only arrive here where there is nothing to scroll, and would mark the text on their way.
class NothingIsTyped final : public QObject {
public:
    explicit NothingIsTyped(QAbstractScrollArea& area)
        : QObject(&area),
          area_(area) {
        area.installEventFilter(this);
        area.viewport()->installEventFilter(this);
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched != &area_) {
            return event->type() == QEvent::MouseMove && static_cast<const QMouseEvent*>(event)->buttons() != Qt::NoButton;
        }
        return event->type() == QEvent::InputMethod && area_.inputMethodQuery(Qt::ImReadOnly).toBool();
    }

private:
    QAbstractScrollArea& area_;
};

/// A press reaches the area only when the finger is lifted again.
void KeepPressesBack(QAbstractScrollArea& area) {
    auto* scroller = QScroller::scroller(area.viewport());
    auto properties = scroller->scrollerProperties();
    properties.setScrollMetric(QScrollerProperties::MousePressEventDelay, kPressKeptBack);
    scroller->setScrollerProperties(properties);
}

} // namespace

void UseByFinger(QAbstractItemView& list, bool on) {
    auto* viewport = list.viewport();
    const auto mode = on ? QAbstractItemView::ScrollPerPixel : QAbstractItemView::ScrollPerItem;
    list.setHorizontalScrollMode(mode);
    list.setVerticalScrollMode(mode);
    auto* taps = viewport->findChild<QObject*>(QLatin1String(kTaps), Qt::FindDirectChildrenOnly);
    if (!on) {
        QScroller::ungrabGesture(viewport);
        delete viewport->findChild<QObject*>(QLatin1String(kGlide), Qt::FindDirectChildrenOnly);
        delete taps;
        return;
    }
    if (taps) {
        return;
    }
    ScrollByFinger(list);
    KeepPressesBack(list);
    new TapsOnly(list); // The viewport owns it.
}

void ScrollByFinger(QAbstractScrollArea& area) {
    QScroller::grabGesture(area.viewport(), QScroller::LeftMouseButtonGesture);
    new GlideWithFinger(area); // The viewport owns it.
}

void ReadByFinger(QAbstractScrollArea& area) {
    ScrollByFinger(area);
    KeepPressesBack(area);
    new NothingIsTyped(area); // The area owns it.
}

} // namespace spark3d::ui::touch
