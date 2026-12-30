#include "value_box.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QContextMenuEvent>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>

#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kInchDecimals = 6; // In mm, enough for a 64th of an inch
constexpr int kTextMargin = 6; // The border and side padding that the theme gives to fields

/// Whether the field shows its word for the lowest value, such as "Automatic".
bool IsWord(const QAbstractSpinBox& box, const QString& text) { return !box.specialValueText().isEmpty() && text == box.specialValueText(); }

/// Runs `act`, in which Qt replaces a text that it cannot use, and puts such a text back. Returns whether it did.
template <typename Act>
bool KeepingText(const QAbstractSpinBox& box, QLineEdit& edit, const Act& act) {
    const QString typed = edit.text();
    QString text = typed;
    int position = edit.cursorPosition();
    const bool isWrong = !IsWord(box, typed) && box.validate(text, position) != QValidator::Acceptable;
    act();
    if (isWrong) {
        edit.setText(typed);
    }
    return isWrong;
}

bool IsEnter(const QKeyEvent& event) { return event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter; }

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

void ValueBox::contextMenuEvent(QContextMenuEvent* event) {
    if (!offersMeasure_) {
        QDoubleSpinBox::contextMenuEvent(event);
        return;
    }
    auto* menu = lineEdit()->createStandardContextMenu();
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto* measure = new QAction(MakeCadIcon(QStringLiteral("measure"), 16), tr("Measure"), menu);
    connect(measure, &QAction::triggered, this, &ValueBox::MeasureWanted);
    auto* first = menu->actions().value(0);
    menu->insertAction(first, measure);
    menu->insertSeparator(first);
    menu->popup(event->globalPos());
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

void ValueBox::focusOutEvent(QFocusEvent* event) {
    const auto leave = [&]() { QDoubleSpinBox::focusOutEvent(event); };
    if (!keepsWrongText_) {
        leave();
    } else if (KeepingText(*this, *lineEdit(), leave)) {
        emit WrongTextKept();
    }
}

void ValueBox::keyPressEvent(QKeyEvent* event) {
    const auto press = [&]() { QDoubleSpinBox::keyPressEvent(event); };
    if (!keepsWrongText_ || !IsEnter(*event)) {
        press();
    } else if (KeepingText(*this, *lineEdit(), press)) {
        emit WrongTextKept();
    }
}

QString ValueBox::Problem() const {
    if (IsWord(*this, lineEdit()->text())) {
        return {};
    }
    const QString typed = Typed(lineEdit()->text());
    if (typed.isEmpty()) {
        return tr("Type a number.");
    }
    const auto value = Evaluate(typed);
    if (!value || !std::isfinite(*value)) {
        return tr("\"%1\" is not a number or a formula that can be used.").arg(typed);
    }
    if (*value < minimum() - 1.0e-9) {
        return tr("The value must be at least %1.").arg(NumberText(minimum()) + suffix());
    }
    if (*value > maximum() + 1.0e-9) {
        return tr("The value must be at most %1.").arg(NumberText(maximum()) + suffix());
    }
    return {};
}

QString CountBox::Problem() const {
    QString text = lineEdit()->text();
    int position = 0;
    return IsWord(*this, text) || validate(text, position) == QValidator::Acceptable ? QString() : tr("Type a whole number from %1 to %2.").arg(minimum()).arg(maximum());
}

void CountBox::focusOutEvent(QFocusEvent* event) {
    if (KeepingText(*this, *lineEdit(), [&]() { QSpinBox::focusOutEvent(event); })) {
        emit WrongTextKept();
    }
}

void CountBox::keyPressEvent(QKeyEvent* event) {
    if (!IsEnter(*event)) {
        QSpinBox::keyPressEvent(event);
    } else if (KeepingText(*this, *lineEdit(), [&]() { QSpinBox::keyPressEvent(event); })) {
        emit WrongTextKept();
    }
}

void ValueBox::TakeName(const QString& name) {
    const QString typed = Typed(lineEdit()->text());
    const bool goesOn = !typed.isEmpty() && QStringLiteral("+-*/^(,").contains(typed.back());
    const bool isTyping = lineEdit()->hasFocus() || hasFocus();
    if (goesOn && !lineEdit()->hasSelectedText()) {
        lineEdit()->setCursorPosition(static_cast<int>(lineEdit()->text().indexOf(typed) + typed.size()));
    } else if (!lineEdit()->hasSelectedText() && !(isTyping && lineEdit()->isModified())) {
        selectAll();
    }
    lineEdit()->insert(name);
    setFocus();
}

void ValueBox::ShowAsLength(document::LengthUnit unit) {
    unit_ = unit;
    if (unit == document::LengthUnit::Inch) {
        setDecimals(kInchDecimals);
        setSingleStep(2.54);
    }
    setSuffix(QLatin1Char(' ') + QLatin1String(document::SymbolOf(unit)));
}

void ValueBox::ShowAsNumber(const QString& suffix) {
    unit_.reset();
    setSuffix(suffix);
}

QString ValueBox::Typed(const QString& text) const {
    QString typed = text.section(QLatin1Char('='), 0, 0).trimmed();
    if (unit_) {
        // The unit stays behind what is typed, so "5 mm" can arrive as "5 mm in".
        return typed.endsWith(suffix()) ? typed.chopped(suffix().size()).trimmed() : typed;
    }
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

std::optional<double> ValueBox::PlainNumber(const QString& typed) const {
    bool isNumber = false;
    double value = locale().toDouble(typed, &isNumber);
    if (!isNumber) {
        value = typed.toDouble(&isNumber);
    }
    return isNumber ? std::optional(value) : std::nullopt;
}

std::optional<double> ValueBox::EvaluateLength(const QString& typed) const {
    using document::LengthUnit;
    if (const auto number = PlainNumber(typed)) {
        formula_.clear();
        return *number * document::MillimetersIn(*unit_);
    }
    for (const auto unit : {LengthUnit::Millimeter, LengthUnit::Inch}) {
        const QString symbol = QLatin1String(document::SymbolOf(unit));
        if (typed.endsWith(symbol)) {
            if (const auto number = PlainNumber(typed.chopped(symbol.size()).trimmed())) {
                formula_.clear();
                return *number * document::MillimetersIn(unit);
            }
        }
    }
    const auto length = evaluator_ ? document::ParseLength(typed.toStdString(), *unit_, evaluator_.KindOf()) : std::nullopt;
    if (!length) {
        return std::nullopt;
    }
    const auto formula = QString::fromStdString(length->formula);
    const auto result = evaluator_(formula);
    if (result) {
        // Without a parameter, "1/2 in" is just a number.
        const bool keeps = length->isLinked || (*unit_ == LengthUnit::Millimeter && !length->hasUnits);
        formula_ = keeps ? formula : QString();
    }
    return result;
}

std::optional<double> ValueBox::Evaluate(const QString& typed) const {
    if (unit_) {
        return EvaluateLength(typed);
    }
    if (const auto number = PlainNumber(typed)) {
        formula_.clear();
        return number;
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
    return Evaluate(Typed(lineEdit()->text())) ? formula_ : QString();
}

void ValueBox::SetFormula(const QString& formula) {
    if (unit_ == document::LengthUnit::Inch && !evaluator_.Shown(formula, *unit_)) {
        return; // Without a parameter, it is just a number.
    }
    if (const auto value = evaluator_ ? evaluator_(formula) : std::nullopt) {
        // The value may be the same as before, and then setValue does not write the text.
        setValue(*value);
        formula_ = formula;
        lineEdit()->setText(textFromValue(this->value()) + suffix());
    }
}

void ValueBox::SetNumber(double number) {
    formula_.clear();
    lineEdit()->setText(textFromValue(number) + suffix());
    setValue(number);
}

QValidator::State ValueBox::validate(QString& text, int&) const {
    const auto value = Evaluate(Typed(text));
    return value && std::isfinite(*value) && *value >= minimum() - 1.0e-9 && *value <= maximum() + 1.0e-9
               ? QValidator::Acceptable
               : QValidator::Intermediate;
}

double ValueBox::valueFromText(const QString& text) const {
    if (unit_ && text == textFromValue(value()) + suffix()) {
        return value(); // The text is rounded, and nobody has changed it.
    }
    return Evaluate(Typed(text)).value_or(value());
}

QString ValueBox::NumberText(double value) const {
    const auto unit = unit_.value_or(document::LengthUnit::Millimeter);
    const int digits = unit_ ? document::DecimalsFor(value, unit, unit == document::LengthUnit::Inch ? 3 : decimals()) : decimals();
    QString number = locale().toString(value / document::MillimetersIn(unit), 'f', digits);
    if (digits > 0) {
        while (number.endsWith(QLatin1Char('0'))) {
            number.chop(1);
        }
        if (number.endsWith(locale().decimalPoint())) {
            number.chop(locale().decimalPoint().size());
        }
    }
    number.remove(locale().groupSeparator());
    return number;
}

QString ValueBox::textFromValue(double value) const {
    QString number = NumberText(value);
    if (!formula_.isEmpty() && evaluator_) {
        const auto now = evaluator_(formula_);
        if (now && std::abs(*now - value) <= std::pow(10.0, -decimals())) {
            const auto shown = unit_ ? evaluator_.Shown(formula_, *unit_) : std::optional(formula_);
            if (!shown && unit_ == document::LengthUnit::Inch) {
                return number; // The formula would be read as another size.
            }
            return shown.value_or(formula_) + QStringLiteral(" = ") + number;
        }
        // Keep the formula. Qt also asks for the text of the limits, to find the width of the field.
    }
    return number;
}

} // namespace spark3d::ui::desktop
