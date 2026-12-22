#include "spark3d/ui/tablet/live_edit.hpp"

#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::ui::tablet {

namespace {

constexpr double kSmallest = 1.0e-4;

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

bool LiveEdit::AllowsNegative() const noexcept {
    return kind_ == EditKind::Extrude || kind_ == EditKind::OffsetFace || kind_ == EditKind::ExtrudeSketch;
}

std::string LiveEdit::Start(EditKind kind, const EditTarget& target) {
    Finish();
    kind_ = kind;
    target_ = target;
    auto error = PlaceHandle();
    if (!error.empty()) {
        kind_ = EditKind::None;
    }
    return error;
}

std::string LiveEdit::PlaceHandle() {
    if (kind_ == EditKind::ExtrudeSketch) {
        const auto sketch = session_.GetFeature(target_.sketchId);
        if (!sketch || !sketch->sketch) {
            return "This sketch no longer exists.";
        }
        handle_ = {MiddleOf(*sketch), sketch->plane.normal};
        return {};
    }
    if (kind_ == EditKind::Fillet || kind_ == EditKind::Chamfer) {
        const auto edges = session_.ListEdges(target_.bodyId);
        const auto edge = std::find_if(edges.begin(), edges.end(), [&](const auto& e) { return e.id == target_.subId; });
        if (edge == edges.end()) {
            return "This edge no longer exists.";
        }
        const auto box = session_.GetBodyBoundingBox(target_.bodyId);
        const auto& at = edge->info.midpoint;
        kernel::Vec3 out{at.x - 0.5 * (box.value.min.x + box.value.max.x),
                         at.y - 0.5 * (box.value.min.y + box.value.max.y),
                         at.z - 0.5 * (box.value.min.z + box.value.max.z)};
        const double length = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
        handle_ = {at, length > kSmallest ? kernel::Vec3{out.x / length, out.y / length, out.z / length}
                                          : kernel::Vec3{0.0, 0.0, 1.0}};
        return {};
    }
    const auto faces = session_.ListFaces(target_.bodyId);
    const auto face = std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return f.id == target_.subId; });
    if (face == faces.end()) {
        return "This face no longer exists.";
    }
    handle_ = {face->info.centroid, face->info.normal};
    if (kind_ == EditKind::Shell) {
        // The walls grow into the body.
        handle_.direction = {-face->info.normal.x, -face->info.normal.y, -face->info.normal.z};
    }
    return {};
}

document::CommandResult LiveEdit::Apply(double value) {
    const auto& [body, sub, sketchId] = target_;
    switch (kind_) {
    case EditKind::Extrude:
        return session_.PushPullFace(body, sub, value);
    case EditKind::OffsetFace:
        return session_.OffsetFace(body, sub, value);
    case EditKind::Shell:
        // Negative: the walls grow inward, so the outer size stays the same.
        return session_.ShellBody(body, {sub}, -value);
    case EditKind::Fillet:
        return session_.FilletEdges(body, {sub}, value);
    case EditKind::Chamfer:
        return session_.ChamferEdges(body, {sub}, value);
    case EditKind::ExtrudeSketch: {
        const auto sketch = session_.GetFeature(sketchId);
        if (!sketch) {
            return document::CommandResult::Failure("Extrude", "This sketch no longer exists.");
        }
        document::FeatureNode f;
        f.type = document::FeatureType::ExtrudeSketch;
        f.name = "Extrude";
        f.referenceFeatureId = sketchId;
        const auto side = value > 0.0 ? document::ExtrudeSide::AlongNormal : document::ExtrudeSide::AgainstNormal;
        f.parameters = {{document::param::kDistance, std::abs(value)},
                        {document::param::kSide, static_cast<double>(side)}};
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

std::string LiveEdit::SetValue(double value) {
    if (!Active()) {
        return {};
    }
    if (!AllowsNegative()) {
        value = std::max(value, 0.0);
    }
    if (value == value_) {
        return {};
    }
    const double before = value_;
    const auto show = [this](double wanted) -> std::string {
        TakeBack();
        value_ = 0.0;
        if (std::abs(wanted) < kSmallest) {
            return {};
        }
        const auto result = Apply(wanted);
        if (!result.ok) {
            return result.error;
        }
        applied_ = true;
        appliedContent_ = session_.ContentId();
        value_ = wanted;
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
    value_ = 0.0;
    kind_ = EditKind::None;
    return changed;
}

void LiveEdit::Cancel() {
    TakeBack();
    Finish();
}

} // namespace spark3d::ui::tablet
