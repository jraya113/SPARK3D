#include "spark3d/document/press_pull.hpp"

#include "feature_support.hpp"
#include "spark3d/document/face_edits.hpp"
#include "spark3d/document/related_parts.hpp"
#include "spark3d/kernel/face_travel.hpp"
#include "spark3d/kernel/related_items.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <memory>
#include <vector>

namespace spark3d::document {

using namespace support;

namespace {

constexpr int kMostDimensions = 40; // Of a sketch that are tried
constexpr int kMostFaces = 400;     // Of a body whose change is shown in color
constexpr double kLeastValue = 1.0e-3;

struct Candidate {
    std::string featureId;
    std::string parameter;
    double value = 0.0;
    bool isSigned = false;
};

/// What a changed value does to the faces of the body.
struct Effect {
    double travel = 0.0; // Of the pulled face
    int others = 0;      // Flat faces that move as well
};

/// `value` for a formula, without an exponent.
std::string Text(double value) {
    char digits[40];
    const auto end = std::to_chars(digits, digits + sizeof digits, std::round(value * 1.0e6) / 1.0e6, std::chars_format::fixed);
    return {digits, end.ptr};
}

/// The formula of a value, or nothing when it is only a number.
std::string FormulaOf(const FeatureNode& f, std::string_view parameter) {
    if (!parameter.starts_with(kDimensionPrefix)) {
        const auto formula = f.formulas.find(std::string(parameter));
        return formula == f.formulas.end() ? std::string() : formula->second;
    }
    parameter.remove_prefix(std::string_view(kDimensionPrefix).size());
    if (f.sketch) {
        for (const auto& c : f.sketch->constraints) {
            if (std::to_string(c.id) == parameter) {
                return c.formula;
            }
        }
    }
    return {};
}

/// Changes a value of a feature from `value` by `change`.
CommandResult Change(ICommandSession& session, const std::string& featureId, const std::string& parameter, double value, double change) {
    const auto feature = session.GetFeature(featureId);
    if (!feature) {
        return CommandResult::Failure("PullFace", "The feature that this face belongs to is gone", false);
    }
    const std::string formula = FormulaOf(*feature, parameter);
    ParameterChange all;
    all.links.push_back({featureId, parameter,
                         formula.empty() ? Text(value + change) : "(" + formula + ")" + (change < 0.0 ? " - " : " + ") + Text(std::abs(change))});
    return session.ChangeParameters(all);
}

/// Each feature that moved the face after it was made is the one to pull again.
std::optional<FeatureNode> LastMover(const ICommandSession& session, std::string_view bodyId, std::string_view faceId) {
    const auto features = session.ListFeatures();
    const auto found = std::find_if(features.rbegin(), features.rend(), [&](const FeatureNode& f) {
        const bool moves = f.type == FeatureType::EditFaces || f.type == FeatureType::PushPullFace || f.type == FeatureType::OffsetFace ||
                           f.type == FeatureType::MoveFace || f.type == FeatureType::RotateFace;
        return moves && IsActive(f) && f.targetBodyId == bodyId &&
               (f.targetFaceId == faceId || std::ranges::find(f.targetFaceIds, faceId) != f.targetFaceIds.end());
    });
    return found == features.rend() ? std::nullopt : std::optional(*found);
}

/// The lengths of a feature that can move a face of it alone.
std::vector<const char*> LengthsOf(const FeatureNode& f) {
    switch (f.type) {
    case FeatureType::Box: return {param::kDx, param::kDy, param::kDz};
    case FeatureType::Cylinder:
    case FeatureType::Sphere:
    case FeatureType::ExtrudeRect:
    case FeatureType::ExtrudeCircle:
    case FeatureType::ExtrudePolygon: return {param::kDistance, param::kHeight, param::kWidth, param::kRadius};
    case FeatureType::ExtrudeSketch:
        if (GetInt(f, param::kExtent, 0) != static_cast<int>(ExtrudeExtent::Distance)) {
            return {};
        }
        return {param::kDistance, param::kDistance2};
    case FeatureType::CutParts: return {param::kDistance};
    case FeatureType::Hole:
        // The size of a thread or a screw comes from its standard.
        if (GetInt(f, param::kTapped, 0) != 0 || Get(f, param::kScrew, 0.0) != 0.0) {
            return {param::kDepth};
        }
        return {param::kDiameter, param::kDepth, param::kHeadDiameter, param::kHeadDepth};
    case FeatureType::Fillet: return {param::kRadius};
    case FeatureType::Chamfer: return {param::kDistance};
    case FeatureType::EditFaces: return {GetInt(f, param::kKind, 0) == static_cast<int>(FaceEdit::Diameter) ? param::kDiameter : param::kOffset};
    case FeatureType::PushPullFace:
    case FeatureType::OffsetFace: return {param::kOffset};
    default: return {};
    }
}

std::vector<Candidate> CandidatesOf(const ICommandSession& session, const FeatureNode& f) {
    std::vector<Candidate> out;
    for (const char* name : LengthsOf(f)) {
        const auto it = f.parameters.find(name);
        const bool isOffset = std::string_view(name) == param::kOffset;
        if (it != f.parameters.end() && (isOffset || it->second > kLeastValue)) {
            out.push_back({f.id, name, it->second, isOffset});
        }
    }
    const bool isDrawn = f.type == FeatureType::ExtrudeSketch || f.type == FeatureType::RevolveSketch || f.type == FeatureType::CutParts;
    const auto sketch = isDrawn ? session.GetFeature(f.referenceFeatureId) : std::nullopt;
    if (sketch && sketch->sketch && !IsDerived(*sketch)) {
        int count = 0;
        for (const auto& c : sketch->sketch->constraints) {
            if (IsDimension(c.kind) && c.kind != SketchConstraintKind::Angle && !c.driven && c.value > kLeastValue && ++count <= kMostDimensions) {
                out.push_back({sketch->id, kDimensionPrefix + std::to_string(c.id), c.value, false});
            }
        }
    }
    return out;
}

/// The document as it was right after a feature, so that trying a value is quick.
std::unique_ptr<ICommandSession> UpTo(const ICommandSession& session, std::string_view featureId) {
    auto copy = session.Copy();
    const auto features = copy->ListFeatures();
    const auto at = std::ranges::find(features, featureId, &FeatureNode::id);
    if (at == features.end()) {
        return nullptr;
    }
    const auto next = std::next(at);
    if (next != features.end() && !next->rolledBack && !copy->MoveEndOfPart(next->id).ok) {
        return nullptr;
    }
    return copy;
}

class Trial {
public:
    Trial(const ICommandSession& session, std::string_view bodyId, std::string_view faceId, bool isRounding)
        : session_(session), bodyId_(bodyId), faceId_(faceId), faces_(session.ListFaces(bodyId)) {
        const auto shape = session.GetBodyShape(bodyId);
        const auto index = session.ResolveFaceIndex(bodyId, faceId);
        if (!shape || !index) {
            return;
        }
        // Only the middle of a rounded edge goes as far as the arrow.
        for (const int rows : isRounding ? std::vector{1} : std::vector{3, 9}) {
            places_ = KernelAdapter::SampleFace(shape.value, *index, rows);
            if (!places_.empty()) {
                break;
            }
        }
    }

    [[nodiscard]] std::optional<Effect> Of(const Candidate& candidate, double change) const {
        if (places_.empty()) {
            return std::nullopt;
        }
        const auto copy = session_.Copy();
        if (!Change(*copy, candidate.featureId, candidate.parameter, candidate.value, change).ok) {
            return std::nullopt;
        }
        const auto shape = copy->GetBodyShape(bodyId_);
        const auto index = copy->ResolveFaceIndex(bodyId_, faceId_);
        const auto travels = shape && index ? kernel::DistancesToSurface(shape.value, *index, places_) : std::vector<std::optional<double>>{};
        const double near = 1.0e-3 * std::abs(change);
        if (travels.empty() || !travels.front() || std::abs(*travels.front()) < near) {
            return std::nullopt;
        }
        Effect out{*travels.front(), 0};
        // A face that turns, or a hole that goes somewhere else, does not follow the arrow.
        if (!std::ranges::all_of(travels, [&](const auto& t) { return t && std::abs(*t - out.travel) < near; })) {
            return std::nullopt;
        }
        const Vec3 shift = places_.front().normal * out.travel;
        const auto after = copy->ListFaces(bodyId_);
        for (const auto& face : faces_) {
            const auto now = std::ranges::find(after, face.id, &FaceRef::id);
            if (face.id == faceId_ || now == after.end() || face.info.surfaceType != kernel::FaceSurfaceType::Plane) {
                continue;
            }
            const double moved = Dot(now->info.centroid - face.info.centroid, face.info.normal);
            if (std::abs(moved) < near) {
                continue;
            }
            ++out.others;
            if (std::abs(Dot(face.info.normal, places_.front().normal) + 1.0) < 1.0e-6 && std::abs(moved - Dot(shift, face.info.normal)) < near) {
                return std::nullopt; // The opposite side goes along, so this only shifts the shape.
            }
        }
        return out;
    }

private:
    const ICommandSession& session_;
    std::string bodyId_;
    std::string faceId_;
    std::vector<FaceRef> faces_;
    std::vector<kernel::SurfacePlace> places_;
};

} // namespace

std::optional<PullTarget> FindPullTarget(const ICommandSession& session, std::string_view bodyId, std::string_view faceId) {
    auto maker = LastMover(session, bodyId, faceId);
    if (!maker) {
        maker = session.GetFeature(MakerOf(session, bodyId, faceId));
    }
    if (!maker || !IsActive(*maker)) {
        return std::nullopt;
    }
    const auto candidates = CandidatesOf(session, *maker);
    const auto then = candidates.empty() ? nullptr : UpTo(session, maker->id);
    if (!then) {
        return std::nullopt;
    }
    const Trial trial(*then, bodyId, faceId, maker->type == FeatureType::Fillet);
    std::optional<PullTarget> best;
    Effect least{};
    for (const auto& candidate : candidates) {
        double change = std::clamp(0.01 * std::abs(candidate.value), 0.01, 0.5);
        auto effect = trial.Of(candidate, change);
        if (!effect) {
            change = -change;
            effect = candidate.value + change > kLeastValue ? trial.Of(candidate, change) : std::nullopt;
        }
        if (effect && (!best || effect->others < least.others)) {
            least = *effect;
            best = PullTarget{std::string(bodyId), candidate.featureId, candidate.parameter, candidate.value, effect->travel / change, candidate.isSigned};
        }
        if (best && least.others == 0) {
            break;
        }
    }
    return best;
}

CommandResult PullFace(ICommandSession& session, const PullTarget& target, double pull) {
    if (!target.isSigned && target.ValueAfter(pull) < kLeastValue) {
        return CommandResult::Failure("PullFace", "The face cannot go that far. Nothing would be left of this size", false);
    }
    return Change(session, target.featureId, target.parameter, target.value, pull / target.rate);
}

kernel::Result<FeaturePreview> PreviewPull(const ICommandSession& session, const PullTarget& target, double pull) {
    using Out = kernel::Result<FeaturePreview>;
    const auto copy = session.Copy();
    if (const auto done = PullFace(*copy, target, pull); !done.ok) {
        return Out::Failure(done.error);
    }
    FeaturePreview preview;
    preview.type = FeatureType::EditFaces;
    bool allKnown = true;
    for (const auto& body : copy->ListBodies()) {
        const auto after = copy->GetBodyShape(body.id);
        const auto before = session.GetBodyShape(body.id);
        if (!after || (before && kernel::IsSameShape(before.value, after.value))) {
            continue;
        }
        preview.bodies.push_back({body.id, after.value});
        const auto change = before && body.faceCount <= kMostFaces ? kernel::ChangeBetween(before.value, after.value)
                                                                   : kernel::Result<kernel::ShapeChange>::Failure("Not known");
        allKnown = allKnown && change.ok;
        if (change && change.value.added) {
            preview.changes.push_back({kernel::BooleanOp::Fuse, change.value.added});
        }
        if (change && change.value.removed) {
            preview.changes.push_back({kernel::BooleanOp::Cut, change.value.removed});
        }
    }
    if (!allKnown) {
        preview.changes.clear();
    }
    for (const auto& body : session.ListBodies()) {
        if (!copy->GetBodyShape(body.id)) {
            preview.removedBodyIds.push_back(body.id);
        }
    }
    return Out::Success(std::move(preview));
}

} // namespace spark3d::document
