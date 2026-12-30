#pragma once

#include "spark3d/bim/steel_sections.hpp"

#include <string>
#include <vector>

class QComboBox;
class QLineEdit;
class QWidget;

namespace spark3d::ui::desktop {

class ParameterDialog;
class TypeFields;
class ValueBox;

/// The choice of a rolled steel section for beams and columns, such as IPE 200, and how it is turned
class SectionFields {
public:
    explicit SectionFields(ParameterDialog& panel);

    /// A section that the catalog does not know can be kept.
    void Select(const bim::SteelSection& section, double turn);
    /// Shows `sizes` only while neither a type nor a section says them, and hides the section when a type is chosen or `shown`
    /// is false.
    void Show(const TypeFields& type, const std::vector<QWidget*>& sizes, bool shown = true);
    /// The same for a part that is there already
    void ShowFor(bool shown, const std::vector<QWidget*>& sizes);
    /// Calls Show after each choice. Concrete becomes steel in `material` with the first section.
    void Follow(TypeFields& type, std::vector<QWidget*> sizes, QLineEdit* material);

    [[nodiscard]] bool IsChosen() const;
    [[nodiscard]] QComboBox* Box() const { return family_; }
    [[nodiscard]] bool IsChanged(const bim::PartForm& old) const;
    /// Gives the parts the section that is chosen, or the rectangle.
    [[nodiscard]] bim::Result<std::string> Apply(bim::IfcDocument& made, const std::vector<std::string>& ids, const bim::Result<std::string>& last) const;

private:
    void ListSizes();
    [[nodiscard]] bim::SteelSection Chosen() const;

    ParameterDialog& panel_;
    QComboBox* family_ = nullptr;
    QComboBox* size_ = nullptr;
    ValueBox* turn_ = nullptr;
    bim::SteelSection own_; // Not from the catalog
    bool isShown_ = true;
};

} // namespace spark3d::ui::desktop
