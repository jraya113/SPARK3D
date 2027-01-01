#include "spark3d/simulation/report.hpp"
#include "spark3d/simulation/study_answers.hpp"
#include "spark3d/simulation/weld_check.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::simulation {

namespace {

std::string Escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c;
        }
    }
    return out;
}

/// Plain tables and few styles, because the PDF is made from the same text.
class Page {
public:
    void Heading(const std::string& text) { html += "<h2>" + Escaped(text) + "</h2>\n"; }
    void Text(const std::string& text) { html += "<p>" + Escaped(text) + "</p>\n"; }
    void Table(const std::vector<std::vector<std::string>>& rows, bool header) {
        html += "<table border=\"1\" cellspacing=\"0\" cellpadding=\"5\" width=\"100%\">\n";
        for (std::size_t r = 0; r < rows.size(); ++r) {
            const std::string tag = header && r == 0 ? "th" : "td";
            html += "<tr>";
            for (const auto& cell : rows[r]) {
                html += "<" + tag + " align=\"left\">" + Escaped(cell) + "</" + tag + ">";
            }
            html += "</tr>\n";
        }
        html += "</table>\n";
    }

    std::string html;
};

std::string WithUnit(double value, const char* unit) {
    const std::string text = NumberText(value);
    return *unit == '\0' ? text : text + " " + unit;
}

void AddMaterial(Page& page, const Study& study, const Material& m, const std::string& title) {
    page.Heading(title);
    std::vector<std::vector<std::string>> rows{{"Name", m.name}};
    const auto add = [&rows](const char* name, double value, const char* unit) {
        if (value != 0.0) {
            rows.push_back({name, WithUnit(value, unit)});
        }
    };
    if (study.kind != StudyKind::Heat && study.kind != StudyKind::Cooling) {
        add("Stiffness (Young's modulus)", m.youngMPa, "MPa");
        add("Poisson's ratio", m.poisson, "");
        add("Strength (yield)", m.yieldMPa, "MPa");
        if (study.kind == StudyKind::Stress && study.yields) {
            add("Strength (break)", m.breakMPa, "MPa");
            add("Stretch at break", 100.0 * m.breakStretch, "%");
        }
    }
    add("Density", m.densityKgM3, "kg/m\u00B3");
    if (study.kind != StudyKind::Vibration && study.kind != StudyKind::Buckling) {
        add("Thermal conductivity", m.conductivityWmK, "W/(m K)");
        add("The same through its thickness", m.acrossWmK, "W/(m K)");
        if (study.kind != StudyKind::Cooling) {
            add("Thermal expansion", m.expansionPerK, "1/K");
        }
    }
    page.Table(rows, false);
}

void AddContacts(Page& page, const StudyResult& result) {
    const auto& study = result.study;
    if (study.others.empty() || study.kind == StudyKind::Cooling) {
        return;
    }
    const auto text = [](ContactKind kind, double friction) {
        return std::string(TitleOf(kind)) + (kind == ContactKind::Touching ? ", friction " + NumberText(friction) : "");
    };
    page.Heading("Contacts");
    std::vector<std::vector<std::string>> rows{{"Parts", "Contact"}, {"All that touch", text(study.contact, study.friction)}};
    for (const auto& c : study.contacts) {
        rows.push_back({NameOfPart(result, c.bodyIds[0]) + " and " + NameOfPart(result, c.bodyIds[1]), text(c.kind, c.friction)});
    }
    page.Table(rows, true);
}

void AddContactForces(Page& page, const StudyResult& result) {
    if (result.contacts.empty()) {
        return;
    }
    page.Heading("Forces between the parts");
    std::vector<std::vector<std::string>> rows{{"From", "To", "X", "Y", "Z", "Total"}};
    for (const auto& c : result.contacts) {
        rows.push_back({NameOfPart(result, c.bodyIds[1]), NameOfPart(result, c.bodyIds[0]), WithUnit(c.force.x, "N"), WithUnit(c.force.y, "N"),
                        WithUnit(c.force.z, "N"), WithUnit(Length(c.force), "N")});
    }
    page.Table(rows, true);
}

void AddWelds(Page& page, const StudyResult& result) {
    if (result.welds.empty()) {
        return;
    }
    const auto& check = result.study.welds;
    page.Heading("Welds");
    std::string standard = std::string("Checked by ") + TitleOf(check.code);
    if (check.code == WeldCode::Aisc) {
        standard += ", with a filler of " + WithUnit(check.fillerMPa, "MPa") + (check.strongerAcross ? " that is stronger across the weld" : "");
    }
    page.Text(standard + ". The loads must have their safety factors in them.");
    std::vector<std::vector<std::string>> rows{{"Weld", "Force", "Length", "Throat", "Stress", "Allowed", "Used"}};
    const auto known = [](double value, const char* unit) { return value > 0.0 ? WithUnit(value, unit) : std::string("-"); };
    for (const auto& w : result.welds) {
        rows.push_back({NameOfPart(result, w.bodyId), WithUnit(Length(w.force), "N"), known(w.length, "mm"), known(w.throat, "mm"), known(w.stress, "MPa"),
                        known(w.allowed, "MPa"), w.allowed > 0.0 ? WithUnit(std::ceil(100.0 * w.use - 1.0e-6), "%") : "-"});
    }
    page.Table(rows, true);
    for (const auto& w : result.welds) {
        for (const auto& note : w.notes) {
            page.Text(NameOfPart(result, w.bodyId) + ": " + note + ".");
        }
    }
}

void AddPrinting(Page& page, const Study& study) {
    const Printing& p = study.printing;
    if (!p.on || !UsesPrinting(study.kind)) {
        return;
    }
    const auto percent = [](double share) { return WithUnit(100.0 * share, "%"); };
    page.Heading("3D printing");
    std::vector<std::vector<std::string>> rows{
        {"Upward", "(" + NumberText(p.up.x) + ", " + NumberText(p.up.y) + ", " + NumberText(p.up.z) + ")"},
        {"Stiffness between the layers", percent(p.layerStiffness) + " of the stiffness along them"},
        {"Strength when the layers are pulled apart", percent(p.layerStrength) + " of the strength along them"},
        {"Strength when the layers slide", percent(p.layerShear) + " of the strength along them"},
        {"Infill", p.IsSolid() ? std::string("Solid") : percent(p.infill) + ", " + TitleOf(p.pattern)}};
    if (!p.IsSolid()) {
        rows.push_back({"Direction of the infill", WithUnit(p.infillAngle, "\u00B0")});
        rows.push_back({"Solid walls", WithUnit(p.wall, "mm")});
        rows.push_back({"Solid top and bottom", WithUnit(p.topAndBottom, "mm")});
    }
    if (study.kind == StudyKind::Warping) {
        const auto celsius = [](double value) { return WithUnit(value, UnitOf(LoadKind::Temperature)); };
        rows.push_back({"The plastic sets at", celsius(p.heat.sets)});
        rows.push_back({"Print bed", celsius(p.heat.bed)});
        rows.push_back({"Air around the part", celsius(p.heat.air)});
        rows.push_back({"The bed lets go at", p.heat.grip > 0.0 ? WithUnit(p.heat.grip, "MPa") : std::string("Never")});
        page.Table(rows, false);
        page.Text("This is an estimate. Real parts often warp half or twice as much, because the plastic also creeps while it cools. "
                  "Use it to compare shapes, directions and temperatures.");
        return;
    }
    page.Table(rows, false);
    page.Text("This is an estimate. The printer, the temperature and the brand of the plastic change the strength of a print, and the "
              "calculation does not see gaps, seams or thin infill walls that fold under pressure. Print and test important parts.");
}

void AddFluid(Page& page, const Fluid& fluid) {
    page.Heading("Fluid");
    page.Table({{"Name", fluid.name},
                {"Density", WithUnit(fluid.densityKgM3, "kg/m\u00B3")},
                {"Viscosity", WithUnit(fluid.viscosityMPas, "mPa s")}},
               false);
}

void AddFlow(Page& page, const StudyResult& result) {
    const FlowResult& flow = *result.flow;
    const auto nameOf = [&result](int id) {
        const auto& loads = result.study.loads;
        const auto it = std::find_if(loads.begin(), loads.end(), [id](const Load& l) { return l.id == id; });
        return it == loads.end() ? std::string() : it->name;
    };
    if (!flow.totals.openings.empty()) {
        page.Heading("Openings");
        std::vector<std::vector<std::string>> rows{{"Opening", "Flow into the body", "Average pressure"}};
        double low = flow.totals.openings.front().pressure;
        double high = low;
        for (const auto& opening : flow.totals.openings) {
            rows.push_back({nameOf(opening.loadId), WithUnit(opening.flow * 60000.0, "L/min"), WithUnit(opening.pressure, "Pa")});
            low = std::min(low, opening.pressure);
            high = std::max(high, opening.pressure);
        }
        page.Table(rows, true);
        page.Text("The largest difference in pressure between openings is " + WithUnit(high - low, "Pa") + ".");
    }
    page.Heading("Force of the fluid on the body");
    const auto row = [](const char* name, const Vec3& f) {
        return std::vector<std::string>{name, WithUnit(f.x, "N"), WithUnit(f.y, "N"), WithUnit(f.z, "N")};
    };
    page.Table({{"Part", "X", "Y", "Z"},
                row("Pressure", flow.totals.pressureForce),
                row("Friction", flow.totals.frictionForce),
                row("Total", Plus(flow.totals.pressureForce, flow.totals.frictionForce))},
               true);
    if (const auto drag = DragOf(result)) {
        page.Text("Drag along the wind: " + WithUnit(drag->force, "N") + ". Drag coefficient: " + NumberText(drag->coefficient) +
                  ", for the area of " + WithUnit(flow.referenceArea * 1.0e-6, "m\u00B2") + " that the wind sees.");
    }
    page.Text("Reynolds number: " + NumberText(flow.reynolds) + ". The flow was calculated as " +
              (flow.turbulent ? "turbulent, with the k-omega SST model." : "laminar, which means without eddies."));
}

void AddCooling(Page& page, const StudyResult& result) {
    const auto& cooling = *result.cooling;
    const auto& air = result.study.air;
    const auto celsius = [](double value) { return WithUnit(value, UnitOf(LoadKind::Temperature)); };
    page.Heading("Temperature of the parts");
    auto parts = cooling.parts;
    std::ranges::stable_sort(parts, [](const auto& a, const auto& b) { return a.hottest > b.hottest; });
    std::vector<std::vector<std::string>> rows{{"Part", "Heat", "Average", "Hottest place", "Limit of " + celsius(air.limit)}};
    for (const auto& part : parts) {
        rows.push_back({part.name, WithUnit(part.watts, "W"), celsius(part.average), celsius(part.hottest), part.hottest > air.limit ? "Too hot" : "Kept"});
    }
    page.Table(rows, true);
    if (!result.spots.empty()) {
        std::vector<std::vector<std::string>> spots{{"Heat", "Size", "Hottest place"}};
        for (const auto& spot : result.spots) {
            const auto it = std::ranges::find(result.study.loads, spot.loadId, &Load::id);
            if (it != result.study.loads.end()) {
                spots.push_back({it->name, WithUnit(it->magnitude, UnitOf(it->kind)), celsius(spot.celsius)});
            }
        }
        page.Table(spots, true);
    }
    page.Heading("Air");
    page.Table({{"Temperature of the surroundings", celsius(air.celsius)},
                {"Heat that the air takes along", WithUnit(cooling.carriedAway, "W")},
                {"Heat that leaves as radiation", WithUnit(cooling.radiated, "W")},
                {"Fastest air", WithUnit(cooling.fastest, "m/s")},
                {"Flow", cooling.turbulent ? "With eddies (LVEL model)" : "In calm layers"},
                {"How well surfaces radiate", WithUnit(100.0 * air.emissivity, "%")}},
               false);
    page.Text("Parts that touch pass on heat as if they were one piece. Solder, glue and gaps make real chips somewhat hotter. "
              "Compared with measurements, such calculations are often 10 to 20 % off in the rise of the temperature.");
}

void AddSetup(Page& page, const Study& study) {
    std::vector<std::vector<std::string>> supports{{"Support", "Kind", "Details"}};
    for (const auto& s : study.supports) {
        if (Accepts(study.kind, s.kind)) {
            supports.push_back({s.name, TitleOf(s.kind), Describe(s)});
        }
    }
    if (supports.size() > 1) {
        page.Heading("Supports");
        page.Table(supports, true);
    }
    std::vector<std::vector<std::string>> loads{{study.kind == StudyKind::Flow ? "Condition" : "Load", "Kind", "Details"}};
    for (const auto& l : study.loads) {
        if (Accepts(study.kind, l.kind)) {
            loads.push_back({l.name, TitleOf(l.kind), Describe(l)});
        }
    }
    if (loads.size() > 1) {
        page.Heading(study.kind == StudyKind::Flow ? "Flow conditions" : "Loads");
        page.Table(loads, true);
    }
}

void AddResults(Page& page, const StudyResult& result) {
    const auto& study = result.study;
    page.Heading("Results");
    if (study.kind == StudyKind::Vibration || study.kind == StudyKind::Buckling) {
        const bool vibration = study.kind == StudyKind::Vibration;
        std::vector<std::vector<std::string>> rows{{"Shape", vibration ? "Natural frequency" : "Load factor"}};
        for (std::size_t i = 0; i < result.steps.size(); ++i) {
            rows.push_back({std::to_string(i + 1), WithUnit(result.steps[i].value, vibration ? "Hz" : "")});
        }
        page.Table(rows, true);
        page.Text(vibration ? "The part can start to shake strongly when something moves it at one of these frequencies."
                            : "The part buckles when all loads grow by the smallest factor. Below 1, it buckles under the "
                              "loads of this study.");
        return;
    }
    std::vector<std::vector<std::string>> rows{{"Result", "Lowest", "Highest"}};
    for (const auto q : QuantitiesOf(result, 0)) {
        const auto range = RangeOf(ValuesOf(result, 0, q));
        const bool capped = q == Quantity::Safety && range.high.value >= kMaxSafety;
        rows.push_back({TitleOf(q), WithUnit(range.low.value, UnitOf(q)),
                        (capped ? "more than " : "") + WithUnit(range.high.value, UnitOf(q))});
    }
    page.Table(rows, true);
    if (ShowsUnloaded(study) && result.steps.size() > 1) {
        page.Text("After the load is gone, the part stays bent by up to " +
                  WithUnit(RangeOf(ValuesOf(result, 1, Quantity::Displacement)).high.value, "mm") + ".");
    }
    if (result.impact) {
        const auto& i = *result.impact;
        page.Text("These are the highest and lowest values of all moments of the impact.");
        page.Heading("Impact");
        page.Table({{"Highest force", WithUnit(i.force, "N") + ", after " + WithUnit(i.atMs, "ms")},
                    {"The same, compared with the weight of what moves", NumberText(i.highestG) + " times"},
                    {"Time from the first to the last touch", WithUnit(i.lastsMs, "ms")},
                    {"Energy of the movement before", WithUnit(i.energyBefore, "J")},
                    {"Energy of the movement after", WithUnit(i.energyAfter, "J")},
                    {"Energy that bent the material for good", WithUnit(i.bent, "J")}},
                   false);
        page.Text("The floor counts as perfectly hard. A real one gives way a little, which makes the force lower. Nothing breaks off in the calculation, "
                  "and it does not know that many plastics are stiffer and stronger when they are hit fast.");
    }
    if (result.warp) {
        page.Text("After the print, the side that was on the bed is " + WithUnit(result.warp->lift, "mm") + " from flat. " +
                  (result.warp->loose > 0.0 ? "During the print, " + WithUnit(100.0 * result.warp->loose, "%") + " of it comes off the bed."
                                            : "The strongest pull on the bed is " + WithUnit(result.warp->strongestPull, "MPa") + "."));
    }
    if (!result.spots.empty()) {
        page.Heading("Temperature of the heat spots");
        std::vector<std::vector<std::string>> spots{{"Heat spot", "Heat", "Highest temperature"}};
        for (const auto& spot : result.spots) {
            const auto it = std::find_if(study.loads.begin(), study.loads.end(), [&spot](const Load& l) { return l.id == spot.loadId; });
            if (it != study.loads.end()) {
                spots.push_back({it->name, WithUnit(it->magnitude, UnitOf(it->kind)), WithUnit(spot.celsius, UnitOf(LoadKind::Temperature))});
            }
        }
        page.Table(spots, true);
    }
}

void AddFatigue(Page& page, const StudyResult& result) {
    if (!result.fatigue) {
        return;
    }
    const auto& f = result.study.fatigue;
    page.Heading("Fatigue");
    std::vector<std::vector<std::string>> rows{{"The loads change", TitleOf(f.cycle)}};
    if (f.cycle == LoadCycle::Ratio) {
        rows.push_back({"Lowest load, compared with the highest", NumberText(f.ratio)});
    }
    if (f.cycle == LoadCycle::History) {
        rows.push_back({"Values in the load history", std::to_string(f.history.size())});
    }
    rows.push_back({f.cycle == LoadCycle::History ? "Wanted runs through the history" : "Wanted cycles", NumberText(f.wantedCycles)});
    rows.push_back({"Correction for the steady part", TitleOf(f.mean)});
    rows.push_back({"Surface", TitleOf(f.finish)});
    rows.push_back({"Share of parts that last that long", WithUnit(100.0 * f.survive, "%")});
    rows.push_back({"Shortest life", CyclesText(result.fatigue->shortest)});
    rows.push_back({"By how much the loads can grow", NumberText(result.fatigue->lowestReserve)});
    page.Table(rows, false);
    page.Text(result.fatigue->estimated ? "The curve of the material is estimated from its tensile strength, not measured." : "The curve of the material comes from fatigue tests of smooth samples.");
    if (result.fatigue->welds.empty()) {
        return;
    }
    page.Heading("Fatigue of the welds");
    std::vector<std::vector<std::string>> welds{{"Weld", "A crack starts", "Stress", "Life", "Loads can grow"}};
    for (const auto& w : result.fatigue->welds) {
        welds.push_back({NameOfPart(result, w.bodyId), CrackPlaceText(result, w), w.isKnown ? WithUnit(w.stress, "MPa") : "-", w.isKnown ? CyclesText(w.cycles) : "-",
                         w.isKnown ? NumberText(w.reserve) : "-"});
    }
    page.Table(welds, true);
    page.Text(
        "After the hot-spot method of the International Institute of Welding, with class 90 beside welds and 36 at their roots for steel, and 36 and 12 for aluminum. "
        "More than 95 of 100 welds last longer.");
}

void AddReactions(Page& page, const StudyResult& result) {
    if (result.reactions.empty()) {
        return;
    }
    page.Heading("Forces at the supports");
    std::vector<std::vector<std::string>> rows{{"Support", "X", "Y", "Z", "Total"}};
    // Tiny numbers that only come from rounding would look like results.
    double largest = 0.0;
    for (const auto& r : result.reactions) {
        largest = std::max(largest, Length(r.force));
    }
    const auto newton = [largest](double v) { return WithUnit(std::abs(v) < 1.0e-5 * largest ? 0.0 : v, "N"); };
    for (const auto& r : result.reactions) {
        const auto it = std::find_if(result.study.supports.begin(), result.study.supports.end(),
                                     [&r](const Support& s) { return s.id == r.supportId; });
        rows.push_back({it == result.study.supports.end() ? "" : it->name, newton(r.force.x), newton(r.force.y),
                        newton(r.force.z), newton(Length(r.force))});
    }
    page.Table(rows, true);
}

} // namespace

std::string WriteReport(const StudyResult& result, const std::vector<ReportPicture>& pictures) {
    const auto& study = result.study;
    Page page;
    page.html = "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\"><title>" + Escaped(study.name) +
                "</title>\n<style>body{font-family:sans-serif;max-width:50em;margin:2em auto;padding:0 1em;color:#222}"
                "table{border-collapse:collapse}th{background:#eee}img{width:100%;max-width:640px}</style></head><body>\n";
    page.html += "<h1>" + Escaped(study.name) + "</h1>\n";
    page.Text(result.cooling ? "Cooling study of " + std::to_string(result.parts.size()) + (result.parts.size() == 1 ? " body" : " bodies") + ", solved with " + std::to_string(result.cooling->air.Cells()) + " cells."
              : result.flow ? "Flow study, solved with " + std::to_string(result.flow->mesh.cellCount) + " cells."
                          : std::string(TitleOf(study.kind)) + " study of " + (result.parts.size() > 1 ? std::to_string(result.parts.size()) + " bodies" : std::string("a body")) + " with " + WithUnit(result.massKg, "kg") + ", solved with " +
              std::to_string(result.mesh.elements.size()) + " elements and " + std::to_string(result.mesh.nodes.size()) +
              " nodes.");
    if (study.kind == StudyKind::Stress && study.largeMovement) {
        page.Text("The calculation follows large movements.");
    }
    if (study.kind == StudyKind::Stress && study.yields) {
        page.Text("The material can bend for good above its yield strength.");
    }
    if (!result.flow && !result.cooling && study.leftOutHoles > 0.0) {
        page.Text("Holes of up to " + WithUnit(study.leftOutHoles, "mm") + " were left out.");
    }
    std::string answer;
    for (const auto& sentence : InWords(result).sentences) {
        answer += (answer.empty() ? "" : " ") + sentence;
    }
    if (!answer.empty()) {
        page.html += "<p><b>" + Escaped(answer) + "</b></p>\n";
    }
    for (const auto& warning : result.warnings) {
        page.html += "<p><b>Warning:</b> " + Escaped(warning) + ".</p>\n";
    }
    if (result.cooling) {
        AddCooling(page, result);
    } else {
        AddResults(page, result);
    }
    AddFatigue(page, result);
    for (const auto& picture : pictures) {
        page.html += "<p><b>" + Escaped(picture.title) + "</b></p>\n<p><img width=\"520\" alt=\"" + Escaped(picture.title) +
                     "\" src=\"data:image/png;base64," + picture.pngBase64 + "\"></p>\n";
    }
    AddReactions(page, result);
    AddWelds(page, result);
    AddContactForces(page, result);
    if (result.flow) {
        AddFlow(page, result);
        AddFluid(page, study.fluid);
    } else {
        const auto bodies = BodiesOf(study);
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            AddMaterial(page, study, MaterialOf(study, i), bodies.size() == 1 ? "Material" : "Material of " + NameOfPart(result, bodies[i]));
        }
        AddContacts(page, result);
        AddPrinting(page, study);
    }
    AddSetup(page, study);
    page.Text(std::string("Made with Spark Designer") + (result.impact || result.cooling ? ". " : " and ") + (result.flow ? "OpenFOAM. " : result.impact || result.cooling ? "" : "CalculiX. ") + "A simulation is only as good as its " +
              (result.flow ? "conditions and its mesh" : "loads, supports and material") + ". Check "
              "important parts by hand or with a test.");
    page.html += "</body></html>\n";
    return page.html;
}

} // namespace spark3d::simulation
