#include "spark3d/simulation/flow_case.hpp"

#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"
#include "vec.hpp"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::simulation {

namespace {

// How fast the elements grow with the distance from a wall.
constexpr double kGrowth = 0.35;
// Elements across a narrow face, such as the edge of a plate. With one, the pressure on a blunt
// edge comes out a tenth higher.
constexpr double kAcrossNarrow = 2.0;
// A narrow face gets elements no smaller than this part of the size on the other walls.
constexpr double kSmallestPart = 0.125;
// Where a curved face needs them, elements get this small compared with the size on the walls.
constexpr double kCurvedPart = 0.25;
// Elements on walls that look back along the wind, where the flow leaves the body, compared with
// the other walls.
constexpr double kRearPart = 0.3;
// They may take up this share of the area of all walls. Beyond that they are made larger.
constexpr double kRearShare = 0.3;
// How fast the elements grow at least in the wake of such a wall, with the distance along the wind.
constexpr double kWakeGrowth = 0.05;

/// Places on the walls with the size of the elements there. The elements grow from each of them,
/// and the smallest of those sizes counts.
class SizeField {
public:
    struct Sample {
        Vec3 at;
        double size = 0.0;
        // Behind a wall where the flow leaves the body is its wake, in which the elements grow more
        // slowly: over this length along the wind the distance counts only this much. 1 elsewhere.
        double slower = 1.0;
        double wake = 0.0;
    };

    SizeField(std::vector<Sample> samples, const Vec3& along) : samples_(std::move(samples)), along_(along) {
        if (!samples_.empty()) {
            Build(0, samples_.size());
        }
    }

    [[nodiscard]] double At(const Vec3& p) const {
        double best = 1.0e30;
        if (tree_.empty()) {
            return best;
        }
        std::array<std::size_t, 64> open{};
        std::size_t count = 0;
        open[count++] = 0;
        while (count > 0) {
            const std::size_t self = open[--count];
            const Branch& branch = tree_[self];
            if (branch.least + kGrowth * branch.slowest * branch.Distance(p) >= best) {
                continue;
            }
            if (branch.right == 0) {
                for (std::size_t i = branch.first; i < branch.last; ++i) {
                    best = std::min(best, samples_[i].size + kGrowth * Away(samples_[i], p));
                }
                continue;
            }
            // The closer half last, so that it is looked at first.
            const bool leftFirst = tree_[self + 1].Distance(p) <= tree_[branch.right].Distance(p);
            if (count + 2 <= open.size()) {
                open[count++] = leftFirst ? branch.right : self + 1;
                open[count++] = leftFirst ? self + 1 : branch.right;
            }
        }
        return best;
    }

private:
    struct Branch {
        Vec3 low{1.0e30, 1.0e30, 1.0e30};
        Vec3 high{-1.0e30, -1.0e30, -1.0e30};
        double least = 1.0e30;  // The smallest size in it
        double slowest = 1.0;   // The smallest `slower`
        std::size_t first = 0;
        std::size_t last = 0;
        std::size_t right = 0; // The left one comes next. 0 at a leaf

        [[nodiscard]] double Distance(const Vec3& p) const {
            const auto outside = [](double x, double lo, double hi) { return std::max({lo - x, x - hi, 0.0}); };
            return std::hypot(outside(p.x, low.x, high.x), outside(p.y, low.y, high.y), outside(p.z, low.z, high.z));
        }
    };

    /// The distance from a sample, shorter where `p` is in its wake.
    [[nodiscard]] double Away(const Sample& sample, const Vec3& p) const {
        const Vec3 to = Minus(p, sample.at);
        if (sample.slower >= 1.0) {
            return Length(to);
        }
        const double behind = Dot(to, along_);
        if (behind <= 0.0) {
            return Length(to);
        }
        const double beside = Length(Minus(to, Times(along_, behind)));
        return std::hypot(beside, sample.slower * std::min(behind, sample.wake) + std::max(behind - sample.wake, 0.0));
    }

    void Build(std::size_t first, std::size_t last) {
        const std::size_t self = tree_.size();
        Branch branch;
        branch.first = first;
        branch.last = last;
        for (std::size_t i = first; i < last; ++i) {
            const Vec3& p = samples_[i].at;
            branch.low = {std::min(branch.low.x, p.x), std::min(branch.low.y, p.y), std::min(branch.low.z, p.z)};
            branch.high = {std::max(branch.high.x, p.x), std::max(branch.high.y, p.y), std::max(branch.high.z, p.z)};
            branch.least = std::min(branch.least, samples_[i].size);
            branch.slowest = std::min(branch.slowest, samples_[i].slower);
        }
        tree_.push_back(branch);
        if (last - first <= 8) {
            return;
        }
        const Vec3 size = Minus(branch.high, branch.low);
        const std::size_t axis = size.x >= size.y && size.x >= size.z ? 0 : (size.y >= size.z ? 1 : 2);
        const std::size_t half = (first + last) / 2;
        const auto at = [this](std::size_t i) { return samples_.begin() + static_cast<std::ptrdiff_t>(i); };
        std::nth_element(at(first), at(half), at(last),
                         [axis](const Sample& a, const Sample& b) { return Values(a.at)[axis] < Values(b.at)[axis]; });
        Build(first, half);
        tree_[self].right = tree_.size();
        Build(half, last);
    }

    std::vector<Sample> samples_;
    std::vector<Branch> tree_;
    Vec3 along_;
};

/// The middles of pieces of a triangle that are no longer than half the size of the elements
/// there, so that no place on the wall is far from one of them.
void Scatter(const Vec3& a, const Vec3& b, const Vec3& c, const SizeField::Sample& like, std::vector<SizeField::Sample>& out) {
    const double size = like.size;
    struct Piece {
        Vec3 a, b, c;
    };
    std::vector<Piece> open{{a, b, c}};
    while (!open.empty()) {
        const Piece t = open.back();
        open.pop_back();
        const double ab = Length(Minus(t.b, t.a));
        const double bc = Length(Minus(t.c, t.b));
        const double ca = Length(Minus(t.a, t.c));
        if (std::max({ab, bc, ca}) <= 0.5 * size) {
            out.push_back(like);
            out.back().at = Times(Plus(Plus(t.a, t.b), t.c), 1.0 / 3.0);
        } else if (ab >= bc && ab >= ca) { // Cut the longest side in two
            const Vec3 m = Times(Plus(t.a, t.b), 0.5);
            open.push_back({t.a, m, t.c});
            open.push_back({m, t.b, t.c});
        } else if (bc >= ca) {
            const Vec3 m = Times(Plus(t.b, t.c), 0.5);
            open.push_back({t.a, t.b, m});
            open.push_back({t.a, m, t.c});
        } else {
            const Vec3 m = Times(Plus(t.c, t.a), 0.5);
            open.push_back({t.a, t.b, m});
            open.push_back({m, t.b, t.c});
        }
    }
}

/// How wide a face is where it is narrow: twice its area over the length of its rim, which is
/// the width of a long strip and the radius of a disc. In mm.
double WidthOf(const TopoDS_Face& face) {
    GProp_GProps area;
    BRepGProp::SurfaceProperties(face, area);
    double rim = 0.0;
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        const TopoDS_Edge edge = TopoDS::Edge(it.Current());
        // Not where a round face meets itself, nor at the tip of a cone
        if (BRep_Tool::Degenerated(edge) || BRep_Tool::IsClosed(edge, face)) {
            continue;
        }
        GProp_GProps length;
        BRepGProp::LinearProperties(edge, length);
        rim += length.Mass();
    }
    return rim > 0.0 ? 2.0 * std::abs(area.Mass()) / rim : 1.0e30;
}

meshing::VolumeMeshOptions SizesOrThrow(const FlowSpace& space, const Vec3& wind, double given) {
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(kernel::OcctShape(space.shape), TopAbs_FACE, faces);
    std::vector<int> walls;
    Bnd_Box box;
    for (int i = 1; i <= faces.Extent() && static_cast<std::size_t>(i) <= space.faces.size(); ++i) {
        if (space.faces[static_cast<std::size_t>(i) - 1].kind == FlowBoundary::Wall) {
            walls.push_back(i);
            BRepBndLib::AddOptimal(faces.FindKey(i), box, false, false);
        }
    }
    double lo[3]{};
    double hi[3]{};
    if (!walls.empty()) {
        box.Get(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    }
    const double thickness = std::min({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    // A long slender body has far more wall than its width tells, and can do with larger elements.
    const double reach = std::max(space.width, 0.2 * space.length);
    const double near = given > 0.0 ? given : std::clamp(0.35 * thickness, reach / 40.0, reach / 14.0);

    meshing::VolumeMeshOptions options;
    options.size = 2.0 * reach;
    options.minSize = kCurvedPart * near;
    const Vec3 along = Unit(wind);
    struct Piece {
        std::array<Vec3, 3> corners;
        double size = 0.0;
        double width = 0.0; // Of its face
        bool rear = false;  // Looks back along the wind, where the flow leaves the body
    };
    std::vector<Piece> pieces;
    double whole = 0.0;
    double back = 0.0;
    for (const int i : walls) {
        // A copy, because the triangles are written into the face.
        const TopoDS_Face face = TopoDS::Face(BRepBuilderAPI_Copy(faces.FindKey(i), true, false).Shape());
        const double width = WidthOf(face);
        const double size = std::min(near, std::max(width / kAcrossNarrow, kSmallestPart * near));
        options.faceSizes.push_back({{i - 1}, size});
        BRepMesh_IncrementalMesh(face, 0.2 * size, false, 0.35, false);
        TopLoc_Location place;
        const auto triangles = BRep_Tool::Triangulation(face, place);
        if (triangles.IsNull()) {
            continue;
        }
        // The face looks out of the fluid, so into the body.
        const double outward = face.Orientation() == TopAbs_REVERSED ? 1.0 : -1.0;
        for (int t = 1; t <= triangles->NbTriangles(); ++t) {
            std::array<int, 3> n{};
            triangles->Triangle(t).Get(n[0], n[1], n[2]);
            Piece piece;
            for (std::size_t k = 0; k < 3; ++k) {
                const gp_Pnt p = triangles->Node(n[k]).Transformed(place.Transformation());
                piece.corners[k] = {p.X(), p.Y(), p.Z()};
            }
            const Vec3 area = Times(Cross(Minus(piece.corners[1], piece.corners[0]), Minus(piece.corners[2], piece.corners[0])), 0.5);
            piece.size = size;
            piece.width = width;
            piece.rear = outward * Dot(Unit(area), along) > 0.7;
            whole += Length(area);
            back += piece.rear ? Length(area) : 0.0;
            pieces.push_back(piece);
        }
    }
    // The pressure behind a body decides much of its drag, and needs smaller elements to come out
    // right. On a slender body that costs little, and on a blunt one it would cost the most.
    const double rear = near * std::clamp(std::sqrt(back / std::max(kRearShare * whole, 1.0e-30)), kRearPart, 1.0);
    std::vector<SizeField::Sample> samples;
    for (const auto& piece : pieces) {
        SizeField::Sample sample;
        sample.size = piece.size;
        if (piece.rear) {
            // The wake is as wide as the wall it comes from, and the elements double in size over
            // that width. Behind a thin edge that is how they grow anyway.
            const double across = std::min(2.0 * piece.width, space.width);
            sample.size = std::min(piece.size, rear);
            sample.slower = std::clamp(sample.size / across, kWakeGrowth, kGrowth) / kGrowth;
            sample.wake = 3.0 * across;
        }
        Scatter(piece.corners[0], piece.corners[1], piece.corners[2], sample, samples);
    }
    if (samples.empty()) {
        return options;
    }
    const auto field = std::make_shared<const SizeField>(std::move(samples), along);
    options.sizeAt = [field](const Vec3& p) { return field->At(p); };
    return options;
}

} // namespace

meshing::VolumeMeshOptions SizesAround(const FlowSpace& space, const Vec3& wind, double elementSize) {
    try {
        return SizesOrThrow(space, wind, elementSize);
    } catch (const Standard_Failure&) {
        // Without a look at the faces: the same size on every wall, and Gmsh lets it grow.
        meshing::VolumeMeshOptions options;
        options.size = 2.0 * std::max(space.width, 0.2 * space.length);
        const double near = elementSize > 0.0 ? elementSize : space.width / 14.0;
        options.minSize = kCurvedPart * near;
        for (std::size_t i = 0; i < space.faces.size(); ++i) {
            if (space.faces[i].kind == FlowBoundary::Wall) {
                options.faceSizes.push_back({{static_cast<int>(i)}, near});
            }
        }
        return options;
    }
}

kernel::Result<FlowMesh> MeshFlow(const FlowSpace& space, const meshing::VolumeMeshOptions& sizes) {
    using Out = kernel::Result<FlowMesh>;
    // Gmsh sometimes fails with elements that are large for a thin or pointed part, and gets
    // through with smaller ones.
    constexpr int kTries = 3;
    constexpr double kSmaller = 0.7;
    std::string error;
    double scale = 1.0;
    for (int i = 0; i < kTries; ++i, scale *= kSmaller) {
        meshing::VolumeMeshOptions options = sizes;
        options.minSize *= scale;
        for (auto& face : options.faceSizes) {
            face.size *= scale;
        }
        if (sizes.sizeAt) {
            options.sizeAt = [scale, at = sizes.sizeAt](const Vec3& p) { return scale * at(p); };
        } else {
            options.size *= scale;
        }
        const auto mesh = meshing::GmshMesher::MeshSolid(space.shape, options);
        if (!mesh) {
            error = mesh.error;
            continue;
        }
        auto cells = BuildFlowMesh(mesh.value, space);
        if (cells) {
            return cells;
        }
        error = cells.error;
    }
    return Out::Failure(std::move(error));
}

} // namespace spark3d::simulation
