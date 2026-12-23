#include "harness_sheets.hpp"

#include "spark3d/document/route_lines.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/generators/harness_layout.hpp"
#include "spark3d/generators/harness_plan.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

drawing::HarnessSheet SheetOf(const document::FeatureNode& f, const document::ICommandSession& session) {
    drawing::HarnessSheet sheet;
    sheet.id = f.id;
    sheet.name = f.name;
    const auto lines = document::RouteLines(f, session);
    const auto spec = document::HarnessOf(f);
    const auto harness = lines ? generators::DescribeHarness(lines.value, spec) : kernel::Result<generators::Harness>::Failure(lines.error);
    if (!harness) {
        sheet.problem = harness.error;
        return sheet;
    }
    const auto plan = f.harness ? *f.harness : generators::PlanFor(spec, static_cast<int>(generators::HarnessEnds(lines.value).size()));
    if (const auto flat = generators::LayFlat(harness.value.runs)) {
        for (const auto& run : flat.value.runs) {
            sheet.runs.push_back({run.from, run.to, run.length, run.diameter, static_cast<int>(run.wires.size())});
        }
        for (const auto& end : flat.value.ends) {
            const auto connector = std::ranges::find(plan.connectors, end.end, &generators::PlanConnector::end);
            const auto plug = std::ranges::find(harness.value.connectors, end.end, &generators::HarnessConnector::end);
            const bool isPlug = plug != harness.value.connectors.end();
            const bool isNamed = connector != plan.connectors.end();
            sheet.ends.push_back({isNamed ? connector->name : std::to_string(end.end + 1),
                                  !isPlug ? std::string() : isNamed && !connector->part.empty() ? connector->part : generators::ConnectorName(plug->spec),
                                  end.at, end.out});
        }
    } else {
        sheet.problem = flat.error;
    }
    const auto place = [&](int connector, const std::string& pin) { return plan.connectors.at(static_cast<std::size_t>(connector)).name + "." + pin; };
    for (std::size_t i = 0; i < plan.wires.size() && i < harness.value.wireLengths.size(); ++i) {
        const auto& wire = plan.wires[i];
        sheet.wires.push_back({wire.name, place(wire.from, wire.fromPin), place(wire.to, wire.toPin), drawing::NumberText(wire.area, 2) + " mm²",
                               wire.color, wire.signal, harness.value.wireLengths[i]});
    }
    for (std::size_t c = 0; c < plan.connectors.size(); ++c) {
        for (const auto& pin : plan.connectors[c].pins) {
            drawing::HarnessSheet::Pin row{plan.connectors[c].name, pin, {}, {}};
            for (const auto& wire : plan.wires) {
                if ((wire.from == static_cast<int>(c) && wire.fromPin == pin) || (wire.to == static_cast<int>(c) && wire.toPin == pin)) {
                    row.wires += (row.wires.empty() ? "" : ", ") + wire.name;
                    if (row.signal.empty()) {
                        row.signal = wire.signal;
                    }
                }
            }
            sheet.pins.push_back(std::move(row));
        }
    }
    return sheet;
}

} // namespace

std::vector<drawing::HarnessSheet> HarnessSheetsOf(const document::ICommandSession& session) {
    std::vector<drawing::HarnessSheet> sheets;
    for (const auto& f : session.ListFeatures()) {
        if (document::IsActive(f) && f.type == document::FeatureType::Harness) {
            sheets.push_back(SheetOf(f, session));
        }
    }
    return sheets;
}

} // namespace spark3d::ui::desktop
