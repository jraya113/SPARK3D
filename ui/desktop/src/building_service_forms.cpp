// The panels of the Building tab for devices, and their fields in Edit Part
#include "building_forms.hpp"

#include "building_clicks.hpp"
#include "building_device_fields.hpp"
#include "building_fields.hpp"
#include "building_way_fields.hpp"

#include <QCheckBox>
#include <QSpinBox>

#include <algorithm>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using Made = bim::Result<std::string>;

DeviceFields::DeviceFields(ParameterDialog& panel, const bim::EquipmentKind& kind)
    : flow_(panel.AddNumber(QStringLiteral("flow"), BuildingForms::Tr("Flow:"), QStringLiteral(" l/s"), kind.flow, 0.0, 1.0e6, 2)),
      heat_(panel.AddNumber(QStringLiteral("heat"), BuildingForms::Tr("Heat for the room:"), QStringLiteral(" W"), kind.heat, 0.0, 1.0e8, 0)),
      power_(panel.AddNumber(QStringLiteral("power"), BuildingForms::Tr("Electric power:"), QStringLiteral(" W"), kind.power, 0.0, 1.0e8, 0)) {
    ShowFor(panel, kind);
}

void DeviceFields::ShowFor(ParameterDialog& panel, const bim::EquipmentKind& kind) {
    panel.SetShown(flow_, !kind.isSource && (kind.service == bim::Service::Air || kind.service == bim::Service::Water));
    panel.SetShown(heat_, !kind.isSource && kind.service == bim::Service::Heat);
    panel.SetShown(power_, kind.power > 0.0 || (kind.service == bim::Service::Power && !kind.isSource));
}

void DeviceFields::Fill(const bim::EquipmentKind& kind) {
    flow_->setValue(kind.flow);
    heat_->setValue(kind.heat);
    power_->setValue(kind.power);
}

void DeviceFields::Fill(const bim::IfcElement& device) {
    flow_->setValue(bim::FlowOf(device));
    heat_->setValue(bim::HeatOf(device));
    power_->setValue(bim::PowerOf(device));
}

void DeviceFields::Apply(bim::IfcElement& device) const {
    const auto* kind = bim::EquipmentKindOf(device);
    if (!kind) {
        return;
    }
    const auto put = [&](const char* key, const QDoubleSpinBox* box, double usual) {
        if (box->value() == usual) {
            device.properties.erase(key);
        } else {
            device.properties[key] = QString::number(box->value(), 'g', 12).toStdString();
        }
    };
    put(bim::kFlow, flow_, kind->flow);
    put(bim::kHeat, heat_, kind->heat);
    put(bim::kPower, power_, kind->power);
}

bool BuildingForms::AskEquipment(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Equipment"), host_.window);
    Prepare(panel);
    const auto& kinds = bim::EquipmentKinds();
    QStringList names;
    for (const auto& kind : kinds) {
        names << Tr(kind.name);
    }
    auto* which = panel.AddChoice(QStringLiteral("kind"), Tr("Kind:"), names);
    const auto kind = [&]() -> const bim::EquipmentKind& { return kinds[static_cast<std::size_t>(std::clamp(which->currentIndex(), 0, which->count() - 1))]; };
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Points, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Typed"));
    const PlaceFields at(panel, QStringLiteral("at"), Tr("Middle X:"), Tr("Middle Y:"), {});
    auto* above = panel.AddLength(QStringLiteral("above"), Tr("Bottom above the floor:"), kind().height * kMm, -kFar, kFar);
    auto* turn = panel.AddAngle(QStringLiteral("turn"), Tr("Turned by:"), 0.0, -360.0, 360.0);
    DeviceFields values(panel, kind());
    auto* connects = panel.AddCheck(QStringLiteral("connects"), Tr("Connect to the nearest duct or pipe"), false);
    const auto show = [&]() {
        at.SetShown(panel, way.IsTyped());
        values.ShowFor(panel, kind());
        panel.SetShown(connects, kind().service != bim::Service::Power && !kind().isSource);
    };
    QObject::connect(which, &QComboBox::currentIndexChanged, &panel, [&]() {
        above->setValue(kind().height * kMm);
        values.Fill(kind());
        show();
    });
    way.OnChoice(panel, show);
    const auto make = [&](IfcDocument& made) {
        auto last = NothingClicked();
        const auto floor = made.FindLevel(on.Id());
        for (auto place : way.IsClicked() ? clicks.Points() : std::vector{at.At()}) {
            place.z = (floor ? floor->elevationMeters : 0.0) + Meters(above);
            last = bim::AddEquipment(made, kind(), on.Id(), place, turn->value());
            if (!last) {
                return last;
            }
            auto device = *made.FindElement(last.value);
            values.Apply(device);
            made.UpdateElement(device);
            if (connects->isChecked() && kind().service != bim::Service::Power && !kind().isSource) {
                if (const auto runs = bim::ConnectToRun(made, last.value); !runs) {
                    return Made::Failure(runs.error);
                }
            }
        }
        return last;
    };
    return Run(panel, building, id, make, &clicks, [&]() { return on.Id(); });
}

} // namespace spark3d::ui::desktop
