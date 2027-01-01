#include "whole_value_clicks.hpp"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QDateTimeEdit>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QSpinBox>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr char kAlways[] = "clickSelectsAll";
constexpr int kAllClicks = 3; // From this one on, clicks in a row select everything

/// The number field around this line, or the line itself when it is an open cell of a table. Null for all others.
QWidget* FieldOf(QLineEdit& line) {
    auto* around = line.parentWidget();
    if (qobject_cast<QAbstractSpinBox*>(around)) {
        return qobject_cast<QDateTimeEdit*>(around) ? nullptr : around; // A date has parts that are changed one by one.
    }
    const auto* view = around ? qobject_cast<const QAbstractItemView*>(around->parentWidget()) : nullptr;
    return view && view->viewport() == around ? &line : nullptr;
}

QString SuffixOf(const QWidget& field) {
    if (const auto* number = qobject_cast<const QDoubleSpinBox*>(&field)) {
        return number->suffix();
    }
    const auto* count = qobject_cast<const QSpinBox*>(&field);
    return count ? count->suffix() : QString();
}

/// A number with its unit, and no formula.
bool IsPlainNumber(const QWidget& field, QString text) {
    const QString suffix = SuffixOf(field);
    if (!suffix.isEmpty() && text.endsWith(suffix)) {
        text.chop(suffix.size());
    }
    return std::none_of(text.cbegin(), text.cend(), [](QChar c) { return c.isLetter() || QStringLiteral("*/^()_=").contains(c); });
}

} // namespace

void WholeValueClicks::Install() {
    if (!qApp->findChild<WholeValueClicks*>(Qt::FindDirectChildrenOnly)) {
        qApp->installEventFilter(new WholeValueClicks(qApp));
    }
}

void WholeValueClicks::AlwaysSelect(QWidget& field) { field.setProperty(kAlways, true); }

bool WholeValueClicks::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::FocusIn:
        if (watched->isWidgetType()) { // The style hears of it right after the field.
            untouched_ = static_cast<QWidget*>(watched);
        }
        break;
    case QEvent::KeyPress:
        untouched_ = nullptr;
        clicks_ = 0;
        break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease: {
        auto* line = qobject_cast<QLineEdit*>(watched);
        const auto& mouse = *static_cast<const QMouseEvent*>(event);
        auto* field = line && mouse.button() == Qt::LeftButton ? FieldOf(*line) : nullptr;
        if (!field) {
            break;
        }
        event->type() == QEvent::MouseButtonRelease ? OnRelease(*field, *line, mouse) : OnPress(*field, mouse);
        break;
    }
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void WholeValueClicks::OnPress(QWidget& field, const QMouseEvent& press) {
    // By the clock of the events: a preview in between can hold them up for longer than any limit.
    const auto limit = 2 * static_cast<quint64>(QApplication::doubleClickInterval());
    if (clicked_ != &field || press.timestamp() - pressedAt_ > limit) {
        clicks_ = 0;
    }
    clicked_ = &field;
    pressedAt_ = press.timestamp();
    pressedOn_ = press.position().toPoint();
    isDouble_ = press.type() == QEvent::MouseButtonDblClick;
    clicks_ = isDouble_ ? std::max(clicks_ + 1, 2) : clicks_ + 1;
}

void WholeValueClicks::OnRelease(QWidget& field, QLineEdit& line, const QMouseEvent& release) {
    const bool isFirst = untouched_ == &field && !line.hasSelectedText();
    untouched_ = nullptr;
    const bool isAlways = field.property(kAlways).toBool(); // Between two digits a finger hits nothing anyway.
    if (!isAlways && (release.position().toPoint() - pressedOn_).manhattanLength() >= QApplication::startDragDistance()) {
        clicks_ = 0; // The user has marked a part of the text.
    } else if (isAlways || isFirst || clicks_ >= kAllClicks || (isDouble_ && IsPlainNumber(field, line.text()))) {
        line.selectAll();
    }
}

} // namespace spark3d::ui::desktop
