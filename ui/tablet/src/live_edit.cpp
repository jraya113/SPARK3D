#include "spark3d/ui/tablet/live_edit.hpp"

#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::tablet {

namespace {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

constexpr double kSmallest = 1.0e-4;
constexpr std::size_t kArrows = 3; // Before the turns of MoveBody

kernel::Vec3 Cross(const kernel::Vec3& a, const kernel::Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/// The middle of the drawn shapes, so that the arrow stands on them and not at the plane's origin.
kernel::Vec3 MiddleOf(const document::FeatureNode& sketch) {
    double low[2] = {0.0, 0.0};
    double high[2] = {0.0, 0.0};
    bool first = true;
    for (const auto& curve : sketch.sketch->curves) {
        if (curve.construction) {
            continue;
        }
        for (const auto& p : kernel::SampleCurve(document::GeometryOf(*sketch.sketch, curve))) {
            const double at[2] = {p.u, p.v};
            for (int i = 0; i < 2; ++i) {
                low[i] = first ? at[i] : std::min(low[i], at[i]);
                high[i] = first ? at[i] : std::max(high[i], at[i]);
            }
            first = false;
        }
    }
    const double u = 0.5 * (low[0] + high[0]);
    const double v = 0.5 * (low[1] + high[1]);
    const auto& [origin, n, x] = sketch.plane;
    const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    return {origin.x + u * x.x + v * y.x, origin.y + u * x.y + v * y.y, origin.z + u * x.z + v * y.z};
}

} // namespace

LiveEdit::LiveEdit(document::ICommandSession& session)
    : session_(session) {}

double LiveEdit::Value(std::size_t handle) const noexcept {
    return handle < values_.size() ? values_[handle] : 0.0;
}

bool LiveEdit::AllowsNegative() const noexcept {
    switch (kind_) {
    case EditKind::Extrude:
    case EditKind::OffsetFace:
    case EditKind::TiltFace:
    case EditKind::ExtrudeSketch:
    case EditKind::MoveBody:
        return true;
    default:
        return false;
    }
}

std::string LiveEdit::Start(EditKind kind, const EditTarget& target) {
    Finish();
    kind_ = kind;
    target_ = target;
    auto error = PlaceHandles();
    if (!error.empty()) {
        Finish();
        return error;
    }
    for (const auto& handle : handles_) {
        values_.push_back(RestValue(handle.unit));
    }
    return {};
}

std::string LiveEdit::PlaceHandles() {
    if (kind_ == EditKind::ExtrudeSketch) {
        const auto sketch = session_.GetFeature(target_.sketchId);
        if (!sketch || !sketch->sketch) {
            return "This sketch no longer exists.";
        }
        handles_ = {{MiddleOf(*sketch), sketch->plane.normal}};
        return {};
    }
    if (kind_ == EditKind::MoveBody || kind_ == EditKind::ScaleBody) {
        kernel::BoundingBox all;
        bool first = true;
        for (const auto& id : target_.bodyIds) {
            const auto box = session_.GetBodyBoundingBox(id);
            if (!box) {
                return "This body no longer exists.";
            }
            const auto& [low, high] = box.value;
            all.min = first ? low : kernel::Vec3{std::min(all.min.x, low.x), std::min(all.min.y, low.y), std::min(all.min.z, low.z)};
            all.max = first ? high : kernel::Vec3{std::max(all.max.x, high.x), std::max(all.max.y, high.y), std::max(all.max.z, high.z)};
            first = false;
        }
        if (first) {
            return "Select a body first.";
        }
        const kernel::Vec3 center{0.5 * (all.min.x + all.max.x), 0.5 * (all.min.y + all.max.y),
                                  0.5 * (all.min.z + all.max.z)};
        if (kind_ == EditKind::MoveBody) {
            using Unit = EditHandle::Unit;
            for (const Unit unit : {Unit::Length, Unit::Angle}) {
                for (const kernel::Vec3& axis : {kernel::Vec3{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}) {
                    handles_.push_back({center, axis, unit});
                }
            }
        } else {
            // The arrow stands on top of the body and goes up with it.
            const double half = std::max(0.5 * all.SizeZ(), kSmallest);
            handles_ = {{center, {0.0, 0.0, 1.0}, EditHandle::Unit::Factor, half}};
        }
        return {};
    }
    // The handle belongs to what was picked last.
    if (target_.subIds.empty()) {
        return "Select a face or an edge first.";
    }
    if (kind_ == EditKind::Fillet || kind_ == EditKind::Chamfer) {
        const auto edges = session_.ListEdges(target_.bodyId);
        const auto edge =
            std::find_if(edges.begin(), edges.end(), [&](const auto& e) { return e.id == target_.subIds.back(); });
        if (edge == edges.end()) {
            return "This edge no longer exists.";
        }
        const auto box = session_.GetBodyBoundingBox(target_.bodyId);
        const auto& at = edge->info.midpoint;
        kernel::Vec3 out{at.x - 0.5 * (box.value.min.x + box.value.max.x),
                         at.y - 0.5 * (box.value.min.y + box.value.max.y),
                         at.z - 0.5 * (box.value.min.z + box.value.max.z)};
        const double length = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
        handles_ = {{at, length > kSmallest ? kernel::Vec3{out.x / length, out.y / length, out.z / length}
                                            : kernel::Vec3{0.0, 0.0, 1.0}}};
        return {};
    }
    const auto faces = session_.ListFaces(target_.bodyId);
    const auto face =
        std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return f.id == target_.subIds.back(); });
    if (face == faces.end()) {
        return "This face no longer exists.";
    }
    if (kind_ == EditKind::TiltFace) {
        const auto plane = session_.GetFacePlane(target_.bodyId, face->id);
        if (!plane) {
            return "Only a flat face can be tilted.";
        }
        const auto& x = plane.value.xDir;
        for (const auto& axis : {x, Cross(plane.value.normal, x)}) {
            handles_.push_back({face->info.centroid, axis, EditHandle::Unit::Angle});
        }
        return {};
    }
    handles_ = {{face->info.centroid, face->info.normal}};
    if (kind_ == EditKind::Shell) {
        // The walls grow into the body.
        handles_.front().direction = {-face->info.normal.x, -face->info.normal.y, -face->info.normal.z};
    }
    return {};
}

std::vector<FeatureNode> LiveEdit::MoveSteps(const std::string& bodyId) const {
    FeatureNode move;
    move.type = FeatureType::MoveBody;
    move.name = "Move Body";
    move.targetBodyId = bodyId;
    std::vector<FeatureNode> steps;
    for (const std::size_t handle : turns_) {
        if (std::abs(values_[handle]) >= kSmallest) {
            steps.push_back(move);
            steps.back().origin = handles_[handle].base;
            steps.back().parameters = {{param::kAxis, static_cast<double>(handle - kArrows)},
                                       {param::kAngleDeg, values_[handle]}};
        }
    }
    if (std::hypot(values_[0], values_[1], values_[2]) >= kSmallest) {
        // Turning and moving fit into one step, so that the history stays short.
        if (steps.empty()) {
            steps.push_back(move);
        }
        steps.back().parameters[param::kDx] = values_[0];
        steps.back().parameters[param::kDy] = values_[1];
        steps.back().parameters[param::kDz] = values_[2];
    }
    return steps;
}

std::vector<FeatureNode> LiveEdit::TiltSteps() const {
    std::vector<FeatureNode> steps;
    for (std::size_t i = 0; i < values_.size(); ++i) {
        if (std::abs(values_[i]) < kSmallest) {
            continue;
        }
        FeatureNode f;
        f.type = FeatureType::RotateFace;
        f.name = "Tilt Face";
        f.targetBodyId = target_.bodyId;
        f.targetFaceId = target_.subIds.back();
        f.origin = handles_[i].base;
        f.direction = handles_[i].direction;
        if (i == 1) {
            // The first tilt has taken the second axis along.
            const double angle = values_[0] * std::numbers::pi / 180.0;
            const auto& y = handles_[1].direction;
            const auto up = Cross(handles_[0].direction, y);
            f.direction = {std::cos(angle) * y.x + std::sin(angle) * up.x, std::cos(angle) * y.y + std::sin(angle) * up.y,
                           std::cos(angle) * y.z + std::sin(angle) * up.z};
        }
        f.parameters[param::kAngleDeg] = values_[i];
        steps.push_back(std::move(f));
    }
    return steps;
}

document::CommandResult LiveEdit::Apply() {
    const auto& [body, subs, sketchId, bodyIds] = target_;
    const double value = values_.front();
    std::vector<FeatureNode> steps;
    switch (kind_) {
    case EditKind::Extrude:
        for (const auto& face : subs) {
            FeatureNode f;
            f.type = FeatureType::PushPullFace;
            f.targetBodyId = body;
            f.targetFaceId = face;
            f.parameters[param::kOffset] = value;
            steps.push_back(std::move(f));
        }
        return session_.AddFeatures(steps);
    case EditKind::OffsetFace:
        for (const auto& face : subs) {
            FeatureNode f;
            f.type = FeatureType::OffsetFace;
            f.targetBodyId = body;
            f.targetFaceId = face;
            f.parameters[param::kOffset] = value;
            steps.push_back(std::move(f));
        }
        return session_.AddFeatures(steps);
    case EditKind::TiltFace:
        return session_.AddFeatures(TiltSteps());
    case EditKind::MoveBody:
        for (const auto& id : bodyIds) {
            for (auto& step : MoveSteps(id)) {
                steps.push_back(std::move(step));
            }
        }
        return session_.AddFeatures(steps);
    case EditKind::ScaleBody:
        for (const auto& id : bodyIds) {
            FeatureNode f;
            f.type = FeatureType::ScaleBody;
            f.name = "Scale";
            f.targetBodyId = id;
            f.origin = handles_.front().base;
            f.parameters[param::kFactor] = value;
            steps.push_back(std::move(f));
        }
        return session_.AddFeatures(steps);
    case EditKind::Shell:
        // Negative: the walls grow inward, so the outer size stays the same.
        return session_.ShellBody(body, subs, -value);
    case EditKind::Fillet:
        return session_.FilletEdges(body, subs, value);
    case EditKind::Chamfer:
        return session_.ChamferEdges(body, subs, value);
    case EditKind::ExtrudeSketch: {
        const auto sketch = session_.GetFeature(sketchId);
        if (!sketch) {
            return document::CommandResult::Failure("Extrude", "This sketch no longer exists.");
        }
        FeatureNode f;
        f.type = FeatureType::ExtrudeSketch;
        f.name = "Extrude";
        f.referenceFeatureId = sketchId;
        const auto side = value > 0.0 ? document::ExtrudeSide::AlongNormal : document::ExtrudeSide::AgainstNormal;
        f.parameters = {{param::kDistance, std::abs(value)}, {param::kSide, static_cast<double>(side)}};
        if (!sketch->targetBodyId.empty()) {
            // Out of the face adds to the body it lies on, into the face cuts it.
            f.targetBodyId = sketch->targetBodyId;
            f.booleanOp = value > 0.0 ? kernel::BooleanOp::Fuse : kernel::BooleanOp::Cut;
        }
        return session_.AddFeature(f);
    }
    case EditKind::None:
        break;
    }
    return document::CommandResult::Failure("Edit", "There is nothing to change.");
}

void LiveEdit::TakeBack() {
    if (applied_ && session_.ContentId() == appliedContent_) {
        session_.Undo();
    }
    applied_ = false;
}

std::string LiveEdit::SetValue(double value, std::size_t handle) {
    if (!Active() || handle >= values_.size()) {
        return {};
    }
    if (kind_ == EditKind::ScaleBody) {
        value = std::max(value, 0.01);
    } else if (!AllowsNegative()) {
        value = std::max(value, 0.0);
    }
    if (value == values_[handle]) {
        return {};
    }
    if (handles_[handle].unit == EditHandle::Unit::Angle &&
        std::find(turns_.begin(), turns_.end(), handle) == turns_.end()) {
        turns_.push_back(handle);
    }
    const double before = values_[handle];
    const auto show = [&](double wanted) -> std::string {
        TakeBack();
        values_[handle] = wanted;
        bool atRest = true;
        for (std::size_t i = 0; i < values_.size(); ++i) {
            const double rest = RestValue(handles_[i].unit);
            if (std::abs(values_[i] - rest) < kSmallest) {
                values_[i] = rest;
            } else {
                atRest = false;
            }
        }
        if (atRest) {
            return {};
        }
        const auto result = Apply();
        if (!result.ok) {
            return result.error;
        }
        applied_ = true;
        appliedContent_ = session_.ContentId();
        return {};
    };
    auto error = show(value);
    if (!error.empty()) {
        static_cast<void>(show(before)); // It worked a moment ago.
    }
    return error;
}

bool LiveEdit::Finish() {
    const bool changed = applied_;
    applied_ = false;
    handles_.clear();
    values_.clear();
    turns_.clear();
    kind_ = EditKind::None;
    return changed;
}

void LiveEdit::Cancel() {
    TakeBack();
    Finish();
}

} // namespace spark3d::ui::tablet
