#include "spark3d/kernel/molded_part.hpp"

#include "solid_helpers.hpp"
#include "steady_order.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr double kSameVolume = 1.0e-6; // As a part of the volume of the outside

double VolumeOfSolid(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? volume.value : 0.0;
}

int Solids(const Shape& shape) {
    return static_cast<int>(SubShapes(UnwrapShape(shape), TopAbs_SOLID).Extent());
}

std::vector<Shape> With(const MoldedPart& part, MoldedRole role) {
    std::vector<Shape> solids;
    for (const auto& element : part.elements) {
        if (element.role == role) {
            solids.push_back(element.solid);
        }
    }
    return solids;
}

/// Everything that is not further from `of` than `distance`, or with a negative one, all of its inside that is
/// further from its surface.
Result<Shape> Offset(const Shape& of, double distance, const char* failure) {
    // Round edges first. Where those fail, which they do at inner corners, sharp ones.
    for (const auto join : {GeomAbs_Arc, GeomAbs_Intersection}) {
        try {
            const TopoDS_Shape body = CopyOf(UnwrapShape(of));
            BRepOffsetAPI_MakeOffsetShape offset;
            GuardLibrary([&] {
                offset.PerformByJoin(body, distance, 1.0e-4, BRepOffset_Skin, join == GeomAbs_Intersection, false, join);
            });
            if (!offset.IsDone() || offset.Shape().IsNull()) {
                continue;
            }
            const TopoDS_Shape made = detail::OffsetInSteadyOrder(body, offset);
            const ShapeMap solids = SubShapes(made, TopAbs_SOLID);
            const ShapeMap shells = SubShapes(made, TopAbs_SHELL);
            if (solids.Extent() != 1 && shells.Extent() != 1) {
                continue;
            }
            TopoDS_Solid solid = solids.IsEmpty() ? BRepBuilderAPI_MakeSolid(TopoDS::Shell(shells(1))).Solid() : TopoDS::Solid(solids(1));
            BRepLib::OrientClosedSolid(solid); // The one inside can come out turned over.
            const auto checked = Checked(solid, failure);
            if (checked && (VolumeOfSolid(checked.value) > VolumeOfSolid(of)) == (distance > 0.0)) {
                return checked;
            }
        } catch (const Standard_Failure&) {
            continue;
        }
    }
    return Result<Shape>::Failure(failure);
}

/// Every flat face of `outside` that lies in the plane of an opening.
Result<std::vector<int>> OpenFaces(const Shape& outside, const std::vector<Plane3>& openings) {
    using Out = Result<std::vector<int>>;
    const auto faces = KernelAdapter::EnumerateFaces(outside);
    std::vector<int> open;
    for (const auto& plane : openings) {
        bool found = false;
        for (const auto& face : faces) {
            if (face.surfaceType != FaceSurfaceType::Plane) {
                continue;
            }
            const Vec3 way{face.centroid.x - plane.origin.x, face.centroid.y - plane.origin.y, face.centroid.z - plane.origin.z};
            const double height = way.x * plane.normal.x + way.y * plane.normal.y + way.z * plane.normal.z;
            const double turn = face.normal.x * plane.normal.x + face.normal.y * plane.normal.y + face.normal.z * plane.normal.z;
            if (std::abs(height) < 1.0e-4 && turn > 1.0 - 1.0e-8) {
                found = true;
                if (std::find(open.begin(), open.end(), face.index) == open.end()) {
                    open.push_back(face.index);
                }
            }
        }
        if (!found) {
            return Out::Failure("Nothing is left of an open side of the molded part");
        }
    }
    return Out::Success(std::move(open));
}

/// The walls inside of `outside`, which is open at some of its faces.
Result<Shape> Walls(const Shape& outside, const std::vector<int>& open, double wall) {
    const double whole = VolumeOfSolid(outside);
    const auto simple = KernelAdapter::MakeShell(outside, open, -wall);
    // Where another shape stands on an open face, this gives something that is no solid.
    const double left = simple ? VolumeOfSolid(simple.value) : 0.0;
    if (open.empty() || (left > 0.0 && left < whole * (1.0 - kSameVolume))) {
        return simple;
    }
    // With a lid as thick as the walls on each open face, the inside ends at that face.
    const ShapeMap faces = SubShapes(UnwrapShape(outside), TopAbs_FACE);
    const auto infos = KernelAdapter::EnumerateFaces(outside);
    std::vector<Shape> closed{outside};
    for (const int index : open) {
        const Vec3 n = infos[static_cast<std::size_t>(index)].normal;
        closed.push_back(WrapShape(BRepPrimAPI_MakePrism(faces(index + 1), gp_Vec(n.x, n.y, n.z) * wall, true).Shape()));
    }
    const auto lidded = UniteSolids(closed);
    if (!lidded) {
        return lidded;
    }
    const auto inside = Offset(lidded.value, -wall, "The walls are too thick for this shape");
    return inside ? KernelAdapter::Boolean(outside, inside.value, BooleanOp::Cut) : inside;
}

} // namespace

Result<Shape> MakeMoldedPart(const MoldedPart& part) {
    using Out = Result<Shape>;
    if (part.wall <= 0.0) {
        return Out::Failure("The walls need a thickness");
    }
    if (part.shape.IsNull() || Solids(part.shape) != 1) {
        return Out::Failure("A molded part is made from one solid");
    }
    const auto cut = [](const Out& from, const std::vector<Shape>& tools) {
        if (!from || tools.empty()) {
            return from;
        }
        const auto tool = UniteSolids(tools);
        return tool ? KernelAdapter::Boolean(from.value, tool.value, BooleanOp::Cut) : tool;
    };

    auto shapes = With(part, MoldedRole::Shape);
    shapes.insert(shapes.begin(), part.shape);
    const auto joined = shapes.size() > 1 ? UniteSolids(shapes) : Out::Success(part.shape);
    if (joined && Solids(joined.value) != 1) {
        return Out::Failure("An added shape does not touch the part");
    }
    if (!joined) {
        return joined;
    }
    const auto& outside = joined;
    const auto open = OpenFaces(outside.value, part.openings);
    if (!open) {
        return Out::Failure(open.error);
    }
    const auto walls = Walls(outside.value, open.value, part.wall);
    if (!walls) {
        return walls;
    }

    // The wall around a pocket is the space within its thickness, as far as the part goes.
    auto thin = walls;
    if (const auto pockets = With(part, MoldedRole::Pocket); !pockets.empty()) {
        std::vector<Shape> grown{walls.value};
        for (const auto& pocket : pockets) {
            const auto around = Offset(pocket, part.wall, "The wall around a pocket cannot be made");
            const auto within = around ? KernelAdapter::Boolean(around.value, outside.value, BooleanOp::Common) : around;
            if (!within || VolumeOfSolid(within.value) <= 0.0) {
                return Out::Failure(around ? "A pocket does not reach into the part" : around.error);
            }
            grown.push_back(within.value);
        }
        thin = cut(UniteSolids(grown), pockets);
        if (!thin) {
            return thin;
        }
    }

    auto made = thin;
    if (const auto ribs = With(part, MoldedRole::Rib); !ribs.empty()) {
        const auto inside = cut(outside, {thin.value});
        if (!inside) {
            return inside;
        }
        // What a pocket takes away is no space for ribs.
        const auto hollow = cut(inside, With(part, MoldedRole::Pocket));
        if (!hollow) {
            return hollow;
        }
        const double least = kSameVolume * VolumeOfSolid(outside.value);
        std::vector<Shape> kept;
        for (const auto& rib : ribs) {
            const auto within = KernelAdapter::Boolean(rib, hollow.value, BooleanOp::Common);
            if (!within || VolumeOfSolid(within.value) <= least) {
                return Out::Failure("A rib does not reach into the inside of the part");
            }
            kept.push_back(within.value);
        }
        const auto all = cut(UniteSolids(kept), With(part, MoldedRole::KeepOut));
        if (!all) {
            return all;
        }
        if (VolumeOfSolid(all.value) > least) {
            made = KernelAdapter::Boolean(thin.value, all.value, BooleanOp::Fuse);
        }
    }
    made = cut(made, With(part, MoldedRole::Cutout));
    if (!made) {
        return made;
    }
    if (Solids(made.value) != 1) {
        return Out::Failure("A piece of the molded part would hang free. Let its elements touch a wall, or add a rib between them");
    }
    return Checked(UnwrapShape(made.value), "The molded part cannot be made with these sizes");
}

} // namespace spark3d::kernel
