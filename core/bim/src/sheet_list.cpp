#include "spark3d/bim/sheet_composer.hpp"

namespace spark3d::bim {

namespace {

struct Entry {
    SheetComposer::SheetName name;
    Result<std::string> (*compose)(const IfcDocument&);
};

template <DrawingSheet (*Build)(const IfcDocument&)>
Result<std::string> Views(const IfcDocument& doc) {
    return SheetComposer::ComposeSheetSvg(doc, Build(doc));
}

const std::vector<Entry>& Entries() {
    using S = SheetComposer;
    static const std::vector<Entry> entries{
        {{"G001", "Cover sheet"}, S::ComposeCoverSheetSvg},
        {{"C101", "Site plan"}, S::ComposeSiteSheetSvg},
        {{"A101", "Plan, section and elevation"}, Views<S::BuildDefaultA101Sheet>},
        {{"A201", "Elevations"}, Views<S::BuildDefaultA201Sheet>},
        {{"A301", "Ceiling plan and wall sections"}, Views<S::BuildDefaultA301Sheet>},
        {{"A401", "Stair"}, S::ComposeStairDetailSheetSvg},
        {{"A501", "Doors and windows"}, S::ComposeDoorWindowLegendSheetSvg},
        {{"S101", "Structural framing"}, Views<S::BuildDefaultS101Sheet>},
        {{"S201", "Foundation"}, Views<S::BuildDefaultS201Sheet>},
        {{"M101", "Heating, ventilation and clashes"}, Views<S::BuildDefaultM101Sheet>},
        {{"M201", "Plumbing"}, S::ComposePlumbingRiserSheetSvg},
        {{"E101", "Lighting and power"}, Views<S::BuildDefaultE101Sheet>},
        {{"P101", "Schedules"}, S::ComposeScheduleSheetSvg},
        {{"P201", "Checks"}, S::ComposeComplianceSheetSvg},
    };
    return entries;
}

} // namespace

const std::vector<SheetComposer::SheetName>& SheetComposer::AllSheets() {
    static const std::vector<SheetName> names = [] {
        std::vector<SheetName> out;
        for (const auto& entry : Entries()) {
            out.push_back(entry.name);
        }
        return out;
    }();
    return names;
}

Result<std::string> SheetComposer::ComposeByNumber(const IfcDocument& doc, const std::string& number) {
    for (const auto& entry : Entries()) {
        if (entry.name.number == number) {
            return entry.compose(doc);
        }
    }
    return Result<std::string>::Failure("There is no sheet " + number + ".");
}

} // namespace spark3d::bim
