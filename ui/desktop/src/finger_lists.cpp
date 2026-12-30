#include "finger_lists.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QMouseEvent>
#include <QScroller>
#include <QScrollerProperties>

#include <memory>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kTaps = "tapsOnly";
/// In seconds. QScroller keeps a press back until the finger is lifted or scrolls, but no longer than this.
constexpr double kPressKeptBack = 60.0;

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

} // namespace

void UseByFinger(QAbstractItemView& list, bool on) {
    auto* viewport = list.viewport();
    const auto mode = on ? QAbstractItemView::ScrollPerPixel : QAbstractItemView::ScrollPerItem;
    list.setHorizontalScrollMode(mode);
    list.setVerticalScrollMode(mode);
    auto* taps = viewport->findChild<QObject*>(QLatin1String(kTaps), Qt::FindDirectChildrenOnly);
    if (!on) {
        QScroller::ungrabGesture(viewport);
        delete taps;
        return;
    }
    if (taps) {
        return;
    }
    QScroller::grabGesture(viewport, QScroller::LeftMouseButtonGesture);
    auto* scroller = QScroller::scroller(viewport);
    auto properties = scroller->scrollerProperties();
    properties.setScrollMetric(QScrollerProperties::MousePressEventDelay, kPressKeptBack);
    scroller->setScrollerProperties(properties);
    new TapsOnly(list); // The viewport owns it.
}

} // namespace spark3d::ui::desktop
