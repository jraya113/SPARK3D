#pragma once

#include "spark3d/mbd/annotation_rules.hpp"

#include <QDialog>

#include <array>
#include <string>
#include <vector>

class QComboBox;
class QFormLayout;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace spark3d::ui::desktop {

class ValueBox;

/// The table of rules by which annotations are written. The sets of the program can only be copied.
class AnnotationRulesDialog final : public QDialog {
    Q_OBJECT

public:
    AnnotationRulesDialog(const std::string& name, QWidget* parent);

    /// The set that was open last
    [[nodiscard]] std::string Name() const { return now_.name; }

    void accept() override;

protected:
    /// Turning the wheel over the table scrolls it, and changes none of its values.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void MakeTop(QFormLayout* form);
    void MakeTable();
    void FillNames();
    /// Shows a set, after keeping the changes of the one before. Goes back to that one when it has a mistake.
    void Open(int index);
    void Show(const mbd::RuleSet& set);
    void AddRow(int row, const mbd::AnnotationRule& rule);
    void FillWrites(int row, mbd::RuleWrites chosen);
    void FillValues(int row, const QString& value);
    [[nodiscard]] mbd::AnnotationRule RuleAt(int row) const;
    [[nodiscard]] mbd::RuleSet Read() const;
    /// False, with a message, when a rule has a mistake. The sets of the program have nothing to keep.
    bool Keep();
    void Copy();
    void Delete();
    void Add();
    void Remove();
    void Move(int by);
    void ShowDecimals();
    /// The row of a widget in the table
    [[nodiscard]] int RowOf(const QWidget* inside) const;

    std::vector<mbd::RuleSet> known_;
    mbd::RuleSet now_; // As it was opened
    QComboBox* names_ = nullptr;
    QLabel* about_ = nullptr;
    QComboBox* standard_ = nullptr;
    QComboBox* general_ = nullptr;
    QWidget* decimals_ = nullptr;
    std::array<ValueBox*, 4> lengths_{};
    ValueBox* angle_ = nullptr;
    QComboBox* unit_ = nullptr;
    QPlainTextEdit* notes_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* delete_ = nullptr;
    std::vector<QWidget*> changing_; // What the sets of the program leave off
};

} // namespace spark3d::ui::desktop
