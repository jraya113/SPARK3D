#include "weld_features.hpp"

#include "feature_support.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "spark3d/kernel/weld_others.hpp"

#include <algorithm>

namespace spark3d::document {

namespace {

using namespace support;
using kernel::GrooveWeld;
using kernel::WeldFaces;

bool IsOn(const FeatureNode& f, const char* name, bool fallback = false) {
    return GetInt(f, name, fallback ? 1 : 0) != 0;
}

kernel::WeldSpans SpansOf(const FeatureNode& f) {
    return {Get(f, param::kPieceLength, 0.0), Get(f, param::kPitch, 0.0), GetInt(f, param::kCount, 0), IsOn(f, param::kStaggered)};
}

kernel::Result<GrooveWeld> OnlyBead(kernel::Result<kernel::WeldBead> bead) {
    using Out = kernel::Result<GrooveWeld>;
    if (!bead) {
        return Out::Failure(std::move(bead.error));
    }
    GrooveWeld out;
    out.bead = std::move(bead.value);
    return Out::Success(std::move(out));
}

kernel::Result<GrooveWeld> Fillet(const FeatureNode& f, const WeldFaces& first, const WeldFaces& second) {
    kernel::FilletBead bead;
    bead.firstLeg = Get(f, param::kLeg, 6.0);
    bead.secondLeg = Get(f, param::kLeg2, 0.0);
    bead.isThroat = IsOn(f, param::kThroat);
    bead.bulge = Get(f, param::kBulge, 0.0);
    bead.corner = IsOn(f, param::kCorner) ? kernel::WeldCorner::Round : kernel::WeldCorner::Miter;
    bead.mostGap = Get(f, param::kMostGap, 2.0);
    bead.allAround = IsOn(f, param::kAllAround);
    bead.bothSides = IsOn(f, param::kBothSides);
    bead.spans = SpansOf(f);
    return OnlyBead(kernel::MakeFilletBead(first, second, bead));
}

kernel::Result<GrooveWeld> Groove(const FeatureNode& f, WeldKind kind, const WeldFaces& first, const WeldFaces& second) {
    kernel::GrooveBead bead;
    bead.shape = static_cast<kernel::GrooveShape>(static_cast<int>(kind) - static_cast<int>(WeldKind::Square));
    bead.depth = Get(f, param::kDepth, 0.0);
    bead.angleDegrees = Get(f, param::kAngleDeg, 60.0);
    bead.rootGap = Get(f, param::kRootGap, 2.0);
    bead.rootFace = Get(f, param::kRootFace, 0.0);
    bead.rootRadius = Get(f, param::kRootRadius, 6.0);
    bead.bulge = Get(f, param::kBulge, 0.0);
    bead.cutsParts = IsOn(f, param::kCutsParts, true);
    bead.bothSides = IsOn(f, param::kBothSides);
    bead.allAround = IsOn(f, param::kAllAround);
    bead.mostGap = std::max(Get(f, param::kMostGap, 5.0), bead.rootGap);
    bead.spans = SpansOf(f);
    return kernel::MakeGrooveBead(first, second, bead);
}

kernel::Result<GrooveWeld> Cap(const FeatureNode& f, const WeldFaces& first, const WeldFaces& second) {
    kernel::CapBead bead;
    bead.width = Get(f, param::kWidth, 8.0);
    bead.height = Get(f, param::kHeight, 2.0);
    bead.mostGap = Get(f, param::kMostGap, 2.0);
    bead.allAround = IsOn(f, param::kAllAround);
    bead.spans = SpansOf(f);
    return OnlyBead(kernel::MakeCapBead(first, second, bead));
}

kernel::Result<GrooveWeld> Layer(const FeatureNode& f, const WeldFaces& first) {
    using Out = kernel::Result<GrooveWeld>;
    const double thickness = Get(f, param::kThickness, 3.0);
    if (thickness <= 0.0 || first.faces.empty()) {
        return Out::Failure(first.faces.empty() ? "Select a face first" : "The thickness must be larger than 0");
    }
    auto layer = kernel::ThickenFaces(first.body, first.faces, thickness, false);
    if (!layer) {
        return Out::Failure(std::move(layer.error));
    }
    GrooveWeld out;
    out.bead.shape = std::move(layer.value);
    return Out::Success(std::move(out));
}

kernel::Result<GrooveWeld> Fused(const FeatureNode& f, WeldKind kind, const WeldFaces& first, const WeldFaces& second, const FeatureNode* sketch) {
    if (!sketch || !sketch->sketch) {
        return kernel::Result<GrooveWeld>::Failure(SketchMissing(f.referenceFeatureId));
    }
    kernel::FusedBead bead;
    bead.through = sketch->plane.normal;
    bead.width = Get(f, param::kWidth, 6.0);
    bead.depth = Get(f, param::kDepth, 0.0);
    bead.mostGap = Get(f, param::kMostGap, 0.5);
    if (kind == WeldKind::Spot) {
        for (const auto& place : MarkedPlaces(*sketch->sketch)) {
            bead.spots.push_back(InSpace(sketch->plane, place));
        }
    } else {
        for (const auto& curve : ProfileOf(*sketch->sketch)) {
            if (curve.kind != kernel::SketchCurveKind::Line) {
                return kernel::Result<GrooveWeld>::Failure("A seam weld follows straight lines only");
            }
            bead.lines.push_back({InSpace(sketch->plane, curve.points.at(0)), InSpace(sketch->plane, curve.points.at(1))});
        }
    }
    return kernel::MakeFusedBead(first.body, second.body, bead);
}

kernel::Result<WeldFaces> FacesFor(const FeatureContext& context, const std::string& bodyId, const std::vector<std::string>& faceIds) {
    using Out = kernel::Result<WeldFaces>;
    const BodyView body = context.findBody(bodyId);
    if (!body.shape) {
        return Out::Failure(BodyMissing(bodyId));
    }
    WeldFaces out{*body.shape, {}};
    for (const auto& id : faceIds) {
        const auto* face = FindFace(body, id);
        if (!face) {
            return Out::Failure(FaceMissing(id));
        }
        out.faces.push_back(face->currentIndex);
    }
    return Out::Success(std::move(out));
}

} // namespace

kernel::Result<GrooveWeld> MakeWeld(const FeatureNode& f, const WeldFaces& first, const WeldFaces& second, const FeatureNode* sketch) {
    const auto kind = static_cast<WeldKind>(GetInt(f, param::kKind, 0));
    switch (kind) {
    case WeldKind::Fillet: return Fillet(f, first, second);
    case WeldKind::Square:
    case WeldKind::V:
    case WeldKind::Bevel:
    case WeldKind::U:
    case WeldKind::J: return Groove(f, kind, first, second);
    case WeldKind::FlareV:
    case WeldKind::FlareBevel:
        return OnlyBead(kernel::MakeFlareBead(first, second, Get(f, param::kDepth, 0.0), Get(f, param::kMostGap, 0.5), IsOn(f, param::kBothSides)));
    case WeldKind::Plug: return OnlyBead(kernel::MakePlugBead(first, second, Get(f, param::kDepth, 0.0), Get(f, param::kMostGap, 2.0)));
    case WeldKind::Spot:
    case WeldKind::Seam: return Fused(f, kind, first, second, sketch);
    case WeldKind::Back:
    case WeldKind::Edge: return Cap(f, first, second);
    case WeldKind::Surfacing: return Layer(f, first);
    }
    return kernel::Result<GrooveWeld>::Failure("Unknown kind of weld");
}

kernel::Result<FeatureOutcome> EvaluateWeld(const FeatureNode& f, const FeatureContext& context) {
    const auto first = FacesFor(context, f.targetBodyId, f.targetFaceIds);
    if (!first) {
        return Fail(first.error);
    }
    WeldFaces second;
    if (!f.toolBodyId.empty()) {
        const auto found = FacesFor(context, f.toolBodyId, f.toolFaceId.empty() ? std::vector<std::string>() : std::vector{f.toolFaceId});
        if (!found) {
            return Fail(found.error);
        }
        second = found.value;
    }
    auto made = MakeWeld(f, first.value, second, FindReference(f, context, FeatureType::Sketch));
    if (!made) {
        return Fail(std::move(made.error));
    }
    FeatureOutcome outcome;
    outcome.shape = std::move(made.value.bead.shape);
    if (!made.value.first.IsNull()) {
        outcome.others.push_back({f.targetBodyId, {}, std::move(made.value.first), std::move(made.value.firstHistory)});
    }
    if (!made.value.second.IsNull()) {
        outcome.others.push_back({f.toolBodyId, {}, std::move(made.value.second), std::move(made.value.secondHistory)});
    }
    return Outcome::Success(std::move(outcome));
}

} // namespace spark3d::document
