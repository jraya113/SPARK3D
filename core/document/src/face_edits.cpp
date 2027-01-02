#include "spark3d/document/face_edits.hpp"

#include "face_edit_operations.hpp"
#include "feature_support.hpp"
#include "spark3d/kernel/edit_faces.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "surface_operations.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <set>

namespace spark3d::document {

using namespace support;
using kernel::FaceMotion;

namespace {

struct EditedFaces {
    std::vector<int> all; // The chosen ones first
    std::vector<std::pair<int, int>> mirrored; // One of `all` and its mirror image, which moves the other way
    Plane3 mirror{};
};

/// The plane that a part is symmetric to: through the origin, or else through its middle.
EditedFaces WithMirrored(const Shape& body, std::vector<int> faces, int axis) {
    EditedFaces out;
    out.mirror.normal = AxisDirection(axis - 1);
    out.mirrored = kernel::MirroredFaces(body, faces, out.mirror);
    if (out.mirrored.empty()) {
        if (const auto box = KernelAdapter::ComputeBoundingBox(body)) {
            out.mirror.origin = (box.value.min + box.value.max) * 0.5;
            out.mirrored = kernel::MirroredFaces(body, faces, out.mirror);
        }
    }
    const std::set<int> known(faces.begin(), faces.end());
    std::erase_if(out.mirrored, [&](const auto& pair) { return known.contains(pair.second); });
    out.all = std::move(faces);
    return out;
}

kernel::Result<EditedFaces> Related(const FeatureNode& f, const Shape& body, const std::vector<int>& chosen) {
    using Out = kernel::Result<EditedFaces>;
    unsigned relations = 0;
    for (const auto& [name, relation] : {std::pair{param::kFollowPlane, kernel::kSamePlane}, std::pair{param::kFollowAxis, kernel::kSameAxis},
                                         std::pair{param::kFollowSize, kernel::kSameRadius}, std::pair{param::kFollowSmooth, kernel::kSmoothTo},
                                         std::pair{param::kFollowParallel, kernel::kParallelTo}}) {
        if (GetInt(f, name, 0) != 0) {
            relations |= relation;
        }
    }
    std::vector<int> faces = chosen;
    for (const int face : kernel::FacesRelatedTo(body, chosen, relations)) {
        if (std::find(faces.begin(), faces.end(), face) == faces.end()) {
            faces.push_back(face);
        }
    }
    const int mirror = GetInt(f, param::kMirrored, 0);
    if (mirror < 0 || mirror > 3) {
        return Out::Failure("Unknown direction of the symmetry");
    }
    if (mirror == 0) {
        return Out::Success({std::move(faces), {}, {}});
    }
    auto out = WithMirrored(body, std::move(faces), mirror);
    if (out.mirrored.empty()) {
        return Out::Failure("These faces have no mirror image in that direction");
    }
    return Out::Success(std::move(out));
}

Vec3 Reflected(const Vec3& way, const Plane3& plane) {
    return way - plane.normal * (2.0 * Dot(way, plane.normal));
}

FaceMotion Reflected(FaceMotion motion, const Plane3& plane) {
    motion.shift = Reflected(motion.shift, plane);
    motion.axis.origin = motion.axis.origin - plane.normal * (2.0 * Dot(motion.axis.origin - plane.origin, plane.normal));
    motion.axis.direction = Reflected(motion.axis.direction, plane);
    motion.angleDegrees = -motion.angleDegrees; // A mirror turns the other way round.
    return motion;
}

/// How a direction turns into another one.
FaceMotion TurnTo(const Vec3& from, const Vec3& to, const Vec3& around) {
    FaceMotion out;
    const Vec3 across = Cross(from, to);
    const double size = Length(across);
    out.axis = {around, size > 1.0e-9 ? across * (1.0 / size) : Vec3{0, 0, 1}};
    out.angleDegrees = size > 1.0e-9 ? std::atan2(size, Dot(from, to)) * 180.0 / std::numbers::pi : 0.0;
    return out;
}

/// Brings the first face to the other one.
kernel::Result<FaceMotion> AlignMotion(const FeatureNode& f, const FeatureContext& context, const Shape& body, int face, const kernel::FaceInfo& info) {
    using Out = kernel::Result<FaceMotion>;
    const auto target = FindTargetFace(context, f.toolBodyId, f.toolFaceId, false);
    if (!target.face) {
        return Out::Failure(f.toolFaceId.empty() ? "Select the face to align with" : target.error);
    }
    if (info.surfaceType == kernel::FaceSurfaceType::Plane && target.face->info.surfaceType == kernel::FaceSurfaceType::Plane) {
        const Plane3 plane = PlaneOfFace(target.face->info);
        const double same = Dot(info.normal, plane.normal);
        const Vec3 normal = same < 0.0 ? plane.normal * -1.0 : plane.normal;
        FaceMotion out = TurnTo(info.normal, normal, info.centroid);
        out.shift = normal * (Dot(plane.origin - info.centroid, normal) + Get(f, param::kOffset, 0.0));
        return Out::Success(out);
    }
    const auto own = kernel::DescribeCylinderFace(body, face);
    const auto other = kernel::DescribeCylinderFace(*target.body.shape, target.face->currentIndex);
    if (!own || !other) {
        return Out::Failure("Select two flat faces, or two round ones");
    }
    const Vec3 way = own.value.axis.direction;
    const Vec3 to = Dot(way, other.value.axis.direction) < 0.0 ? other.value.axis.direction * -1.0 : other.value.axis.direction;
    FaceMotion out = TurnTo(way, to, info.centroid);
    // The middle of the face goes straight across to the other axis.
    const Vec3 onOwn = own.value.axis.origin + way * Dot(info.centroid - own.value.axis.origin, way);
    out.axis.origin = onOwn;
    const Vec3 gap = other.value.axis.origin - onOwn;
    out.shift = gap - to * Dot(gap, to);
    return Out::Success(out);
}

/// Takes fillets away and makes them again with another radius.
Outcome ResizeFillets(const Shape& body, const std::vector<int>& faces, double radius) {
    kernel::TopologyHistory opened;
    const auto sharp = KernelAdapter::DeleteFaceAndHeal(body, faces, &opened);
    if (!sharp) {
        return Fail("These rounded faces cannot get another size. Select the whole row of the fillet, or turn on Smooth faces");
    }
    // The edges that were not there before are those that the fillet had rounded.
    std::set<int> old;
    for (const auto& images : opened.edges) {
        old.insert(images.begin(), images.end());
    }
    std::vector<int> fresh;
    for (const auto& edge : KernelAdapter::EnumerateEdges(sharp.value)) {
        if (!old.contains(edge.index)) {
            fresh.push_back(edge.index);
        }
    }
    if (fresh.empty()) {
        return Fail("These rounded faces are no fillet, and their neighbors do not let them change their size");
    }
    kernel::TopologyHistory rounded;
    const auto out = KernelAdapter::FilletEdges(sharp.value, fresh, radius, &rounded);
    if (!out) {
        return Fail("The fillet cannot get this size");
    }
    return Done(out, kernel::JoinHistories(opened, rounded));
}

} // namespace

namespace {

std::optional<kernel::Result<FeatureOutcome>> ReadEdit(int kind, FaceMotion& each, const FeatureNode& f,
                                                       const FeatureContext& context, double& radius, const Shape& body,
                                                       std::vector<int>& chosen) {
    switch (static_cast<FaceEdit>(kind)) {
    case FaceEdit::Offset: each.offset = Get(f, param::kOffset, 0.0); break;
    case FaceEdit::Move:
    case FaceEdit::Copy: each.shift = {Get(f, param::kDx, 0.0), Get(f, param::kDy, 0.0), Get(f, param::kDz, 0.0)}; break;
    case FaceEdit::Turn: {
        const auto axis = TurnAxis(f, context);
        if (!axis) {
            return Fail(axis.error);
        }
        each.axis = axis.value;
        each.angleDegrees = Get(f, param::kAngleDeg, 0.0);
        break;
    }
    case FaceEdit::Diameter:
        radius = 0.5 * Get(f, param::kDiameter, 0.0);
        if (radius < 1.0e-4) {
            return Fail("The diameter must be larger than 0");
        }
        break;
    case FaceEdit::Align: {
        const auto info = KernelAdapter::EnumerateFaces(body);
        const auto motion = AlignMotion(f, context, body, chosen.front(), info.at(static_cast<std::size_t>(chosen.front())));
        if (!motion) {
            return Fail(motion.error);
        }
        each = motion.value;
        break;
    }
    }
    return std::nullopt;
}

std::optional<kernel::Result<FeatureOutcome>> MoveFaces(const EditedFaces& faces, const FaceMotion& each, double radius,
                                                        const Shape& body, std::vector<FaceMotion>& motions,
                                                        kernel::TopologyHistory& history, kernel::Result<kernel::Shape>& moved) {
    for (const int face : faces.all) {
        FaceMotion motion = each;
        motion.face = face;
        motions.push_back(motion);
    }
    for (const auto& [face, image] : faces.mirrored) {
        FaceMotion motion = Reflected(each, faces.mirror);
        motion.face = image;
        motions.push_back(motion);
    }
    if (radius > 0.0) {
        for (auto& motion : motions) {
            const double now = kernel::RadiusOfFace(body, motion.face);
            if (now < 0.0) {
                return Fail("Only round faces have a diameter. Turn off the relations that bring in flat ones");
            }
            // The outside of a hole lies at its axis, so a wider hole goes inwards.
            motion.offset = kernel::IsHollowFace(body, motion.face) ? now - radius : radius - now;
        }
    }
    moved = kernel::MoveFaces(body, motions, &history);
    if (moved) {
        return Done(moved, std::move(history));
    }
    if (radius > 0.0) {
        std::vector<int> all = faces.all;
        for (const auto& pair : faces.mirrored) {
            all.push_back(pair.second);
        }
        const auto resized = ResizeFillets(body, all, radius);
        return resized ? resized : Fail(moved.error);
    }
    return std::nullopt;
}

} // namespace

kernel::Result<FeatureOutcome> EvaluateFaceEdit(const FeatureNode& f, const FeatureContext& context) {
    const BodyView view = context.findBody(f.targetBodyId);
    if (!view.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    if (f.targetFaceIds.empty()) {
        return Fail("Select the faces to change");
    }
    const Shape& body = *view.shape;
    std::vector<int> chosen;
    for (const auto& id : f.targetFaceIds) {
        const auto target = FindTargetFace(context, f.targetBodyId, id, false);
        if (!target.face) {
            return Fail(target.error);
        }
        chosen.push_back(target.face->currentIndex);
    }
    const auto related = Related(f, body, chosen);
    if (!related) {
        return Fail(related.error);
    }
    const auto& faces = related.value;
    const int kind = GetInt(f, param::kKind, 0);
    if (kind < 0 || kind > static_cast<int>(FaceEdit::Copy)) {
        return Fail("Unknown change of faces");
    }

    FaceMotion each;
    double radius = 0.0;
    if (auto early = ReadEdit(kind, each, f, context, radius, body, chosen)) {
        return std::move(*early);
    }

    if (static_cast<FaceEdit>(kind) == FaceEdit::Copy) {
        const int count = GetInt(f, param::kCount, 1);
        if (count < 1 || count > 500) {
            return Fail("The number of copies must be between 1 and 500");
        }
        std::vector<FaceMotion> places;
        for (int i = 1; i <= count; ++i) {
            FaceMotion place;
            place.shift = each.shift * static_cast<double>(i);
            places.push_back(place);
        }
        kernel::TopologyHistory history;
        const auto copied = kernel::CopyFaces(body, faces.all, places, true, &history);
        return Done(copied, std::move(history));
    }

    std::vector<FaceMotion> motions;
    kernel::TopologyHistory history;
    kernel::Result<kernel::Shape> moved;
    if (auto early = MoveFaces(faces, each, radius, body, motions, history, moved)) {
        return std::move(*early);
    }
    // A single flat face can still grow into others or cut through them, and a whole hole or boss can go
    // somewhere else, where its rim looks different.
    if (motions.size() == 1 && (static_cast<FaceEdit>(kind) == FaceEdit::Offset || static_cast<FaceEdit>(kind) == FaceEdit::Move)) {
        const auto info = KernelAdapter::EnumerateFaces(body).at(static_cast<std::size_t>(motions.front().face));
        if (info.surfaceType == kernel::FaceSurfaceType::Plane) {
            const double by = each.offset + Dot(each.shift, info.normal);
            if (auto pushed = KernelAdapter::PushPullFace(body, info.index, by, &history); pushed && SolidCount(pushed.value) >= 1) {
                return Done(pushed, std::move(history));
            }
        }
    }
    if (faces.mirrored.empty() && each.offset == 0.0) {
        if (auto placed = kernel::CopyFaces(body, faces.all, std::vector{each}, false, &history)) {
            return Done(placed, std::move(history));
        }
    }
    return Fail(moved.error);
}

kernel::Result<std::vector<int>> FacesOfEdit(const ICommandSession& session, const FeatureNode& edit) {
    using Out = kernel::Result<std::vector<int>>;
    const auto body = session.GetBodyShape(edit.targetBodyId);
    if (!body) {
        return Out::Failure(body.error);
    }
    std::vector<int> chosen;
    for (const auto& id : edit.targetFaceIds) {
        const auto index = session.ResolveFaceIndex(edit.targetBodyId, id);
        if (!index) {
            return Out::Failure(FaceMissing(id));
        }
        chosen.push_back(*index);
    }
    const auto related = Related(edit, body.value, chosen);
    if (!related) {
        return Out::Failure(related.error);
    }
    std::vector<int> out = related.value.all;
    for (const auto& pair : related.value.mirrored) {
        out.push_back(pair.second);
    }
    return Out::Success(std::move(out));
}

std::string WhyFacesStay(const FeatureNode& feature, const std::vector<BodyRecord>& bodies) {
    if (feature.type != FeatureType::DeleteFaces || feature.suppressed || feature.rolledBack) {
        return {};
    }
    const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == feature.targetBodyId; });
    const bool stays = body != bodies.end() && std::any_of(body->faces.begin(), body->faces.end(), [&](const auto& f) {
        return std::find(feature.targetFaceIds.begin(), feature.targetFaceIds.end(), f.id) != feature.targetFaceIds.end();
    });
    if (!stays) {
        return {};
    }
    return feature.targetFaceIds.size() == 1
               ? "The body cannot close without this face, because the faces around it do not meet. To remove a "
                 "pocket or a boss, select all of its faces"
               : "The body cannot close without these faces, because the faces around them do not meet. To remove a "
                 "pocket or a boss, select all of its faces";
}

} // namespace spark3d::document
