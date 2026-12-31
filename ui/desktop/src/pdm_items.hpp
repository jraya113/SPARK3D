#pragma once

#include "pdm_list_dialog.hpp"
#include "spark3d/services/pdm/items.hpp"

#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QLineEdit;

namespace spark3d::ui::desktop {

/// How a cost or a quantity is shown and typed: with the user's own sign for the fraction.
[[nodiscard]] QString ShownNumber(double number);
/// The number, or nothing for a text that is none. It can have a point or a comma.
[[nodiscard]] std::optional<double> TypedNumber(const QString& text);
[[nodiscard]] QString SourceText(services::pdm::Source source);
/// What most of these have.
[[nodiscard]] std::string UsualCurrency(const std::vector<services::pdm::Item>& items);

/// Asks for what is known about a part number, or about several at once.
class PdmItemDialog final : public PdmDialog {
public:
    /// Without items, it makes a new one. `isNumbered` offers the next number of the vault for it.
    PdmItemDialog(const std::vector<services::pdm::Item>& items, bool isNumbered, QWidget* parent);
    /// Of several, those fields that the user left empty stay as they were.
    [[nodiscard]] std::vector<services::pdm::Item> Items() const;
    void SuggestCurrency(const std::string& currency); // For one that has none yet
    [[nodiscard]] bool WantsNumber() const; // The vault gives the number of the new item.

private:
    [[nodiscard]] QString Problem() const override;
    [[nodiscard]] QLineEdit* AddText(const char* name, const QString& label, std::string services::pdm::Item::*field);

    struct Field {
        std::string services::pdm::Item::*field;
        QLineEdit* edit;
    };
    std::vector<services::pdm::Item> items_;
    bool isNumbered_;
    QLineEdit* number_ = nullptr; // Only for a new one
    QComboBox* source_ = nullptr;
    QLineEdit* cost_ = nullptr;
    QLineEdit* currency_ = nullptr;
    std::vector<Field> fields_;
};

/// All records of part numbers in the vault.
class PdmItemsDialog final : public PdmListDialog {
    Q_OBJECT

public:
    PdmItemsDialog(PdmSession& session, bool mayEdit, QWidget* parent);

private:
    struct Contents {
        std::vector<services::pdm::Item> items;
        bool isNumbered = false; // The vault gives part numbers.
    };
    void AddButtons();
    void Read(std::function<void(PdmSession::Access&)> first, const QString& done);
    void Show(const Contents& contents);
    void Filter();
    void Edit(bool isNew);
    void Remove();
    void Export();
    [[nodiscard]] std::vector<services::pdm::Item> ChosenItems() const;

    bool mayEdit_;
    Contents contents_;
    QLineEdit* words_ = nullptr;
    QTableWidget* table_ = nullptr;
};

} // namespace spark3d::ui::desktop
