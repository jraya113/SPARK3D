#include "spark3d/simulation/study.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <initializer_list>
#include <locale>
#include <optional>
#include <sstream>
#include <utility>

namespace spark3d::simulation {

namespace {

constexpr std::size_t kUndoSteps = 100;
constexpr char kAfterBody = '#'; // Between the body and the face in a FaceKey

bool Any(const Study& study, std::initializer_list<LoadKind> kinds) {
    return std::any_of(study.loads.begin(), study.loads.end(), [&](const Load& load) {
        return Accepts(study.kind, load.kind) && std::find(kinds.begin(), kinds.end(), load.kind) != kinds.end();
    });
}

std::string MissingInFlow(const Study& study) {
    if (!(study.fluid.densityKgM3 > 0.0) || !(study.fluid.viscosityMPas > 0.0)) {
        return "The fluid needs a density and a viscosity";
    }
    int winds = 0;
    int pressures = 0;
    bool moves = false;
    bool differ = false;
    std::optional<double> first;
    for (const auto& load : study.loads) {
        if (!Accepts(StudyKind::Flow, load.kind)) {
            continue;
        }
        if (load.kind == LoadKind::Wind) {
            winds += 1;
        } else if (load.kind == LoadKind::FlowPressure) {
            pressures += 1;
            differ = differ || (first && *first != load.magnitude);
            first = load.magnitude;
        }
        if (load.kind != LoadKind::FlowPressure) {
            moves = moves || load.magnitude != 0.0;
        }
    }
    const bool inside = Any(study, {LoadKind::FlowSpeed, LoadKind::FlowVolume, LoadKind::FlowPressure});
    if (winds == 0 && !inside) {
        return "Add a wind for a flow around the body, or a speed, a volume or a pressure at each opening for a flow through it";
    }
    if (winds > 0 && inside) {
        return "A study can have a wind around the body or a flow through it, but not both";
    }
    if (winds > 1) {
        return "A study can only have one wind";
    }
    if (winds > 0) {
        return moves ? "" : "The wind needs a speed";
    }
    if (pressures == 0) {
        return "Give one opening a flow pressure, so that the fluid can come in or leave there. 0 is an open end";
    }
    if (!moves && !differ) {
        return "Nothing moves the fluid. Give an opening a speed or a volume, or two openings different pressures";
    }
    return {};
}

std::string NotKnown(const Material& material, const char* value) {
    return "The " + std::string(value) + " of " + (material.name.empty() ? "the material" : material.name) +
           " is not known. Type it in Study Material, or choose another material";
}

std::string MissingInCooling(const Study& study) {
    for (std::size_t i = 0; i <= study.others.size(); ++i) {
        if (const Material& m = MaterialOf(study, i); !(m.conductivityWmK > 0.0)) {
            return NotKnown(m, "thermal conductivity");
        }
    }
    int winds = 0;
    bool heats = false;
    for (const auto& load : study.loads) {
        winds += load.kind == LoadKind::Wind ? 1 : 0;
        heats = heats || ((load.kind == LoadKind::HeatSource || load.kind == LoadKind::HeatSpot) && load.magnitude != 0.0);
        if (load.kind == LoadKind::Fan && !(load.diameter > 0.0)) {
            return "The fan needs a diameter";
        }
    }
    if (!heats) {
        return "Say which parts make heat, with Heat Source or Heat Spot";
    }
    return winds > 1 ? "A study can only have one wind" : "";
}

} // namespace

bool operator==(const Load& a, const Load& b) {
    const auto same = [](const kernel::Vec3& u, const kernel::Vec3& v) { return u.x == v.x && u.y == v.y && u.z == v.z; };
    return a.id == b.id && a.name == b.name && a.kind == b.kind && a.faceIds == b.faceIds && a.magnitude == b.magnitude &&
           a.along == b.along && same(a.direction, b.direction) && a.ambient == b.ambient &&
           same(a.at, b.at) && a.diameter == b.diameter && a.bodyId == b.bodyId && a.hitsFloor == b.hitsFloor && a.friction == b.friction &&
           a.suppressed == b.suppressed;
}

bool operator==(const Surroundings& a, const Surroundings& b) {
    return a.celsius == b.celsius && a.up.x == b.up.x && a.up.y == b.up.y && a.up.z == b.up.z && a.emissivity == b.emissivity && a.limit == b.limit;
}

Material FromLibrary(const materials::Material& known) {
    static constexpr std::array kBreaksFirst{"Cast Iron", "Plastic",           "3D Printing", "Composite", "Glass",
                                             "Ceramic",   "Timber and Panels", "Wood",        "Concrete",  "Stone"};
    const bool breaks = std::find(kBreaksFirst.begin(), kBreaksFirst.end(), known.category) != kBreaksFirst.end();
    Material m;
    m.name = known.name;
    m.youngMPa = known.youngsModulus.value_or(0.0);
    m.poisson = known.poissonRatio.value_or(m.poisson);
    m.densityKgM3 = known.density;
    m.yieldMPa = known.yieldStrength.value_or(breaks ? known.tensileStrength.value_or(0.0) : 0.0);
    m.conductivityWmK = known.conductivity.value_or(0.0);
    m.expansionPerK = known.expansion.value_or(0.0);
    m.breakMPa = known.tensileStrength.value_or(0.0);
    m.breakStretch = 0.01 * known.elongation.value_or(0.0);
    return m;
}

const std::vector<Fluid>& FluidLibrary() {
    static const std::vector<Fluid> kFluids = {
        {"Air", 1.204, 0.01825},          {"Water", 998.2, 1.002},
        {"Water, 60 \u00B0C", 983.2, 0.466}, {"Seawater", 1025.0, 1.08},
        {"Nitrogen", 1.165, 0.0176},      {"Ethanol", 789.0, 1.2},
        {"Glycerin", 1261.0, 1410.0},     {"Hydraulic Oil ISO VG 46, 40 \u00B0C", 860.0, 39.6},
    };
    return kFluids;
}

Study* StudyBook::Active() {
    const auto it = std::find_if(studies.begin(), studies.end(), [this](const Study& s) { return s.id == active; });
    return it == studies.end() ? nullptr : &*it;
}

const Study* StudyBook::Active() const {
    return const_cast<StudyBook*>(this)->Active();
}

bool NeedsFaces(LoadKind kind) {
    return kind != LoadKind::Gravity && kind != LoadKind::Warming && kind != LoadKind::HeatSource &&
           kind != LoadKind::Wind && kind != LoadKind::Speed && kind != LoadKind::Fan;
}

bool Accepts(StudyKind study, LoadKind load) {
    switch (load) {
    case LoadKind::Force:
    case LoadKind::Pressure:
    case LoadKind::Bearing:
    case LoadKind::Moment:
    case LoadKind::Gravity:
    case LoadKind::Spin: return study == StudyKind::Stress || study == StudyKind::Buckling || study == StudyKind::HeatStress;
    case LoadKind::Warming: return study == StudyKind::Stress;
    case LoadKind::Temperature:
    case LoadKind::HeatFlow:
    case LoadKind::Convection: return study == StudyKind::Heat || study == StudyKind::HeatStress;
    case LoadKind::HeatSource:
    case LoadKind::HeatSpot: return study == StudyKind::Heat || study == StudyKind::HeatStress || study == StudyKind::Cooling;
    case LoadKind::Fan: return study == StudyKind::Cooling;
    case LoadKind::Wind: return study == StudyKind::Flow || study == StudyKind::Cooling;
    case LoadKind::FlowSpeed:
    case LoadKind::FlowVolume:
    case LoadKind::FlowPressure: return study == StudyKind::Flow;
    case LoadKind::Speed: return study == StudyKind::Impact;
    }
    return false;
}

bool Accepts(StudyKind study, SupportKind support) {
    // A moved support is a load, which has no place where only shapes are looked for.
    return study != StudyKind::Heat && study != StudyKind::Flow && study != StudyKind::Warping && study != StudyKind::Cooling &&
           (support != SupportKind::Displacement || study == StudyKind::Stress || study == StudyKind::HeatStress);
}

bool UsesPrinting(StudyKind kind) {
    return kind == StudyKind::Stress || kind == StudyKind::Vibration || kind == StudyKind::Buckling || kind == StudyKind::Warping;
}

const char* TitleOf(StudyKind kind) {
    switch (kind) {
    case StudyKind::Stress: return "Stress";
    case StudyKind::Vibration: return "Vibration";
    case StudyKind::Buckling: return "Buckling";
    case StudyKind::Heat: return "Heat";
    case StudyKind::HeatStress: return "Heat and stress";
    case StudyKind::Flow: return "Flow";
    case StudyKind::Warping: return "Warping in 3D printing";
    case StudyKind::Impact: return "Impact";
    case StudyKind::Cooling: return "Cooling with air";
    }
    return "";
}

const char* TitleOf(SupportKind kind) {
    switch (kind) {
    case SupportKind::Fixed: return "Fixed";
    case SupportKind::Frictionless: return "Frictionless";
    case SupportKind::Pin: return "Pin";
    case SupportKind::Displacement: return "Displacement";
    }
    return "";
}

const char* TitleOf(LoadKind kind) {
    switch (kind) {
    case LoadKind::Force: return "Force";
    case LoadKind::Pressure: return "Pressure";
    case LoadKind::Bearing: return "Bearing Load";
    case LoadKind::Moment: return "Moment";
    case LoadKind::Gravity: return "Gravity";
    case LoadKind::Spin: return "Spin";
    case LoadKind::Warming: return "Warming";
    case LoadKind::Temperature: return "Temperature";
    case LoadKind::HeatFlow: return "Heat Flow";
    case LoadKind::Convection: return "Convection";
    case LoadKind::HeatSource: return "Heat Source";
    case LoadKind::HeatSpot: return "Heat Spot";
    case LoadKind::Wind: return "Wind";
    case LoadKind::FlowSpeed: return "Flow Speed";
    case LoadKind::FlowVolume: return "Flow Volume";
    case LoadKind::FlowPressure: return "Flow Pressure";
    case LoadKind::Speed: return "Impact";
    case LoadKind::Fan: return "Fan";
    }
    return "";
}

const char* TitleOf(ContactKind kind) {
    switch (kind) {
    case ContactKind::Glued: return "Glued";
    case ContactKind::Sliding: return "Sliding";
    case ContactKind::Touching: return "Touching";
    case ContactKind::None: return "No contact";
    }
    return "";
}

const char* UnitOf(LoadKind kind) {
    switch (kind) {
    case LoadKind::Force:
    case LoadKind::Bearing: return "N";
    case LoadKind::Pressure: return "MPa";
    case LoadKind::Moment: return "N m";
    case LoadKind::Gravity: return "m/s\u00B2";
    case LoadKind::Spin: return "rpm";
    case LoadKind::Warming: return "K";
    case LoadKind::Temperature: return "\u00B0C";
    case LoadKind::HeatFlow:
    case LoadKind::HeatSource:
    case LoadKind::HeatSpot: return "W";
    case LoadKind::Convection: return "W/(m\u00B2 K)";
    case LoadKind::Wind:
    case LoadKind::Speed:
    case LoadKind::FlowSpeed: return "m/s";
    case LoadKind::FlowVolume: return "L/min";
    case LoadKind::FlowPressure: return "kPa";
    case LoadKind::Fan: return "m\u00B3/h";
    }
    return "";
}

std::string NumberText(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (const double size = std::abs(value); size >= 9999.5 && size < 1.0e7) { // 22030 reads better than 2.203e+04
        const double step = std::pow(10.0, std::floor(std::log10(size)) - 3.0);
        out << std::fixed << std::setprecision(0) << std::round(value / step) * step;
    } else {
        out << std::setprecision(4) << value;
    }
    return out.str();
}

std::string Describe(const Support& support) {
    const auto faces = std::to_string(support.faceIds.size()) + (support.faceIds.size() == 1 ? " face" : " faces");
    std::string text;
    const auto add = [&text](const std::string& part) { text += (text.empty() ? "" : ", ") + part; };
    if (support.kind == SupportKind::Pin) {
        if (support.holdsRadial) {
            add("held across the axis");
        }
        if (support.holdsAxial) {
            add("held along the axis");
        }
        if (support.holdsTurning) {
            add("cannot turn");
        }
    }
    if (support.kind == SupportKind::Displacement) {
        for (std::size_t i = 0; i < 3; ++i) {
            if (support.displacement[i]) {
                add(std::string(1, "XYZ"[i]) + " " + NumberText(*support.displacement[i]) + " mm");
            }
        }
    }
    add("on " + faces);
    return text;
}

std::string Describe(const Load& load) {
    std::string text = NumberText(load.magnitude) + " " + UnitOf(load.kind);
    const bool directed = load.kind == LoadKind::Force || load.kind == LoadKind::Bearing || load.kind == LoadKind::Gravity ||
                          load.kind == LoadKind::Wind || load.kind == LoadKind::Speed || load.kind == LoadKind::Fan;
    const bool turning = load.kind == LoadKind::Moment || load.kind == LoadKind::Spin;
    if ((directed || turning) && load.along == LoadDirection::Vector) {
        text += (directed ? " along (" : " around (") + NumberText(load.direction.x) + ", " + NumberText(load.direction.y) +
                ", " + NumberText(load.direction.z) + ")";
    }
    if (load.kind == LoadKind::Speed) {
        text += load.hitsFloor ? " onto a hard floor" : load.bodyId.empty() ? "" : " of " + load.bodyId;
    }
    if (load.kind == LoadKind::Convection) {
        text += " to " + NumberText(load.ambient) + " \u00B0C";
    }
    if (load.kind == LoadKind::HeatSpot) {
        return text + " in a spot of " + NumberText(load.diameter) + " mm at (" + NumberText(load.at.x) + ", " +
               NumberText(load.at.y) + ", " + NumberText(load.at.z) + ")";
    }
    if (load.kind == LoadKind::Fan) {
        text += ", with a diameter of " + NumberText(load.diameter) + " mm";
    }
    if (NeedsFaces(load.kind)) {
        text += " on " + std::to_string(load.faceIds.size()) + (load.faceIds.size() == 1 ? " face" : " faces");
    }
    return text;
}

std::string Describe(const Contact& contact) {
    std::string text = TitleOf(contact.kind);
    if (contact.kind == ContactKind::Touching && contact.friction > 0.0) {
        text += " with a friction of " + NumberText(contact.friction);
    }
    return text + " between " + contact.bodyIds[0] + " and " + contact.bodyIds[1];
}

std::vector<std::string> BodiesOf(const Study& study) {
    std::vector<std::string> bodies{study.bodyId};
    if (TakesMoreParts(study.kind)) {
        for (const auto& part : study.others) {
            bodies.push_back(part.bodyId);
        }
    }
    return bodies;
}

const Material& MaterialOf(const Study& study, std::size_t part) {
    return part == 0 ? study.material : study.others.at(part - 1).material;
}

std::string FaceKey(const Study& study, std::string_view bodyId, std::string_view faceId) {
    return bodyId == study.bodyId ? std::string(faceId) : std::string(bodyId) + kAfterBody + std::string(faceId);
}

FaceOfBody BodyAndFace(const Study& study, std::string_view key) {
    for (const auto& part : study.others) {
        const auto length = part.bodyId.size();
        if (key.size() > length && key.starts_with(part.bodyId) && key[length] == kAfterBody) {
            return {part.bodyId, std::string(key.substr(length + 1))};
        }
    }
    return {study.bodyId, std::string(key)};
}

Contact ContactBetween(const Study& study, std::size_t a, std::size_t b) {
    const auto bodies = BodiesOf(study);
    const auto& first = bodies.at(a);
    const auto& second = bodies.at(b);
    for (const auto& c : study.contacts) {
        if ((c.bodyIds[0] == first && c.bodyIds[1] == second) || (c.bodyIds[0] == second && c.bodyIds[1] == first)) {
            return c;
        }
    }
    Contact usual;
    usual.kind = study.contact;
    usual.friction = study.friction;
    usual.bodyIds = {first, second};
    return usual;
}

bool ShowsUnloaded(const Study& study) {
    // A moved support is no load that can be taken away.
    return study.kind == StudyKind::Stress && study.yields &&
           std::none_of(study.supports.begin(), study.supports.end(), [](const Support& s) {
               return s.kind == SupportKind::Displacement &&
                      std::any_of(s.displacement.begin(), s.displacement.end(), [](const auto& d) { return d.value_or(0.0) != 0.0; });
           });
}

bool TakesMoreParts(StudyKind kind) {
    return kind != StudyKind::Flow && kind != StudyKind::Warping;
}

void SetBodies(Study& study, const std::vector<std::string>& bodyIds) {
    if (bodyIds.empty()) {
        return;
    }
    const auto stays = [&bodyIds](const std::string& id) { return std::ranges::find(bodyIds, id) != bodyIds.end(); };
    const Study before = study;
    study.bodyId = stays(before.bodyId) ? before.bodyId : bodyIds.front();
    const auto known = std::ranges::find(before.others, study.bodyId, &StudyPart::bodyId);
    study.material = known == before.others.end() ? before.material : known->material;
    study.others.clear();
    for (const auto& id : bodyIds) {
        if (id != study.bodyId && std::ranges::find(study.others, id, &StudyPart::bodyId) == study.others.end()) {
            const auto old = std::ranges::find(before.others, id, &StudyPart::bodyId);
            study.others.push_back({id, old == before.others.end() ? study.material : old->material});
        }
    }
    const auto rename = [&](std::vector<std::string>& keys) {
        std::vector<std::string> kept;
        for (const auto& key : keys) {
            if (const auto face = BodyAndFace(before, key); stays(face.bodyId)) {
                kept.push_back(FaceKey(study, face.bodyId, face.faceId));
            }
        }
        keys = std::move(kept);
    };
    for (auto& s : study.supports) {
        rename(s.faceIds);
    }
    std::erase_if(study.probes, [&stays](const Probe& p) { return !stays(p.bodyId); });
    for (auto& l : study.loads) {
        rename(l.faceIds);
        if (!stays(l.bodyId)) {
            l.bodyId.clear();
        }
    }
    for (auto& l : study.localSizes) {
        rename(l.faceIds);
    }
    std::erase_if(study.localSizes, [](const LocalSize& l) { return l.faceIds.empty(); });
    std::erase_if(study.contacts, [&](const Contact& c) { return !stays(c.bodyIds[0]) || !stays(c.bodyIds[1]); });
}

namespace {

/// What one of the materials lacks for the study.
std::string MissingInMaterial(const Study& study, const Material& m) {
    const bool moves = study.kind != StudyKind::Heat;
    const bool warm = study.kind == StudyKind::Heat || study.kind == StudyKind::HeatStress;
    if (moves && !(m.youngMPa > 0.0)) {
        return NotKnown(m, "stiffness (Young's modulus)");
    }
    if (moves && !(m.poisson >= 0.0 && m.poisson < 0.5)) {
        return "Poisson's ratio of the material must be from 0 to less than 0.5";
    }
    if (warm && !(m.conductivityWmK > 0.0)) {
        return NotKnown(m, "thermal conductivity");
    }
    if ((study.kind == StudyKind::Vibration || study.kind == StudyKind::Impact || Any(study, {LoadKind::Gravity, LoadKind::Spin})) && !(m.densityKgM3 > 0.0)) {
        return NotKnown(m, "density");
    }
    if ((study.kind == StudyKind::HeatStress || (moves && Any(study, {LoadKind::Warming}))) && m.expansionPerK == 0.0) {
        return NotKnown(m, "thermal expansion");
    }
    return {};
}

} // namespace

Study WithoutSuppressed(Study study) {
    std::erase_if(study.supports, [](const Support& s) { return s.suppressed; });
    std::erase_if(study.loads, [](const Load& l) { return l.suppressed; });
    return study;
}

std::string MissingInput(const Study& given) {
    const Study study = WithoutSuppressed(given);
    const Material& m = study.material;
    const bool moves = study.kind != StudyKind::Heat;
    const bool warm = study.kind == StudyKind::Heat || study.kind == StudyKind::HeatStress;
    if (study.bodyId.empty()) {
        return "Choose the body to simulate";
    }
    if (study.kind == StudyKind::Flow) {
        return MissingInFlow(study);
    }
    if (study.kind == StudyKind::Cooling) {
        return MissingInCooling(study);
    }
    if (moves && !(m.youngMPa > 0.0)) {
        return NotKnown(m, "stiffness (Young's modulus)");
    }
    if (moves && !(m.poisson >= 0.0 && m.poisson < 0.5)) {
        return "Poisson's ratio of the material must be from 0 to less than 0.5";
    }
    if (study.printing.on && UsesPrinting(study.kind)) {
        if (auto problem = ProblemWith(study.printing); !problem.empty()) {
            return problem;
        }
    }
    if (study.kind == StudyKind::Warping) {
        const auto& heat = study.printing.heat;
        if (!study.printing.on) {
            return "Say how the part is printed, with 3D Printing";
        }
        if (m.expansionPerK == 0.0) {
            return NotKnown(m, "thermal expansion");
        }
        return heat.sets > heat.air ? "" : "The plastic must set at a higher temperature than that of the air around the part";
    }
    if (!study.others.empty() && study.printing.on && UsesPrinting(study.kind)) {
        return "Studies of several parts take each part as solid. Turn off 3D Printing, or take the other parts out of the study";
    }
    if (study.kind == StudyKind::Stress && (study.yields || study.largeMovement)) {
        if (study.printing.on) {
            return "Large movements and yielding cannot be calculated for a 3D printed part. Turn off one of the two";
        }
        bool strong = m.yieldMPa > 0.0;
        for (const auto& part : study.others) {
            strong = strong || part.material.yieldMPa > 0.0;
        }
        if (study.yields && !strong) {
            return NotKnown(m, "strength");
        }
    }
    for (std::size_t i = 0; i <= study.others.size(); ++i) {
        if (auto lacks = MissingInMaterial(study, MaterialOf(study, i)); !lacks.empty()) {
            return lacks;
        }
    }
    if (warm && !Any(study, {LoadKind::Temperature, LoadKind::Convection})) {
        return "Give a face a temperature or a convection, so that the heat has somewhere to go";
    }
    if (study.kind == StudyKind::Impact) {
        const auto speeds = std::count_if(study.loads.begin(), study.loads.end(), [](const Load& l) { return l.kind == LoadKind::Speed && l.magnitude != 0.0; });
        if (speeds != 1) {
            return speeds == 0 ? "Say how fast the part hits something, with Impact" : "An impact study takes only one speed. Delete the others";
        }
        return {};
    }
    const bool held = std::any_of(study.supports.begin(), study.supports.end(),
                                  [&](const Support& s) { return Accepts(study.kind, s.kind); });
    if (moves && study.kind != StudyKind::Vibration && !held) {
        return "Add a support that holds the part";
    }
    const bool pulled = std::any_of(study.supports.begin(), study.supports.end(), [](const Support& s) {
        return s.kind == SupportKind::Displacement &&
               std::any_of(s.displacement.begin(), s.displacement.end(), [](const auto& d) { return d.value_or(0.0) != 0.0; });
    });
    const bool loaded = std::any_of(study.loads.begin(), study.loads.end(),
                                    [&](const Load& l) { return Accepts(study.kind, l.kind) && l.magnitude != 0.0; });
    if ((study.kind == StudyKind::Stress && !loaded && !pulled) || (study.kind == StudyKind::Buckling && !loaded)) {
        return "Add a load";
    }
    return {};
}

void StudyEditor::Set(StudyBook next) {
    if (next == book_) {
        return;
    }
    undo_.push_back(std::exchange(book_, std::move(next)));
    if (undo_.size() > kUndoSteps) {
        undo_.erase(undo_.begin());
    }
    redo_.clear();
}

void StudyEditor::Activate(int studyId) {
    if (std::any_of(book_.studies.begin(), book_.studies.end(), [&](const Study& s) { return s.id == studyId; })) {
        book_.active = studyId;
    }
}

void StudyEditor::Reset(StudyBook book) {
    book_ = std::move(book);
    undo_.clear();
    redo_.clear();
}

bool StudyEditor::Undo() {
    if (undo_.empty()) {
        return false;
    }
    redo_.push_back(std::exchange(book_, std::move(undo_.back())));
    undo_.pop_back();
    return true;
}

bool StudyEditor::Redo() {
    if (redo_.empty()) {
        return false;
    }
    undo_.push_back(std::exchange(book_, std::move(redo_.back())));
    redo_.pop_back();
    return true;
}

} // namespace spark3d::simulation
