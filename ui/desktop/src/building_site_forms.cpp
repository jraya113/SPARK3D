// Where the building stands on the earth
#include "building_forms.hpp"

#include "building_fields.hpp"

#include <cmath>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using Made = bim::Result<std::string>;

bool BuildingForms::AskLocation(IfcDocument& building) {
    ParameterDialog panel(Tr("Location"), host_.window);
    Prepare(panel);
    const auto old = building.Site().value_or(bim::SitePlace{});
    auto* latitude = panel.AddNumber(QStringLiteral("latitude"), Tr("Latitude:"), Tr("°"), old.latitude, -90.0, 90.0, 5);
    auto* longitude = panel.AddNumber(QStringLiteral("longitude"), Tr("Longitude:"), Tr("°"), old.longitude, -180.0, 180.0, 5);
    auto* north = panel.AddNumber(QStringLiteral("north"), Tr("True north:"), Tr("°"), old.north, -360.0, 360.0, 2);
    north->setToolTip(Tr("From the top of the plan clockwise to north"));
    panel.SetHint(Tr("Maps show latitude and longitude. South and west are negative."));
    std::string same;
    return Run(panel, building, same, [&](IfcDocument& made) {
        made.SetSite(bim::SitePlace{latitude->value(), longitude->value(), std::remainder(north->value(), 360.0)});
        return Made::Success({});
    });
}

} // namespace spark3d::ui::desktop
