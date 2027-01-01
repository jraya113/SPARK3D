#include "design_replay.hpp"

#include <NCollection_IndexedDataMap.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Rounded and beveled edges of a replayed part.
namespace spark3d::recognition::replay {

using cadir::At;
using cadir::Kind;
namespace param = document::param;

std::vector<std::string> Replay::EdgesAt(const Json& witness) const {
    const auto point = Design::PointIn(At(witness, "point"));
    const Json& ends = At(witness, "endpoints");
    const Json& curves = At(witness, "curves");
    const auto first = ends.is_array() && ends.size() == 2 ? Design::PointIn(ends[0]) : std::nullopt;
    const auto last = first ? Design::PointIn(ends[1]) : std::nullopt;
    const Json* round = nullptr;
    if (curves.is_array() && curves.size() == 1 && Kind(curves[0]) == "circle") {
        round = &curves[0];
    }
    const auto liesOn = [&](const gp_Pnt& p) {
        if (round) {
            const auto center = Design::PointIn(At(*round, "center"));
            const auto axis = Design::DirectionIn(At(*round, "axis"));
            const Json& radius = At(*round, "radius");
            if (!center || !axis || !radius.is_number() || !first || !last || first->Distance(*last) > kSamePlace) {
                return false; // A part of a circle has only its middle to go by.
            }
            return std::abs(Along(*axis, p) - Along(*axis, *center)) < kSamePlace &&
                   std::abs(p.Distance(*center) - radius.get<double>()) < kSamePlace;
        }
        return first && last && first->Distance(*last) > kSamePlace &&
               std::abs(first->Distance(p) + p.Distance(*last) - first->Distance(*last)) < kSamePlace &&
               gp_Lin(*first, gp_Dir(gp_Vec(*first, *last))).Distance(p) < kSamePlace;
    };
    std::vector<std::string> out;
    const TopoDS_Shape body = Body();
    const ShapeMap edges = SubShapes(body, TopAbs_EDGE);
    for (const auto& edge : Session().ListEdges(bodyId_)) {
        const TopoDS_Edge candidate = TopoDS::Edge(edges.FindKey(edge.currentIndex + 1));
        const bool found = Try(false, [&] {
            return (point && DistanceToSurface(*point, candidate) < kSamePlace) ||
                   (liesOn(PointOn(candidate, 0.5)) && liesOn(PointOn(candidate, 0.2)));
        });
        if (found) {
            out.push_back(edge.id);
        }
    }
    return out;
}

std::vector<std::string> Replay::EdgesTakenOff(const Blend& blend) const {
    std::vector<std::string> out;
    const TopoDS_Shape body = Body();
    const ShapeMap edges = SubShapes(body, TopAbs_EDGE);
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> beside;
    TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, beside);
    for (const auto& edge : Session().ListEdges(bodyId_)) {
        const TopoDS_Edge candidate = TopoDS::Edge(edges.FindKey(edge.currentIndex + 1));
        const auto& faces = beside.FindFromKey(candidate);
        if (faces.Extent() != 2) {
            continue;
        }
        const bool found = Try(false, [&] {
            for (const double t : {0.5, 0.23, 0.77}) {
                const gp_Pnt p = PointOn(candidate, t);
                const auto a = NormalAt(TopoDS::Face(faces.First()), p);
                const auto b = NormalAt(TopoDS::Face(faces.Last()), p);
                const double turn = a && b ? a->Angle(*b) : 0.0;
                if (turn < 0.02 || turn > std::numbers::pi - 0.02) {
                    continue;
                }
                const double gap = blend.Gap(turn);
                if (std::abs(DistanceToSurface(p, original_) - gap) < std::max(1.0e-4, 0.01 * gap)) {
                    return true;
                }
            }
            return false;
        });
        if (found) {
            out.push_back(edge.id);
        }
    }
    return out;
}

std::vector<Replay::EdgeIds> Replay::EdgesOf(const Json& selection, const Blend& blend) const {
    const auto add = [](EdgeIds& to, const EdgeIds& more) {
        for (const auto& id : more) {
            if (std::find(to.begin(), to.end(), id) == to.end()) {
                to.push_back(id);
            }
        }
    };
    EdgeIds named;
    const auto picks = Design::PicksOf(selection);
    bool all = !picks.empty();
    for (const auto& pick : picks) {
        const auto found = pick.witness ? EdgesAt(*pick.witness) : EdgeIds();
        all = all && !found.empty();
        add(named, found);
    }
    std::vector<EdgeIds> out{named};
    if (!all) {
        const auto gone = EdgesTakenOff(blend);
        EdgeIds both = named;
        add(both, gone);
        out.push_back(both);
        out.push_back(gone);
    }
    std::erase_if(out, [](const auto& ids) { return ids.empty(); });
    return out;
}

std::vector<Replay::EdgeIds> Replay::Chains(const EdgeIds& ids) const {
    const auto all = Session().ListEdges(bodyId_);
    const auto infoOf = [&](const std::string& id) {
        return std::find_if(all.begin(), all.end(), [&](const auto& e) { return e.id == id; })->info;
    };
    const auto touch = [&](const std::string& a, const std::string& b) {
        const auto p = infoOf(a);
        const auto q = infoOf(b);
        for (const auto& x : {p.start, p.end}) {
            for (const auto& y : {q.start, q.end}) {
                if (PointOf(x).Distance(PointOf(y)) < kSamePlace) {
                    return true;
                }
            }
        }
        return false;
    };
    std::vector<EdgeIds> out;
    for (const auto& id : ids) {
        EdgeIds group{id};
        for (auto it = out.begin(); it != out.end();) {
            if (std::any_of(it->begin(), it->end(), [&](const auto& other) { return touch(id, other); })) {
                group.insert(group.end(), it->begin(), it->end());
                it = out.erase(it);
            } else {
                ++it;
            }
        }
        out.push_back(std::move(group));
    }
    return out;
}

void Replay::RoundOrBevel(const Json& what, bool chamfer) {
    const Json& sets = At(what, "sets");
    if (!sets.is_array() || sets.empty()) {
        throw Problem{"the file does not say which edges it changes"};
    }
    for (const auto& set : sets) {
        Blend blend;
        blend.chamfer = chamfer;
        if (chamfer) {
            const Json& size = At(set, "size");
            const Json& value = At(size, "value");
            const auto one = design_.Number(Kind(size) == "distance" ? size : Json());
            const auto plain = design_.Number(value);
            const auto distance = design_.Number(At(value, "distance"));
            const auto angle = design_.Number(At(value, "angle"));
            const auto first = design_.Number(At(value, "first"));
            const auto second = design_.Number(At(value, "second"));
            if (Kind(size) == "distance" && (plain || one)) {
                blend.first = blend.second = plain ? *plain : *one;
            } else if (Kind(size) == "distance_angle" && distance && angle) {
                blend.first = *distance;
                blend.second = *distance * std::tan(*angle);
            } else if (Kind(size) == "distances" && first && second) {
                blend.first = *first;
                blend.second = *second;
            } else {
                throw Problem{"bevels of this kind are not supported yet"};
            }
        } else {
            const auto radius = design_.Number(At(set, {"section", "size", "value"}));
            const std::string profile = Kind(At(set, {"section", "profile"}));
            if (Kind(set) != "edges" || Kind(At(set, {"section", "size"})) != "radius" || !radius ||
                (!profile.empty() && profile != "circular")) {
                throw Problem{"roundings of this kind are not supported yet"};
            }
            blend.first = *radius;
        }
        const auto edges = EdgesOf(At(set, "edges"), blend);
        if (edges.empty()) {
            throw Problem{"its edges could not be found"};
        }
        const FeatureNode f = Step(chamfer ? FeatureType::Chamfer : FeatureType::Fillet, chamfer ? "Chamfer" : "Fillet");
        try {
            AddBlend(f, blend, edges);
        } catch (const Problem&) {
            // Edges that Open CASCADE cannot change in one go often work one after the other.
            const auto chains = Chains(edges.front());
            if (chains.size() < 2) {
                throw;
            }
            for (std::size_t i = 0; i < chains.size(); ++i) {
                FeatureNode part = i == 0 ? f : Step(f.type, chamfer ? "Chamfer" : "Fillet");
                part.name = i == 0 ? f.name : f.name + " (" + std::to_string(i + 1) + ")";
                AddBlend(part, blend, {chains[i]});
            }
        }
    }
}

void Replay::AddBlend(FeatureNode f, const Blend& blend, const std::vector<EdgeIds>& edges) {
    std::vector<Candidate> candidates;
    for (const auto& ids : edges) {
        f.targetEdgeIds = ids;
        f.parameters[blend.chamfer ? param::kDistance : param::kRadius] = Clean(blend.first);
        if (blend.chamfer && std::abs(blend.first - blend.second) > 1.0e-6) {
            f.parameters[param::kDistance2] = Clean(blend.second);
            f.parameters[param::kFlipped] = 1.0;
            candidates.push_back({f});
            f.parameters[param::kFlipped] = 0.0;
        }
        candidates.push_back({f});
    }
    AddOneOf(candidates, true, blend.chamfer ? "the edges could not be bevelled" : "the edges could not be rounded");
}

} // namespace spark3d::recognition::replay
