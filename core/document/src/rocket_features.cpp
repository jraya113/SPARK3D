#include "rocket_features.hpp"

#include "feature_support.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/materials.hpp"
#include "spark3d/rocketry/rocket_shapes.hpp"

#include <algorithm>
#include <map>
#include <span>

namespace spark3d::document {

namespace {

using namespace support;
using rocketry::RocketShoulder;
using rocketry::BodySection;
using rocketry::NoseShape;
using kernel::Vec2;

constexpr double kMm = 0.001;
constexpr double kGram = 0.001;
constexpr int kMostFins = 12;
constexpr int kMostRings = 12;
constexpr int kMostMotors = 7;
constexpr int kMostStages = 10;
constexpr int kMostSides = 8;
constexpr int kMostSideGroups = 6;
/// How much smaller a shoulder is than the tube that it slides into, across the diameter.
constexpr double kShoulderPlay = 0.1 * kMm;
constexpr const char* kCopy = ".side";

double Mm(const FeatureNode& f, const char* name, double fallback) {
    return kMm * Get(f, name, fallback);
}

struct Ring {
    double start = 0.0;
    double thickness = 0.0;
    double outerRadius = 0.0;
    double innerRadius = 0.0;
};

/// What one feature adds to a rocket. Lengths are in meters from the tip of the nose.
struct Part {
    std::size_t rocket = 0;
    int stage = 0;
    double start = 0.0;
    double length = 0.0;
    BodySection section; // Of a nose cone, a body tube or a transition
    RocketShoulder front;
    RocketShoulder rear;
    bool isTube = false;
    bool isTaken = false; // Another part follows this one
    double innerRadius = 0.0; // At the back end
    double outerRadius = 0.0; // Of a motor mount or a launch lug
    rocketry::FinSet fins;
    double bodyRadius = 0.0; // Under the fins or the launch lug
    std::vector<Ring> rings;
    std::vector<Vec2> tubes; // Of a motor mount, around the axis
    int side = -1; // The group beside the rocket. Lengths then count from the tip of its own nose.
};

using Added = kernel::Result<Part>;

double Volume(const BodySection& section) {
    rocketry::RocketDesign alone;
    alone.body.push_back(section);
    alone.body.back().density = 1.0;
    return rocketry::EmptyMass(alone).mass;
}

double TubeVolume(double length, double outerRadius, double innerRadius) {
    return std::numbers::pi * length * (outerRadius * outerRadius - innerRadius * innerRadius);
}

kernel::Result<double> DensityOf(const FeatureNode& f, const char* name, int fallback) {
    using Out = kernel::Result<double>;
    const auto& all = rocketry::RocketMaterials();
    const int index = GetInt(f, name, fallback);
    if (const double own = Get(f, param::kDensity, 0.0); own != 0.0) {
        return own > 0.0 ? Out::Success(own) : Out::Failure("The density must be more than 0");
    }
    return index >= 0 && index < static_cast<int>(all.size())
               ? Out::Success(all[static_cast<std::size_t>(index)].density)
               : Out::Failure("Unknown material");
}

/// The chosen material, or one without known stiffness and strength. With an own density far from
/// that of the material, the part is most likely made of something else.
rocketry::RocketMaterial KnownMaterialOf(const FeatureNode& f, const char* name, int fallback) {
    const auto& all = rocketry::RocketMaterials();
    const int index = GetInt(f, name, fallback);
    if (index < 0 || index >= static_cast<int>(all.size())) {
        return {};
    }
    const auto& material = all[static_cast<std::size_t>(index)];
    const double own = Get(f, param::kDensity, 0.0);
    const bool fits = own == 0.0 || (own > 0.6 * material.density && own < 1.6 * material.density);
    return fits ? material : rocketry::RocketMaterial{};
}

/// The density that gives a part the weight that was measured, or that of its material.
double Weighed(const FeatureNode& f, double density, double volume) {
    const double mass = kGram * Get(f, param::kMass, 0.0);
    return mass > 0.0 && volume > 0.0 ? mass / volume : density;
}

/// Goes through the features in history order and puts each rocket part in its place.
class Builder {
public:
    Added Add(const FeatureNode& f) {
        if (Get(f, param::kMass, 0.0) < 0.0) {
            return Added::Failure("The weight cannot be below zero");
        }
        const auto part = f.type == FeatureType::RocketNose ? Nose(f) : Joined(f);
        if (part) {
            rockets_[part.value.rocket].featureIds.push_back(f.id);
            const int side = part.value.side;
            rockets_[part.value.rocket].featureStages.push_back(
                side < 0 ? part.value.stage : rockets_[part.value.rocket].design.sides[static_cast<std::size_t>(side)].stage);
            rockets_[part.value.rocket].featureSides.push_back(side);
        }
        return part;
    }

    std::vector<Rocket> Take() {
        const auto addMounts = [](rocketry::RocketDesign& design) {
            for (int stage = 0; stage < design.StageCount(); ++stage) {
                if (design.MountOf(stage).diameter > 0.0) {
                    continue;
                }
                // The motor sits in the last tube of the stage.
                const auto kept = design.UpTo(stage);
                const auto& last = kept.body.back();
                design.mounts.push_back({kept.BodyLength(), 2.0 * std::max(0.0, last.aftRadius - last.wallThickness), 1,
                                         stage});
            }
        };
        for (auto& rocket : rockets_) {
            addMounts(rocket.design);
            for (auto& side : rocket.design.sides) {
                addMounts(side.design);
            }
        }
        return std::move(rockets_);
    }

    [[nodiscard]] const Part* Find(const std::string& bodyId) const {
        const auto it = parts_.find(OriginalOf(bodyId));
        return it == parts_.end() ? nullptr : &it->second;
    }

    /// The rocket, or the ones beside it, that a part belongs to.
    [[nodiscard]] rocketry::RocketDesign& DesignOf(const Part& part) {
        auto& design = rockets_[part.rocket].design;
        return part.side < 0 ? design : design.sides[static_cast<std::size_t>(part.side)].design;
    }

private:
    /// Each part of a side booster has copies on the other ones, such as body_7.side2.
    static std::string OriginalOf(const std::string& bodyId) { return bodyId.substr(0, bodyId.find(kCopy)); }

    static std::string NameOf(const FeatureNode& f) { return f.name.empty() ? f.id : f.name; }

    Added Nose(const FeatureNode& f) {
        BodySection s;
        s.aftRadius = 0.5 * Mm(f, param::kDiameter, 25.0);
        s.length = Mm(f, param::kLength, 80.0);
        s.wallThickness = Mm(f, param::kThickness, 1.5);
        if (auto problem = ReadShape(f, s, NoseShape::Ogive); !problem.empty()) {
            return Added::Failure(std::move(problem));
        }
        if (!f.toolBodyId.empty()) {
            return Side(f, std::move(s));
        }
        Part part;
        part.rocket = rockets_.size();
        part.rear = Shoulder(f, param::kShoulderLength, s.aftRadius, 15.0);
        Rocket rocket;
        rocket.noseFeatureId = f.id;
        rocket.name = NameOf(f);
        rocket.tip = f.origin;
        rocket.design.name = rocket.name;
        rockets_.push_back(std::move(rocket));
        auto added = Finish(f, std::move(part), std::move(s), rocketry::kPolystyrene);
        if (!added) {
            rockets_.pop_back();
        }
        return added;
    }

    /// The nose of rockets that stand around a tube of another one.
    Added Side(const FeatureNode& f, BodySection s) {
        const Part* host = Find(f.toolBodyId);
        if (!host || !host->isTube) {
            return Added::Failure("Select a body tube of a rocket for the side boosters");
        }
        if (host->side >= 0) {
            return Added::Failure("A side booster can't carry other side boosters");
        }
        auto& sides = rockets_[host->rocket].design.sides;
        rocketry::SideGroup group;
        group.name = NameOf(f);
        group.count = GetInt(f, param::kCount, 2);
        group.turn = Get(f, param::kTurnDeg, 0.0) / kDegrees;
        group.stage = host->stage;
        group.dropsOff = GetInt(f, param::kStaysOn, 0) == 0;
        group.design.name = group.name;
        const double offset = Mm(f, param::kOffset, 0.0);
        const double gap = Mm(f, param::kGap, 0.0);
        group.position = host->start + offset;
        group.distance = host->section.aftRadius + gap + s.aftRadius;
        if (group.count < 2 || group.count > kMostSides) {
            return Added::Failure("A rocket can have 2 to " + std::to_string(kMostSides) + " side boosters in a group");
        }
        if (sides.size() >= kMostSideGroups) {
            return Added::Failure("A rocket can have up to " + std::to_string(kMostSideGroups) + " groups of side boosters");
        }
        if (gap < 0.0) {
            return Added::Failure("The gap between the bodies cannot be below zero");
        }
        if (group.position < -1.0e-9 || offset > host->length) {
            return Added::Failure("The tips of the side boosters must lie beside the rocket, not in front of it or behind the tube");
        }
        if (group.distance * std::sin(std::numbers::pi / group.count) < s.aftRadius - 1.0e-9) {
            return Added::Failure("The side boosters touch each other. Use fewer or thinner ones, or a larger gap");
        }
        group.position = std::max(0.0, group.position);
        Part part;
        part.rocket = host->rocket;
        part.side = static_cast<int>(sides.size());
        part.rear = Shoulder(f, param::kShoulderLength, s.aftRadius, 15.0);
        sides.push_back(std::move(group));
        auto added = Finish(f, std::move(part), std::move(s), rocketry::kPolystyrene);
        if (!added) {
            sides.pop_back();
        }
        return added;
    }

    /// Reads the shape of a nose or a transition, and says what is wrong with it.
    static std::string ReadShape(const FeatureNode& f, BodySection& s, NoseShape usual) {
        const int kind = GetInt(f, param::kKind, static_cast<int>(usual));
        if (kind < 0 || kind > static_cast<int>(NoseShape::HaackSeries)) {
            return "Unknown nose shape";
        }
        s.shape = static_cast<NoseShape>(kind);
        s.shapeParameter = Get(f, param::kShapeParameter, UsualShapeParameter(s.shape));
        const bool power = s.shape == NoseShape::PowerSeries;
        const double most = s.shape == NoseShape::HaackSeries ? 1.0 / 3.0 + 1.0e-3 : 1.0;
        if (!(s.shapeParameter >= (power ? 0.1 : 0.0) && s.shapeParameter <= most)) {
            return power ? "The shape number must be between 0.1 and 1"
                         : "The shape number must be between 0 and " + std::string(most < 1.0 ? "0.333" : "1");
        }
        if (s.shape == NoseShape::HaackSeries) {
            s.shapeParameter = std::min(s.shapeParameter, 1.0 / 3.0);
        }
        return {};
    }

    static RocketShoulder Shoulder(const FeatureNode& f, const char* name, double radius, double usual) {
        const double length = Mm(f, name, usual);
        return length > 0.0 ? RocketShoulder{length, radius - Mm(f, param::kFitWall, 0.5) - 0.5 * kShoulderPlay}
                            : RocketShoulder{};
    }

    /// Puts a nose, a tube or a transition behind what the rocket has already.
    Added Finish(const FeatureNode& f, Part part, BodySection s, int material) {
        if (s.length <= 0.0 || (s.foreRadius <= 0.0 && s.aftRadius <= 0.0) || s.wallThickness < 0.0 ||
            s.foreRadius < 0.0 || s.aftRadius < 0.0) {
            return Added::Failure("The part needs a length and a diameter");
        }
        for (const auto& [shoulder, radius] : {std::pair{part.front, s.foreRadius}, std::pair{part.rear, s.aftRadius}}) {
            if (shoulder.length > 0.0 && (shoulder.outerRadius <= 0.0 || shoulder.outerRadius >= radius)) {
                return Added::Failure("The shoulder does not fit. Check the wall of the tube that it goes into");
            }
        }
        const auto density = DensityOf(f, param::kMaterial, material);
        if (!density) {
            return Added::Failure(density.error);
        }
        const double widest = std::max(s.foreRadius, s.aftRadius);
        if (s.wallThickness <= 0.0) {
            s.wallThickness = widest;
        }
        const bool solid = s.wallThickness >= widest;
        s.name = NameOf(f);
        auto& design = DesignOf(part);
        part.start = design.BodyLength();
        part.length = s.length;
        part.innerRadius = solid ? 0.0 : std::max(0.0, s.aftRadius - s.wallThickness);

        // The ring that joins a shoulder to the piece counts as a part of the shoulder.
        struct Extra {
            RocketShoulder shoulder;
            double at;
        };
        double volume = Volume(s);
        std::vector<rocketry::MassItem> extras;
        for (const auto& [shoulder, at] : {Extra{part.front, part.start - part.front.length},
                                           Extra{part.rear, part.start + part.length}}) {
            if (shoulder.length > 0.0) {
                const double inner = solid ? 0.0 : std::max(0.0, shoulder.outerRadius - s.wallThickness);
                extras.push_back({s.name + " shoulder", TubeVolume(shoulder.length, shoulder.outerRadius, inner), at,
                                  shoulder.length, shoulder.outerRadius, inner});
                volume += extras.back().mass;
            }
        }
        s.density = Weighed(f, density.value, volume);
        s.stage = part.stage;
        const auto known = KnownMaterialOf(f, param::kMaterial, material);
        s.youngsModulus = 1.0e6 * known.youngsModulus;
        s.crushStrength = 1.0e6 * known.crushStrength;
        for (auto& extra : extras) {
            extra.mass *= s.density;
            extra.stage = part.stage;
            design.masses.push_back(std::move(extra));
        }
        part.section = s;
        part.isTube = f.type == FeatureType::RocketTube;
        design.body.push_back(std::move(s));
        parts_[f.outputBodyId] = part;
        return Added::Success(std::move(part));
    }

    /// The parts that name another one.
    Added Joined(const FeatureNode& f) {
        const auto it = parts_.find(OriginalOf(f.toolBodyId));
        if (it == parts_.end()) {
            return Added::Failure(f.toolBodyId.empty() ? "Select the rocket part that this one joins"
                                                       : "Select a nose cone, a body tube or a transition of a rocket");
        }
        Part& host = it->second;
        switch (f.type) {
        case FeatureType::RocketTube:
        case FeatureType::RocketTransition: return Behind(f, host);
        case FeatureType::RocketLoad: return Load(f, host);
        default: break;
        }
        if (!host.isTube) {
            return Added::Failure("Select a body tube. This part does not fit on a nose cone or a transition");
        }
        switch (f.type) {
        case FeatureType::RocketFins: return Fins(f, host);
        case FeatureType::RocketMotorMount: return MotorMount(f, host);
        case FeatureType::RocketLug: return Lug(f, host);
        default: return Added::Failure("Not a rocket part");
        }
    }

    Added Behind(const FeatureNode& f, Part& host) {
        if (host.isTaken) {
            return Added::Failure("Another part follows this one already. Select the last part of the rocket");
        }
        Part part;
        part.rocket = host.rocket;
        part.side = host.side;
        part.stage = host.stage + (GetInt(f, param::kNewStage, 0) != 0 ? 1 : 0);
        if (part.side >= 0 && part.stage > 0) {
            return Added::Failure("A side booster has one stage. Turn off the new stage");
        }
        if (part.stage >= kMostStages) {
            return Added::Failure("A rocket can have up to " + std::to_string(kMostStages) + " stages");
        }
        const double before = host.section.aftRadius;
        const double own = 0.5 * Mm(f, param::kDiameter, 0.0);
        BodySection s;
        s.foreRadius = own > 0.0 ? own : before;
        Added added;
        if (f.type == FeatureType::RocketTube) {
            s.aftRadius = s.foreRadius;
            s.length = Mm(f, param::kLength, 250.0);
            s.wallThickness = Mm(f, param::kThickness, 0.5);
            added = Finish(f, std::move(part), std::move(s), rocketry::kCardboard);
        } else {
            s.aftRadius = 0.5 * Mm(f, param::kDiameterEnd, 20.0);
            s.length = Mm(f, param::kLength, 40.0);
            s.wallThickness = Mm(f, param::kThickness, 1.5);
            if (auto problem = ReadShape(f, s, NoseShape::Conical); !problem.empty()) {
                return Added::Failure(std::move(problem));
            }
            if (s.foreRadius <= 0.0 || s.aftRadius <= 0.0) {
                return Added::Failure("The part needs a length and a diameter");
            }
            part.front = Shoulder(f, param::kShoulderLength, s.foreRadius, 15.0);
            part.rear = Shoulder(f, param::kShoulderLength2, s.aftRadius, 0.0);
            added = Finish(f, std::move(part), std::move(s), rocketry::kPolystyrene);
        }
        if (added) {
            host.isTaken = true;
        }
        return added;
    }

    Added Fins(const FeatureNode& f, const Part& host) {
        const int kind = GetInt(f, param::kKind, 0);
        const int edge = GetInt(f, param::kEdge, 0);
        if (kind < 0 || kind > static_cast<int>(FinOutline::Free) || edge < 0 ||
            edge > static_cast<int>(rocketry::FinCrossSection::Airfoil)) {
            return Added::Failure("Unknown kind of fin");
        }
        const bool isFree = kind == static_cast<int>(FinOutline::Free);
        double root = Mm(f, param::kRootChord, 50.0);
        const double tip = Mm(f, param::kTipChord, 30.0);
        const double sweep = Mm(f, param::kSweep, 25.0);
        const double span = Mm(f, param::kSpan, 35.0);
        const double offset = Mm(f, param::kOffset, 0.0);
        Part part;
        part.rocket = host.rocket;
        part.side = host.side;
        part.stage = host.stage;
        rocketry::FinSet& fins = part.fins;
        fins.name = NameOf(f);
        fins.stage = host.stage;
        fins.count = GetInt(f, param::kCount, 3);
        fins.thickness = Mm(f, param::kThickness, 2.0);
        fins.turn = Get(f, param::kTurnDeg, 0.0) / kDegrees;
        fins.crossSection = static_cast<rocketry::FinCrossSection>(edge);
        if (fins.count < 1 || fins.count > kMostFins) {
            return Added::Failure("A set can have 1 to " + std::to_string(kMostFins) + " fins");
        }
        if (isFree) {
            // u runs from the front of the root to the tail and v out from the tube.
            for (const auto& corner : f.polygon) {
                fins.outline.push_back({kMm * (corner.u - f.polygon.front().u), kMm * corner.v});
            }
            if (auto problem = rocketry::OutlineProblem(fins.outline); !problem.empty()) {
                return Added::Failure(std::move(problem));
            }
            fins.outline.front().y = 0.0;
            fins.outline.back().y = 0.0;
            root = fins.RootChord();
        } else {
            fins.isSmooth = kind == static_cast<int>(FinOutline::Elliptical);
            fins.outline = fins.isSmooth ? rocketry::EllipticalFin(root, span) : rocketry::TrapezoidalFin(root, tip, sweep, span);
        }
        if (root <= 0.0 || fins.Span() <= 0.0 || fins.thickness <= 0.0 || tip < 0.0) {
            return Added::Failure("The fins need a root, a height and a thickness");
        }
        if (offset < -1.0e-9 || offset + root > host.length + 1.0e-9) {
            return Added::Failure("The fins do not fit on the tube. Make their root shorter or move them");
        }
        if (fins.thickness >= host.section.aftRadius) {
            return Added::Failure("The fins are too thick for this tube");
        }
        fins.position = host.start + host.length - offset - root;
        const auto density = DensityOf(f, param::kMaterial, rocketry::kBalsa);
        if (!density) {
            return Added::Failure(density.error);
        }
        rocketry::RocketDesign alone;
        alone.fins.push_back(fins);
        alone.fins.back().density = 1.0;
        alone.fins.back().stage = 0;
        fins.density = Weighed(f, density.value, rocketry::EmptyMass(alone).mass);
        fins.shearModulus = 1.0e6 * KnownMaterialOf(f, param::kMaterial, rocketry::kBalsa).shearModulus;
        part.start = fins.position;
        part.length = root;
        part.bodyRadius = host.section.aftRadius;
        DesignOf(part).fins.push_back(fins);
        return Added::Success(std::move(part));
    }

    Added MotorMount(const FeatureNode& f, const Part& host) {
        auto& design = DesignOf(host);
        if (design.MountOf(host.stage).diameter > 0.0) {
            return Added::Failure(host.side >= 0  ? "The side booster has a motor mount already"
                                  : host.stage > 0 ? "This stage has a motor mount already"
                                                 : "This rocket has a motor mount already");
        }
        Part part;
        part.rocket = host.rocket;
        part.side = host.side;
        part.stage = host.stage;
        part.length = Mm(f, param::kLength, 70.0);
        part.innerRadius = 0.5 * Mm(f, param::kInnerDiameter, 18.2);
        const double wall = Mm(f, param::kThickness, 0.5);
        part.outerRadius = part.innerRadius + wall;
        const double tubeEnd = host.start + host.length;
        const double end = tubeEnd - Mm(f, param::kOffset, 0.0);
        part.start = end - part.length;
        if (part.length <= 0.0 || part.innerRadius <= 0.0 || wall <= 0.0) {
            return Added::Failure("The motor mount needs a length, a diameter and a wall");
        }
        const int tubes = GetInt(f, param::kMotorTubes, 1);
        if (tubes < 1 || tubes > kMostMotors) {
            return Added::Failure("A motor mount can hold 1 to " + std::to_string(kMostMotors) + " motors");
        }
        part.tubes = rocketry::TubePlaces(tubes, part.outerRadius);
        const double away = std::hypot(part.tubes.front().u, part.tubes.front().v);
        const double widest = away + part.outerRadius;
        if (widest > host.innerRadius + 1.0e-9) {
            return Added::Failure(tubes > 1 ? "The motor tubes do not fit side by side in the tube around them"
                                            : "The motor mount is too wide for the tube around it");
        }
        if (part.start < 0.0 || end <= host.start) {
            return Added::Failure("The motor mount does not lie in this tube");
        }
        const auto density = DensityOf(f, param::kMaterial, rocketry::kCardboard);
        const auto ringDensity = DensityOf(f, param::kRingMaterial, rocketry::kPlywood);
        if (!density || !ringDensity) {
            return Added::Failure("Unknown material");
        }
        const int rings = GetInt(f, param::kCount, 2);
        const double thickness = Mm(f, param::kRingThickness, 3.0);
        const double from = std::max(part.start, host.start);
        const double room = std::min(end, tubeEnd) - from;
        if (rings < 0 || rings > kMostRings) {
            return Added::Failure("A motor mount can have up to " + std::to_string(kMostRings) + " rings");
        }
        if (rings > 0 && (thickness <= 0.0 || rings * thickness > room)) {
            return Added::Failure("The rings do not fit along the motor mount");
        }
        if (rings > 0 && host.innerRadius - widest < 0.05 * kMm) {
            return Added::Failure("The motor mount fills the tube. Set the number of rings to 0");
        }
        for (int i = 0; i < rings; ++i) {
            const double share = rings == 1 ? 0.5 : static_cast<double>(i) / (rings - 1);
            part.rings.push_back({from + share * (room - thickness), thickness, host.innerRadius, part.outerRadius});
        }
        const double tube = tubes * TubeVolume(part.length, part.outerRadius, part.innerRadius);
        // A single hole of the same area as those for the tubes
        for (auto& r : part.rings) {
            r.innerRadius = std::sqrt(static_cast<double>(tubes)) * part.outerRadius;
        }
        double calculated = density.value * tube;
        for (const auto& r : part.rings) {
            calculated += ringDensity.value * TubeVolume(r.thickness, r.outerRadius, r.innerRadius);
        }
        const double given = kGram * Get(f, param::kMass, 0.0);
        const double factor = given > 0.0 ? given / calculated : 1.0;
        // Tubes around the axis turn as hard as one tube that is wider by their distance from it.
        const double turns = std::sqrt((tubes > 6 ? 6.0 / 7.0 : 1.0) * away * away);
        design.masses.push_back({NameOf(f), factor * density.value * tube, part.start, part.length,
                                 std::hypot(part.outerRadius, turns), std::hypot(part.innerRadius, turns), part.stage});
        for (const auto& r : part.rings) {
            design.masses.push_back(
                {NameOf(f) + " ring", factor * ringDensity.value * TubeVolume(r.thickness, r.outerRadius, r.innerRadius),
                 r.start, r.thickness, r.outerRadius, r.innerRadius, part.stage});
        }
        design.mounts.push_back({end + Mm(f, param::kOverhang, 5.0), 2.0 * part.innerRadius, tubes, part.stage});
        return Added::Success(std::move(part));
    }

    Added Lug(const FeatureNode& f, const Part& host) {
        Part part;
        part.rocket = host.rocket;
        part.side = host.side;
        part.stage = host.stage;
        part.length = Mm(f, param::kLength, 30.0);
        part.innerRadius = 0.5 * Mm(f, param::kInnerDiameter, 4.0);
        const double wall = Mm(f, param::kThickness, 0.4);
        part.outerRadius = part.innerRadius + wall;
        part.bodyRadius = host.section.aftRadius;
        const double offset = Mm(f, param::kOffset, 60.0);
        part.start = host.start + host.length - offset - part.length;
        if (part.length <= 0.0 || part.innerRadius <= 0.0 || wall <= 0.0) {
            return Added::Failure("The launch lug needs a length, a diameter and a wall");
        }
        if (offset < -1.0e-9 || offset + part.length > host.length + 1.0e-9) {
            return Added::Failure("The launch lug does not lie on the tube");
        }
        const auto density = DensityOf(f, param::kMaterial, rocketry::kCardboard);
        if (!density) {
            return Added::Failure(density.error);
        }
        const double volume = TubeVolume(part.length, part.outerRadius, part.innerRadius);
        DesignOf(part).lugs.push_back(
            {part.start, part.length, part.outerRadius, part.innerRadius, Weighed(f, density.value, volume),
             part.stage});
        return Added::Success(std::move(part));
    }

    Added Load(const FeatureNode& f, const Part& host) {
        const int kind = GetInt(f, param::kKind, 0);
        if (kind < 0 || kind > static_cast<int>(RocketLoadKind::Other)) {
            return Added::Failure("Unknown kind of load");
        }
        Part part;
        part.rocket = host.rocket;
        part.side = host.side;
        part.stage = host.stage;
        part.length = Mm(f, param::kLength, 40.0);
        const double offset = Mm(f, param::kOffset, 30.0);
        part.start = host.start + offset;
        const double mass = kGram * Get(f, param::kMass, 5.0);
        if (mass <= 0.0 || part.length < 0.0) {
            return Added::Failure("The load needs a weight");
        }
        if (offset < -1.0e-9 || offset + part.length > host.length + 1.0e-9) {
            return Added::Failure("The load does not lie in this part");
        }
        const double radius = host.innerRadius > 0.0 ? host.innerRadius : 0.5 * host.section.aftRadius;
        auto& rocket = rockets_[part.rocket];
        if (kind == static_cast<int>(RocketLoadKind::Parachute)) {
            const double canopy = Mm(f, param::kCanopy, 300.0);
            const double drag = Get(f, param::kDragCoefficient, 0.8);
            if (canopy <= 0.0 || drag <= 0.0) {
                return Added::Failure("The parachute needs a diameter and a drag coefficient");
            }
            const int opening = GetInt(f, param::kOpensAt, 0);
            const double height = Get(f, param::kOpenHeight, 150.0);
            const double delay = Get(f, param::kOpenDelay, 0.0);
            if (opening < 0 || opening > static_cast<int>(rocketry::ParachuteOpening::Height)) {
                return Added::Failure("Unknown moment for the parachute to open");
            }
            if (!(height >= 0.0) || !(delay >= 0.0)) {
                return Added::Failure("The height and the delay of the parachute cannot be below zero");
            }
            const auto* side = part.side < 0 ? nullptr : &rocket.design.sides[static_cast<std::size_t>(part.side)];
            for (int i = 0; i < (side ? side->count : 1); ++i) {
                rocket.parachutes.push_back({NameOf(f), canopy, drag, side ? side->stage : part.stage, side && side->dropsOff,
                                             static_cast<rocketry::ParachuteOpening>(opening), height, delay});
            }
        }
        DesignOf(part).masses.push_back({NameOf(f), mass, part.start, part.length, radius, 0.0, part.stage});
        return Added::Success(std::move(part));
    }

    std::vector<Rocket> rockets_;
    std::map<std::string, Part> parts_; // By the body of the nose, tube or transition
};

Builder Build(std::span<const FeatureNode> features) {
    Builder builder;
    for (const auto& f : features) {
        if (IsRocketPart(f.type) && IsActive(f)) {
            (void)builder.Add(f); // A part that fails is not in the model either.
        }
    }
    return builder;
}

} // namespace

double RocketParachute::DragArea() const {
    return 0.25 * std::numbers::pi * dragCoefficient * diameter * diameter;
}

std::vector<rocketry::Parachute> Rocket::TopParachutes() const {
    std::vector<rocketry::Parachute> top;
    for (const auto& chute : parachutes) {
        if (chute.stage == 0 && !chute.dropsOff) {
            top.push_back({chute.name, chute.DragArea(), chute.opening, chute.openHeight, chute.openDelay});
        }
    }
    return top;
}

double Rocket::ParachuteDragArea() const {
    double sum = 0.0;
    for (const auto& chute : TopParachutes()) {
        sum += chute.dragArea;
    }
    return sum;
}

bool IsRocketPart(FeatureType type) {
    return type >= FeatureType::RocketNose && type <= FeatureType::RocketLoad;
}

double UsualShapeParameter(NoseShape shape) {
    switch (shape) {
    case NoseShape::PowerSeries: return 0.5;
    case NoseShape::HaackSeries: return 0.0;
    default: return 1.0;
    }
}

std::vector<Rocket> RocketsOf(std::span<const FeatureNode> features) {
    return Build(features).Take();
}

std::string RocketPartProblem(std::span<const FeatureNode> earlier, const FeatureNode& part) {
    return Build(earlier).Add(part).error;
}

std::optional<RocketJoint> RocketJointOf(std::span<const FeatureNode> features, const std::string& bodyId) {
    const Builder builder = Build(features);
    const Part* part = builder.Find(bodyId);
    if (!part) {
        return std::nullopt;
    }
    return RocketJoint{2.0 * part->section.foreRadius / kMm, 2.0 * part->section.aftRadius / kMm,
                       2.0 * part->innerRadius / kMm, part->length / kMm, part->isTube, !part->isTaken, part->side >= 0};
}

namespace {

/// The solids of a part on the first body, with the nose tip of the rocket or the side booster at `tip`.
Outcome MakeSolids(const FeatureNode& f, const Part& part, const Vec3& tip) {
    /// Moves a solid from the axis at Z = 0 to its place along the rocket.
    const auto place = [&](const kernel::Result<Shape>& solid, double start, const Vec3& aside = {}) {
        return solid ? kernel::TranslateShape(solid.value, tip + aside + Vec3{0.0, 0.0, -start / kMm}) : solid;
    };
    switch (f.type) {
    case FeatureType::RocketFins: {
        FeatureOutcome outcome;
        const double turn = Get(f, param::kTurnDeg, 0.0);
        for (int i = 0; i < part.fins.count; ++i) {
            const auto fin = place(rocketry::MakeRocketFin(part.fins, part.bodyRadius,
                                                             turn + 360.0 * i / part.fins.count),
                                   part.start);
            if (!fin) {
                return Fail(fin.error);
            }
            const std::string name = (f.name.empty() ? "Fin" : f.name) + " " + std::to_string(i + 1);
            if (i == 0) {
                outcome.shape = fin.value;
                outcome.bodyName = name;
            } else {
                outcome.others.push_back({f.outputBodyId + ".fin" + std::to_string(i + 1), name, fin.value, {}});
            }
        }
        return Outcome::Success(std::move(outcome));
    }
    case FeatureType::RocketMotorMount: {
        const auto tube = rocketry::MakeRocketTube(part.length, part.outerRadius, part.innerRadius);
        const auto tubeAt = [&](const Vec2& at) { return place(tube, part.start, {at.u / kMm, at.v / kMm, 0.0}); };
        auto outcome = Done(tubeAt(part.tubes.front()));
        for (std::size_t i = 1; outcome && i < part.tubes.size(); ++i) {
            const auto next = tubeAt(part.tubes[i]);
            if (!next) {
                return Fail(next.error);
            }
            const std::string number = std::to_string(i + 1);
            outcome.value.others.push_back({f.outputBodyId + ".tube" + number, "Motor tube " + number, next.value, {}});
        }
        for (std::size_t i = 0; outcome && i < part.rings.size(); ++i) {
            const Ring& r = part.rings[i];
            const auto ring = place(rocketry::MakeCenteringRing(r.thickness, r.outerRadius, part.outerRadius, part.tubes),
                                    r.start);
            if (!ring) {
                return Fail(ring.error);
            }
            const std::string number = std::to_string(i + 1);
            outcome.value.others.push_back({f.outputBodyId + ".ring" + number, "Centering ring " + number, ring.value, {}});
        }
        return outcome;
    }
    case FeatureType::RocketLug: {
        const double turn = Get(f, param::kTurnDeg, 60.0) / kDegrees;
        const double away = (part.bodyRadius + part.outerRadius) / kMm;
        return Done(place(rocketry::MakeRocketTube(part.length, part.outerRadius, part.innerRadius), part.start,
                          {away * std::cos(turn), away * std::sin(turn), 0.0}));
    }
    default: return Done(place(rocketry::MakeRocketSection(part.section, part.front, part.rear), part.start));
    }
}

/// Puts copies of the solids around the rocket, one for each side booster of the group.
Outcome AroundRocket(const FeatureNode& f, const Outcome& made, const Vec3& tip, const rocketry::SideGroup& side) {
    if (!made) {
        return made;
    }
    const FeatureOutcome& one = made.value;
    const std::string name = !one.bodyName.empty() ? one.bodyName : f.name.empty() ? "Side booster" : f.name;
    const kernel::Axis3 axis{tip, {0.0, 0.0, 1.0}};
    FeatureOutcome all;
    all.bodyName = one.bodyName;
    for (int i = 0; i < side.count; ++i) {
        const std::string number = std::to_string(i + 1);
        const std::string copy = i == 0 ? std::string() : kCopy + number;
        const std::string called = i == 0 ? std::string() : " (" + number + ")";
        const double angle = side.turn * kDegrees + 360.0 * i / side.count;
        const auto body = kernel::RotateShape(one.shape, axis, angle);
        if (!body) {
            return Fail(body.error);
        }
        if (i == 0) {
            all.shape = body.value;
        } else {
            all.others.push_back({f.outputBodyId + copy, name + called, body.value, {}});
        }
        for (const auto& other : one.others) {
            const auto turned = kernel::RotateShape(other.shape, axis, angle);
            if (!turned) {
                return Fail(turned.error);
            }
            all.others.push_back({other.id + copy, other.name + called, turned.value, {}});
        }
    }
    return Outcome::Success(std::move(all));
}

} // namespace

Outcome EvaluateRocketPart(const FeatureNode& f, const FeatureContext& context) {
    Builder builder = Build(context.earlierFeatures);
    const auto added = builder.Add(f);
    if (!added) {
        return Fail(added.error);
    }
    const Part& part = added.value;
    if (f.type == FeatureType::RocketLoad) {
        return Outcome::Success({});
    }
    const Rocket rocket = builder.Take()[part.rocket];
    if (part.side < 0) {
        return MakeSolids(f, part, rocket.tip);
    }
    const auto& side = rocket.design.sides[static_cast<std::size_t>(part.side)];
    // Made to the right of the rocket first, so that "turn" of a fin or a lug counts from outward.
    const Vec3 tip = rocket.tip + Vec3{side.distance / kMm, 0.0, -side.position / kMm};
    return AroundRocket(f, MakeSolids(f, part, tip), rocket.tip, side);
}

} // namespace spark3d::document
