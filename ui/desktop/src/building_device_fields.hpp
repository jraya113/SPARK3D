#pragma once

#include "parameter_dialog.hpp"
#include "spark3d/bim/equipment.hpp"
#include "value_box.hpp"

namespace spark3d::ui::desktop {

/// How much air, water, heat or electricity a device of a building takes
class DeviceFields {
public:
    DeviceFields(ParameterDialog& panel, const bim::EquipmentKind& kind);

    void ShowFor(ParameterDialog& panel, const bim::EquipmentKind& kind);
    void Fill(const bim::EquipmentKind& kind);
    void Fill(const bim::IfcElement& device);
    /// Values that are usual for the kind are left out.
    void Apply(bim::IfcElement& device) const;

private:
    QDoubleSpinBox* flow_;
    QDoubleSpinBox* heat_;
    QDoubleSpinBox* power_;
};

} // namespace spark3d::ui::desktop
