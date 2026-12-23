#pragma once

#include "spark3d/document/length_unit.hpp"

#include <QDoubleSpinBox>
#include <QString>

#include <functional>
#include <optional>

namespace spark3d::ui::desktop {

/// Number field that also takes a formula, such as "width / 2". While the formula is in use, the
/// field shows both, as in "width / 2 = 20 mm".
class ValueBox final : public QDoubleSpinBox {
    Q_OBJECT

public:
    using Evaluator = std::function<std::optional<double>(const QString&)>;

    ValueBox(Evaluator evaluator, QWidget* parent);

    /// What the user typed when it is more than a number, or an empty string.
    [[nodiscard]] QString Formula() const;
    /// Uses `formula`, if it can be evaluated.
    void SetFormula(const QString& formula);
    /// Sets a plain number, also when there is a formula with the same result.
    void SetNumber(double number);

    /// Shows and takes a length in this unit. The value stays in millimeters.
    void ShowAsLength(document::LengthUnit unit);
    /// Shows a plain number again.
    void ShowAsNumber(const QString& suffix);

    [[nodiscard]] bool IsLength() const { return unit_.has_value(); }
    /// Adds "Measure" to the right-click menu.
    void OfferMeasure() { offersMeasure_ = true; }

    QValidator::State validate(QString& text, int& position) const override;
    double valueFromText(const QString& text) const override;
    QString textFromValue(double value) const override;

signals:
    /// The user wants to click what this number is to be as long as.
    void MeasureWanted();

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    /// Gives the text the whole width of the field.
    void PlaceText();
    /// The part before "=", without the unit.
    [[nodiscard]] QString Typed(const QString& text) const;
    [[nodiscard]] std::optional<double> Evaluate(const QString& typed) const;

    /// The number that was typed, in the language of the user or with a point.
    [[nodiscard]] std::optional<double> PlainNumber(const QString& typed) const;
    /// A length in mm. Also finds the formula to keep.
    [[nodiscard]] std::optional<double> EvaluateLength(const QString& typed) const;

    Evaluator evaluator_;
    bool offersMeasure_ = false;
    std::optional<document::LengthUnit> unit_; // Of a length
    mutable QString formula_; // Set while Qt turns the text into a value
};

} // namespace spark3d::ui::desktop
