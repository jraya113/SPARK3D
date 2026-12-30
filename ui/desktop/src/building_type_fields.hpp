#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <QString>

#include <string>
#include <vector>

class QComboBox;
class QLineEdit;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// A field for a material, which finds the names of the library of materials while the user types. Any other text is fine too.
QLineEdit* AddMaterial(ParameterDialog& panel, const QString& name, const QString& label, const QString& value);

[[nodiscard]] QString NameOf(const bim::IfcFamilyType& type);

/// The choice of a type for new parts, or for parts that are there already
class TypeFields {
public:
    /// `none` is the first entry, which stands for no type.
    TypeFields(ParameterDialog& panel, const bim::IfcDocument& building, const QString& none);

    /// Offers the types for this kind of part. Hides the choice when there are none.
    void SetKind(bim::IfcElementType kind);
    void Select(const std::string& typeId);
    [[nodiscard]] bool IsChosen() const { return !Id().empty(); }
    [[nodiscard]] std::string Id() const;
    [[nodiscard]] QComboBox* Box() const { return box_; }
    /// The sizes and the material of the chosen type, or else what is typed
    [[nodiscard]] double Width(double typed) const;
    [[nodiscard]] double Height(double typed) const;
    [[nodiscard]] std::string Material(const std::string& typed) const;

    /// Gives the parts the chosen type. Types that were made on the way and that no part has are left out.
    [[nodiscard]] bim::Result<std::string> Apply(bim::IfcDocument& made, const std::vector<std::string>& ids, const bim::Result<std::string>& last) const;

private:
    [[nodiscard]] const bim::IfcFamilyType* Type() const;

    ParameterDialog& panel_;
    std::vector<bim::IfcFamilyType> all_;
    QString none_;
    QComboBox* box_ = nullptr;
};

} // namespace spark3d::ui::desktop
