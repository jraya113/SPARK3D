#pragma once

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

    QValidator::State validate(QString& text, int& position) const override;
    double valueFromText(const QString& text) const override;
    QString textFromValue(double value) const override;

protected:
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    /// Gives the text the whole width of the field.
    void PlaceText();
    /// The part before "=", without the unit.
    [[nodiscard]] QString Typed(const QString& text) const;
    [[nodiscard]] std::optional<double> Evaluate(const QString& typed) const;

    Evaluator evaluator_;
    mutable QString formula_; // Set while Qt turns the text into a value
};

} // namespace spark3d::ui::desktop
