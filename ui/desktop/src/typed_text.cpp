#include "typed_text.hpp"

#include <QEvent>
#include <QInputMethodEvent>
#include <QLineEdit>

namespace spark3d::ui::desktop {

TypedText::TypedText(QLineEdit& input) : QObject(&input), input_(input), last_(input.text()) {
    input.installEventFilter(this);
    connect(&input, &QLineEdit::textChanged, this, &TypedText::Look);
}

QString TypedText::Text() const { return input_.text().insert(input_.cursorPosition(), unfinished_); }

bool TypedText::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::InputMethod) {
        unfinished_ = static_cast<const QInputMethodEvent*>(event)->preeditString();
        QMetaObject::invokeMethod(this, &TypedText::Look, Qt::QueuedConnection); // Once the input has it
    }
    return QObject::eventFilter(watched, event);
}

void TypedText::Look() {
    if (const QString now = Text(); now != last_) {
        last_ = now;
        emit Changed();
    }
}

} // namespace spark3d::ui::desktop
