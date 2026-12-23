#include "spark3d/freeform/cage_edit.hpp"

#include "cage_fit.hpp"
#include "cage_join.hpp"
#include "cage_symmetry.hpp"
#include "subdivision.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>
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

Out Edit(const Cage& cage, const CageEdit& edit) {
    if (const auto problem = CheckCage(cage); !problem.empty()) {
        return Out::Failure(problem);
    }
    const auto edges = EdgesOf(cage);
    for (const int f : edit.selection.faces) {
        if (f < 0 || At(f) >= cage.faces.size()) {
            return Out::Failure("The form has no such face");
        }
    }
    for (const auto& edge : edit.selection.edges) {
        if (!std::binary_search(edges.begin(), edges.end(), edge)) {
            return Out::Failure("The form has no such edge");
        }
    }
    const bool canBeWhole = edit.action == CageAction::Refine || edit.action == CageAction::Unfreeze || edit.action == CageAction::Symmetry;
    if (!canBeWhole && edit.selection.IsEmpty()) {
        return Out::Failure("Select faces or edges of the form");
    }
    for (const double value : {edit.offset.x, edit.offset.y, edit.offset.z, edit.alongNormal, edit.turnDegrees.x, edit.turnDegrees.y, edit.turnDegrees.z}) {
        if (!std::isfinite(value)) {
            return Out::Failure("Every value must be a number");
        }
    }
    if (!(edit.scale > 1.0e-3 && edit.scale < 1.0e3)) {
        return Out::Failure("The scale must be more than 0");
    }

    if (edit.action == CageAction::Symmetry) {
        return SetSymmetry(cage, edit);
    }

    std::optional<Mirror> mirror;
    CageSelection across;
    const auto& plane = cage.symmetry ? cage.symmetry : edit.mirror;
    if (plane && !edit.selection.IsEmpty()) {
        mirror.emplace(cage, *plane);
        const auto found = mirror->Across(edit.selection);
        if (!found) {
            return Out::Failure("The form has nothing that matches on the other side of the plane");
        }
        across = *found;
    }
    std::set<int> faces(edit.selection.faces.begin(), edit.selection.faces.end());
    faces.insert(across.faces.begin(), across.faces.end());

    const Mirror* both = mirror ? &*mirror : nullptr;

    Out result = Out::Success(cage);
    switch (edit.action) {
    case CageAction::Move: result = Moved(cage, MovedPoints(cage, edit, both)); break;
    case CageAction::Slide: result = Slide(cage, edit, both); break;
    case CageAction::Flatten: result = Flatten(cage, edit, both); break;
    case CageAction::Straighten: result = Straighten(cage, edit, both); break;
    case CageAction::PullTo: result = PullTo(cage, edit, both); break;
    case CageAction::Match: result = Match(cage, edit, both); break;
    case CageAction::Extrude:
        if (faces.empty() || !edit.selection.edges.empty()) {
            return Out::Failure("Select faces of the form to pull out");
        }
        result = Extrude(cage, faces, MovedPoints(cage, edit, both));
        break;
    case CageAction::InsertLoop:
        result = InsertLoops(cage, edit, both);
        break;
    case CageAction::Crease:
    case CageAction::Smooth: {
        std::set<CageEdge> wanted(edit.selection.edges.begin(), edit.selection.edges.end());
        wanted.insert(across.edges.begin(), across.edges.end());
        const Net net(cage);
        for (const auto& edge : net.Edges()) { // Of faces, the edges around them
            if (std::count_if(edge.faces.begin(), edge.faces.end(), [&](int f) { return faces.contains(f); }) == 1) {
                wanted.insert(edge.points);
            }
        }
        std::set<CageEdge> creases(cage.creases.begin(), cage.creases.end());
        for (const auto& edge : wanted) {
            if (edit.action == CageAction::Smooth) {
                creases.erase(edge);
            } else if (net.EdgeBetween(edge[0], edge[1]).faces.size() == 2) { // A border is always sharp.
                creases.insert(edge);
            }
        }
        result.value.creases.assign(creases.begin(), creases.end());
        if (result.value.creases == cage.creases) {
            return Out::Failure(edit.action == CageAction::Smooth ? "These edges are smooth already" : "These edges are sharp already");
        }
        break;
    }
    case CageAction::Delete:
        if (faces.empty()) {
            return Out::Failure("Select faces of the form to delete");
        }
        for (auto f = faces.rbegin(); f != faces.rend(); ++f) {
            result.value.faces.erase(result.value.faces.begin() + *f);
        }
        Tidy(result.value);
        break;
    case CageAction::Refine:
        if (!edit.selection.edges.empty()) {
            return Out::Failure("Select only faces of the form to divide");
        }
        if (faces.empty()) {
            result.value = RefineAll(cage);
            const auto problem = CheckCage(result.value);
            return problem.empty() ? result : Out::Failure(problem);
        }
        result.value = RefineFaces(cage, faces);
        break;
    case CageAction::Freeze:
        result.value.frozen = Frozen(cage, edit.selection, across);
        return result;
    case CageAction::Unfreeze:
        if (cage.frozen.empty()) {
            return Out::Failure("No part of the form is frozen");
        }
        result.value.frozen = edit.selection.IsEmpty() ? std::vector<int>{} : Unfrozen(cage, edit.selection, across);
        return result;
    case CageAction::Symmetry: break; // Is done already.
    case CageAction::Bridge:
        result = Bridge(cage, edit, across);
        break;
    case CageAction::Fill:
        result = Fill(cage, edit, across);
        break;
    case CageAction::Weld:
        result = Weld(cage, edit, across);
        break;
    case CageAction::Collapse:
        result = Collapse(cage, edit, across);
        break;
    }
    if (result) {
        if (const auto problem = CheckCage(result.value); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (const auto problem = CarryOver(cage, result.value); !problem.empty()) {
            return Out::Failure(problem);
        }
    }
    return result;
}

} // namespace spark3d::freeform
