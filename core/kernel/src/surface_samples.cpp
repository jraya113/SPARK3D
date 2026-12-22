#include "spark3d/kernel/surface_samples.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr std::size_t kMostTriangles = 400000;

/// Fills the samples with the triangles of one face at a time.
class Sampler {
public:
    explicit Sampler(double longest) : longest_(longest) {}

    void Add(const TopoDS_Face& face) {
        TopLoc_Location place;
        const auto mesh = BRep_Tool::Triangulation(face, place);
        if (mesh.IsNull() || !mesh->HasUVNodes()) {
            return;
        }
        const gp_Trsf move = place.Transformation();
        const BRepAdaptor_Surface surface(face);
        const bool isFlat = surface.GetType() == GeomAbs_Plane;
        const bool turns = (face.Orientation() == TopAbs_REVERSED) != move.IsNegative();
        BRepLProp_SLProps at(surface, isFlat ? 1 : 2, 1.0e-9);
        const auto base = static_cast<std::uint32_t>(out.points.size());
        uv_.clear();
        gp_XY middle(0.0, 0.0);
        for (int i = 1; i <= mesh->NbNodes(); ++i) {
            middle += mesh->UVNode(i).XY() / mesh->NbNodes();
        }
        const auto add = [&](const gp_Pnt& p, const gp_XY& uv) {
            uv_.push_back(uv);
            out.points.push_back({static_cast<float>(p.X()), static_cast<float>(p.Y()), static_cast<float>(p.Z())});
            Describe(at, uv, middle, turns, isFlat);
        };
        for (int i = 1; i <= mesh->NbNodes(); ++i) {
            add(mesh->Node(i).Transformed(move), mesh->UVNode(i).XY());
        }
        std::vector<std::array<std::uint32_t, 3>> open;
        for (int i = 1; i <= mesh->NbTriangles(); ++i) {
            int a = 0;
            int b = 0;
            int c = 0;
            mesh->Triangle(i).Get(a, b, c);
            if (turns) {
                std::swap(b, c);
            }
            open.push_back({base + static_cast<std::uint32_t>(a - 1), base + static_cast<std::uint32_t>(b - 1),
                            base + static_cast<std::uint32_t>(c - 1)});
        }
        // Dividing depends on the edge alone, and both sides of an edge share its middle.
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> middles;
        while (!open.empty()) {
            const auto t = open.back();
            open.pop_back();
            std::size_t side = 0;
            double length = 0.0;
            for (std::size_t i = 0; i < 3; ++i) {
                const double l = Distance(t[i], t[(i + 1) % 3]);
                if (l > length) {
                    length = l;
                    side = i;
                }
            }
            if (isFlat || length <= longest_ || out.triangles.size() + open.size() > kMostTriangles) {
                out.triangles.push_back(t);
                continue;
            }
            const auto from = t[side];
            const auto to = t[(side + 1) % 3];
            const auto other = t[(side + 2) % 3];
            const auto [it, isNew] = middles.try_emplace(std::minmax(from, to), static_cast<std::uint32_t>(out.points.size()));
            if (isNew) {
                // It stays on the triangle, so that the drawn surface keeps its shape.
                const auto& p = out.points[from];
                const auto& q = out.points[to];
                add({0.5 * (double{p[0]} + q[0]), 0.5 * (double{p[1]} + q[1]), 0.5 * (double{p[2]} + q[2])},
                    0.5 * (uv_[from - base] + uv_[to - base]));
            }
            open.push_back({from, it->second, other});
            open.push_back({it->second, to, other});
        }
    }

    SurfaceSamples out;

private:
    [[nodiscard]] double Distance(std::uint32_t a, std::uint32_t b) const {
        const auto& p = out.points[a];
        const auto& q = out.points[b];
        return std::hypot(double{p[0]} - q[0], double{p[1]} - q[1], double{p[2]} - q[2]);
    }

    /// Adds the normal and the bend at `uv`. At the tip of a face, it looks a little to the middle.
    void Describe(BRepLProp_SLProps& at, const gp_XY& uv, const gp_XY& middle, bool turns, bool isFlat) {
        gp_Dir normal(0.0, 0.0, 1.0);
        Bend bend;
        for (const double aside : {0.0, 1.0e-3, 1.0e-2}) {
            const gp_XY p = uv + (middle - uv) * aside;
            at.SetParameters(p.X(), p.Y());
            if (!at.IsNormalDefined()) {
                continue;
            }
            normal = at.Normal();
            if (isFlat) {
                break;
            }
            if (at.IsCurvatureDefined()) {
                // It counts as positive there when the surface bends towards its normal.
                const double sign = turns ? 1.0 : -1.0;
                bend = {sign * at.MaxCurvature(), sign * at.MinCurvature()};
                if (std::abs(bend.most) < std::abs(bend.least)) {
                    std::swap(bend.most, bend.least);
                }
                break;
            }
        }
        if (turns) {
            normal.Reverse();
        }
        out.normals.push_back({static_cast<float>(normal.X()), static_cast<float>(normal.Y()), static_cast<float>(normal.Z())});
        out.bends.push_back(bend);
    }

    double longest_;
    std::vector<gp_XY> uv_; // Of the current face
};

} // namespace

Result<SurfaceSamples> SampleSurface(const Shape& shape) {
    using Out = Result<SurfaceSamples>;
    const TopoDS_Shape& given = OcctShape(shape);
    if (given.IsNull()) {
        return Out::Failure("The body has no surface");
    }
    return Guarded("The surface could not be examined", [&]() {
        // Meshing changes a shape, and the body belongs to the document.
        const TopoDS_Shape copy = BRepBuilderAPI_Copy(given, true, false).Shape();
        Bnd_Box box;
        BRepBndLib::Add(copy, box);
        if (box.IsVoid()) {
            return Out::Failure("The body has no surface");
        }
        const double size = std::sqrt(box.SquareExtent());
        BRepMesh_IncrementalMesh(copy, std::max(size / 2000.0, 1.0e-3), false, 0.2, true);
        Sampler sampler(size / 100.0);
        for (TopExp_Explorer face(copy, TopAbs_FACE); face.More(); face.Next()) {
            sampler.Add(TopoDS::Face(face.Current()));
        }
        return sampler.out.triangles.empty() ? Out::Failure("The body has no surface") : Out::Success(std::move(sampler.out));
    });
}

} // namespace spark3d::kernel
