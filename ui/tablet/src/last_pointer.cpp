#include "last_pointer.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QPointingDevice>

namespace spark3d::ui::tablet {

namespace {

class PointerWatch final : public QObject {
public:
    explicit PointerWatch(QCoreApplication& app)
        : QObject(&app) {
        app.installEventFilter(this);
    }

    [[nodiscard]] bool IsFinger() const { return isFinger_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        switch (event->type()) {
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd:
            isFinger_ = static_cast<const QTouchEvent*>(event)->deviceType() == QInputDevice::DeviceType::TouchScreen;
            break;
        case QEvent::TabletEnterProximity:
        case QEvent::TabletMove:
            isFinger_ = false;
            break;
        case QEvent::MouseMove:
            // Qt also makes moves of a mouse from those of a finger.
            if (const auto* move = static_cast<const QMouseEvent*>(event);
                move->source() == Qt::MouseEventNotSynthesized && move->deviceType() != QInputDevice::DeviceType::TouchScreen) {
                isFinger_ = false;
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    bool isFinger_ = false;
};

} // namespace

bool FingerWasLast() {
    static QPointer<PointerWatch> watch;
    if (!watch) {
        watch = new PointerWatch(*QCoreApplication::instance());
    }
    return watch->IsFinger();
}

} // namespace spark3d::ui::tablet
