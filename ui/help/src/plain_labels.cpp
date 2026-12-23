#include "spark3d/ui/help/plain_labels.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QLabel>

namespace spark3d::ui::help {

namespace {

class PlainLabels final : public QObject {
public:
    using QObject::QObject;

    /// Qt polishes a label once, before it reads the text to find its size.
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Polish) {
            if (auto* label = qobject_cast<QLabel*>(watched); label && label->textFormat() == Qt::AutoText) {
                label->setTextFormat(Qt::PlainText);
            }
        }
        return false;
    }
};

} // namespace

void KeepLabelsPlain(QCoreApplication& app) {
    app.installEventFilter(new PlainLabels(&app));
}

} // namespace spark3d::ui::help
