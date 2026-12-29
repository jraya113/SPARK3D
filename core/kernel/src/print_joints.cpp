#include "spark3d/kernel/print_joints.hpp"

#include "print_shapes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/print_features.hpp"

#include <BRepPrimAPI_MakeCylinder.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace spark3d::kernel {

namespace {

using print::Block;
using print::Out;
using print::Place;
using print::Rod;
using print::Span;
using std::numbers::pi;

constexpr int kMostTabs = 200;

std::string ProblemOf(const EdgeJointSpec& s) {
    if (s.lines.empty()) {
        return "The sketch has no straight lines for the joint";
    }
    if (s.clearance < 0.0) {
        return "The clearance cannot be negative";
    }
    if (s.height < kLeastPrintedWall || (s.shape == JointShape::Dovetail ? s.width < 2.0 * kLeastPrintedWall : s.thickness < kLeastPrintedWall)) {
        return "These sizes are too small to print";
    }
    if (s.shape == JointShape::Dovetail && (s.angleDegrees < 1.0 || s.angleDegrees > 45.0)) {
        return "The angle must be between 1 and 45 degrees";
    }
    if (s.shape != JointShape::Dovetail && (s.count < (s.shape == JointShape::Fingers ? 2 : 1) || s.count > kMostTabs)) {
        return "Enter 1 to 200 tabs, or 2 to 200 fingers";
    }
    return {};
}

/// Where the tabs are along a line of this length. Empty when they do not fit.
std::vector<Span> SpansOf(const EdgeJointSpec& s, double length) {
    std::vector<Span> spans;
    if (s.shape == JointShape::Fingers) {
        const double step = length / s.count;
        for (int i = 0; i < s.count && step - 2.0 * s.clearance >= kLeastPrintedWall; i += 2) {
            spans.push_back({i * step, (i + 1) * step});
        }
        return spans;
    }
    const double gap = (length - s.count * s.width) / (s.count + 1);
    for (int i = 0; i < s.count && gap >= 2.0 * s.clearance && s.width >= kLeastPrintedWall; ++i) {
        const double from = gap + i * (s.width + gap);
        spans.push_back({from, from + s.width});
    }
    return spans;
}

/// The tabs, or with a clearance around them, their room.
Out JointSolids(const EdgeJointSpec& s, double around) {
    if (const auto problem = ProblemOf(s); !problem.empty()) {
        return Out::Failure(problem);
    }
    return Guarded("The joint could not be made", [&]() {
        std::vector<TopoDS_Shape> solids;
        for (const auto& line : s.lines) {
            const gp_Vec along(ToPoint(line.start), ToPoint(line.end));
            const double length = along.Magnitude();
            if (length < kNear) {
                continue;
            }
            const Place place = print::PlaceOf({line.start, s.out}, {along.X(), along.Y(), along.Z()});
            const double top = s.height + around;
            if (s.shape == JointShape::Dovetail) {
                const double angle = s.angleDegrees * pi / 180.0;
                const double foot = 0.5 * s.width + around / std::cos(angle), head = foot + top * std::tan(angle);
                const double past = around > 0.0 ? around + 0.5 : 0.0; // Open at both ends, to slide in
                solids.push_back(print::Prism({place.Point(-past, -foot), place.Point(-past, foot), place.Point(-past, head, top),
                                               place.Point(-past, -head, top)},
                                              place.Vector(length + 2.0 * past, 0.0, 0.0)));
                continue;
            }
            const auto spans = SpansOf(s, length);
            if (spans.empty()) {
                return Out::Failure("The tabs do not fit on a line of the sketch. Make them fewer or narrower");
            }
            for (const auto& span : spans) {
                const double half = 0.5 * s.thickness + around;
                solids.push_back(Block(place, {span.from - around, span.to + around}, {-half, half}, {0.0, top}));
            }
        }
        return solids.empty() ? Out::Failure("The sketch has no straight lines for the joint") : print::United(solids);
    });
}

/// Half the angle that the room for a lug takes at the post.
double HalfLug(const TwistLockSpec& s) {
    return std::asin(std::min(1.0, (0.5 * s.lugWidth + s.clearance) / (0.5 * s.diameter)));
}

std::string ProblemOf(const TwistLockSpec& s) {
    if (s.axes.empty()) {
        return "Choose at least one place";
    }
    if (std::min({s.diameter, s.lugWidth, s.lugReach}) <= 0.0 || s.lugHeight < kLeastPrintedWall || s.clearance < 0.0) {
        return "These sizes are too small to print";
    }
    if (s.lugStart - s.clearance < kLeastPrintedWall) {
        return "The wall that holds the lugs must be at least 0.8 mm thick. Let the lugs start farther up";
    }
    if (s.lugs < 1 || s.lugs > 12) {
        return "Enter 1 to 12 lugs";
    }
    if (0.5 * s.lugWidth + s.clearance >= 0.5 * s.diameter) {
        return "The lugs are too wide for this post";
    }
    constexpr double kBetween = 5.0; // Degrees that stay between two rooms
    if (s.lugs * (2.0 * HalfLug(s) * 180.0 / pi + std::abs(s.turnDegrees) + kBetween) > 360.0) {
        return "The lugs do not have enough room to turn. Use fewer lugs or a smaller turn";
    }
    return {};
}

template <typename Make> Out AtLugs(const TwistLockSpec& s, const Make& make) {
    if (const auto problem = ProblemOf(s); !problem.empty()) {
        return Out::Failure(problem);
    }
    return Guarded("The twist lock could not be made", [&]() {
        std::vector<TopoDS_Shape> solids;
        for (const auto& axis : s.axes) {
            const Place place = print::PlaceOf(axis, s.side);
            const gp_Ax1 middle(place.at, place.z);
            solids.push_back(make(place, true));
            for (int i = 0; i < s.lugs; ++i) {
                solids.push_back(make(Place{place.at, place.x.Rotated(middle, 2.0 * pi * i / s.lugs), place.z}, false));
            }
        }
        return print::United(solids);
    });
}

} // namespace

Result<Shape> MakeJointTabs(const EdgeJointSpec& spec) {
    return JointSolids(spec, 0.0);
}

Result<Shape> MakeJointSlots(const EdgeJointSpec& spec) {
    return JointSolids(spec, spec.clearance);
}

Result<Shape> MakeTwistPosts(const TwistLockSpec& s) {
    const double radius = 0.5 * s.diameter, top = s.lugStart + s.lugHeight;
    return AtLugs(s, [&](const Place& place, bool isPost) {
        if (isPost) {
            return Rod(place, radius, {0.0, top});
        }
        // Round at its end, so that it can turn.
        const double half = 0.5 * s.lugWidth;
        const auto lug = KernelAdapter::Boolean(WrapShape(Block(place, {0.0, radius + s.lugReach + 1.0}, {-half, half}, {s.lugStart, top})),
                                                WrapShape(Rod(place, radius + s.lugReach, {s.lugStart, top})), BooleanOp::Common);
        return lug ? UnwrapShape(lug.value) : throw Standard_Failure(lug.error.c_str());
    });
}

Result<Shape> MakeTwistSockets(const TwistLockSpec& s) {
    const double radius = 0.5 * s.diameter, c = s.clearance;
    const double outside = radius + s.lugReach + c, bottom = s.lugStart + s.lugHeight + c;
    return AtLugs(s, [&](const Place& place, bool isPost) {
        if (isPost) {
            return Rod(place, radius + c, {0.0, bottom});
        }
        const double half = 0.5 * s.lugWidth + c, wide = HalfLug(s), turn = s.turnDegrees * pi / 180.0;
        const auto wayIn = KernelAdapter::Boolean(WrapShape(Block(place, {0.0, outside + 1.0}, {-half, half}, {0.0, bottom})),
                                                  WrapShape(Rod(place, outside, {0.0, bottom})), BooleanOp::Common);
        const gp_Dir from = place.x.Rotated(gp_Ax1(place.at, place.z), std::min(0.0, turn) - wide);
        const gp_Ax2 level(place.Point(0.0, 0.0, s.lugStart - c), place.z, from);
        const TopoDS_Shape turned = BRepPrimAPI_MakeCylinder(level, outside, s.lugHeight + 2.0 * c, std::abs(turn) + 2.0 * wide).Shape();
        const auto both = wayIn ? KernelAdapter::Boolean(wayIn.value, WrapShape(turned), BooleanOp::Fuse) : wayIn;
        return both ? UnwrapShape(both.value) : throw Standard_Failure(both.error.c_str());
    });
}

} // namespace spark3d::kernel
