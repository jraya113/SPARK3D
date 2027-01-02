#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include "kernel_helpers.hpp"
#include "placed_copy.hpp"
#include "topology_tracker.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Builder.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace spark3d::kernel {

using namespace detail;

namespace {

/// Distance from `origin` that is certain to pass through all of `shape`.
double ThroughDepth(const TopoDS_Shape& shape, const Vec3& origin) {
    const BoundingBox box = BoundsOf(shape);
    const double dx = std::max(std::abs(box.min.x - origin.x), std::abs(box.max.x - origin.x));
    const double dy = std::max(std::abs(box.min.y - origin.y), std::abs(box.max.y - origin.y));
    const double dz = std::max(std::abs(box.min.z - origin.z), std::abs(box.max.z - origin.z));
    return std::sqrt(dx * dx + dy * dy + dz * dz) + 1.0;
}

/// The wider part at the top of a hole
std::string AddSeat(const HoleSpec& spec, const gp_Ax2& ax2, TopoDS_Shape& cutter, double radius) {
    // Counterbore recess
    if (spec.type == HoleType::Counterbore && spec.cboreDiameter > spec.diameter && spec.cboreDepth > kEps) {
        const TopoDS_Shape cbore =
            BRepPrimAPI_MakeCylinder(ax2, spec.cboreDiameter * 0.5, spec.cboreDepth).Shape();
        BRepAlgoAPI_Fuse f(cutter, cbore);
        f.Build();
        if (!f.IsDone()) {
            return "The counterbore of the hole could not be made";
        }
        cutter = f.Shape();
    }

    // Countersink cone
    if (spec.type == HoleType::Countersink && spec.csinkDiameter > spec.diameter) {
        constexpr double kDegToRad = std::numbers::pi / 180.0;
        const double halfAng = std::max(10.0, std::min(80.0, spec.csinkAngleDeg * 0.5)) * kDegToRad;
        const double rTop = spec.csinkDiameter * 0.5;
        const double coneH = std::max(0.1, (rTop - radius) / std::tan(halfAng));
        const TopoDS_Shape csink = BRepPrimAPI_MakeCone(ax2, rTop, radius, coneH).Shape();
        BRepAlgoAPI_Fuse f(cutter, csink);
        f.Build();
        if (!f.IsDone()) {
            return "The countersink of the hole could not be made";
        }
        cutter = f.Shape();
    }
    return {};
}

std::string AddThread(const HoleSpec& spec, double depth, Vec3& dir, double radius, TopoDS_Shape& cutter) {
    // Optional modeled ISO/ANSI thread relief grooves along the bore
    if (spec.modelThread && !spec.threadSpec.empty()) {
        const double pitch = 1.0;
        const int rings = std::min(6, std::max(1, static_cast<int>((depth * 0.5) / pitch)));
        for (int i = 1; i <= rings; ++i) {
            const Vec3 ringOrigin{
                spec.axis.origin.x + dir.x * (i * pitch),
                spec.axis.origin.y + dir.y * (i * pitch),
                spec.axis.origin.z + dir.z * (i * pitch),
            };
            gp_Ax2 rAx;
            if (MakeAx2FromAxis({ringOrigin, dir}, rAx)) {
                const TopoDS_Shape groove =
                    BRepPrimAPI_MakeCylinder(rAx, radius * 1.08, pitch * 0.45).Shape();
                BRepAlgoAPI_Fuse f(cutter, groove);
                f.Build();
                if (!f.IsDone()) {
                    return "The thread of the hole could not be made";
                }
                cutter = f.Shape();
            }
        }
    }
    return {};
}

/// The material that a hole takes away.
Result<Shape> HoleCutter(const Shape& solid, const HoleSpec& spec) {
    if (spec.diameter <= kEps) {
        return Result<Shape>::Failure("MakeHole: diameter must be positive");
    }
    Vec3 dir{};
    if (!NormalizeVec(spec.axis.direction, dir)) {
        return Result<Shape>::Failure("MakeHole: invalid axis direction");
    }
    try {
        const double depth = spec.throughAll ? ThroughDepth(UnwrapShape(solid), spec.axis.origin)
                                              : std::max(spec.depth, 0.1);
        const double radius = spec.diameter * 0.5;
        gp_Ax2 ax2;
        if (!MakeAx2FromAxis({spec.axis.origin, dir}, ax2)) {
            return Result<Shape>::Failure("MakeHole: invalid hole axis");
        }

        // Primary bore cylinder
        TopoDS_Shape cutter;
        double endRadius = radius;
        if (spec.taperDepth > kEps) {
            const double cone = std::min(spec.taperDepth, depth);
            endRadius = radius - cone / 32.0;
            if (endRadius <= kEps) {
                return Result<Shape>::Failure("The hole is too deep for its taper");
            }
            cutter = BRepPrimAPI_MakeCone(ax2, radius, endRadius, cone).Shape();
            if (depth > cone + kEps) {
                const gp_Ax2 below = ax2.Translated(gp_Vec(ax2.Direction()) * cone);
                BRepAlgoAPI_Fuse f(cutter, BRepPrimAPI_MakeCylinder(below, endRadius, depth - cone).Shape());
                f.Build();
                if (!f.IsDone()) {
                    return Result<Shape>::Failure("The hole with a taper could not be made");
                }
                cutter = f.Shape();
            }
        } else {
            cutter = BRepPrimAPI_MakeCylinder(ax2, radius, depth).Shape();
        }

        if (const std::string problem = AddSeat(spec, ax2, cutter, radius); !problem.empty()) {
            return Result<Shape>::Failure(problem);
        }

        // Tip of the drill, below the full diameter
        if (!spec.throughAll && spec.pointAngleDeg > 0.0) {
            if (spec.pointAngleDeg < 10.0 || spec.pointAngleDeg >= 180.0) {
                return Result<Shape>::Failure("The drill point angle must be from 10 to 180 degrees");
            }
            constexpr double kDegToRad = std::numbers::pi / 180.0;
            const double tip = endRadius / std::tan(0.5 * spec.pointAngleDeg * kDegToRad);
            const gp_Ax2 bottom = ax2.Translated(gp_Vec(ax2.Direction()) * depth);
            BRepAlgoAPI_Fuse f(cutter, BRepPrimAPI_MakeCone(bottom, endRadius, 0.0, tip).Shape());
            f.Build();
            if (!f.IsDone()) {
                return Result<Shape>::Failure("MakeHole: the drill point failed");
            }
            cutter = f.Shape();
        }

        if (const std::string problem = AddThread(spec, depth, dir, radius, cutter); !problem.empty()) {
            return Result<Shape>::Failure(problem);
        }

        return Result<Shape>::Success(WrapShape(cutter));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeHole", ex));
    }
}

} // namespace

Result<Shape> KernelAdapter::MakeHole(
    const Shape& solid,
    const HoleSpec& spec,
    TopologyHistory* history) {
    return MakeHoles(solid, {spec}, history);
}

Result<Shape> KernelAdapter::MakeHoles(
    const Shape& solid,
    const std::vector<HoleSpec>& specs,
    TopologyHistory* history,
    Shape* removed) {
    if (solid.IsNull() || specs.empty()) {
        return Result<Shape>::Failure("MakeHole: nothing to drill");
    }
    try {
        std::vector<Shape> cutters;
        for (const auto& spec : specs) {
            const auto cutter = HoleCutter(solid, spec);
            if (!cutter) {
                return cutter;
            }
            if (specs.size() > 1) {
                const auto touches = SolidsOverlap(solid, cutter.value);
                if (!touches || !touches.value) {
                    return Result<Shape>::Failure("One of the holes does not touch the body");
                }
            }
            cutters.push_back(cutter.value);
        }
        const auto cutter = cutters.size() == 1 ? Result<Shape>::Success(cutters.front()) : UniteSolids(cutters);
        if (!cutter) {
            return cutter;
        }
        if (removed != nullptr) {
            *removed = cutter.value;
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        const TopoDS_Shape drilled =
            RunBoolean<BRepAlgoAPI_Cut>(UnwrapShape(solid), UnwrapShape(cutter.value), &tracker);
        if (drilled.IsNull()) {
            return Result<Shape>::Failure("MakeHole: boolean cut failed");
        }
        return tracker.Finish(CheckResult("MakeHole", drilled));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeHole", ex));
    }
}

Result<Shape> KernelAdapter::PatternRectangular(
    const Shape& shape,
    const Vec3& dir1,
    int count1,
    double spacing1,
    const Vec3& dir2,
    int count2,
    double spacing2) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("PatternRectangular: shape is null");
    }
    Vec3 d1{};
    Vec3 d2{};
    if (!NormalizeVec(dir1, d1) || !NormalizeVec(dir2, d2)) {
        return Result<Shape>::Failure("PatternRectangular: invalid direction vector");
    }
    try {
        BRep_Builder builder;
        TopoDS_Compound comp;
        builder.MakeCompound(comp);
        const TopoDS_Shape& base = UnwrapShape(shape);
        for (int j = 0; j < std::max(1, count2); ++j) {
            for (int i = 0; i < std::max(1, count1); ++i) {
                gp_Trsf trsf;
                trsf.SetTranslation(gp_Vec(
                    d1.x * spacing1 * i + d2.x * spacing2 * j,
                    d1.y * spacing1 * i + d2.y * spacing2 * j,
                    d1.z * spacing1 * i + d2.z * spacing2 * j));
                builder.Add(comp, BRepBuilderAPI_Transform(base, trsf, true).Shape());
            }
        }
        return CheckResult("PatternRectangular", comp);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("PatternRectangular", ex));
    }
}

Result<Shape> KernelAdapter::PatternCircular(
    const Shape& shape,
    const Axis3& axis,
    int count,
    double totalAngleDegrees) {
    if (shape.IsNull() || count < 1) {
        return Result<Shape>::Failure("PatternCircular: invalid shape or count");
    }
    Vec3 d{};
    if (!NormalizeVec(axis.direction, d)) {
        return Result<Shape>::Failure("PatternCircular: invalid axis direction");
    }
    try {
        constexpr double kDegToRad = std::numbers::pi / 180.0;
        const double stepDeg = (std::abs(totalAngleDegrees - 360.0) < 1.0e-6)
                                   ? (360.0 / static_cast<double>(count))
                                   : (count > 1 ? totalAngleDegrees / static_cast<double>(count - 1) : 0.0);
        const gp_Ax1 ax1(ToPoint(axis.origin), gp_Dir(d.x, d.y, d.z));

        BRep_Builder builder;
        TopoDS_Compound comp;
        builder.MakeCompound(comp);
        const TopoDS_Shape& base = UnwrapShape(shape);
        for (int i = 0; i < count; ++i) {
            gp_Trsf trsf;
            trsf.SetRotation(ax1, stepDeg * i * kDegToRad);
            builder.Add(comp, BRepBuilderAPI_Transform(base, trsf, true).Shape());
        }
        return CheckResult("PatternCircular", comp);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("PatternCircular", ex));
    }
}

Result<Shape> KernelAdapter::MirrorShape(const Shape& shape, const Plane3& mirrorPlane) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("MirrorShape: shape is null");
    }
    gp_Ax2 ax2;
    if (!MakeAx2(mirrorPlane, ax2)) {
        return Result<Shape>::Failure("MirrorShape: invalid mirror plane");
    }
    try {
        gp_Trsf trsf;
        trsf.SetMirror(ax2);
        if (IsMesh(shape)) {
            return TransformedMesh(shape, trsf);
        }
        return CheckResult("MirrorShape", BRepBuilderAPI_Transform(UnwrapShape(shape), trsf, true).Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MirrorShape", ex));
    }
}

} // namespace spark3d::kernel
