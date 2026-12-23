// Lattices inside a body, patterns that change in size over a face, and shapes between faces.
#include "lightweight_features.hpp"

#include "feature_support.hpp"
#include "spark3d/connect/connect_faces.hpp"
#include "spark3d/document/lightweight.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/space_curves.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::document {

using namespace support;

namespace {

/// The parameter as one of `count` choices, which start at 0.
template <typename Choice>
std::optional<Choice> ChoiceOf(const FeatureNode& f, const char* name, Choice fallback, int count) {
    const int value = GetInt(f, name, static_cast<int>(fallback));
    return value >= 0 && value < count ? std::optional(static_cast<Choice>(value)) : std::nullopt;
}

bool IsOn(const FeatureNode& f, const char* name, bool fallback = false) { return Get(f, name, fallback ? 1.0 : 0.0) != 0.0; }

/// The triangles of some faces of a body.
kernel::Result<kernel::Triangles> MeshOfFaces(const Shape& body, const std::vector<int>& faces) {
    const auto shape = kernel::FacesOf(body, faces);
    return shape ? kernel::MeshFromShape(shape.value) : kernel::Result<kernel::Triangles>::Failure(shape.error);
}

Outcome FillBody(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto lattice = LatticeOf(f);
    if (!lattice) {
        return Fail(lattice.error);
    }
    const bool isMesh = kernel::IsMesh(*body.shape);
    if (!isMesh && SolidCount(*body.shape) == 0) {
        return Fail("Select a solid or a closed mesh. A surface has no inside to fill");
    }
    // The last ones of the faces stay without a skin, and the others are those with the other share.
    std::vector<int> faces;
    for (const auto& id : f.targetFaceIds) {
        const auto* face = isMesh ? nullptr : FindFace(body, id);
        if (!face) {
            return Fail(isMesh ? "A mesh has no faces to select. Take the whole surface" : FaceMissing(id));
        }
        faces.push_back(static_cast<int>(face - body.faces->data()));
    }
    const auto open = static_cast<std::size_t>(std::clamp(GetInt(f, param::kOpenFaces, 0), 0, static_cast<int>(faces.size())));
    const std::vector<int> openFaces(faces.end() - static_cast<std::ptrdiff_t>(open), faces.end());
    faces.resize(faces.size() - open);

    meshedit::LatticeFaces parts;
    if (lattice.value.spread == meshedit::LatticeSpread::NearFaces && !faces.empty()) {
        auto nearby = MeshOfFaces(*body.shape, faces);
        if (!nearby) {
            return Fail(nearby.error);
        }
        parts.nearby = std::move(nearby.value);
    }
    if (lattice.value.skin > 0.0 && !openFaces.empty()) {
        std::vector<int> covered;
        for (int i = 0; i < static_cast<int>(body.faces->size()); ++i) {
            if (std::find(openFaces.begin(), openFaces.end(), i) == openFaces.end()) {
                covered.push_back(i);
            }
        }
        if (covered.empty()) {
            return Fail("Every face is open, so there is no skin. Leave out some of them, or enter a skin of 0");
        }
        auto skin = MeshOfFaces(*body.shape, covered);
        if (!skin) {
            return Fail(skin.error);
        }
        parts.covered = std::move(skin.value);
    }
    const auto solid = kernel::MeshFromShape(*body.shape);
    if (!solid) {
        return Fail(solid.error);
    }
    const auto made = meshedit::FillWithLattice(solid.value, lattice.value, parts);
    return made ? Done(kernel::MakeMeshShape(made.value)) : Fail(made.error);
}

Outcome SpreadOverFace(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
    if (!target.face) {
        return Fail(target.error);
    }
    const auto pattern = FacePatternOf(f);
    if (!pattern) {
        return Fail(pattern.error);
    }
    const auto made =
        kernel::MakeFacePattern(*target.body.shape, static_cast<int>(target.face - target.body.faces->data()), pattern.value);
    if (!made || pattern.value.result != kernel::PatternResult::Separate) {
        return Done(made);
    }
    FeatureOutcome outcome; // The body with the face stays as it is.
    outcome.others.push_back({f.id + "_objects", f.name, made.value, std::nullopt});
    return Outcome::Success(std::move(outcome));
}

Outcome JoinFaces(const FeatureNode& f, const FeatureContext& context) {
    connect::ConnectSpec spec;
    const auto style = ChoiceOf(f, param::kKind, connect::ConnectStyle::SmoothArms, connect::kConnectStyles);
    if (!style) {
        return Fail("Unknown shape between faces");
    }
    spec.style = *style;
    spec.amount = Get(f, param::kShare, 0.5);
    spec.clearance = Get(f, param::kClearance, 2.0);
    std::vector<connect::FaceToConnect> faces;
    for (const auto& id : f.targetFaceIds) {
        const std::string bodyId = BodyOfItem(id);
        const BodyView body = context.findBody(bodyId);
        const auto* face = body.shape ? FindFace(body, id) : nullptr;
        if (!face) {
            return Fail(body.shape ? FaceMissing(id) : BodyMissing(bodyId));
        }
        if (std::find(f.toolBodyIds.begin(), f.toolBodyIds.end(), bodyId) != f.toolBodyIds.end()) {
            return Fail("A body with one of the faces cannot be one to avoid as well");
        }
        faces.push_back({*body.shape, static_cast<int>(face - body.faces->data())});
    }
    std::vector<Shape> avoid;
    for (const auto& id : f.toolBodyIds) {
        const BodyView body = context.findBody(id);
        if (!body.shape) {
            return Fail(BodyMissing(id));
        }
        avoid.push_back(*body.shape);
    }
    return Done(connect::ConnectFaces(faces, avoid, spec));
}

} // namespace

kernel::Result<meshedit::Lattice> LatticeOf(const FeatureNode& f) {
    using Out = kernel::Result<meshedit::Lattice>;
    meshedit::Lattice lattice;
    const auto cell = ChoiceOf(f, param::kKind, lattice.cell, meshedit::kLatticeCells);
    const auto spread = ChoiceOf(f, param::kSpread, lattice.spread, static_cast<int>(meshedit::LatticeSpread::NearFaces) + 1);
    if (!cell || !spread) {
        return Out::Failure("Unknown kind of lattice");
    }
    lattice.cell = *cell;
    lattice.spread = *spread;
    lattice.size.x = Get(f, param::kWidth, 10.0);
    lattice.size.y = Get(f, param::kLength, lattice.size.x);
    lattice.size.z = Get(f, param::kHeight, lattice.size.x);
    lattice.shift = {Get(f, param::kOffsetU, 0.0), Get(f, param::kOffsetV, 0.0), Get(f, param::kOffset, 0.0)};
    lattice.turnDeg = AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z))) * Get(f, param::kTurnDeg, 0.0);
    lattice.solidity = Get(f, param::kShare, 0.3);
    lattice.endSolidity = Get(f, param::kShare2, 0.5);
    lattice.direction = AxisDirection(GetInt(f, param::kAxis2, static_cast<int>(StandardAxis::Z))) * (IsOn(f, param::kFlipped) ? -1.0 : 1.0);
    lattice.blend = Get(f, param::kDistance, 10.0);
    lattice.skin = Get(f, param::kThickness, 0.0);
    lattice.detail = Get(f, param::kDetail, 0.5);
    return Out::Success(lattice);
}

kernel::Result<kernel::FacePattern> FacePatternOf(const FeatureNode& f) {
    using Out = kernel::Result<kernel::FacePattern>;
    kernel::FacePattern pattern;
    const auto object = ChoiceOf(f, param::kKind, pattern.object, static_cast<int>(kernel::PatternObject::Cone) + 1);
    const auto layout = ChoiceOf(f, param::kPattern, pattern.layout, static_cast<int>(kernel::PatternLayout::Spokes) + 1);
    const auto growth = ChoiceOf(f, param::kGrowth, pattern.growth, static_cast<int>(kernel::PatternGrowth::Outward) + 1);
    const auto result = ChoiceOf(f, param::kMakes, pattern.result, static_cast<int>(kernel::PatternResult::Separate) + 1);
    if (!object || !layout || !growth || !result) {
        return Out::Failure("Unknown kind of pattern");
    }
    pattern.object = *object;
    pattern.layout = *layout;
    pattern.growth = *growth;
    pattern.result = *result;
    pattern.startSize = Get(f, param::kDiameter, 2.0);
    pattern.endSize = Get(f, param::kDiameterEnd, pattern.startSize);
    pattern.spread = Get(f, param::kSpread, 1.0);
    pattern.spacing = Get(f, param::kSpacing, 5.0);
    pattern.rowSpacing = Get(f, param::kRowGap, 0.0);
    pattern.spokes = GetInt(f, param::kCount, 12);
    pattern.turnDeg = Get(f, param::kAngleDeg, 0.0);
    pattern.height = Get(f, param::kDepth, 1.0);
    pattern.margin = Get(f, param::kMargin, 1.0);
    pattern.whole = !IsOn(f, param::kCutObjects);
    pattern.parallel = IsOn(f, param::kParallel);
    pattern.shiftU = Get(f, param::kOffsetU, 0.0);
    pattern.shiftV = Get(f, param::kOffsetV, 0.0);
    return Out::Success(pattern);
}

kernel::Result<FeatureOutcome> EvaluateLightweight(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::Lattice: return FillBody(f, context);
    case FeatureType::FacePattern: return SpreadOverFace(f, context);
    case FeatureType::ConnectFaces: return JoinFaces(f, context);
    default: return Fail("Not a lattice, pattern or shape between faces");
    }
}

} // namespace spark3d::document
