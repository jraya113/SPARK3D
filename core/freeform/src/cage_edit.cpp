#include "spark3d/freeform/cage_edit.hpp"

#include "cage_fit.hpp"
#include "cage_join.hpp"
#include "cage_symmetry.hpp"
#include "subdivision.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>
#include <optional>
#include <set>

namespace spark3d::freeform {

using kernel::Vec3;
using Out = kernel::Result<Cage>;

namespace {

std::size_t At(int index) {
    return static_cast<std::size_t>(index);
}

/// The normal of a face, as long as twice its area.
Vec3 NormalOf(const Cage& cage, int face) {
    const auto& points = cage.faces[At(face)];
    Vec3 sum{};
    for (std::size_t i = 0; i < points.size(); ++i) {
        sum = Plus(sum, Cross(cage.points[At(points[i])], cage.points[At(points[(i + 1) % points.size()])]));
    }
    return sum;
}

Vec3 Turned(const Vec3& v, const Vec3& degrees) {
    const auto turn = [](double& a, double& b, double angle) {
        const double c = std::cos(angle * std::numbers::pi / 180.0);
        const double s = std::sin(angle * std::numbers::pi / 180.0);
        const double old = a;
        a = c * a - s * b;
        b = s * old + c * b;
    };
    Vec3 out = v;
    turn(out.y, out.z, degrees.x);
    turn(out.z, out.x, degrees.y);
    turn(out.x, out.y, degrees.z);
    return out;
}

/// Where the points of a selection go, by index.
Moves MovedPoints(const Cage& cage, const CageEdit& edit, const Mirror* mirror) {
    const auto frame = FrameOf(cage, edit.selection);
    const Vec3 shift = Plus(edit.offset, frame.normal, edit.alongNormal);
    Moves moved;
    for (const int p : PointsOf(cage, edit.selection)) {
        moved[p] = Plus(Plus(frame.middle, shift), Turned(Minus(cage.points[At(p)], frame.middle), edit.turnDegrees), edit.scale);
    }
    return OnBothSides(std::move(moved), mirror);
}

Out Extrude(Cage cage, const std::set<int>& faces, const std::map<int, Vec3>& moved) {
    const Net net(cage);
    std::vector<std::array<int, 2>> outline; // As the faces that are pulled out go around it
    for (const int f : faces) {
        const auto& face = cage.faces[At(f)];
        for (std::size_t i = 0; i < face.size(); ++i) {
            const int a = face[i];
            const int b = face[(i + 1) % face.size()];
            const auto& two = net.EdgeBetween(a, b).faces;
            if (std::any_of(two.begin(), two.end(), [&](int other) { return !faces.contains(other); }) || two.size() == 1) {
                outline.push_back({a, b});
            }
        }
    }
    if (outline.empty()) {
        return Out::Failure("Leave at least one face of the form unselected");
    }
    std::map<int, int> copy; // The points of the outline stay, and the faces get new ones.
    for (const auto& side : outline) {
        for (const int p : side) {
            if (!copy.contains(p)) {
                copy[p] = static_cast<int>(cage.points.size());
                cage.points.push_back(cage.points[At(p)]);
            }
        }
    }
    const auto now = [&](int p) { return copy.contains(p) ? copy.at(p) : p; };
    for (auto& crease : cage.creases) {
        const auto& two = net.EdgeBetween(crease[0], crease[1]).faces;
        if (std::all_of(two.begin(), two.end(), [&](int f) { return faces.contains(f); }) && two.size() == 2) {
            crease = EdgeOf(now(crease[0]), now(crease[1]));
        }
    }
    std::sort(cage.creases.begin(), cage.creases.end());
    for (const int f : faces) {
        for (int& p : cage.faces[At(f)]) {
            p = now(p);
        }
    }
    for (const auto& [a, b] : outline) {
        cage.faces.push_back({a, b, copy.at(b), copy.at(a)});
    }
    for (const auto& [p, place] : moved) {
        cage.points[At(now(p))] = place;
    }
    return Out::Success(std::move(cage));
}

/// Puts a point on each edge in `cut`, and divides every face that gets two of them.
void CutFaces(Cage& cage, const std::map<CageEdge, int>& cut) {
    const std::size_t count = cage.faces.size();
    for (std::size_t f = 0; f < count; ++f) {
        std::vector<int> face;
        std::vector<std::size_t> added;
        const auto old = cage.faces[f];
        for (std::size_t i = 0; i < old.size(); ++i) {
            face.push_back(old[i]);
            if (const auto on = cut.find(EdgeOf(old[i], old[(i + 1) % old.size()])); on != cut.end()) {
                added.push_back(face.size());
                face.push_back(on->second);
            }
        }
        if (added.size() == 2) {
            const auto from = static_cast<std::ptrdiff_t>(added[0]);
            const auto to = static_cast<std::ptrdiff_t>(added[1]);
            std::vector<int> half(face.begin() + from, face.begin() + to + 1);
            face.erase(face.begin() + from + 1, face.begin() + to);
            cage.faces.push_back(std::move(half));
        }
        cage.faces[f] = std::move(face);
    }
    std::vector<CageEdge> creases;
    for (const auto& crease : cage.creases) {
        if (const auto on = cut.find(crease); on != cut.end()) {
            creases.push_back(EdgeOf(crease[0], on->second));
            creases.push_back(EdgeOf(crease[1], on->second));
        } else {
            creases.push_back(crease);
        }
    }
    std::sort(creases.begin(), creases.end());
    cage.creases = std::move(creases);
}

/// Cuts the row of faces that crosses the edge from `a` to `b`.
Out InsertLoop(Cage cage, int a, int b, double position) {
    const Net net(cage);
    std::map<CageEdge, int> cut; // The new point on each edge
    std::set<int> crossed;
    const auto cutEdge = [&](int from, int to) {
        cut[EdgeOf(from, to)] = static_cast<int>(cage.points.size());
        const Vec3 start = cage.points[At(from)];
        cage.points.push_back(Plus(start, Minus(cage.points[At(to)], start), position));
    };
    cutEdge(a, b);
    for (const int first : net.EdgeBetween(a, b).faces) {
        int from = a;
        int to = b;
        int f = first;
        while (true) {
            const auto& face = cage.faces[At(f)];
            if (face.size() != 4) {
                break; // The row ends here, and this face gets one more point.
            }
            if (!crossed.insert(f).second) {
                return Out::Failure("The new edges would run through one face twice");
            }
            const auto i = static_cast<std::size_t>(std::find(face.begin(), face.end(), from) - face.begin());
            const bool ahead = face[(i + 1) % 4] == to;
            const int nextFrom = face[(i + (ahead ? 3 : 1)) % 4];
            const int nextTo = face[(i + 2) % 4];
            if (cut.contains(EdgeOf(nextFrom, nextTo))) {
                break; // All the way around
            }
            cutEdge(nextFrom, nextTo);
            from = nextFrom;
            to = nextTo;
            const auto& two = net.EdgeBetween(from, to).faces;
            if (two.size() < 2) {
                break;
            }
            f = two[0] == f ? two[1] : two[0];
        }
        if (crossed.size() > 1 && cut.size() == crossed.size()) {
            break; // The row is closed, so there is no second end to go to.
        }
    }

    CutFaces(cage, cut);
    return Out::Success(std::move(cage));
}

/// Puts a point on each of these edges and joins those that lie on one face.
Out JoinEdges(Cage cage, const std::vector<std::array<int, 2>>& edges, double position) {
    // Edges that lie across from each other in a face are cut in the same direction.
    std::map<CageEdge, int> from;
    std::set<CageEdge> chosen;
    for (const auto& [a, b] : edges) {
        chosen.insert(EdgeOf(a, b));
    }
    const auto follow = [&]() {
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto& face : cage.faces) {
                for (std::size_t i = 0; face.size() == 4 && i < 4; ++i) {
                    const auto here = from.find(EdgeOf(face[i], face[(i + 1) % 4]));
                    const auto there = EdgeOf(face[(i + 2) % 4], face[(i + 3) % 4]);
                    if (here != from.end() && chosen.contains(there) && !from.contains(there)) {
                        from[there] = here->second == face[i] ? face[(i + 3) % 4] : face[(i + 2) % 4];
                        changed = true;
                    }
                }
            }
        }
    };
    for (const auto& [a, b] : edges) {
        from.try_emplace(EdgeOf(a, b), a);
        follow();
    }
    std::map<CageEdge, int> cut;
    for (const auto& [edge, start] : from) {
        const int end = edge[0] == start ? edge[1] : edge[0];
        cut[edge] = static_cast<int>(cage.points.size());
        cage.points.push_back(Plus(cage.points[At(start)], Minus(cage.points[At(end)], cage.points[At(start)]), position));
    }
    CutFaces(cage, cut);
    return Out::Success(std::move(cage));
}

Out InsertLoops(const Cage& cage, const CageEdit& edit, const Mirror* mirror) {
    if (edit.selection.edges.empty()) {
        return Out::Failure("Select an edge of the form that the new edges cross");
    }
    if (!(edit.position > 0.01 && edit.position < 0.99)) {
        return Out::Failure("The new edges must lie between both ends of the edge");
    }
    std::vector<std::array<int, 2>> wanted;
    for (const auto& edge : edit.selection.edges) {
        wanted.push_back(edge);
        if (mirror) {
            wanted.push_back({mirror->PointAcross(edge[0]), mirror->PointAcross(edge[1])});
        }
    }
    if (!edit.wholeRow) {
        return JoinEdges(cage, wanted, edit.position);
    }
    Cage changed = cage;
    for (const auto& [a, b] : wanted) {
        const auto edges = EdgesOf(changed);
        if (!std::binary_search(edges.begin(), edges.end(), EdgeOf(a, b))) {
            continue; // An earlier one has cut it.
        }
        // An edge across the mirror is cut twice, so that both halves stay alike.
        const bool twice = mirror && mirror->PointAcross(a) == b && std::abs(edit.position - 0.5) > 1.0e-6;
        const double first = twice ? std::min(edit.position, 1.0 - edit.position) : edit.position;
        const int middle = static_cast<int>(changed.points.size());
        auto cut = InsertLoop(std::move(changed), a, b, first);
        if (cut && twice) {
            cut = InsertLoop(std::move(cut.value), middle, b, (1.0 - 2.0 * first) / (1.0 - first));
        }
        if (!cut) {
            return cut;
        }
        changed = std::move(cut.value);
    }
    return Out::Success(std::move(changed));
}

} // namespace

std::set<int> PointsOf(const Cage& cage, const CageSelection& selection) {
    std::set<int> points;
    for (const int f : selection.faces) {
        points.insert(cage.faces[At(f)].begin(), cage.faces[At(f)].end());
    }
    for (const auto& edge : selection.edges) {
        points.insert(edge.begin(), edge.end());
    }
    return points;
}

void Tidy(Cage& cage) {
    std::vector<int> place(cage.points.size(), -1);
    std::vector<Vec3> points;
    for (auto& face : cage.faces) {
        for (int& p : face) {
            if (place[At(p)] < 0) {
                place[At(p)] = 0;
            }
        }
    }
    for (std::size_t i = 0; i < place.size(); ++i) {
        if (place[i] == 0) {
            place[i] = static_cast<int>(points.size());
            points.push_back(cage.points[i]);
        }
    }
    for (auto& face : cage.faces) {
        for (int& p : face) {
            p = place[At(p)];
        }
    }
    cage.points = std::move(points);
    std::vector<CageEdge> creases;
    const auto edges = EdgesOf(cage);
    for (const auto& [a, b] : cage.creases) {
        const int from = place[At(a)];
        const int to = place[At(b)];
        if (from >= 0 && to >= 0 && std::binary_search(edges.begin(), edges.end(), EdgeOf(from, to))) {
            creases.push_back(EdgeOf(from, to));
        }
    }
    std::sort(creases.begin(), creases.end());
    creases.erase(std::unique(creases.begin(), creases.end()), creases.end());
    cage.creases = std::move(creases);
}

SelectionFrame FrameOf(const Cage& cage, const CageSelection& selection) {
    SelectionFrame frame;
    const auto points = PointsOf(cage, selection);
    if (points.empty()) {
        return frame;
    }
    for (const int p : points) {
        frame.middle = Plus(frame.middle, cage.points[At(p)], 1.0 / static_cast<double>(points.size()));
    }
    Vec3 normal{};
    double size = 0.0;
    const auto add = [&](int face) {
        const Vec3 n = NormalOf(cage, face);
        normal = Plus(normal, n);
        size += std::sqrt(Dot(n, n));
    };
    for (const int f : selection.faces) {
        add(f);
    }
    if (!selection.edges.empty()) {
        const Net net(cage);
        for (const auto& edge : selection.edges) {
            for (const int f : net.EdgeBetween(edge[0], edge[1]).faces) {
                add(f);
            }
        }
    }
    if (std::sqrt(Dot(normal, normal)) > 1.0e-6 * size) {
        frame.normal = UnitOf(normal);
    }
    return frame;
}

namespace {

/// Runs one change of a cage
class CageEditing {
public:
    CageEditing(const Cage& cage, const CageEdit& edit) : cage_(cage), edit_(edit) {}

    Out Run();

private:
    std::string Check();
    std::optional<Out> RunAction();

    const Cage& cage_;
    const CageEdit& edit_;
    CageSelection across_;
    std::set<int> faces_;
    const Mirror* both_ = nullptr;
    Out result_;
};

Out CageEditing::Run() {
    if (const std::string problem = Check(); !problem.empty()) {
        return Out::Failure(problem);
    }

    if (edit_.action == CageAction::Symmetry) {
        return SetSymmetry(cage_, edit_);
    }

    std::optional<Mirror> mirror;
    const auto& plane = cage_.symmetry ? cage_.symmetry : edit_.mirror;
    if (plane && !edit_.selection.IsEmpty()) {
        mirror.emplace(cage_, *plane);
        const auto found = mirror->Across(edit_.selection);
        if (!found) {
            return Out::Failure("The form has nothing that matches on the other side of the plane");
        }
        across_ = *found;
    }
    faces_ = std::set<int>(edit_.selection.faces.begin(), edit_.selection.faces.end());
    faces_.insert(across_.faces.begin(), across_.faces.end());

    both_ = mirror ? &*mirror : nullptr;

    result_ = Out::Success(cage_);
    if (auto early = RunAction()) {
        return std::move(*early);
    }
    if (result_) {
        if (const auto problem = CheckCage(result_.value); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (const auto problem = CarryOver(cage_, result_.value); !problem.empty()) {
            return Out::Failure(problem);
        }
    }
    return result_;
}

std::string CageEditing::Check() {
    if (const auto problem = CheckCage(cage_); !problem.empty()) {
        return problem;
    }
    const auto edges = EdgesOf(cage_);
    for (const int f : edit_.selection.faces) {
        if (f < 0 || At(f) >= cage_.faces.size()) {
            return "The form has no such face";
        }
    }
    for (const auto& edge : edit_.selection.edges) {
        if (!std::binary_search(edges.begin(), edges.end(), edge)) {
            return "The form has no such edge";
        }
    }
    const bool canBeWhole = edit_.action == CageAction::Refine || edit_.action == CageAction::Unfreeze || edit_.action == CageAction::Symmetry;
    if (!canBeWhole && edit_.selection.IsEmpty()) {
        return "Select faces or edges of the form";
    }
    for (const double value : {edit_.offset.x, edit_.offset.y, edit_.offset.z, edit_.alongNormal, edit_.turnDegrees.x,
                               edit_.turnDegrees.y, edit_.turnDegrees.z}) {
        if (!std::isfinite(value)) {
            return "Every value must be a number";
        }
    }
    if (!(edit_.scale > 1.0e-3 && edit_.scale < 1.0e3)) {
        return "The scale must be more than 0";
    }
    return {};
}

std::optional<Out> CageEditing::RunAction() {
    switch (edit_.action) {
    case CageAction::Move: result_ = Moved(cage_, MovedPoints(cage_, edit_, both_)); break;
    case CageAction::Slide: result_ = Slide(cage_, edit_, both_); break;
    case CageAction::Flatten: result_ = Flatten(cage_, edit_, both_); break;
    case CageAction::Straighten: result_ = Straighten(cage_, edit_, both_); break;
    case CageAction::PullTo: result_ = PullTo(cage_, edit_, both_); break;
    case CageAction::Match: result_ = Match(cage_, edit_, both_); break;
    case CageAction::Extrude:
        if (faces_.empty() || !edit_.selection.edges.empty()) {
            return Out::Failure("Select faces of the form to pull out");
        }
        result_ = Extrude(cage_, faces_, MovedPoints(cage_, edit_, both_));
        break;
    case CageAction::InsertLoop:
        result_ = InsertLoops(cage_, edit_, both_);
        break;
    case CageAction::Crease:
    case CageAction::Smooth: {
        std::set<CageEdge> wanted(edit_.selection.edges.begin(), edit_.selection.edges.end());
        wanted.insert(across_.edges.begin(), across_.edges.end());
        const Net net(cage_);
        for (const auto& edge : net.Edges()) { // Of faces, the edges around them
            if (std::count_if(edge.faces.begin(), edge.faces.end(), [&](int f) { return faces_.contains(f); }) == 1) {
                wanted.insert(edge.points);
            }
        }
        std::set<CageEdge> creases(cage_.creases.begin(), cage_.creases.end());
        for (const auto& edge : wanted) {
            if (edit_.action == CageAction::Smooth) {
                creases.erase(edge);
            } else if (net.EdgeBetween(edge[0], edge[1]).faces.size() == 2) { // A border is always sharp.
                creases.insert(edge);
            }
        }
        result_.value.creases.assign(creases.begin(), creases.end());
        if (result_.value.creases == cage_.creases) {
            return Out::Failure(edit_.action == CageAction::Smooth ? "These edges are smooth already" : "These edges are sharp already");
        }
        break;
    }
    case CageAction::Delete:
        if (faces_.empty()) {
            return Out::Failure("Select faces of the form to delete");
        }
        for (auto f = faces_.rbegin(); f != faces_.rend(); ++f) {
            result_.value.faces.erase(result_.value.faces.begin() + *f);
        }
        Tidy(result_.value);
        break;
    case CageAction::Refine:
        if (!edit_.selection.edges.empty()) {
            return Out::Failure("Select only faces of the form to divide");
        }
        if (faces_.empty()) {
            result_.value = RefineAll(cage_);
            const auto problem = CheckCage(result_.value);
            return problem.empty() ? result_ : Out::Failure(problem);
        }
        result_.value = RefineFaces(cage_, faces_);
        break;
    case CageAction::Freeze:
        result_.value.frozen = Frozen(cage_, edit_.selection, across_);
        return result_;
    case CageAction::Unfreeze:
        if (cage_.frozen.empty()) {
            return Out::Failure("No part of the form is frozen");
        }
        result_.value.frozen = edit_.selection.IsEmpty() ? std::vector<int>{} : Unfrozen(cage_, edit_.selection, across_);
        return result_;
    case CageAction::Symmetry: break; // Is done already.
    case CageAction::Bridge:
        result_ = Bridge(cage_, edit_, across_);
        break;
    case CageAction::Fill:
        result_ = Fill(cage_, edit_, across_);
        break;
    case CageAction::Weld:
        result_ = Weld(cage_, edit_, across_);
        break;
    case CageAction::Collapse:
        result_ = Collapse(cage_, edit_, across_);
        break;
    }
    return std::nullopt;
}

} // namespace

Out Edit(const Cage& cage, const CageEdit& edit) {
    return CageEditing(cage, edit).Run();
}

} // namespace spark3d::freeform
