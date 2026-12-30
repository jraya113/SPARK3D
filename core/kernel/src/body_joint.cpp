#include "spark3d/kernel/print_joints.hpp"

#include "print_shapes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/print_features.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>

namespace spark3d::kernel {

namespace {

using print::Out;
using print::Place;
using print::Span;
using Joined = Result<JoinedBodies>;

Vec3 From(const gp_Vec& v) {
    return {v.X(), v.Y(), v.Z()};
}
Vec3 From(const gp_Pnt& p) {
    return {p.X(), p.Y(), p.Z()};
}

/// The flat area where the second body stands on the first one.
struct Contact {
    TopoDS_Shape area;
    gp_Pnt middle;
    gp_Dir into; // The first body
};

std::optional<Contact> ContactOf(const Shape& first, const Shape& second) {
    std::optional<Contact> best;
    double most = 1.0e-3;
    const auto flat = [](const FaceInfo& face) { return face.surfaceType == FaceSurfaceType::Plane; };
    const auto faces = KernelAdapter::EnumerateFaces(first);
    for (const auto& b : KernelAdapter::EnumerateFaces(second)) {
        for (const auto& a : faces) {
            if (!flat(a) || !flat(b) || std::min(a.area, b.area) <= most) {
                continue;
            }
            const gp_Vec normal = ToVector(b.normal);
            if (normal.Dot(ToVector(a.normal)) > -1.0 + 1.0e-6 ||
                std::abs(gp_Vec(ToPoint(b.centroid), ToPoint(a.centroid)).Dot(normal)) > 1.0e-4) {
                continue;
            }
            const auto onFirst = KernelAdapter::GetFaceSubShape(first, a.index);
            const auto onSecond = KernelAdapter::GetFaceSubShape(second, b.index);
            if (!onFirst || !onSecond) {
                continue;
            }
            BRepAlgoAPI_Common common(UnwrapShape(onFirst.value), UnwrapShape(onSecond.value));
            const ShapeMap pieces = common.IsDone() ? SubShapes(common.Shape(), TopAbs_FACE) : ShapeMap{};
            for (int i = 1; i <= pieces.Extent(); ++i) {
                GProp_GProps sums;
                BRepGProp::SurfaceProperties(pieces.FindKey(i), sums);
                if (std::abs(sums.Mass()) > most) {
                    most = std::abs(sums.Mass());
                    best = Contact{pieces.FindKey(i), sums.CentreOfMass(), gp_Dir(normal)};
                }
            }
        }
    }
    return best;
}

/// The longest straight edge gives the way along the joint.
std::optional<gp_Dir> LongestEdge(const TopoDS_Shape& shape) {
    std::optional<gp_Dir> best;
    double longest = kNear;
    const ShapeMap edges = SubShapes(shape, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(edges.FindKey(i)));
        const double length = curve.LastParameter() - curve.FirstParameter();
        if (curve.GetType() == GeomAbs_Line && length > longest + kNear) {
            longest = length;
            best = curve.Line().Direction();
        }
    }
    return best;
}

/// The shared space, with X along the joint, and Z the way that the second body goes in.
struct Region {
    Shape space;
    Place place; // At a corner
    Vec3 size;
};

Region MeasuredFrom(const Shape& space, const gp_Pnt& middle, const gp_Dir& along, const gp_Dir& into) {
    Place place{middle, along, into};
    const auto back = [&](const gp_Dir& way) { return ReachAlong(space, From(middle), From(gp_Vec(way.Reversed()))); };
    const auto ahead = [&](const gp_Dir& way) { return ReachAlong(space, From(middle), From(gp_Vec(way))); };
    const Vec3 low{back(place.x), back(place.Y()), back(place.z)};
    const Vec3 size{low.x + ahead(place.x), low.y + ahead(place.Y()), low.z + ahead(place.z)};
    place.at = place.Point(-low.x, -low.y, -low.z);
    return {space, place, size};
}

gp_Pnt MiddleOf(const Shape& solid) {
    GProp_GProps sums;
    BRepGProp::VolumeProperties(UnwrapShape(solid), sums);
    return sums.CentreOfMass();
}

/// Where the bodies overlap. The way in comes from the side on which more of the second body lies.
Result<Region> OverlapOf(const Shape& overlap, const Shape& second) {
    using Found = Result<Region>;
    const auto space = LargestSolid(overlap);
    const auto along = space ? LongestEdge(UnwrapShape(space.value)) : std::nullopt;
    if (!along) {
        return Found::Failure("The space that the bodies share has no straight edge for the joint to follow");
    }
    std::optional<gp_Dir> flat;
    double most = 0.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(space.value)) {
        if (face.surfaceType == FaceSurfaceType::Plane && face.area > most && std::abs(ToVector(face.normal).Dot(gp_Vec(*along))) < 1.0e-6) {
            most = face.area;
            flat = ToDirection(face.normal);
        }
    }
    if (!flat) {
        return Found::Failure("The space that the bodies share has no flat side");
    }
    const gp_Pnt middle = MiddleOf(space.value);
    const gp_Vec from(MiddleOf(second), middle);
    gp_Dir into = *flat;
    if (const gp_Dir other = along->Crossed(*flat); std::abs(from.Dot(gp_Vec(other))) > std::abs(from.Dot(gp_Vec(into))) + kNear) {
        into = other;
    }
    if (from.Dot(gp_Vec(into)) < 0.0) {
        into.Reverse();
    }
    return Found::Success(MeasuredFrom(space.value, middle, *along, into));
}

/// The contact pushed into the first body.
Result<Region> PushedIn(const Contact& contact, const Shape& first, double depth) {
    using Found = Result<Region>;
    const Vec3 into = From(gp_Vec(contact.into));
    const Shape area = WrapShape(contact.area);
    auto space = depth > 0.0 ? ExtrudeFaces(area, {into.x * depth, into.y * depth, into.z * depth}) : ExtrudeToNext(area, into, first, true);
    if (!space) {
        const double all = ReachAlong(first, From(contact.middle), into);
        space = ExtrudeFaces(area, {into.x * all, into.y * all, into.z * all});
    }
    if (!space) {
        return Found::Failure(space.error);
    }
    const gp_Dir along = LongestEdge(contact.area).value_or(gp_Ax2(contact.middle, contact.into).XDirection());
    return Found::Success(MeasuredFrom(space.value, contact.middle, along, contact.into));
}

struct Parts {
    std::vector<Span> spans; // Of the second body, along the joint
    double flare = 0.0;      // How much wider a tail is at its end, on each side
};
Result<Parts> PartsOf(const BodyJointSpec& s, const Vec3& size) {
    using Found = Result<Parts>;
    Parts out;
    if (s.count < 1 || s.count > 200) {
        return Found::Failure("Enter a number from 1 to 200");
    }
    if (s.kind == BodyJointKind::Fingers) {
        const double step = size.x / s.count;
        if (s.count < 2 || step - 2.0 * s.clearance < kLeastPrintedWall) {
            return Found::Failure("A finger joint needs at least 2 fingers that are wide enough to print");
        }
        for (int i = 1; i < s.count; i += 2) {
            out.spans.push_back({i * step, (i + 1) * step});
        }
        return Found::Success(std::move(out));
    }
    if (s.kind == BodyJointKind::Dovetails) {
        if (s.angleDegrees < 1.0 || s.angleDegrees > 45.0) {
            return Found::Failure("The angle must be between 1 and 45 degrees");
        }
        out.flare = size.z * std::tan(s.angleDegrees * std::numbers::pi / 180.0);
    }
    const double gap = (size.x - s.count * s.width) / (s.count + 1);
    if (s.width < kLeastPrintedWall || gap - 2.0 * (out.flare + s.clearance) < (s.count > 1 ? kLeastPrintedWall : 0.0)) {
        return Found::Failure("The tabs do not fit where the bodies meet. Make them fewer or narrower");
    }
    for (int i = 0; i < s.count; ++i) {
        const double from = gap + i * (s.width + gap);
        out.spans.push_back({from, from + s.width});
    }
    return Found::Success(std::move(out));
}

/// The stretches of the second body, larger by `around` on all sides but the one where they come from.
Out Stretches(const Region& region, const Parts& parts, double around) {
    std::vector<TopoDS_Shape> solids;
    const double deep = region.size.z + around;
    const double flare = parts.flare * deep / region.size.z;
    for (const auto& [from, to] : parts.spans) {
        const auto at = [&](double x, double z) { return region.place.Point(x, -around, z); };
        solids.push_back(print::Prism({at(from - around, 0.0), at(to + around, 0.0), at(to + around + flare, deep), at(from - around - flare, deep)},
                                      region.place.Vector(0.0, region.size.y + 2.0 * around, 0.0)));
    }
    return print::United(solids);
}

/// A post on the second body where it stands on the first one, as large as there is room for.
Joined Twisted(const Shape& first, const Contact& contact, const BodyJointSpec& s) {
    const Vec3 into = From(gp_Vec(contact.into));
    const gp_Dir side = LongestEdge(contact.area).value_or(gp_Ax2(contact.middle, contact.into).XDirection());
    const Place place{contact.middle, side, contact.into};
    const print::FlatBorder border(contact.area, place);
    const double room = border.Contains({0.0, 0.0}) ? border.DistanceTo({0.0, 0.0}) : 0.0;
    const auto stretches = StretchesAlong(first, From(contact.middle), into);
    const auto wall = std::ranges::find_if(stretches, [](const auto& stretch) { return stretch.second > kNear; });
    const double deep = wall == stretches.end() ? 0.0 : wall->second;
    TwistLockSpec lock;
    lock.axes = {{From(contact.middle), into}};
    lock.side = From(gp_Vec(side));
    lock.diameter = s.diameter > 0.0 ? s.diameter : 1.2 * room;
    lock.lugs = s.count;
    lock.lugReach = std::max(0.6, 0.1 * lock.diameter);
    lock.lugWidth = std::max(2.0 * kLeastPrintedWall, 0.25 * lock.diameter);
    lock.lugHeight = std::max(2.0 * kLeastPrintedWall, 0.35 * deep);
    lock.lugStart = std::max(kLeastPrintedWall + s.clearance, 0.2 * deep);
    lock.turnDegrees = s.turnDegrees;
    lock.clearance = s.clearance;
    if (0.5 * lock.diameter + lock.lugReach + s.clearance > room) {
        return Joined::Failure("The twist lock does not fit where the bodies meet");
    }
    if (lock.lugStart + lock.lugHeight + s.clearance > deep - kLeastPrintedWall) {
        return Joined::Failure("The first body is too thin for a twist lock");
    }
    const auto post = MakeTwistPosts(lock);
    const auto socket = post ? MakeTwistSockets(lock) : post;
    return socket ? Joined::Success({{{}, socket.value, 0.0}, {post.value, {}, 0.0}}) : Joined::Failure(socket.error);
}

} // namespace

Result<JoinedBodies> MakeBodyJoint(const Shape& first, const Shape& second, const BodyJointSpec& spec) {
    if (spec.clearance < 0.0 || spec.depth < 0.0 || spec.diameter < 0.0) {
        return Joined::Failure("The sizes of a joint cannot be negative");
    }
    return Guarded("The joint could not be made", [&]() {
        const auto common = KernelAdapter::Boolean(first, second, BooleanOp::Common);
        const bool overlap = common && print::VolumeOf(common.value) > 1.0e-3;
        const auto contact = overlap ? std::nullopt : ContactOf(first, second);
        if (!overlap && !contact) {
            return Joined::Failure("The bodies do not meet. They have to overlap, or one has to stand on a flat face of the other");
        }
        if (spec.kind == BodyJointKind::TwistLock) {
            return contact ? Twisted(first, *contact, spec)
                           : Joined::Failure("For a twist lock, one body has to stand on a flat face of the other, without overlap");
        }
        const auto region = overlap ? OverlapOf(common.value, second) : PushedIn(*contact, first, spec.depth);
        const auto parts = region ? PartsOf(spec, region.value.size) : Result<Parts>::Failure(region.error);
        if (!parts) {
            return Joined::Failure(parts.error);
        }
        const auto rooms = Stretches(region.value, parts.value, spec.clearance);
        const auto stretches = Stretches(region.value, parts.value, 0.0);
        if (!rooms || !stretches) {
            return Joined::Failure(rooms ? stretches.error : rooms.error);
        }
        const auto own = KernelAdapter::Boolean(region.value.space, stretches.value, overlap ? BooleanOp::Cut : BooleanOp::Common);
        if (!own) {
            return Joined::Failure(own.error);
        }
        const BodyChange other = overlap ? BodyChange{{}, own.value, 0.0} : BodyChange{own.value, {}, 0.0};
        return Joined::Success({{{}, rooms.value, 0.0}, other});
    });
}

} // namespace spark3d::kernel
