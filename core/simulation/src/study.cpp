#include "spark3d/simulation/study.hpp"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <iomanip>
#include <locale>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <utility>

namespace spark3d::simulation {

namespace {

constexpr std::size_t kUndoSteps = 100;
constexpr char kAfterBody = '#'; // Between the body and the face in a FaceKey

} // namespace

bool operator==(const Load& a, const Load& b) {
    const auto same = [](const kernel::Vec3& u, const kernel::Vec3& v) { return u.x == v.x && u.y == v.y && u.z == v.z; };
    return a.id == b.id && a.name == b.name && a.kind == b.kind && a.faceIds == b.faceIds && a.magnitude == b.magnitude &&
           a.along == b.along && same(a.direction, b.direction) && a.ambient == b.ambient &&
           same(a.at, b.at) && a.diameter == b.diameter && a.bodyId == b.bodyId && a.hitsFloor == b.hitsFloor && a.friction == b.friction;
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
    m.fatigue = known.fatigue;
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
    case LoadKind::Spin: return study == StudyKind::Stress || study == StudyKind::Buckling || study == StudyKind::HeatStress || study == StudyKind::Fatigue;
    case LoadKind::Warming: return study == StudyKind::Stress || study == StudyKind::Fatigue;
    case LoadKind::Preload: return study == StudyKind::Stress;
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
           (support != SupportKind::Displacement || study == StudyKind::Stress || study == StudyKind::HeatStress || study == StudyKind::Fatigue);
}

bool UsesPrinting(StudyKind kind) {
    return kind == StudyKind::Stress || kind == StudyKind::Vibration || kind == StudyKind::Buckling || kind == StudyKind::Warping;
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
