// Studies in the file of a document.
#include "spark3d/simulation/study.hpp"

#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iomanip>
#include <locale>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <utility>

namespace spark3d::simulation {

using nlohmann::json;

namespace {

constexpr int kVersion = 1;

template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
};

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kStudyKinds{
    NamedValue<StudyKind>{StudyKind::Stress, "stress"}, NamedValue<StudyKind>{StudyKind::Vibration, "vibration"},
    NamedValue<StudyKind>{StudyKind::Buckling, "buckling"}, NamedValue<StudyKind>{StudyKind::Heat, "heat"},
    NamedValue<StudyKind>{StudyKind::HeatStress, "heatStress"}, NamedValue<StudyKind>{StudyKind::Flow, "flow"},
    NamedValue<StudyKind>{StudyKind::Warping, "warping"}, NamedValue<StudyKind>{StudyKind::Impact, "impact"},
    NamedValue<StudyKind>{StudyKind::Cooling, "cooling"}, NamedValue<StudyKind>{StudyKind::Fatigue, "fatigue"}};

constexpr std::array kSupportKinds{
    NamedValue<SupportKind>{SupportKind::Fixed, "fixed"},
    NamedValue<SupportKind>{SupportKind::Frictionless, "frictionless"}, NamedValue<SupportKind>{SupportKind::Pin, "pin"},
    NamedValue<SupportKind>{SupportKind::Displacement, "displacement"}};

constexpr std::array kLoadKinds{
    NamedValue<LoadKind>{LoadKind::Force, "force"}, NamedValue<LoadKind>{LoadKind::Pressure, "pressure"},
    NamedValue<LoadKind>{LoadKind::Bearing, "bearing"}, NamedValue<LoadKind>{LoadKind::Moment, "moment"},
    NamedValue<LoadKind>{LoadKind::Gravity, "gravity"}, NamedValue<LoadKind>{LoadKind::Spin, "spin"},
    NamedValue<LoadKind>{LoadKind::Warming, "warming"}, NamedValue<LoadKind>{LoadKind::Temperature, "temperature"},
    NamedValue<LoadKind>{LoadKind::HeatFlow, "heatFlow"}, NamedValue<LoadKind>{LoadKind::Convection, "convection"},
    NamedValue<LoadKind>{LoadKind::HeatSource, "heatSource"}, NamedValue<LoadKind>{LoadKind::Wind, "wind"},
    NamedValue<LoadKind>{LoadKind::FlowSpeed, "flowSpeed"}, NamedValue<LoadKind>{LoadKind::FlowVolume, "flowVolume"},
    NamedValue<LoadKind>{LoadKind::FlowPressure, "flowPressure"}, NamedValue<LoadKind>{LoadKind::HeatSpot, "heatSpot"},
    NamedValue<LoadKind>{LoadKind::Speed, "speed"}, NamedValue<LoadKind>{LoadKind::Fan, "fan"},
    NamedValue<LoadKind>{LoadKind::Preload, "preload"}};

constexpr std::array kContactKinds{
    NamedValue<ContactKind>{ContactKind::Glued, "glued"}, NamedValue<ContactKind>{ContactKind::Sliding, "sliding"},
    NamedValue<ContactKind>{ContactKind::Touching, "touching"}, NamedValue<ContactKind>{ContactKind::None, "none"}};

constexpr std::array kWeldCodes{NamedValue<WeldCode>{WeldCode::Eurocode, "eurocode"}, NamedValue<WeldCode>{WeldCode::Aisc, "aisc"}};

constexpr std::array kCycles{
    NamedValue<LoadCycle>{LoadCycle::OnAndOff, "onAndOff"}, NamedValue<LoadCycle>{LoadCycle::BackAndForth, "backAndForth"},
    NamedValue<LoadCycle>{LoadCycle::Ratio, "ratio"}, NamedValue<LoadCycle>{LoadCycle::History, "history"}};

constexpr std::array kMeans{
    NamedValue<MeanCorrection>{MeanCorrection::Goodman, "goodman"}, NamedValue<MeanCorrection>{MeanCorrection::Gerber, "gerber"},
    NamedValue<MeanCorrection>{MeanCorrection::Soderberg, "soderberg"}, NamedValue<MeanCorrection>{MeanCorrection::None, "none"}};

constexpr std::array kFinishes{
    NamedValue<SurfaceFinish>{SurfaceFinish::Polished, "polished"}, NamedValue<SurfaceFinish>{SurfaceFinish::Ground, "ground"},
    NamedValue<SurfaceFinish>{SurfaceFinish::Machined, "machined"}, NamedValue<SurfaceFinish>{SurfaceFinish::Rolled, "rolled"},
    NamedValue<SurfaceFinish>{SurfaceFinish::Forged, "forged"}, NamedValue<SurfaceFinish>{SurfaceFinish::Welded, "welded"}};

constexpr std::array kDirections{NamedValue<LoadDirection>{LoadDirection::Face, "face"},
                                 NamedValue<LoadDirection>{LoadDirection::Vector, "vector"}};

constexpr std::array kPatterns{
    NamedValue<InfillPattern>{InfillPattern::Grid, "grid"},     NamedValue<InfillPattern>{InfillPattern::Lines, "lines"},
    NamedValue<InfillPattern>{InfillPattern::Triangles, "triangles"}, NamedValue<InfillPattern>{InfillPattern::Cubic, "cubic"},
    NamedValue<InfillPattern>{InfillPattern::Gyroid, "gyroid"}, NamedValue<InfillPattern>{InfillPattern::Honeycomb, "honeycomb"}};

template <typename Enum, std::size_t N>
const char* NameOf(const std::array<NamedValue<Enum>, N>& names, Enum value) {
    const auto it = std::find_if(names.begin(), names.end(), [value](const auto& n) { return n.value == value; });
    return it == names.end() ? "" : it->name;
}

template <typename Enum, std::size_t N>
Enum ValueOf(const std::array<NamedValue<Enum>, N>& names, const json& j) {
    const auto text = j.get<std::string>();
    const auto it = std::find_if(names.begin(), names.end(), [&text](const auto& n) { return text == n.name; });
    if (it == names.end()) {
        throw std::runtime_error("\"" + text + "\" is unknown");
    }
    return it->value;
}

double Number(const json& j) {
    const double value = j.get<double>();
    if (!std::isfinite(value)) {
        throw std::runtime_error("a number is not finite");
    }
    return value;
}

json Write(const Material& m) {
    json out{{"name", m.name},
            {"young", m.youngMPa},
            {"poisson", m.poisson},
            {"density", m.densityKgM3},
            {"yield", m.yieldMPa},
            {"conductivity", m.conductivityWmK},
            {"expansion", m.expansionPerK}};
    if (m.breakMPa > 0.0 || m.breakStretch > 0.0) {
        out["breaks"] = {m.breakMPa, m.breakStretch};
    }
    if (m.acrossWmK > 0.0) {
        out["across"] = m.acrossWmK;
    }
    if (!m.fatigue.empty()) {
        out["fatigue"] = m.fatigue;
    }
    return out;
}

Material ReadMaterial(const json& j) {
    Material m;
    m.name = j.at("name").get<std::string>();
    m.youngMPa = Number(j.at("young"));
    m.poisson = Number(j.at("poisson"));
    m.densityKgM3 = Number(j.at("density"));
    m.yieldMPa = Number(j.at("yield"));
    m.conductivityWmK = Number(j.at("conductivity"));
    m.expansionPerK = Number(j.at("expansion"));
    if (j.contains("across")) {
        m.acrossWmK = std::max(0.0, Number(j.at("across")));
    }
    if (j.contains("breaks")) {
        m.breakMPa = std::max(0.0, Number(j.at("breaks").at(0)));
        m.breakStretch = std::max(0.0, Number(j.at("breaks").at(1)));
    }
    if (j.contains("fatigue")) {
        for (const auto& point : j.at("fatigue")) {
            m.fatigue.push_back({Number(point.at(0)), Number(point.at(1))});
            const auto& [cycles, stress] = m.fatigue.back();
            const auto* before = m.fatigue.size() > 1 ? &m.fatigue[m.fatigue.size() - 2] : nullptr;
            if (!(cycles >= 1.0) || !(stress > 0.0) || (before && (cycles <= (*before)[0] || stress >= (*before)[1]))) {
                throw std::runtime_error("the fatigue values of a material are damaged");
            }
        }
    }
    return m;
}

json Write(const Printing& p) {
    json out = {{"up", {p.up.x, p.up.y, p.up.z}},
            {"layerStiffness", p.layerStiffness},
            {"layerStrength", p.layerStrength},
            {"layerShear", p.layerShear},
            {"infill", p.infill},
            {"pattern", NameOf(kPatterns, p.pattern)},
            {"infillAngle", p.infillAngle},
            {"wall", p.wall},
            {"topAndBottom", p.topAndBottom},
            {"heat", {{"sets", p.heat.sets}, {"bed", p.heat.bed}, {"air", p.heat.air}, {"grip", p.heat.grip}}}};
    if (!p.denser.IsEmpty()) {
        const auto& d = p.denser;
        out["denser"] = {{"origin", {d.origin.x, d.origin.y, d.origin.z}},
                         {"step", d.step},
                         {"count", d.count},
                         {"densities", d.densities},
                         {"levels", LevelsToText(d)}};
    }
    return out;
}

Printing ReadPrinting(const json& j) {
    Printing p;
    p.on = true;
    const auto& up = j.at("up");
    p.up = {Number(up.at(0)), Number(up.at(1)), Number(up.at(2))};
    p.layerStiffness = Number(j.at("layerStiffness"));
    p.layerStrength = Number(j.at("layerStrength"));
    p.layerShear = Number(j.at("layerShear"));
    p.infill = Number(j.at("infill"));
    p.pattern = ValueOf(kPatterns, j.at("pattern"));
    p.infillAngle = Number(j.at("infillAngle"));
    p.wall = Number(j.at("wall"));
    p.topAndBottom = Number(j.at("topAndBottom"));
    if (j.contains("heat")) {
        const auto& heat = j.at("heat");
        p.heat = {Number(heat.at("sets")), Number(heat.at("bed")), Number(heat.at("air")), Number(heat.at("grip"))};
    }
    if (j.contains("denser")) {
        const auto& saved = j.at("denser");
        auto& d = p.denser;
        const auto& origin = saved.at("origin");
        d.origin = {Number(origin.at(0)), Number(origin.at(1)), Number(origin.at(2))};
        d.step = Number(saved.at("step"));
        for (std::size_t i = 0; i < d.count.size(); ++i) {
            d.count[i] = package::WholeNumber(saved.at("count").at(i));
        }
        for (const auto& density : saved.at("densities")) {
            d.densities.push_back(Number(density));
        }
        const bool fits = std::all_of(d.densities.begin(), d.densities.end(), [](double v) { return v > 0.0 && v <= 1.0; });
        if (!(d.step > 0.0) || d.densities.size() > 20 || !fits || !LevelsFromText(d, saved.at("levels").get<std::string>())) {
            throw std::runtime_error("the regions of the infill are damaged");
        }
    }
    return p;
}

json Write(const FatigueSettings& f) {
    json out{{"cycle", NameOf(kCycles, f.cycle)}, {"mean", NameOf(kMeans, f.mean)}, {"finish", NameOf(kFinishes, f.finish)}, {"wanted", f.wantedCycles}, {"survive", f.survive}};
    if (f.ratio != 0.0) {
        out["ratio"] = f.ratio;
    }
    if (!f.history.empty()) {
        out["history"] = f.history;
    }
    return out;
}

FatigueSettings ReadFatigue(const json& j) {
    FatigueSettings f;
    f.cycle = ValueOf(kCycles, j.at("cycle"));
    f.mean = ValueOf(kMeans, j.at("mean"));
    f.finish = ValueOf(kFinishes, j.at("finish"));
    f.wantedCycles = std::clamp(Number(j.at("wanted")), 1.0, 1.0e12);
    f.survive = std::clamp(Number(j.at("survive")), 0.5, 0.999);
    f.ratio = j.contains("ratio") ? std::clamp(Number(j.at("ratio")), -1.0, 0.99) : 0.0;
    if (j.contains("history")) {
        for (const auto& value : j.at("history")) {
            f.history.push_back(Number(value));
        }
    }
    return f;
}

void WriteSupports(const Study& s, json& supports) {
    for (const auto& support : s.supports) {
        json j{{"id", support.id},
               {"name", support.name},
               {"kind", NameOf(kSupportKinds, support.kind)},
               {"faces", support.faceIds}};
        if (support.kind == SupportKind::Pin) {
            j["holds"] = {support.holdsRadial, support.holdsAxial, support.holdsTurning};
        }
        if (support.kind == SupportKind::Displacement) {
            json move = json::array();
            for (const auto& d : support.displacement) {
                move.push_back(d ? json(*d) : json(nullptr));
            }
            j["move"] = std::move(move);
        }
        supports.push_back(std::move(j));
    }
}

void WriteLoads(const Study& s, json& loads) {
    for (const auto& load : s.loads) {
        loads.push_back({{"id", load.id},
                         {"name", load.name},
                         {"kind", NameOf(kLoadKinds, load.kind)},
                         {"faces", load.faceIds},
                         {"magnitude", load.magnitude},
                         {"along", NameOf(kDirections, load.along)},
                         {"direction", {load.direction.x, load.direction.y, load.direction.z}},
                         {"ambient", load.ambient}});
        if (load.kind == LoadKind::HeatSpot || load.kind == LoadKind::Fan) {
            loads.back()["at"] = {load.at.x, load.at.y, load.at.z};
            loads.back()["diameter"] = load.diameter;
        }
        if (!load.bodyId.empty()) {
            loads.back()["body"] = load.bodyId;
        }
        if (load.hitsFloor) {
            loads.back()["hitsFloor"] = true;
            loads.back()["friction"] = load.friction;
        }
    }
}

json Write(const Study& s) {
    json supports = json::array();
    WriteSupports(s, supports);
    json loads = json::array();
    WriteLoads(s, loads);
    json sizes = json::array();
    for (const auto& local : s.localSizes) {
        sizes.push_back({{"id", local.id}, {"faces", local.faceIds}, {"size", local.size}});
    }
    json out{{"id", s.id},
            {"name", s.name},
            {"kind", NameOf(kStudyKinds, s.kind)},
            {"body", s.bodyId},
            {"material", Write(s.material)},
            {"supports", std::move(supports)},
            {"loads", std::move(loads)},
            {"elementSize", s.elementSize},
            {"localSizes", std::move(sizes)},
            {"modes", s.modes},
            {"freeTemperature", s.freeTemperature}};
    if (s.leftOutHoles > 0.0) {
        out["leftOutHoles"] = s.leftOutHoles;
    }
    if (s.printing.on) {
        out["printing"] = Write(s.printing);
    }
    if (s.kind == StudyKind::Flow) {
        out["fluid"] = {{"name", s.fluid.name}, {"density", s.fluid.densityKgM3}, {"viscosity", s.fluid.viscosityMPas}};
    }
    if (s.kind == StudyKind::Cooling) {
        out["air"] = {{"celsius", s.air.celsius}, {"up", {s.air.up.x, s.air.up.y, s.air.up.z}}, {"emissivity", s.air.emissivity}, {"limit", s.air.limit}};
    }
    if (s.kind == StudyKind::Fatigue) {
        out["fatigue"] = Write(s.fatigue);
    }
    if (!s.rocketId.empty()) {
        out["rocket"] = s.rocketId;
    }
    if (s.largeMovement) {
        out["largeMovement"] = true;
    }
    if (s.yields) {
        out["yields"] = true;
    }
    if (s.welds != WeldCheck{}) {
        out["welds"] = {{"code", NameOf(kWeldCodes, s.welds.code)}, {"filler", s.welds.fillerMPa}, {"strongerAcross", s.welds.strongerAcross}};
    }
    if (s.impactMs > 0.0) {
        out["impactMs"] = s.impactMs;
    }
    if (!s.others.empty()) {
        json parts = json::array();
        for (const auto& part : s.others) {
            parts.push_back({{"body", part.bodyId}, {"material", Write(part.material)}});
        }
        json contacts = json::array();
        for (const auto& c : s.contacts) {
            contacts.push_back({{"id", c.id}, {"name", c.name}, {"kind", NameOf(kContactKinds, c.kind)}, {"bodies", c.bodyIds}, {"friction", c.friction}});
        }
        out["others"] = std::move(parts);
        out["contacts"] = std::move(contacts);
        out["contact"] = NameOf(kContactKinds, s.contact);
        out["friction"] = s.friction;
        out["contactGap"] = s.contactGap;
    }
    return out;
}

void ReadSupports(const json& j, Study& s) {
    for (const auto& entry : j.at("supports")) {
        Support support;
        support.id = package::WholeNumber(entry.at("id"));
        support.name = entry.at("name").get<std::string>();
        support.kind = ValueOf(kSupportKinds, entry.at("kind"));
        support.faceIds = entry.at("faces").get<std::vector<std::string>>();
        if (support.kind == SupportKind::Pin) {
            const auto& holds = entry.at("holds");
            support.holdsRadial = holds.at(0).get<bool>();
            support.holdsAxial = holds.at(1).get<bool>();
            support.holdsTurning = holds.at(2).get<bool>();
        }
        if (support.kind == SupportKind::Displacement) {
            for (std::size_t i = 0; i < 3; ++i) {
                if (const auto& d = entry.at("move").at(i); !d.is_null()) {
                    support.displacement[i] = Number(d);
                }
            }
        }
        s.supports.push_back(std::move(support));
    }
}

void ReadLoads(const json& j, Study& s) {
    for (const auto& entry : j.at("loads")) {
        Load load;
        load.id = package::WholeNumber(entry.at("id"));
        load.name = entry.at("name").get<std::string>();
        load.kind = ValueOf(kLoadKinds, entry.at("kind"));
        load.faceIds = entry.at("faces").get<std::vector<std::string>>();
        load.magnitude = Number(entry.at("magnitude"));
        load.along = ValueOf(kDirections, entry.at("along"));
        const auto& d = entry.at("direction");
        load.direction = {Number(d.at(0)), Number(d.at(1)), Number(d.at(2))};
        load.ambient = Number(entry.at("ambient"));
        if (load.kind == LoadKind::HeatSpot || load.kind == LoadKind::Fan) {
            const auto& at = entry.at("at");
            load.at = {Number(at.at(0)), Number(at.at(1)), Number(at.at(2))};
            load.diameter = Number(entry.at("diameter"));
        }
        load.bodyId = entry.value("body", std::string());
        load.hitsFloor = entry.value("hitsFloor", false);
        if (load.hitsFloor) {
            load.friction = std::max(0.0, Number(entry.at("friction")));
        }
        s.loads.push_back(std::move(load));
    }
}

Study ReadStudy(const json& j) {
    Study s;
    s.id = package::WholeNumber(j.at("id"));
    s.name = j.at("name").get<std::string>();
    s.kind = ValueOf(kStudyKinds, j.at("kind"));
    s.bodyId = j.at("body").get<std::string>();
    s.material = ReadMaterial(j.at("material"));
    ReadSupports(j, s);
    ReadLoads(j, s);
    s.elementSize = std::max(0.0, Number(j.at("elementSize")));
    for (const auto& entry : j.at("localSizes")) {
        s.localSizes.push_back(
            {package::WholeNumber(entry.at("id")), entry.at("faces").get<std::vector<std::string>>(), Number(entry.at("size"))});
    }
    s.modes = std::clamp(package::WholeNumber(j.at("modes")), 1, 100);
    s.freeTemperature = Number(j.at("freeTemperature"));
    if (j.contains("leftOutHoles")) {
        s.leftOutHoles = std::max(0.0, Number(j.at("leftOutHoles")));
    }
    if (j.contains("printing")) {
        s.printing = ReadPrinting(j.at("printing"));
    }
    if (j.contains("fluid")) {
        const auto& fluid = j.at("fluid");
        s.fluid = {fluid.at("name").get<std::string>(), Number(fluid.at("density")), Number(fluid.at("viscosity"))};
    }
    if (j.contains("air")) {
        const auto& air = j.at("air");
        const auto& up = air.at("up");
        s.air = {std::max(-constants::kZeroCelsius, Number(air.at("celsius"))), {Number(up.at(0)), Number(up.at(1)), Number(up.at(2))}, std::clamp(Number(air.at("emissivity")), 0.0, 1.0), Number(air.at("limit"))};
    }
    if (j.contains("fatigue")) {
        s.fatigue = ReadFatigue(j.at("fatigue"));
    }
    s.rocketId = j.value("rocket", std::string());
    s.largeMovement = j.value("largeMovement", false);
    s.yields = j.value("yields", false);
    if (j.contains("welds")) {
        const auto& welds = j.at("welds");
        s.welds = {ValueOf(kWeldCodes, welds.at("code")), std::max(0.0, Number(welds.at("filler"))), welds.at("strongerAcross").get<bool>()};
    }
    if (j.contains("impactMs")) {
        s.impactMs = std::max(0.0, Number(j.at("impactMs")));
    }
    if (j.contains("others")) {
        for (const auto& entry : j.at("others")) {
            s.others.push_back({entry.at("body").get<std::string>(), ReadMaterial(entry.at("material"))});
        }
        for (const auto& entry : j.at("contacts")) {
            Contact c;
            c.id = package::WholeNumber(entry.at("id"));
            c.name = entry.at("name").get<std::string>();
            c.kind = ValueOf(kContactKinds, entry.at("kind"));
            c.bodyIds = entry.at("bodies").get<std::array<std::string, 2>>();
            c.friction = std::max(0.0, Number(entry.at("friction")));
            s.contacts.push_back(std::move(c));
        }
        s.contact = ValueOf(kContactKinds, j.at("contact"));
        s.friction = std::max(0.0, Number(j.at("friction")));
        s.contactGap = std::max(0.0, Number(j.at("contactGap")));
    }
    return s;
}

} // namespace

std::string Serialize(const StudyBook& book) {
    json studies = json::array();
    for (const auto& study : book.studies) {
        studies.push_back(Write(study));
    }
    return json{{"version", kVersion}, {"active", book.active}, {"nextId", book.nextId}, {"studies", std::move(studies)}}.dump();
}

kernel::Result<StudyBook> Parse(std::string_view text) {
    using Out = kernel::Result<StudyBook>;
    try {
        const json j = json::parse(text);
        if (package::WholeNumber(j.at("version")) > kVersion) {
            return Out::Failure("The simulation was saved by a newer version of Spark Designer");
        }
        StudyBook book;
        for (const auto& study : j.at("studies")) {
            book.studies.push_back(ReadStudy(study));
        }
        book.active = package::WholeNumber(j.at("active"));
        book.nextId = std::max(1, package::WholeNumber(j.at("nextId")));
        for (const auto& study : book.studies) { // IDs stay unique even in a damaged file.
            book.nextId = std::max(book.nextId, study.id + 1);
            for (const auto& s : study.supports) {
                book.nextId = std::max(book.nextId, s.id + 1);
            }
            for (const auto& l : study.loads) {
                book.nextId = std::max(book.nextId, l.id + 1);
            }
            for (const auto& l : study.localSizes) {
                book.nextId = std::max(book.nextId, l.id + 1);
            }
            for (const auto& c : study.contacts) {
                book.nextId = std::max(book.nextId, c.id + 1);
            }
        }
        if (!book.Active()) {
            book.active = book.studies.empty() ? 0 : book.studies.front().id;
        }
        return Out::Success(std::move(book));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The simulation in the file cannot be read: ") + ex.what());
    }
}

} // namespace spark3d::simulation
