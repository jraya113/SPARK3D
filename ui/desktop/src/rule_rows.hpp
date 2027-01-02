#pragma once

#include "spark3d/mbd/annotation_rules.hpp"

#include <QTableWidget>

#include <vector>

namespace spark3d::ui::desktop {

/// The lines of the table of rules, each with its choices and numbers.
class RuleRows final : public QTableWidget {
    Q_OBJECT

public:
    explicit RuleRows(QWidget* parent);

    /// Shows these in place of those before.
    void Show(const std::vector<mbd::AnnotationRule>& rules, bool canChange);
    [[nodiscard]] std::vector<mbd::AnnotationRule> Rules() const;

    /// Below the selected line, or at the end
    void Add();
    /// The selected line
    void Remove();
    void Move(int by);

protected:
    /// Turning the wheel over the table scrolls it, and changes none of its values.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void AddRow(int row, const mbd::AnnotationRule& rule);
    void FillWrites(int row, mbd::RuleWrites chosen);
    void FillValues(int row, const QString& value);
    [[nodiscard]] mbd::AnnotationRule RuleAt(int row) const;
    /// The row of a widget in the table
    [[nodiscard]] int RowOf(const QWidget* inside) const;
};

} // namespace spark3d::ui::desktop
