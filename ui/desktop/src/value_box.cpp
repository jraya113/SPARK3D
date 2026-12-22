#include "value_box.hpp"

#include <QLineEdit>

#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kTextMargin = 6; // The border and side padding that the theme gives to fields

} // namespace

ValueBox::ValueBox(Evaluator evaluator, QWidget* parent)
    : QDoubleSpinBox(parent),
      evaluator_(std::move(evaluator)) {
    // A half-typed formula has no value yet.
    lineEdit()->setMaxLength(200);
    setButtonSymbols(QAbstractSpinBox::NoButtons);
}

void ValueBox::PlaceText() {
    // Qt 6.12.0 makes the text one pixel wide when a field has a style sheet and no buttons.
    QRect text = lineEdit()->geometry();
    text.setLeft(kTextMargin);
    text.setRight(width() - 1 - kTextMargin);
    lineEdit()->setGeometry(text);
}

void ValueBox::resizeEvent(QResizeEvent* event) {
    QDoubleSpinBox::resizeEvent(event);
    PlaceText();
}

void ValueBox::changeEvent(QEvent* event) {
    QDoubleSpinBox::changeEvent(event);
    PlaceText();
}

void ValueBox::showEvent(QShowEvent* event) {
    QDoubleSpinBox::showEvent(event);
    PlaceText();
}

QString ValueBox::Typed(const QString& text) const {
    QString typed = text.section(QLatin1Char('='), 0, 0).trimmed();
    const QString unit = suffix().trimmed();
    if (!unit.isEmpty() && typed.endsWith(unit)) {
        const QString rest = typed.chopped(unit.size());
        // "20 mm" ends with the unit, but a parameter called "form" does not.
        if (rest.isEmpty() || !(rest.back().isLetterOrNumber() || rest.back() == QLatin1Char('_')) ||
            QStringView(rest).back().isDigit()) {
            typed = rest.trimmed();
        }
    }
    return typed;
}

std::optional<double> ValueBox::Evaluate(const QString& typed) const {
    bool isNumber = false;
    double value = locale().toDouble(typed, &isNumber);
    if (!isNumber) {
        value = typed.toDouble(&isNumber);
    }
    if (isNumber) {
        formula_.clear();
        return value;
    }
    if (typed.isEmpty() || !evaluator_) {
        return std::nullopt;
    }
    const auto result = evaluator_(typed);
    if (result) {
        formula_ = typed;
    }
    return result;
}

QString ValueBox::Formula() const {
    const QString typed = Typed(lineEdit()->text());
    bool isNumber = false;
    static_cast<void>(locale().toDouble(typed, &isNumber));
    if (!isNumber) {
        static_cast<void>(typed.toDouble(&isNumber));
    }
    return isNumber || !Evaluate(typed) ? QString() : typed;
}

void ValueBox::SetFormula(const QString& formula) {
    if (const auto value = Evaluate(formula)) {
        // The value may be the same as before, and then setValue does not write the text.
        setValue(*value);
        formula_ = formula;
        lineEdit()->setText(textFromValue(this->value()) + suffix());
    }
}

QValidator::State ValueBox::validate(QString& text, int&) const {
    const auto value = Evaluate(Typed(text));
    return value && std::isfinite(*value) && *value >= minimum() - 1.0e-9 && *value <= maximum() + 1.0e-9
               ? QValidator::Acceptable
               : QValidator::Intermediate;
}

double ValueBox::valueFromText(const QString& text) const {
    return Evaluate(Typed(text)).value_or(value());
}

QString ValueBox::textFromValue(double value) const {
    QString number = locale().toString(value, 'f', decimals());
    if (decimals() > 0) {
        while (number.endsWith(QLatin1Char('0'))) {
            number.chop(1);
        }
        if (number.endsWith(locale().decimalPoint())) {
            number.chop(locale().decimalPoint().size());
        }
    }
    number.remove(locale().groupSeparator());
    if (!formula_.isEmpty() && evaluator_) {
        const auto now = evaluator_(formula_);
        if (now && std::abs(*now - value) <= std::pow(10.0, -decimals())) {
            return formula_ + QStringLiteral(" = ") + number;
        }
        // Keep the formula. Qt also asks for the text of the limits, to find the width of the field.
    }
    return number;
}

} // namespace spark3d::ui::desktop
