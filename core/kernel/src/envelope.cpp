#include "spark3d/kernel/envelope.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAlgoAPI_BuilderAlgo.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepClass3d.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <NCollection_List.hxx>
#include <Poly_Triangulation.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace spark3d::kernel {

namespace {

constexpr int kPixels = 768;

using Corners = std::array<gp_XYZ, 3>;

std::vector<Corners> TrianglesIn(const TopoDS_Shape& shape, double deflection) {
    // Meshing writes to the shape, which the document shares.
    TopoDS_Shape copy = BRepBuilderAPI_Copy(shape, true, true).Shape();
    BRepMesh_IncrementalMesh(copy, deflection, false, 0.5, true);
    std::vector<Corners> out;
    for (TopExp_Explorer it(copy, TopAbs_FACE); it.More(); it.Next()) {
        TopLoc_Location at;
        const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), at);
        if (mesh.IsNull()) {
            continue;
        }
        for (int i = 1; i <= mesh->NbTriangles(); ++i) {
            int a = 0;
            int b = 0;
            int c = 0;
            mesh->Triangle(i).Get(a, b, c);
            Corners corners{mesh->Node(a).XYZ(), mesh->Node(b).XYZ(), mesh->Node(c).XYZ()};
            for (auto& corner : corners) {
                at.Transformation().Transforms(corner);
            }
            out.push_back(corners);
        }
    }
    return out;
}

/// The model as it looks from one side: which shape is in front at each point.
class Look {
public:
    Look(const gp_XYZ& direction, const gp_XYZ& center, double radius)
        : toViewer_(direction.Normalized()), center_(center), scale_(0.5 * kPixels / radius), depth_(kPixels * kPixels, -std::numeric_limits<double>::infinity()),
          owner_(kPixels * kPixels, -1) {
        const gp_XYZ aside = std::abs(toViewer_.Z()) < 0.9 ? gp_XYZ(0, 0, 1) : gp_XYZ(1, 0, 0);
        right_ = aside.Crossed(toViewer_).Normalized();
        up_ = toViewer_.Crossed(right_);
    }

    void Draw(const Corners& triangle, int owner) {
        std::array<gp_XYZ, 3> p;
        for (std::size_t i = 0; i < 3; ++i) {
            const gp_XYZ v = triangle[i] - center_;
            p[i] = {v.Dot(right_) * scale_ + 0.5 * kPixels, v.Dot(up_) * scale_ + 0.5 * kPixels, v.Dot(toViewer_)};
        }
        // A triangle that is smaller than a pixel must not get lost.
        const gp_XYZ middle = (p[0] + p[1] + p[2]) / 3.0;
        Put(static_cast<int>(middle.X()), static_cast<int>(middle.Y()), middle.Z(), owner);

        const auto [left, right] = std::minmax({p[0].X(), p[1].X(), p[2].X()});
        const auto [low, high] = std::minmax({p[0].Y(), p[1].Y(), p[2].Y()});
        const double area = Cross(p[0], p[1], p[2].X(), p[2].Y());
        if (std::abs(area) < 1.0e-12) {
            return;
        }
        for (int y = static_cast<int>(std::ceil(low - 0.5)); y + 0.5 <= high; ++y) {
            for (int x = static_cast<int>(std::ceil(left - 0.5)); x + 0.5 <= right; ++x) {
                const double a = Cross(p[1], p[2], x + 0.5, y + 0.5) / area;
                const double b = Cross(p[2], p[0], x + 0.5, y + 0.5) / area;
                const double c = 1.0 - a - b;
                if (a >= -1.0e-9 && b >= -1.0e-9 && c >= -1.0e-9) {
                    Put(x, y, a * p[0].Z() + b * p[1].Z() + c * p[2].Z(), owner);
                }
            }
        }
    }

    void MarkSeen(std::vector<bool>& seen) const {
        for (const int owner : owner_) {
            if (owner >= 0) {
                seen[static_cast<std::size_t>(owner)] = true;
            }
        }
    }

private:
    static double Cross(const gp_XYZ& a, const gp_XYZ& b, double x, double y) {
        return (b.X() - a.X()) * (y - a.Y()) - (b.Y() - a.Y()) * (x - a.X());
    }

    void Put(int x, int y, double depth, int owner) {
        if (x < 0 || y < 0 || x >= kPixels || y >= kPixels) {
            return;
        }
        const auto at = static_cast<std::size_t>(y) * kPixels + static_cast<std::size_t>(x);
        if (depth > depth_[at]) {
            depth_[at] = depth;
            owner_[at] = owner;
        }
    }

    gp_XYZ toViewer_;
    gp_XYZ right_;
    gp_XYZ up_;
    gp_XYZ center_;
    double scale_;
    std::vector<double> depth_;
    std::vector<int> owner_;
};

} // namespace

Result<std::vector<bool>> SeenFromOutside(const std::vector<Shape>& shapes) {
    using Out = Result<std::vector<bool>>;
    return Guarded("Looking from outside failed", [&]() -> Out {
        Bnd_Box box;
        for (const auto& shape : shapes) {
            BRepBndLib::Add(OcctShape(shape), box);
        }
        std::vector<bool> seen(shapes.size(), false);
        if (box.IsVoid()) {
            return Out::Success(std::move(seen));
        }
        const double size = std::max(1.0e-3, box.CornerMin().Distance(box.CornerMax()));
        const gp_XYZ center = 0.5 * (box.CornerMin().XYZ() + box.CornerMax().XYZ());
        std::vector<std::vector<Corners>> meshes;
        for (const auto& shape : shapes) {
            meshes.push_back(TrianglesIn(OcctShape(shape), size / 1000.0));
        }
        for (int x = -1; x <= 1; ++x) {
            for (int y = -1; y <= 1; ++y) {
                for (int z = -1; z <= 1; ++z) {
                    if (x == 0 && y == 0 && z == 0) {
                        continue;
                    }
                    Look look(gp_XYZ(x, y, z), center, 0.51 * size);
                    for (std::size_t i = 0; i < meshes.size(); ++i) {
                        for (const auto& triangle : meshes[i]) {
                            look.Draw(triangle, static_cast<int>(i));
                        }
                    }
                    look.MarkSeen(seen);
                }
            }
        }
        return Out::Success(std::move(seen));
    });
}

Result<FilledVoids> FillVoids(const Shape& shape) {
    using Out = Result<FilledVoids>;
    return Guarded("Filling the voids failed", [&]() -> Out {
        FilledVoids out{shape, 0};
        BRepTools_ReShape change;
        for (TopExp_Explorer it(OcctShape(shape), TopAbs_SOLID); it.More(); it.Next()) {
            const TopoDS_Solid solid = TopoDS::Solid(it.Current());
            const TopoDS_Shell outer = BRepClass3d::OuterShell(solid);
            for (TopExp_Explorer shell(solid, TopAbs_SHELL); shell.More(); shell.Next()) {
                if (!outer.IsNull() && !shell.Current().IsSame(outer)) {
                    change.Remove(shell.Current());
                    ++out.voids;
                }
            }
        }
        if (out.voids > 0) {
            out.shape = FromOcctShape(change.Apply(OcctShape(shape)));
        }
        return Out::Success(std::move(out));
    });
}

Result<Shape> JoinShapes(const std::vector<Shape>& shapes) {
    using Out = Result<Shape>;
    return Guarded("Joining the parts failed", [&]() -> Out {
        if (shapes.empty()) {
            return Out::Failure("There is nothing to join");
        }
        NCollection_List<TopoDS_Shape> first;
        NCollection_List<TopoDS_Shape> others;
        for (const auto& shape : shapes) {
            if (IsMesh(shape)) {
                return Out::Failure("A body that is made of triangles only cannot be joined");
            }
            (first.IsEmpty() ? first : others).Append(OcctShape(shape));
        }
        if (others.IsEmpty()) {
            return Out::Success(shapes.front());
        }
        BRepAlgoAPI_Fuse fuse;
        fuse.SetArguments(first);
        fuse.SetTools(others);
        fuse.SetRunParallel(true);
        fuse.SetNonDestructive(true);
        fuse.Build();
        if (!fuse.IsDone() || fuse.HasErrors() || fuse.Shape().IsNull()) {
            return Out::Failure("The parts cannot be joined");
        }
        ShapeUpgrade_UnifySameDomain unify(fuse.Shape(), true, true, false);
        unify.Build();
        return Out::Success(FromOcctShape(unify.Shape()));
    });
}

} // namespace spark3d::kernel
