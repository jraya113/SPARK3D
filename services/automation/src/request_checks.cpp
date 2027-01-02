#include "request_checks.hpp"

#include "feature_choices.hpp"

#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <array>
#include <map>

namespace spark3d::services::automation {

using namespace document;

namespace {

/// A size that a new feature must have, and what the document takes without it
struct NeededSize {
    FeatureType type;
    const char* name;
    double usual;
};

constexpr std::array kNeeded{
    NeededSize{FeatureType::Box, param::kDx, 10.0},
    NeededSize{FeatureType::Box, param::kDy, 10.0},
    NeededSize{FeatureType::Box, param::kDz, 10.0},
    NeededSize{FeatureType::Cylinder, param::kRadius, 5.0},
    NeededSize{FeatureType::Cylinder, param::kHeight, 10.0},
    NeededSize{FeatureType::Sphere, param::kRadius, 5.0},
    NeededSize{FeatureType::Cone, param::kRadiusBottom, 5.0},
    NeededSize{FeatureType::Cone, param::kRadiusTop, 2.0},
    NeededSize{FeatureType::Cone, param::kHeight, 10.0},
    NeededSize{FeatureType::Torus, param::kMajorRadius, 10.0},
    NeededSize{FeatureType::Torus, param::kMinorRadius, 2.0},
    NeededSize{FeatureType::Fillet, param::kRadius, 1.0},
    NeededSize{FeatureType::Chamfer, param::kDistance, 1.0},
    NeededSize{FeatureType::Shell, param::kThickness, -1.0},
    NeededSize{FeatureType::Hole, param::kDiameter, 6.0},
    NeededSize{FeatureType::Hole, param::kDepth, 12.0},
    NeededSize{FeatureType::ExtrudeSketch, param::kDistance, 10.0},
    NeededSize{FeatureType::PatternCircular, param::kCount, 6.0},
    NeededSize{FeatureType::PatternRectangular, param::kCountX, 2.0},
};

/// What the document takes for other parameters
struct Usual {
    FeatureType type;
    const char* name;
    const char* text;
};

constexpr std::array kUsual{
    Usual{FeatureType::ExtrudeSketch, param::kExtent, "Distance"},
    Usual{FeatureType::ExtrudeSketch, param::kSide, "AlongNormal"},
    Usual{FeatureType::ExtrudeSketch, param::kDistance2, "10"},
    Usual{FeatureType::RevolveSketch, param::kAngleDeg, "360"},
    Usual{FeatureType::Hole, param::kThroughAll, "false"},
    Usual{FeatureType::Hole, param::kPointAngleDeg, "0, a flat bottom,"},
    Usual{FeatureType::Hole, param::kHeadDiameter, "twice the diameter"},
    Usual{FeatureType::Hole, param::kHeadDepth, "the diameter"},
    Usual{FeatureType::Hole, param::kHeadAngleDeg, "90"},
    Usual{FeatureType::Hole, param::kPitch, "1"},
    Usual{FeatureType::PatternCircular, param::kAngleDeg, "360"},
    Usual{FeatureType::PatternCircular, param::kTotal, "true"},
    Usual{FeatureType::PatternRectangular, param::kCountY, "1"},
    Usual{FeatureType::Coil, param::kPitch, "5"},
    Usual{FeatureType::Coil, param::kTurns, "5"},
};

bool Has(const FeatureNode& f, const char* name) {
    return f.parameters.contains(name);
}

double ValueOr(const FeatureNode& f, const char* name, double other) {
    const auto it = f.parameters.find(name);
    return it == f.parameters.end() ? other : it->second;
}

/// True when other fields say what this size would.
bool IsSaidElsewhere(const FeatureNode& f, std::string_view name) {
    switch (f.type) {
    case FeatureType::Hole:
        return name == param::kDiameter ? ValueOr(f, param::kScrew, 0.0) > 0.0 : ValueOr(f, param::kThroughAll, 0.0) != 0.0;
    case FeatureType::ExtrudeSketch: return ValueOr(f, param::kExtent, 0.0) != static_cast<double>(ExtrudeExtent::Distance);
    case FeatureType::Fillet: return ValueOr(f, param::kMiddleFaces, 0.0) > 0.0; // A full round finds its own radius.
    default: return false;
    }
}

} // namespace

std::string UsualValue(FeatureType type, std::string_view parameter) {
    if (std::any_of(kNeeded.begin(), kNeeded.end(), [&](const auto& n) { return n.type == type && parameter == n.name; })) {
        return type == FeatureType::Hole && parameter == param::kDepth ? "needed without throughAll"
               : type == FeatureType::Hole                             ? "needed without screw"
               : type == FeatureType::ExtrudeSketch                    ? "needed when extent is Distance"
                                                                       : "needed";
    }
    const auto usual = std::find_if(kUsual.begin(), kUsual.end(), [&](const auto& u) { return u.type == type && parameter == u.name; });
    return usual == kUsual.end() ? std::string() : std::string(usual->text) + " when left out";
}

void CheckSizes(const FeatureNode& f) {
    Names missing;
    for (const auto& size : kNeeded) {
        if (size.type == f.type && !Has(f, size.name) && !IsSaidElsewhere(f, size.name)) {
            missing.emplace_back(size.name);
        }
    }
    if (missing.empty()) {
        return;
    }
    std::string more;
    if (f.type == FeatureType::Hole && missing.back() == param::kDepth) {
        more = ". Instead of a depth it can have throughAll: true";
    } else if (f.type == FeatureType::ExtrudeSketch) {
        more = ". Or set extent, such as ThroughAll";
    }
    throw ApiError("A " + FeatureTypeName(f.type) + " needs " + Joined(missing) + more);
}

void FillSizes(FeatureNode& f) {
    for (const auto& size : kNeeded) {
        if (size.type == f.type && !IsSaidElsewhere(f, size.name)) {
            f.parameters.try_emplace(size.name, size.usual);
        }
    }
}

void CheckShapeFields(const json& shape) {
    static const std::map<std::string, Names> kFields{
        {"line", {"from", "to"}},
        {"polyline", {"points", "closed"}},
        {"rectangle", {"corner", "center", "width", "height"}},
        {"circle", {"center", "diameter", "radius"}},
        {"arc", {"center", "from", "to", "clockwise"}},
        {"spline", {"points"}},
        {"ellipse", {"center", "to", "other"}},
        {"polygon", {"center", "corner", "sides"}},
        {"slot", {"from", "to", "width"}},
        {"point", {"at"}},
    };
    const auto known = kFields.find(shape.at("kind").get<std::string>());
    if (known == kFields.end()) {
        return; // The drawing says which kinds there are.
    }
    for (const auto& [key, value] : shape.items()) {
        if (key != "kind" && key != "construction" && std::find(known->second.begin(), known->second.end(), key) == known->second.end()) {
            throw ApiError("A " + known->first + " has no field '" + key + "'. Its fields are: " + Joined(known->second) + ", construction");
        }
    }
}

std::string FreeName(const std::string& name, const ICommandSession& session) {
    const auto features = session.ListFeatures();
    const auto isTaken = [&](const std::string& wanted) {
        return std::any_of(features.begin(), features.end(), [&](const auto& f) { return f.name == wanted; });
    };
    std::string free = name;
    for (int number = 2; isTaken(free); ++number) {
        free = name + " (" + std::to_string(number) + ")";
    }
    return free;
}

std::vector<std::string> HoldWhereAsked(FeatureNode& f, const json& request, bool isNew) {
    if (f.type != FeatureType::Constraint || request.contains(param::kDriven) || ValueOr(f, param::kDriven, 0.0) != 0.0) {
        return {};
    }
    const auto kind = static_cast<assembly::ConstraintKind>(static_cast<int>(ValueOr(f, param::kKind, 0.0)));
    const auto asks = [&](const char* name) { return request.contains(name) && !(isNew && ValueOr(f, name, 0.0) == 0.0); };
    if (!assembly::IsJoint(kind) || !((assembly::CanTurn(kind) && asks(param::kAngleDeg)) || (assembly::CanSlide(kind) && asks(param::kOffset)))) {
        return {};
    }
    f.parameters[param::kDriven] = 1.0;
    return {"The joint is now held at this position, which is driven: true. With driven: false it can move again"};
}

std::string WithRemedy(const std::string& error, const FeatureNode& f) {
    const auto says = [&](const char* text) { return error.find(text) != std::string::npos; };
    if (f.type == FeatureType::Constraint && (says("The face is not in the part") || says("The edge is not in the part"))) {
        return error +
               ". In an assembly, IDs begin with the body of the assembly: a part's own body_1/face/feat_2/0 is "
               "body_3/face/body_1/face/feat_2/0 when the part is body_3. list_faces and list_edges give them";
    }
    if (!says("does not touch the body") && !says("Try the other direction")) {
        return error;
    }
    if (f.type == FeatureType::ExtrudeSketch) {
        const auto side = static_cast<ExtrudeSide>(static_cast<int>(ValueOr(f, param::kSide, 0.0)));
        if (side == ExtrudeSide::BothSides && says("does not lie on this side")) {
            return "The body lies on one side of the sketch only. Use side AlongNormal or AgainstNormal in place of BothSides";
        }
        return error + (side == ExtrudeSide::AgainstNormal ? ". For that, set side to AlongNormal" : ". For that, set side to AgainstNormal");
    }
    if (IsKnownParameter(f.type, param::kFlipped)) {
        return error + (ValueOr(f, param::kFlipped, 0.0) != 0.0 ? ". The other direction is flipped: false" : ". The other direction is flipped: true");
    }
    return error;
}

} // namespace spark3d::services::automation
