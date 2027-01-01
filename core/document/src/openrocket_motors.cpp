// The motors of a design, when its stages drop off, and its flight.
#include "openrocket_importer.hpp"

#include "openrocket_parts.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/openrocket_import.hpp"
#include "spark3d/document/rocket_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document::openrocket {

namespace {

constexpr int kMostMotors = 7;

} // namespace

void RocketImporter::ReadSideFlight() {
    const Node& n = *beside_.node;
    out_.flight.sides.emplace_back();
    auto& side = out_.flight.sides.back();
    const Node* motor = stages_.front().motor;
    if (!motor) {
        return;
    }
    if (const auto* found = FindMotor(motors_, *motor)) {
        side.motor = *found;
    } else {
        NoteMissing(*motor);
    }
    const Node& lights = Configured(*stages_.front().mount, "ignitionconfiguration");
    const auto event = lights.Text("ignitionevent");
    side.lightDelay = std::clamp(lights.Number("ignitiondelay", 0.0), 0.0, 60.0);
    const Node& drops = Configured(n, "separationconfiguration");
    const auto leaves = drops.Text("separationevent");
    side.dropDelay = std::clamp(drops.Number("separationdelay", 0.0), 0.0, 60.0);
    const bool drop = Is(n, "parallelstage") || Is(n, "booster");
    if (leaves == "ejection") {
        side.dropDelay += motor->Number("delay").value_or(0.0);
    } else if (drop && leaves != "burnout" && leaves != "never") {
        Note(NameOf(n) + " drops off after its burnout here, not when the design says. Check the delays in Rocket Flight.");
    }
    if (event != "automatic" && event != "launch" && !event.empty()) {
        Note("The motors of " + NameOf(n) + " light together with the stage that carries them here. Check the delay in Rocket Flight.");
    }
}

void RocketImporter::NoteMissing(const Node& motor) {
    Note("The motor " + motor.Text("manufacturer") + " " + motor.Text("designation") +
         " is not in the list of ready motors. Choose another one or its file in Rocket Flight.");
}

std::string RocketImporter::UsualConfiguration() const {
    for (const auto& child : rocket_.children) {
        if (Is(child, "motorconfiguration") && child.Attribute("default") == "true") {
            return child.Attribute("configid");
        }
    }
    return {};
}

const Node& RocketImporter::Configured(const Node& n, std::string_view name) const {
    for (const auto& child : n.children) {
        if (Is(child, name) && child.Attribute("configid") == configuration_) {
            return child;
        }
    }
    return n;
}

void RocketImporter::FindMotors() {
    std::vector<Stage> found(fileStages_.size());
    std::vector<int> motors(found.size());
    const auto take = [&](const Node& n, std::size_t stage, Item* tube) {
        const Node* mount = MountOf(n);
        if (!mount) {
            return;
        }
        auto& best = found[stage];
        const bool hasMotor = MotorIn(*mount, {}) != nullptr;
        motors[stage] += hasMotor ? 1 : 0;
        if (!best.mount || (hasMotor && !MotorIn(*best.mount, {})) || (!best.tube && tube && hasMotor)) {
            best.mount = mount;
            best.tube = tube;
        }
    };
    for (auto& p : pieces_) {
        take(*p.node, p.stage, nullptr);
    }
    for (auto& item : items_) {
        take(*item.node, pieces_[item.piece].stage, &item);
    }
    configuration_ = UsualConfiguration();
    const auto isUsed = [&](const Stage& s) { return s.mount && MotorIn(*s.mount, configuration_); };
    if (configuration_.empty() || std::ranges::none_of(found, isUsed)) {
        for (const auto& s : found) {
            const Node* any = s.mount ? MotorIn(*s.mount, {}) : nullptr;
            if (any) {
                configuration_ = any->Attribute("configid");
                break;
            }
        }
    }

    std::vector<std::size_t> place(found.size());
    bool merged = false;
    for (std::size_t i = 0; i < found.size(); ++i) {
        found[i].node = fileStages_[i];
        const bool hasMotor = found[i].mount && MotorIn(*found[i].mount, {});
        if (stages_.empty() || (hasMotor && stages_.back().mount && MotorIn(*stages_.back().mount, {}))) {
            stages_.push_back(found[i]);
        } else {
            merged = true;
            if (found[i].mount && (hasMotor || !stages_.back().mount)) {
                stages_.back() = found[i];
            }
        }
        place[i] = stages_.size() - 1;
        if (motors[i] > 1) {
            Note("Only one motor tube, or one group of equal ones, counts in each stage.");
            otherMotors_ = true;
        }
    }
    if (merged) {
        Note("A stage without a motor stays with the stage next to it.");
    }
    for (auto& p : pieces_) {
        p.stage = place[p.stage];
    }
    for (auto& stage : stages_) {
        stage.motor = stage.mount ? MotorIn(*stage.mount, configuration_) : nullptr;
    }
}

void RocketImporter::ReadStaging(std::size_t index) {
    const Stage& stage = stages_[index];
    auto& booster = out_.flight.BoosterOf(static_cast<int>(index));
    const double charge = stage.motor ? stage.motor->Number("delay").value_or(0.0) : 0.0;
    bool isClear = true;

    const Node& lights = Configured(*stages_[index - 1].mount, "ignitionconfiguration");
    const auto event = lights.Text("ignitionevent");
    double light = lights.Number("ignitiondelay", 0.0);
    if (event == "automatic" || event == "ejectioncharge" || event.empty()) {
        light += charge;
    } else if (event != "burnout") {
        isClear = false;
    }
    const Node& drops = Configured(*stage.node, "separationconfiguration");
    const auto leaves = drops.Text("separationevent");
    double drop = drops.Number("separationdelay", 0.0);
    if (leaves == "upperignition" || leaves.empty()) {
        drop += light;
    } else if (leaves == "ejection") {
        drop += charge;
    } else if (leaves != "burnout") {
        drop = light;
        isClear = false;
    }
    booster.dropDelay = std::clamp(drop, 0.0, std::max(0.0, light));
    booster.lightDelay = std::max(0.0, light - booster.dropDelay);
    if (!isClear || drop > light + 1.0e-6) {
        Note(NameOf(*stage.node) + " drops off after its burnout here, not when the design says. Check the delays in Rocket Flight.");
    }
}

void RocketImporter::AddMount(Stage& stage) {
    Item& tube = *stage.tube;
    const Piece& host = pieces_[tube.piece];
    const Node& n = *tube.node;
    if (!Is(*host.node, "bodytube")) {
        return;
    }
    const double outer = std::min(OuterRadius(n, tube.around), host.Inner());
    const double inner = outer - n.Number("thickness", 0.0);
    const int tubes = TubesOf(n) <= kMostMotors ? TubesOf(n) : 1;
    const double from = std::max(tube.start, host.start);
    const double to = std::min(tube.start + tube.length, host.End());

    std::vector<Item*> rings;
    int count = 0;
    double thickness = 0.0;
    double mass = tube.mass;
    for (auto& item : items_) {
        const double middle = item.start + 0.5 * item.length;
        if (Is(*item.node, "centeringring") && item.parent == host.node && middle > from && middle < to &&
            std::abs(weights_.RingHole(*item.node) - outer) < 0.5e-3) {
            rings.push_back(&item);
            count += Instances(*item.node);
            thickness += Instances(*item.node) * item.length;
            mass += item.mass;
        }
    }
    if (count > 12 || thickness > to - from || host.Inner() - outer < kShoulderPlay || thickness <= 0.0) {
        rings.clear();
        count = 0;
        mass = tube.mass;
    }
    auto f = Part(FeatureType::RocketMotorMount, NameOf(n), host.bodyId);
    auto& v = f.parameters;
    v[param::kLength] = kMm * tube.length;
    v[param::kInnerDiameter] = 2.0 * kMm * inner;
    v[param::kThickness] = kMm * (outer - inner);
    v[param::kOffset] = kMm * (host.End() - tube.start - tube.length);
    v[param::kOverhang] = kMm * stage.mount->Number("overhang", 0.0);
    v[param::kCount] = count;
    if (tubes > 1) {
        v[param::kMotorTubes] = tubes;
    }
    if (count > 0) {
        v[param::kRingThickness] = kMm * thickness / count;
    }
    v[param::kMass] = std::max(1.0e-6, kGrams * mass);
    auto problem = Add(f);
    bool isSingle = tubes < TubesOf(n);
    if (!problem.empty() && tubes > 1) {
        f.parameters.erase(param::kMotorTubes);
        problem = Add(f);
        isSingle = true;
    }
    if (!problem.empty()) {
        Note(NameOf(n) + " counts with its weight only. " + problem + ".");
        return;
    }
    tube.used = true;
    for (auto* ring : rings) {
        ring->used = true;
    }
    if (isSingle) {
        otherMotors_ = true;
        Note(NameOf(n) + " is a group of motor tubes that does not fit here. It is one tube with one motor and the weight of all tubes.");
    } else if (tubes > 1 && !n.Text("clusterconfiguration").ends_with("ring") && tubes != 2 && tubes != 7) {
        Note(NameOf(n) + " has its motor tubes in a ring here.");
    }
}

void RocketImporter::ReadFlight() {
    auto& flight = out_.flight;
    const bool hasAny = std::ranges::any_of(stages_, [](const auto& s) { return s.motor != nullptr; });
    for (std::size_t i = 0; i < stages_.size(); ++i) {
        const Node* motor = stages_[i].motor;
        if (i > 0) {
            ReadStaging(i);
        }
        if (!motor) {
            if (hasAny) {
                Note(NameOf(*stages_[i].node) + " has no motor in the usual configuration. Choose one in Rocket Flight.");
            }
            continue;
        }
        if (const auto* found = FindMotor(motors_, *motor)) {
            (i == 0 ? flight.motor : flight.BoosterOf(static_cast<int>(i)).motor) = *found;
        } else {
            NoteMissing(*motor);
        }
    }
    std::optional<double> delay = stages_.front().motor ? stages_.front().motor->Number("delay") : std::nullopt;
    if (otherMotors_) { // Another motor may be the one that opens the parachute.
        delay.reset();
    }
    bool usesCharge = false;
    for (const auto& item : items_) {
        if (!Is(*item.node, "parachute") || pieces_[item.piece].stage > 0) {
            continue;
        }
        const auto event = Configured(*item.node, "deploymentconfiguration").Text("deployevent");
        usesCharge = usesCharge || event == "ejection" || event.empty();
        if (event != "ejection" && event != "apogee" && event != "altitude" && !event.empty()) {
            Note(NameOf(*item.node) + " opens at the highest point here, not when the design says.");
        }
    }
    flight.ejectionDelay = usesCharge ? delay : std::nullopt;

    ReadConditions(root_, configuration_, flight);
}

} // namespace spark3d::document::openrocket
