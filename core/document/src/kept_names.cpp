#include "kept_names.hpp"

#include "spark3d/kernel/faces_behind.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace spark3d::document {

/// What UpdateTopologyIds puts before the number of a new face or edge
std::string PrefixOf(const FeatureNode& f, const BodyRecord& body, bool isEdge) {
    const std::string start = body.id + (isEdge ? "/edge/" : "/face/");
    return body.id == f.outputBodyId && body.id != f.targetBodyId ? start : start + f.id + "/";
}

bool HasOwnNumber(const std::string& id, const std::string& prefix) {
    return id.size() > prefix.size() && id.starts_with(prefix) &&
           std::all_of(id.begin() + static_cast<std::ptrdiff_t>(prefix.size()), id.end(), [](char c) { return c >= '0' && c <= '9'; });
}

/// The names of the faces at each edge.
std::vector<std::vector<std::string>> Beside(const BodyRecord& body) {
    const auto around = kernel::FacesAtEdges(body.shape);
    std::vector<std::vector<std::string>> out(body.edges.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        for (const int index : around.at(static_cast<std::size_t>(body.edges[i].currentIndex))) {
            out[i].push_back(std::ranges::find(body.faces, index, &FaceRef::currentIndex)->id);
        }
        std::ranges::sort(out[i]);
    }
    return out;
}

namespace {

bool Concerns(const NameRules& rules, const MadeName& name) {
    return name.isEdge == rules.isEdge && name.id.starts_with(rules.prefix);
}

/// From 0 for nothing in common to 1 for the same. Both are sorted.
double Likeness(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<std::string> both;
    std::ranges::set_intersection(a, b, std::back_inserter(both));
    return both.empty() ? 0.0 : static_cast<double>(both.size()) / static_cast<double>(a.size() + b.size() - both.size());
}

/// Pairs the items in `made` with the names that are kept. The most alike come first, and equal ones stay in their order.
template <typename Ref>
std::vector<const MadeName*> Pair(const std::vector<MadeName>& kept, const std::vector<Ref>& refs, const std::vector<std::size_t>& made,
                                  const std::vector<std::vector<std::string>>& from, const NameRules& rules) {
    std::vector<std::tuple<double, std::size_t, std::size_t>> candidates;
    for (std::size_t k = 0; k < kept.size(); ++k) {
        for (const std::size_t item : made) {
            if (const double like = Concerns(rules, kept[k]) ? Likeness(kept[k].from, from[item]) : 0.0; like > 0.0) {
                candidates.emplace_back(-like, k, item);
            }
        }
    }
    std::ranges::sort(candidates);
    std::vector<const MadeName*> names(refs.size(), nullptr);
    std::set<std::size_t> taken;
    for (const auto& [like, k, item] : candidates) {
        if (-like > rules.above && !names[item] && taken.insert(k).second) {
            names[item] = &kept[k];
        }
    }
    // What is left and has only each other goes together: an edge that now ends at another face.
    std::erase_if(candidates, [&](const auto& c) { return names[std::get<2>(c)] != nullptr || taken.contains(std::get<1>(c)); });
    for (const auto& [like, k, item] : candidates) {
        const auto isOnly = [name = k, ref = item](const auto& c) { return (std::get<1>(c) == name) == (std::get<2>(c) == ref); };
        if (std::ranges::all_of(candidates, isOnly)) {
            names[item] = &kept[k];
        }
    }
    return names;
}

} // namespace

template <typename Ref>
void Keep(FeatureNode& f, std::vector<Ref>& refs, const std::vector<std::vector<std::string>>& from, const NameRules& rules,
          std::set<std::string>& usedIds) {
    std::vector<std::size_t> made;
    for (std::size_t i = 0; i < refs.size(); ++i) {
        if (HasOwnNumber(refs[i].id, rules.prefix)) {
            made.push_back(i);
            usedIds.erase(refs[i].id);
        }
    }
    const auto names = Pair(f.madeNames, refs, made, from, rules);
    std::vector<MadeName> kept = f.madeNames;
    if (!made.empty() && std::ranges::all_of(made, [&](std::size_t i) { return names[i] == nullptr; })) {
        std::erase_if(kept, [&](const MadeName& name) { return Concerns(rules, name); }); // They are of another body.
    }
    std::set<std::string> reserved = usedIds;
    for (const MadeName& name : kept) {
        reserved.insert(name.id);
    }
    int next = 0;
    for (const std::size_t i : made) {
        if (names[i]) {
            refs[i].id = names[i]->id;
        } else {
            do {
                refs[i].id = rules.prefix + std::to_string(next++);
            } while (!reserved.insert(refs[i].id).second);
            if (!from[i].empty()) {
                kept.push_back({refs[i].id, from[i], rules.isEdge});
            }
        }
        usedIds.insert(refs[i].id);
    }
    f.madeNames = std::move(kept);
}

template <typename Ref>
void Read(FeatureNode& f, const std::vector<Ref>& refs, const std::vector<std::vector<std::string>>& from, const NameRules& rules) {
    for (std::size_t i = 0; i < refs.size(); ++i) {
        if (HasOwnNumber(refs[i].id, rules.prefix) && !from[i].empty()) {
            f.madeNames.push_back({refs[i].id, from[i], rules.isEdge});
        }
    }
}

template void Keep(FeatureNode&, std::vector<FaceRef>&, const std::vector<std::vector<std::string>>&, const NameRules&, std::set<std::string>&);
template void Keep(FeatureNode&, std::vector<EdgeRef>&, const std::vector<std::vector<std::string>>&, const NameRules&, std::set<std::string>&);
template void Read(FeatureNode&, const std::vector<FaceRef>&, const std::vector<std::vector<std::string>>&, const NameRules&);
template void Read(FeatureNode&, const std::vector<EdgeRef>&, const std::vector<std::vector<std::string>>&, const NameRules&);

} // namespace spark3d::document
