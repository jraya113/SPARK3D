// Puts points of a cage onto lines, planes and other geometry, and divides faces without changing the surface.
#include "cage_fit.hpp"

#include "measured_line.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_Surface.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <string>

namespace spark3d::freeform {

using kernel::Vec3;
using Out = kernel::Result<Cage>;

namespace {

std::size_t At(int index) {
    return static_cast<std::size_t>(index);
}

gp_Pnt ToPoint(const Vec3& p) {
    return {p.x, p.y, p.z};
}
Vec3 FromPoint(const gp_XYZ& p) {
    return {p.X(), p.Y(), p.Z()};
}

/// Edges of a cage that join end to end.
struct Row {
    std::vector<int> points; // A closed one does not repeat its first point.
    bool closed = false;
};

/// The rows that a selection of edges makes up, or the reason why it makes none.
kernel::Result<std::vector<Row>> RowsOf(const std::vector<CageEdge>& selected) {
    using Rows = kernel::Result<std::vector<Row>>;
    std::map<int, std::set<int>> next;
    for (const auto& [a, b] : selected) {
        next[a].insert(b);
        next[b].insert(a);
    }
    if (next.empty()) {
        return Rows::Failure("Select edges of the form");
    }
    std::vector<Row> rows;
    const auto follow = [&](int start) {
        Row row{{start}, false};
        for (int at = start; !next.at(at).empty();) {
            const int to = *next.at(at).begin();
            next.at(at).erase(to);
            next.at(to).erase(at);
            if (to == start) {
                row.closed = true;
                break;
            }
            row.points.push_back(to);
            at = to;
        }
        rows.push_back(std::move(row));
    };
    std::vector<int> ends;
    for (const auto& [p, others] : next) {
        if (others.size() > 2) {
            return Rows::Failure("Select edges that follow each other, without a branch");
        }
        if (others.size() == 1) {
            ends.push_back(p);
        }
    }
    for (const int p : ends) {
        if (!next.at(p).empty()) {
            follow(p);
        }
    }
    for (const auto& [p, others] : next) {
        if (!others.empty()) {
            follow(p);
        }
    }
    return Rows::Success(std::move(rows));
}

/// The points before and after one in a face.
std::array<int, 2> Beside(const std::vector<int>& face, int point) {
    const auto n = face.size();
    const auto i = static_cast<std::size_t>(std::find(face.begin(), face.end(), point) - face.begin());
    return {face[(i + n - 1) % n], face[(i + 1) % n]};
}

/// Where the surface of a target runs on to beyond its border, at right angles to the border.
std::optional<Vec3> Onwards(const TopoDS_Face& face, const Vec3& at, const Vec3& along) {
    const Handle(Geom_Surface) surface = BRep_Tool::Surface(face);
    GeomAPI_ProjectPointOnSurf nearest(ToPoint(at), surface);
    if (nearest.NbPoints() == 0) {
        return std::nullopt;
    }
    double u = 0.0;
    double v = 0.0;
    nearest.LowerDistanceParameters(u, v);
    gp_Pnt p;
    gp_Vec du;
    gp_Vec dv;
    surface->D1(u, v, p, du, dv);
    const Vec3 out = UnitOf(Cross(UnitOf(FromPoint(du.Crossed(dv).XYZ())), along));
    if (Dot(out, out) < 0.5) {
        return std::nullopt;
    }
    // The face itself lies on the other side.
    const double step = 1.0e-3 * (1.0 + LengthOf(at));
    const auto distanceTo = [&](double side) {
        const BRepExtrema_DistShapeShape apart(BRepBuilderAPI_MakeVertex(ToPoint(Plus(at, out, side * step))).Vertex(), face);
        return apart.IsDone() ? apart.Value() : 0.0;
    };
    return Times(distanceTo(1.0) >= distanceTo(-1.0) ? 1.0 : -1.0, out);
}

} // namespace

Out Moved(Cage cage, const Moves& moves) {
    std::size_t moved = 0;
    for (const auto& [p, place] : moves) {
        if (!std::binary_search(cage.frozen.begin(), cage.frozen.end(), p)) {
            cage.points[At(p)] = place;
            ++moved;
        }
    }
    return moved > 0 ? Out::Success(std::move(cage)) : Out::Failure("This part of the form is frozen");
}

Out Slide(const Cage& cage, const CageEdit& edit, const Mirror* mirror) {
    if (!edit.selection.faces.empty()) {
        return Out::Failure("Select only edges of the form to slide");
    }
    if (!(edit.position > -0.99 && edit.position < 0.99)) {
        return Out::Failure("Edges can slide by less than the way to the edges beside them");
    }
    const auto rows = RowsOf(edit.selection.edges);
    if (!rows) {
        return Out::Failure(rows.error);
    }
    const Net net(cage);
    const std::set<CageEdge> chosen(edit.selection.edges.begin(), edit.selection.edges.end());
    Moves moves;
    for (const auto& row : rows.value) {
        std::map<int, std::set<int>> beside; // On the side that it slides to
        const std::size_t n = row.points.size();
        for (std::size_t i = 0; i + (row.closed ? 0 : 1) < n; ++i) {
            const int a = row.points[i];
            const int b = row.points[(i + 1) % n];
            for (const int f : net.EdgeBetween(a, b).faces) {
                const auto& face = cage.faces[At(f)];
                const bool isLeft = Beside(face, a)[1] == b;
                if (isLeft == (edit.position > 0.0)) {
                    beside[a].insert(Beside(face, a)[isLeft ? 0 : 1]);
                    beside[b].insert(Beside(face, b)[isLeft ? 1 : 0]);
                }
            }
        }
        for (const int p : row.points) {
            Vec3 middle{};
            double count = 0.0;
            for (const int other : beside[p]) {
                if (!chosen.contains(EdgeOf(p, other))) {
                    middle = Plus(middle, cage.points[At(other)]);
                    count += 1.0;
                }
            }
            if (count == 0.0) {
                return Out::Failure("There is no edge on that side to slide to");
            }
            const Vec3& from = cage.points[At(p)];
            moves[p] = Plus(from, Minus(Times(1.0 / count, middle), from), std::abs(edit.position));
        }
    }
    return Moved(cage, OnBothSides(std::move(moves), mirror));
}

Out Flatten(const Cage& cage, const CageEdit& edit, const Mirror* mirror) {
    const auto frame = FrameOf(cage, edit.selection);
    if (Dot(frame.normal, frame.normal) < 0.5) {
        return Out::Failure("The selection faces all ways, so it has no plane");
    }
    Moves moves;
    for (const int p : PointsOf(cage, edit.selection)) {
        const Vec3& at = cage.points[At(p)];
        moves[p] = Plus(at, frame.normal, -Dot(Minus(at, frame.middle), frame.normal));
    }
    return Moved(cage, OnBothSides(std::move(moves), mirror));
}

Out Straighten(const Cage& cage, const CageEdit& edit, const Mirror* mirror) {
    if (!edit.selection.faces.empty()) {
        return Out::Failure("Select only edges of the form to straighten");
    }
    const auto rows = RowsOf(edit.selection.edges);
    if (!rows) {
        return Out::Failure(rows.error);
    }
    Moves moves;
    for (const auto& row : rows.value) {
        const Vec3 from = cage.points[At(row.points.front())];
        const Vec3 along = Minus(cage.points[At(row.points.back())], from);
        if (row.closed || row.points.size() < 3 || LengthOf(along) < 1.0e-9) {
            return Out::Failure("Select at least two edges that follow each other and do not go all the way around");
        }
        for (const int p : row.points) {
            const double t = Dot(Minus(cage.points[At(p)], from), along) / Dot(along, along);
            moves[p] = Plus(from, along, t);
        }
    }
    return Moved(cage, OnBothSides(std::move(moves), mirror));
}

Out PullTo(const Cage& cage, const CageEdit& edit, const Mirror* mirror) {
    if (edit.target.IsNull()) {
        return Out::Failure("Select a face to pull the form to");
    }
    try {
        const TopoDS_Shape& target = kernel::OcctShape(edit.target);
        const auto at = SurfaceAt(cage);
        Moves places;
        for (const int p : PointsOf(cage, edit.selection)) {
            const BRepExtrema_DistShapeShape nearest(BRepBuilderAPI_MakeVertex(ToPoint(at[At(p)])).Vertex(), target);
            if (!nearest.IsDone() || nearest.NbSolution() < 1) {
                return Out::Failure("The form cannot be pulled to this face");
            }
            places[p] = FromPoint(nearest.PointOnShape2(1).XYZ());
        }
        places = OnBothSides(std::move(places), mirror);
        std::erase_if(places, [&](const auto& place) { return std::binary_search(cage.frozen.begin(), cage.frozen.end(), place.first); });
        if (places.empty()) {
            return Out::Failure("This part of the form is frozen");
        }
        Cage changed = cage;
        PullThrough(changed, places);
        return Out::Success(std::move(changed));
    } catch (const Standard_Failure& failure) {
        return Out::Failure(std::string("The form cannot be pulled to this face: ") + failure.what());
    }
}

namespace {

/// Moves an open edge of a cage to a given edge
class CageMatching {
public:
    CageMatching(const Cage& cage, const CageEdit& edit, const Mirror* mirror) : cage_(cage), edit_(edit), mirror_(mirror) {}

    Out Run();

private:
    std::string FindRow();
    std::string FindStart(const MeasuredLine& line, Moves& places, std::vector<Vec3>& onwards);
    Out SmoothSecondRow(std::vector<std::vector<int>>& inside, std::vector<double>& length, const std::vector<Vec3>& onwards, Cage& changed);

    const Cage& cage_;
    const CageEdit& edit_;
    const Mirror* mirror_;
    Net net_{cage_};
    std::set<CageEdge> border_;
    std::set<CageEdge> wanted_;
    std::vector<CageEdge> open_;
    const Row* row_ = nullptr;
    std::size_t n_ = 0;
};

Out CageMatching::Run() {
    for (const auto& edge : net_.Edges()) {
        if (edge.faces.size() == 1) {
            border_.insert(edge.points);
        }
    }
    if (!edit_.selection.faces.empty() || !std::all_of(edit_.selection.edges.begin(), edit_.selection.edges.end(),
                                                       [&](const auto& e) { return border_.contains(e); })) {
        return Out::Failure("Select open edges of the form, where a face is missing");
    }
    wanted_ = std::set<CageEdge>(edit_.selection.edges.begin(), edit_.selection.edges.end());
    open_ = std::vector<CageEdge>(wanted_.begin(), wanted_.end());
    if (const std::string problem = FindRow(); !problem.empty()) {
        return Out::Failure(problem);
    }
    try {
        const MeasuredLine line(kernel::OcctShape(edit_.target));
        if (line.Length() < 1.0e-6) {
            return Out::Failure("The edges to match do not join up");
        }
        if (line.IsClosed() != row_->closed) {
            return Out::Failure(row_->closed ? "The open edges go all the way around, but the edge to match does not"
                                             : "The edge to match goes all the way around, but the open edges do not");
        }
        Moves places;
        std::vector<Vec3> onwards;
        if (const std::string problem = FindStart(line, places, onwards); !problem.empty()) {
            return Out::Failure(problem);
        }
        for (const auto& [p, place] : places) {
            if (std::binary_search(cage_.frozen.begin(), cage_.frozen.end(), p)) {
                return Out::Failure("This part of the form is frozen");
            }
        }
        places = OnBothSides(std::move(places), mirror_);
        Cage changed = cage_;
        PullThrough(changed, places);
        if (onwards.empty()) {
            return Out::Success(std::move(changed));
        }

        // Next to the border, the slope of the surface at a point is that of the cage there and at both
        // neighbors, with the weights 1, 4 and 1. Each edge into the form is turned so that the sum fits.
        std::vector<std::vector<int>> inside(n_);
        std::vector<double> length(n_);
        return SmoothSecondRow(inside, length, onwards, changed);
    } catch (const Standard_Failure& failure) {
        return Out::Failure(std::string("The form cannot be matched to this edge: ") + failure.what());
    }
}

std::string CageMatching::FindRow() {
    while (edit_.wholeOpenings && !open_.empty()) {
        const auto [a, b] = open_.back();
        open_.pop_back();
        for (const int p : {a, b}) {
            if (net_.FacesAt(p).size() < 2) {
                continue; // The corner of a sheet
            }
            for (const int e : net_.EdgesAt(p)) {
                if (const auto& next = net_.Edges()[At(e)].points; border_.contains(next) && wanted_.insert(next).second) {
                    open_.push_back(next);
                }
            }
        }
    }
    const auto rows = RowsOf({wanted_.begin(), wanted_.end()});
    if (!rows || rows.value.size() != 1) {
        return rows ? "Select one row of open edges" : rows.error;
    }
    row_ = &rows.value.front();
    n_ = row_->points.size();
    return {};
}

std::string CageMatching::FindStart(const MeasuredLine& line, Moves& places, std::vector<Vec3>& onwards) {
    // The points keep their share of the length, in the direction and from the start that move them least.
    const auto at = SurfaceAt(cage_);
    std::vector<double> share{0.0};
    for (std::size_t i = 0; i + (row_->closed ? 0 : 1) < n_; ++i) {
        share.push_back(share.back() + LengthOf(Minus(at[At(row_->points[(i + 1) % n_])], at[At(row_->points[i])])));
    }
    for (auto& s : share) {
        s /= std::max(share.back(), 1.0e-9);
    }
    double bestStart = 0.0;
    double bestTurn = 1.0;
    double least = std::numeric_limits<double>::max();
    const int starts = line.IsClosed() ? 72 : 1;
    for (int s = 0; s < starts; ++s) {
        for (const double turn : {1.0, -1.0}) {
            const double start = line.IsClosed() ? static_cast<double>(s) / starts : turn > 0.0 ? 0.0
                                                                                                : 1.0;
            double sum = 0.0;
            for (std::size_t i = 0; i < n_; ++i) {
                const Vec3 apart = Minus(line.PointAt(start + turn * share[i]), at[At(row_->points[i])]);
                sum += Dot(apart, apart);
            }
            if (sum < least * (1.0 - 1.0e-9)) {
                least = sum;
                bestStart = start;
                bestTurn = turn;
            }
        }
    }
    for (std::size_t i = 0; i < n_; ++i) {
        const double t = bestStart + bestTurn * share[i];
        places[row_->points[i]] = line.PointAt(t);
        if (!edit_.targetFace.IsNull()) {
            const TopoDS_Shape& face = kernel::OcctShape(edit_.targetFace);
            const auto out = face.ShapeType() == TopAbs_FACE ? Onwards(TopoDS::Face(face), line.PointAt(t), line.DirectionAt(t)) : std::nullopt;
            if (!out) {
                return "The form cannot run on smoothly from this face";
            }
            onwards.push_back(*out);
        }
    }
    return {};
}

Out CageMatching::SmoothSecondRow(std::vector<std::vector<int>>& inside, std::vector<double>& length,
                                  const std::vector<Vec3>& onwards, Cage& changed) {
    for (std::size_t i = 0; i < n_; ++i) {
        const int p = row_->points[i];
        for (const int e : net_.EdgesAt(p)) {
            const auto& edge = net_.Edges()[At(e)];
            if (!wanted_.contains(edge.points)) {
                inside[i].push_back(edge.points[0] == p ? edge.points[1] : edge.points[0]);
                length[i] += LengthOf(Minus(cage_.points[At(inside[i].back())], cage_.points[At(p)]));
            }
        }
        if (inside[i].size() > 1) {
            return Out::Failure("The form can only run on smoothly where its faces meet the open edges side by side");
        }
    }
    std::vector<Vec3> slope(n_);
    for (std::size_t i = 0; i < n_; ++i) {
        slope[i] = Times(length[i], onwards[i]);
    }
    const auto goal = slope;
    for (int round = 0; round < 60; ++round) {
        const auto old = slope;
        for (std::size_t i = 0; i < n_; ++i) {
            const bool isEnd = !row_->closed && (i == 0 || i + 1 == n_);
            if (inside[i].empty() || isEnd) {
                continue;
            }
            const Vec3 sum = Times(1.0 / 6.0, Plus(Plus(Times(4.0, old[i]), old[(i + n_ - 1) % n_]), old[(i + 1) % n_]));
            // Only the direction has to fit, so the length may be what it is.
            const Vec3 fit = Times(Dot(sum, goal[i]) / std::max(Dot(goal[i], goal[i]), 1.0e-18), goal[i]);
            slope[i] = Plus(old[i], Minus(fit, sum));
        }
    }
    Moves second;
    for (std::size_t i = 0; i < n_; ++i) {
        if (!inside[i].empty()) {
            second[inside[i].front()] = Plus(changed.points[At(row_->points[i])], slope[i]);
        }
    }
    return Moved(std::move(changed), OnBothSides(std::move(second), mirror_));
}

} // namespace

Out Match(const Cage& cage, const CageEdit& edit, const Mirror* mirror) {
    if (edit.target.IsNull()) {
        return Out::Failure("Select an edge of another body to match");
    }
    return CageMatching(cage, edit, mirror).Run();
}

double LargestGap(const Cage& cage, const std::vector<CageEdge>& edges, const kernel::Shape& target) {
    const auto body = ShapeOf(cage);
    if (!body || target.IsNull()) {
        return std::numeric_limits<double>::infinity();
    }
    const auto all = EdgesOf(cage);
    double most = 0.0;
    try {
        std::size_t e = 0;
        std::set<const void*> seen;
        for (TopExp_Explorer it(kernel::OcctShape(body.value.shape), TopAbs_EDGE); it.More(); it.Next()) {
            const TopoDS_Edge edge = TopoDS::Edge(it.Current());
            if (!seen.insert(edge.TShape().get()).second) {
                continue;
            }
            const int inCage = body.value.edges[e++];
            if (inCage < 0 || std::find(edges.begin(), edges.end(), all[At(inCage)]) == edges.end()) {
                continue;
            }
            const BRepAdaptor_Curve curve(edge);
            for (const double t : {0.0, 0.25, 0.5, 0.75}) {
                const BRepExtrema_DistShapeShape apart(BRepBuilderAPI_MakeVertex(curve.Value(t)).Vertex(), kernel::OcctShape(target));
                most = std::max(most, apart.Value());
            }
        }
    } catch (const Standard_Failure&) {
        return std::numeric_limits<double>::infinity();
    }
    return most;
}

kernel::Shape FaceBeside(const kernel::Shape& body, int edge, const Vec3& towards, bool other) {
    if (body.IsNull()) {
        return {};
    }
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(kernel::OcctShape(body), TopAbs_EDGE, edges);
    if (edge < 0 || edge >= edges.Extent()) {
        return {};
    }
    std::vector<TopoDS_Shape> faces;
    for (TopExp_Explorer face(kernel::OcctShape(body), TopAbs_FACE); face.More(); face.Next()) {
        for (TopExp_Explorer own(face.Current(), TopAbs_EDGE); own.More(); own.Next()) {
            if (own.Current().IsSame(edges(edge + 1))) {
                faces.push_back(face.Current());
                break;
            }
        }
    }
    if (faces.empty()) {
        return {};
    }
    const MeasuredLine line(edges(edge + 1));
    const Vec3 middle = line.PointAt(0.5);
    std::vector<double> fit;
    for (const auto& face : faces) {
        const auto out = Onwards(TopoDS::Face(face), middle, line.DirectionAt(0.5));
        fit.push_back(out ? Dot(*out, UnitOf(Minus(towards, middle))) : -2.0);
    }
    const auto best = (other ? std::min_element(fit.begin(), fit.end()) : std::max_element(fit.begin(), fit.end())) - fit.begin();
    return kernel::FromOcctShape(faces[static_cast<std::size_t>(best)]);
}

Cage RefineFaces(const Cage& cage, const std::set<int>& faces) {
    const Net net(cage);
    const auto finer = Subdivide(cage).cage;
    const auto at = SurfaceAt(finer);
    const int points = static_cast<int>(cage.points.size());
    const int count = static_cast<int>(cage.faces.size());

    Cage out = cage;
    out.faces.clear();
    std::map<int, Vec3> places;
    for (int p = 0; p < points; ++p) {
        places[p] = at[At(p)];
    }
    const auto add = [&](int inFiner) {
        const int p = static_cast<int>(out.points.size());
        out.points.push_back(finer.points[At(inFiner)]);
        places[p] = at[At(inFiner)];
        return p;
    };
    std::map<CageEdge, int> middle;
    for (const int f : faces) {
        const auto& face = cage.faces[At(f)];
        for (std::size_t i = 0; i < face.size(); ++i) {
            const auto edge = EdgeOf(face[i], face[(i + 1) % face.size()]);
            if (!middle.contains(edge)) {
                middle[edge] = add(points + count + net.EdgeIndex(edge[0], edge[1]));
            }
        }
    }
    for (int f = 0; f < count; ++f) {
        const auto& face = cage.faces[At(f)];
        const std::size_t n = face.size();
        if (faces.contains(f)) {
            const int center = add(points + f);
            for (std::size_t i = 0; i < n; ++i) {
                out.faces.push_back({face[i], middle.at(EdgeOf(face[i], face[(i + 1) % n])), center, middle.at(EdgeOf(face[(i + n - 1) % n], face[i]))});
            }
            continue;
        }
        std::vector<int> wider; // A neighbor gets the new points on its edges.
        for (std::size_t i = 0; i < n; ++i) {
            wider.push_back(face[i]);
            if (const auto on = middle.find(EdgeOf(face[i], face[(i + 1) % n])); on != middle.end()) {
                wider.push_back(on->second);
            }
        }
        out.faces.push_back(std::move(wider));
    }
    out.creases.clear();
    for (const auto& crease : cage.creases) {
        if (const auto on = middle.find(crease); on != middle.end()) {
            out.creases.push_back(EdgeOf(crease[0], on->second));
            out.creases.push_back(EdgeOf(crease[1], on->second));
        } else {
            out.creases.push_back(crease);
        }
    }
    std::sort(out.creases.begin(), out.creases.end());
    for (const int p : cage.frozen) {
        places.erase(p);
    }
    PullThrough(out, places);
    return out;
}

} // namespace spark3d::freeform
