#pragma once

#include "company_rules.hpp"
#include "spark3d/mbd/annotation_rules.hpp"

#include <QDialog>

#include <array>
#include <set>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace spark3d::ui::desktop {

class ValueBox;

/// The table of rules by which annotations are written. The sets of the program can only be copied, and those of the company
/// too, unless the user is an administrator of its vault.
class AnnotationRulesDialog final : public QDialog {
    Q_OBJECT

public:
    AnnotationRulesDialog(const std::string& name, RuleSharing sharing, QWidget* parent);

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
    /// Takes over the rules of a file.
    void OpenFile();
    void SaveFile();
    void Share(bool on);
    [[nodiscard]] bool MayChange(const std::string& name) const;
    /// Shows a set that is new here
    void AddSet(mbd::RuleSet set);
    /// Hands the vault what has changed. False, with a message, when it did not take it.
    bool SendShared();
    void Add();
    void Remove();
    void Move(int by);
    void ShowDecimals();
    /// The row of a widget in the table
    [[nodiscard]] int RowOf(const QWidget* inside) const;

    std::vector<mbd::RuleSet> known_;
    RuleSharing sharing_;
    std::vector<mbd::RuleSet> sharedBefore_; // As the vault had them
    std::set<std::string> shared_;           // The names of those of the company
    mbd::RuleSet now_; // As it was opened
    QComboBox* names_ = nullptr;
    QLabel* about_ = nullptr;
    QCheckBox* share_ = nullptr;
    QComboBox* standard_ = nullptr;
    QComboBox* general_ = nullptr;
    QWidget* decimals_ = nullptr;
    QLabel* decimalsLabel_ = nullptr;
    std::array<ValueBox*, 4> lengths_{};
    ValueBox* angle_ = nullptr;
    QComboBox* unit_ = nullptr;
    QPlainTextEdit* notes_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* delete_ = nullptr;
    std::vector<QWidget*> changing_; // What is off for rules that the user may not change
};

} // namespace spark3d::ui::desktop
