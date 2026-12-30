#pragma once

#include "formula_reader.hpp"
#include "spark3d/document/length_unit.hpp"

#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QString>

#include <functional>
#include <optional>

namespace spark3d::ui::desktop {

/// Number field that also takes a formula, such as "width / 2". While the formula is in use, the
/// field shows both, as in "width / 2 = 20 mm".
class ValueBox final : public QDoubleSpinBox {
    Q_OBJECT

public:
    using Evaluator = FormulaReader;

    ValueBox(Evaluator evaluator, QWidget* parent);

    /// What the user typed when it is more than a number, or an empty string.
    [[nodiscard]] QString Formula() const;
    /// Uses `formula`, if it can be evaluated.
    void SetFormula(const QString& formula);
    /// Sets a plain number, also when there is a formula with the same result.
    void SetNumber(double number);

    /// Puts a name into the formula: in place of the marked text, or behind an operator. Otherwise it takes the
    /// place of the whole value.
    void TakeName(const QString& name);

    /// Shows and takes a length in this unit. The value stays in millimeters.
    void ShowAsLength(document::LengthUnit unit);
    /// Shows a plain number again.
    void ShowAsNumber(const QString& suffix);

    [[nodiscard]] bool IsLength() const { return unit_.has_value(); }
    /// Adds "Measure" to the right-click menu.
    void OfferMeasure() { offersMeasure_ = true; }

    /// Leaves a text that is no usable number in the field, instead of going back to the last good one
    /// without a word. The owner has to ask for the Problem before it uses the value.
    void KeepWrongText() { keepsWrongText_ = true; }
    /// Why the text in the field cannot be used, or an empty string.
    [[nodiscard]] QString Problem() const;

    QValidator::State validate(QString& text, int& position) const override;
    double valueFromText(const QString& text) const override;
    QString textFromValue(double value) const override;

signals:
    /// The user wants to click what this number is to be as long as.
    void MeasureWanted();
    /// The user has left the field or pressed Enter, and the text cannot be used.
    void WrongTextKept();

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    /// Gives the text the whole width of the field.
    void PlaceText();
    /// The part before "=", without the unit.
    [[nodiscard]] QString Typed(const QString& text) const;
    /// A number without the formula, as the field writes it.
    [[nodiscard]] QString NumberText(double value) const;
    [[nodiscard]] std::optional<double> Evaluate(const QString& typed) const;

    /// The number that was typed, in the language of the user or with a point.
    [[nodiscard]] std::optional<double> PlainNumber(const QString& typed) const;
    /// A length in mm. Also finds the formula to keep.
    [[nodiscard]] std::optional<double> EvaluateLength(const QString& typed) const;

    Evaluator evaluator_;
    bool offersMeasure_ = false;
    bool keepsWrongText_ = false;
    std::optional<document::LengthUnit> unit_; // Of a length
    mutable QString formula_; // Gives mm or degrees. Set while Qt turns the text into a value
};

/// Field for a whole number that also keeps a wrong text, see ValueBox::KeepWrongText.
class CountBox final : public QSpinBox {
    Q_OBJECT

public:
    using QSpinBox::QSpinBox;

    /// Why the text in the field cannot be used, or an empty string.
    [[nodiscard]] QString Problem() const;

signals:
    void WrongTextKept();

protected:
    void focusOutEvent(QFocusEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
};

} // namespace spark3d::ui::desktop
