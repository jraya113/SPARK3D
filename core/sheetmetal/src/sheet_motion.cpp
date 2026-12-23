#include "spark3d/sheetmetal/sheet_motion.hpp"

#include "sheet_development.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>
#include <utility>

namespace spark3d::sheetmetal {

namespace {

gp_Pnt ToPoint(const kernel::Vec3& v) {
    return {v.x, v.y, v.z};
}

kernel::Vec3 FromXyz(const gp_XYZ& v) {
    return {v.X(), v.Y(), v.Z()};
}

/// TurnOf goes once around. This one is a little below zero for a point right
/// behind the beginning.
double SignedTurn(const SheetRegion& bend, const gp_Pnt& point) {
    const double turn = bend.TurnOf(point);
    return turn > bend.angle + 0.5 * (2.0 * std::numbers::pi - bend.angle) ? turn - 2.0 * std::numbers::pi : turn;
}

double DistanceToLine(const gp_XY& p, const gp_XY& a, const gp_XY& b) {
    const gp_XY along = b - a;
    const double size = along.SquareModulus();
    const double part = size > 0.0 ? std::clamp((p - a).Dot(along) / size, 0.0, 1.0) : 0.0;
    return (p - a - along * part).Modulus();
}

/// Where a region lies in the flat sheet, in triangles.
class Footprint {
public:
    void Add(const gp_XY& a, const gp_XY& b, const gp_XY& c) {
        triangles_.push_back({a, b, c});
        for (const auto& p : triangles_.back()) {
            low_ = {std::min(low_.X(), p.X()), std::min(low_.Y(), p.Y())};
            high_ = {std::max(high_.X(), p.X()), std::max(high_.Y(), p.Y())};
        }
    }

    /// How far a point lies outside. Distances above `limit` may come out too
    /// small, but not below it.
    [[nodiscard]] double DistanceOf(const gp_XY& p, double limit) const {
        const double dx = std::max({0.0, low_.X() - p.X(), p.X() - high_.X()});
        const double dy = std::max({0.0, low_.Y() - p.Y(), p.Y() - high_.Y()});
        const double toBox = std::hypot(dx, dy);
        if (triangles_.empty() || toBox > limit) {
            return triangles_.empty() ? std::numeric_limits<double>::max() : toBox;
        }
        double nearest = std::numeric_limits<double>::max();
        for (const auto& [a, b, c] : triangles_) {
            const double ab = (b - a).Crossed(p - a);
            const double bc = (c - b).Crossed(p - b);
            const double ca = (a - c).Crossed(p - c);
            if ((ab >= 0.0 && bc >= 0.0 && ca >= 0.0) || (ab <= 0.0 && bc <= 0.0 && ca <= 0.0)) {
                return 0.0;
            }
            nearest = std::min({nearest, DistanceToLine(p, a, b), DistanceToLine(p, b, c), DistanceToLine(p, c, a)});
        }
        return nearest;
    }

private:
    std::vector<std::array<gp_XY, 3>> triangles_;
    gp_XY low_{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    gp_XY high_{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
};

} // namespace

/// How the regions of the sheet move. A bend opens around an axis that moves
/// away from the sheet, so that its neutral line keeps its length.
struct SheetMotion::Kinematics {
    std::vector<SheetRegion> regions;

    struct Arms {
        gp_Vec along;   // The axis of the bend
        gp_Vec up;      // From the axis to where the bend begins
        gp_Vec across;  // Into the bend
        gp_Pnt neutral; // Where the neutral line begins, beside the start of the axis
    };
    static Arms ArmsOf(const SheetRegion& bend) {
        const gp_Vec along(bend.axis.Direction());
        const gp_Vec to(bend.axis.Location(), bend.start);
        const gp_Vec up = (to - along * to.Dot(along)).Normalized();
        return {along, up, along.Crossed(up), bend.axis.Location().Translated(up * bend.neutralRadius)};
    }

    /// Where the neutral line has got to after `turn`, while the bend is only
    /// folded by `fold`.
    static gp_Pnt OnNeutral(const SheetRegion& bend, const Arms& arms, double turn, double fold) {
        const double r = bend.neutralRadius;
        const double across = fold > 1.0e-9 ? r * std::sin(fold * turn) / fold : r * turn;
        const double down = fold > 1.0e-9 ? r * (std::cos(fold * turn) - 1.0) / fold : 0.0;
        return arms.neutral.Translated(arms.across * across + arms.up * down);
    }

    /// The motion of everything behind a bend, before what the bend itself hangs
    /// on has moved.
    static gp_Trsf BehindBend(const SheetRegion& bend, double fold) {
        const Arms arms = ArmsOf(bend);
        gp_Trsf turn;
        turn.SetRotation(bend.axis, (fold - 1.0) * bend.angle);
        const gp_Pnt end = OnNeutral(bend, arms, bend.angle, 1.0).Transformed(turn);
        gp_Trsf shift;
        shift.SetTranslation(gp_Vec(end, OnNeutral(bend, arms, bend.angle, fold)));
        return shift * turn;
    }

    /// The motion of each region. For a bend, that of the place where it begins.
    [[nodiscard]] std::vector<gp_Trsf> MotionsAt(double fold) const {
        std::vector<gp_Trsf> motions(regions.size());
        for (std::size_t i = 0; i < regions.size(); ++i) {
            const int parent = regions[i].parent; // Always an earlier one
            if (parent < 0) {
                continue;
            }
            const auto before = static_cast<std::size_t>(parent);
            motions[i] = regions[before].isBend ? motions[before] * BehindBend(regions[before], fold) : motions[before];
        }
        return motions;
    }
};

SheetMotion::Step SheetMotion::At(double flat) const {
    Step step;
    if (!kinematics_) {
        return step;
    }
    const double fold = 1.0 - std::clamp(flat, 0.0, 1.0);
    const auto motions = kinematics_->MotionsAt(fold);
    std::vector<Kinematics::Arms> arms;
    for (const auto& region : kinematics_->regions) {
        arms.push_back(region.isBend ? Kinematics::ArmsOf(region) : Kinematics::Arms{});
    }
    step.points.reserve(points_.size());
    step.normals.reserve(points_.size());
    for (const auto& point : points_) {
        const auto number = static_cast<std::size_t>(point.region);
        const SheetRegion& region = kinematics_->regions[number];
        gp_Pnt at = ToPoint(point.at);
        gp_Vec normal(point.normal.x, point.normal.y, point.normal.z);
        if (region.isBend) {
            gp_Trsf turn;
            turn.SetRotation(region.axis, (fold - 1.0) * point.turn);
            const gp_Pnt neutral = Kinematics::OnNeutral(region, arms[number], point.turn, 1.0).Transformed(turn);
            at = at.Transformed(turn).Translated(
                gp_Vec(neutral, Kinematics::OnNeutral(region, arms[number], point.turn, fold)));
            normal.Transform(turn);
        }
        at.Transform(motions[number]);
        normal.Transform(motions[number]);
        step.points.push_back({static_cast<float>(at.X()), static_cast<float>(at.Y()), static_cast<float>(at.Z())});
        step.normals.push_back(
            {static_cast<float>(normal.X()), static_cast<float>(normal.Y()), static_cast<float>(normal.Z())});
    }
    return step;
}

/// Finds the region that each point of the part moves with.
class SheetMotionBuilder {
public:
    explicit SheetMotionBuilder(const SheetDevelopment& sheet)
        : sheet_(sheet),
          faces_(SubShapes(sheet.solid, TopAbs_FACE)),
          footprints_(sheet.regions.size()) {
        auto kinematics = std::make_shared<SheetMotion::Kinematics>();
        kinematics->regions = sheet.regions;
        motion_.kinematics_ = std::move(kinematics);
    }

    kernel::Result<SheetMotion> Run() {
        using Out = kernel::Result<SheetMotion>;
        // Meshing changes a shape, and the body belongs to the document.
        BRepBuilderAPI_Copy copy(sheet_.solid, true, false);
        Bnd_Box box;
        BRepBndLib::Add(copy.Shape(), box);
        const double size = box.IsVoid() ? 0.0 : std::sqrt(box.SquareExtent());
        constexpr double kStep = 0.1; // Radians, about 16 pieces for a right angle
        BRepMesh_IncrementalMesh(copy.Shape(), std::max(size / 1000.0, 1.0e-3), false, kStep, true);

        const ShapeMap copies = SubShapes(copy.Shape(), TopAbs_FACE); // In the same order
        if (copies.Extent() != faces_.Extent()) {
            return Out::Failure("The sheet could not be copied");
        }

        std::vector<int> regionOf(static_cast<std::size_t>(faces_.Extent()), -1);
        for (std::size_t i = 0; i < sheet_.regions.size(); ++i) {
            const int face = sheet_.regions[i].faceIndex;
            regionOf[static_cast<std::size_t>(face)] = static_cast<int>(i);
            AddFootprint(i, TopoDS::Face(copies(face + 1)));
        }
        std::set<const void*> drawn; // Edges
        for (int i = 0; i < faces_.Extent(); ++i) {
            AddFace(TopoDS::Face(copies(i + 1)), regionOf[static_cast<std::size_t>(i)], NearTo(i), drawn);
        }
        if (motion_.triangles_.empty()) {
            return Out::Failure("The sheet has no surface");
        }
        AddBendLines();
        return Out::Success(std::move(motion_));
    }

private:
    const SheetDevelopment& sheet_;
    ShapeMap faces_;
    std::vector<Footprint> footprints_;
    SheetMotion motion_;

    [[nodiscard]] static gp_Pnt Flatten(const SheetRegion& region, const gp_Pnt& point) {
        if (!region.isBend) {
            return point.Transformed(region.toFlat);
        }
        const double turn = SignedTurn(region, point);
        const gp_Pnt rolled = point.Rotated(region.axis, -turn).Transformed(region.toFlat);
        const double way = turn * region.neutralRadius;
        return {rolled.X() + region.out.X() * way, rolled.Y() + region.out.Y() * way, rolled.Z()};
    }

    void AddFootprint(std::size_t number, const TopoDS_Face& face) {
        TopLoc_Location place;
        const auto mesh = BRep_Tool::Triangulation(face, place);
        for (int i = 1; !mesh.IsNull() && i <= mesh->NbTriangles(); ++i) {
            std::array<int, 3> corner{};
            mesh->Triangle(i).Get(corner[0], corner[1], corner[2]);
            const auto at = [&](std::size_t c) {
                const gp_Pnt p = Flatten(sheet_.regions[number], mesh->Node(corner[c]).Transformed(place));
                return gp_XY(p.X(), p.Y());
            };
            footprints_[number].Add(at(0), at(1), at(2));
        }
    }

    /// The regions that a side wall of the sheet can belong to. None stands for
    /// all.
    [[nodiscard]] std::vector<int> NearTo(int face) const {
        if (const auto wall = sheet_.walls.find(face); wall != sheet_.walls.end()) {
            return {wall->second};
        }
        std::set<int> near;
        const ShapeMap own = SubShapes(faces_(face + 1), TopAbs_EDGE);
        for (std::size_t i = 0; i < sheet_.regions.size(); ++i) {
            for (TopExp_Explorer edges(sheet_.regions[i].face, TopAbs_EDGE); edges.More(); edges.Next()) {
                if (own.Contains(edges.Current())) {
                    near.insert(static_cast<int>(i));
                    break;
                }
            }
        }
        return {near.begin(), near.end()};
    }

    /// How badly a point fits into a region. 0 for one inside of its material.
    [[nodiscard]] double Misfit(int number, const gp_Pnt& point, const gp_Vec& normal, bool isFarSide, double limit) const {
        const auto index = static_cast<std::size_t>(number);
        const SheetRegion& region = sheet_.regions[index];
        const gp_Pnt flat = Flatten(region, point);
        double misfit = footprints_[index].DistanceOf({flat.X(), flat.Y()}, limit);
        misfit += std::max({0.0, flat.Z(), -sheet_.thickness - flat.Z()});
        if (isFarSide) {
            // In a closed hem, the far sides of two pieces touch, and only their
            // directions differ.
            gp_Vec facing = normal;
            if (region.isBend) {
                facing.Rotate(region.axis, -SignedTurn(region, point));
            }
            misfit += facing.Transformed(region.toFlat).Z() < -0.9 ? 0.0 : sheet_.thickness;
        }
        return misfit;
    }

    [[nodiscard]] int BestOf(const std::vector<int>& regions, const gp_Pnt& point, const gp_Vec& normal, bool isFarSide,
                             double& misfit) const {
        int best = -1;
        misfit = std::numeric_limits<double>::max();
        for (const int region : regions) {
            const double here = Misfit(region, point, normal, isFarSide, misfit);
            if (here < misfit - 1.0e-6) {
                misfit = here;
                best = region;
            }
        }
        return best;
    }

    [[nodiscard]] int RegionAt(const std::vector<int>& near, const gp_Pnt& point, const gp_Vec& normal) const {
        double misfit = 0.0;
        const int best = BestOf(near, point, normal, false, misfit);
        if (best >= 0 && (near.size() == 1 || misfit < 0.1 * sheet_.thickness)) {
            return best;
        }
        std::vector<int> all(sheet_.regions.size());
        for (std::size_t i = 0; i < all.size(); ++i) {
            all[i] = static_cast<int>(i);
        }
        double other = 0.0;
        const int second = BestOf(all, point, normal, near.empty(), other);
        return best >= 0 && misfit <= other ? best : std::max(second, 0);
    }

    void AddPoint(const gp_Pnt& at, const gp_Vec& normal, int number) {
        const SheetRegion& region = sheet_.regions[static_cast<std::size_t>(number)];
        motion_.points_.push_back(
            {FromXyz(at.XYZ()), FromXyz(normal.XYZ()), number, region.isBend ? SignedTurn(region, at) : 0.0});
    }

    void AddFace(const TopoDS_Face& face, int region, const std::vector<int>& near, std::set<const void*>& drawn) {
        TopLoc_Location place;
        const auto mesh = BRep_Tool::Triangulation(face, place);
        if (mesh.IsNull()) {
            return;
        }
        mesh->ComputeNormals();
        const bool turns = face.Orientation() == TopAbs_REVERSED;
        const auto base = static_cast<std::uint32_t>(motion_.points_.size());
        const auto pointOf = [base](int node) { return base + static_cast<std::uint32_t>(node - 1); };
        for (int i = 1; i <= mesh->NbNodes(); ++i) {
            const gp_Pnt at = mesh->Node(i).Transformed(place);
            gp_Vec normal = gp_Vec(mesh->Normal(i)).Transformed(place);
            if (turns) {
                normal.Reverse();
            }
            AddPoint(at, normal, region >= 0 ? region : RegionAt(near, at, normal));
        }
        for (int i = 1; i <= mesh->NbTriangles(); ++i) {
            int a = 0;
            int b = 0;
            int c = 0;
            mesh->Triangle(i).Get(a, b, c);
            if (turns) {
                std::swap(b, c);
            }
            motion_.triangles_.push_back({pointOf(a), pointOf(b), pointOf(c)});
        }
        for (TopExp_Explorer edges(face, TopAbs_EDGE); edges.More(); edges.Next()) {
            const TopoDS_Edge& edge = TopoDS::Edge(edges.Current());
            const auto line = BRep_Tool::PolygonOnTriangulation(edge, mesh, place);
            if (line.IsNull() || BRep_Tool::Degenerated(edge) || !drawn.insert(edge.TShape().get()).second) {
                continue;
            }
            auto& points = motion_.edges_.emplace_back();
            for (int i = 1; i <= line->NbNodes(); ++i) {
                points.push_back(pointOf(line->Node(i)));
            }
        }
    }

    void AddBendLines() {
        const auto numbers = NumberBends(sheet_.regions);
        for (std::size_t i = 0; i < sheet_.regions.size(); ++i) {
            const SheetRegion& bend = sheet_.regions[i];
            if (!bend.isBend) {
                continue;
            }
            const gp_Vec2d inFlat = AlongBend(bend);
            const gp_Vec along = gp_Vec(inFlat.X(), inFlat.Y(), 0.0).Transformed(bend.toFlat.Inverted());
            const gp_Vec normal =
                gp_Vec(0.0, 0.0, 1.0).Transformed(bend.toFlat.Inverted()).Rotated(bend.axis, 0.5 * bend.angle);
            for (const auto& [from, to] : MiddleSpans(bend)) {
                const auto first = static_cast<std::uint32_t>(motion_.points_.size());
                for (const double way : {from, to}) {
                    AddPoint(bend.start.Translated(along * way).Rotated(bend.axis, 0.5 * bend.angle), normal,
                             static_cast<int>(i));
                }
                motion_.bendLines_.push_back({numbers[i], first, first + 1});
            }
        }
        const int bends = numbers.empty() ? 0 : *std::max_element(numbers.begin(), numbers.end()) + 1;
        for (const auto& line : sheet_.placedMarks) {
            const auto& region = sheet_.regions[static_cast<std::size_t>(line.region)];
            const gp_Vec normal = gp_Vec(0.0, 0.0, 1.0).Transformed(region.toFlat.Inverted());
            const auto first = static_cast<std::uint32_t>(motion_.points_.size());
            AddPoint(line.from, normal, line.region);
            AddPoint(line.to, normal, line.region);
            motion_.bendLines_.push_back({bends + line.mark, first, first + 1});
        }
    }
};

kernel::Result<SheetMotion> SheetMetalEngine::MakeMotion(const DevelopmentPtr& development) {
    if (!development) {
        return kernel::Result<SheetMotion>::Failure("There is nothing to unfold");
    }
    return Guarded("The unfolding could not be shown", [&] { return SheetMotionBuilder(*development).Run(); });
}

} // namespace spark3d::sheetmetal
