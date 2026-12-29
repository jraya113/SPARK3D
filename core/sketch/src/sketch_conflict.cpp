#include "spark3d/sketch/sketch_conflict.hpp"

#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_solve.hpp"

#include <algorithm>
#include <functional>
#include <iterator>
#include <set>
#include <tuple>
#include <utility>

namespace spark3d::sketch {

namespace {

using document::SketchConstraint;
using document::SketchData;
using Constraints = std::vector<SketchConstraint>;

Constraints Joined(Constraints a, const Constraints& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

/// The curves of the constraint, and the points that it names or that carry those curves
std::set<int> TouchedBy(const SketchData& sketch, const SketchConstraint& c) {
    std::set<int> ids(c.points.begin(), c.points.end());
    for (const int id : c.curves) {
        ids.insert(id);
        if (const auto* curve = document::FindCurve(sketch, id)) {
            ids.insert(curve->points.begin(), curve->points.end());
        }
    }
    return ids;
}

/// The constraints that hold something, those beside `cause` first and then ever further away.
Constraints ByDistance(const SketchData& sketch, int cause) {
    Constraints left;
    std::copy_if(sketch.constraints.begin(), sketch.constraints.end(), std::back_inserter(left), [](const auto& c) { return !c.driven; });
    const auto start = std::find_if(left.begin(), left.end(), [&](const auto& c) { return c.id == cause; });
    if (start == left.end()) {
        return left;
    }
    Constraints out{*start};
    left.erase(start);
    std::set<int> reached = TouchedBy(sketch, out.front());
    for (bool grows = true; grows;) {
        for (const auto& curve : sketch.curves) { // On to the other ends of the curves there
            if (std::any_of(curve.points.begin(), curve.points.end(), [&](int id) { return reached.contains(id); })) {
                reached.insert(curve.points.begin(), curve.points.end());
            }
        }
        const auto end = std::stable_partition(left.begin(), left.end(), [&](const auto& c) {
            const auto ids = TouchedBy(sketch, c);
            return std::any_of(ids.begin(), ids.end(), [&](int id) { return reached.contains(id); });
        });
        grows = end != left.begin();
        for (auto it = left.begin(); it != end; ++it) {
            reached.merge(TouchedBy(sketch, *it));
        }
        out.insert(out.end(), left.begin(), end);
        left.erase(left.begin(), end);
    }
    return Joined(std::move(out), left);
}

/// Finds a smallest set by halves ("QuickXplain"), which takes far fewer attempts than leaving out one
/// constraint after the other.
class ConflictSearch {
public:
    explicit ConflictSearch(const SketchData& sketch) : sketch_(sketch) {}

    [[nodiscard]] bool Fits(const Constraints& constraints) const {
        SketchData trial = sketch_;
        trial.constraints = constraints;
        return SolveSketch(trial).Ok();
    }

    /// The part of `among` that contradicts `held` or itself. `hasGrown` when `held` was not tried yet.
    [[nodiscard]] Constraints Search(const Constraints& held, bool hasGrown, const Constraints& among) const {
        if (hasGrown && !Fits(held)) {
            return {};
        }
        if (among.size() == 1) {
            return among;
        }
        const auto middle = among.begin() + static_cast<std::ptrdiff_t>(among.size() / 2);
        const Constraints first(among.begin(), middle);
        const Constraints second(middle, among.end());
        const Constraints ofSecond = Search(Joined(held, first), true, second);
        const Constraints ofFirst = Search(Joined(held, ofSecond), !ofSecond.empty(), first);
        return Joined(ofFirst, ofSecond);
    }

private:
    const SketchData& sketch_;
};

/// The constraint of `wanted` that is not in `before`, or not with this size. The newest one of several.
std::pair<int, bool> CauseOf(const SketchData& before, const SketchData& wanted) {
    for (auto c = wanted.constraints.rbegin(); c != wanted.constraints.rend(); ++c) {
        const auto old = std::find_if(before.constraints.begin(), before.constraints.end(), [&](const auto& each) { return each.id == c->id; });
        if (old == before.constraints.end()) {
            return {c->id, true};
        }
        if (old->value != c->value || old->driven != c->driven) {
            return {c->id, false};
        }
    }
    return {0, false};
}

} // namespace

std::vector<int> FindConflictingConstraints(const SketchData& sketch, int cause) {
    const ConflictSearch search(sketch);
    const Constraints all = ByDistance(sketch, cause);
    if (all.empty() || search.Fits(all) || !search.Fits({})) {
        return {};
    }
    std::vector<int> ids;
    for (const auto& c : search.Search({}, false, all)) {
        ids.push_back(c.id);
    }
    std::sort(ids.begin(), ids.end(), std::greater<>());
    return ids;
}

std::optional<SketchConflict> FindConflict(const SketchEditor& editor) {
    SketchConflict conflict;
    if (editor.Refused()) {
        conflict.sketch = *editor.Refused();
        std::tie(conflict.cause, conflict.isNew) = CauseOf(editor.Data(), conflict.sketch);
    } else if (!editor.Status().Ok()) {
        conflict.sketch = editor.Data();
    }
    if (!document::CheckSketch(conflict.sketch).empty()) {
        return std::nullopt; // An edit that stopped halfway
    }
    conflict.constraints = FindConflictingConstraints(conflict.sketch, conflict.cause);
    if (conflict.constraints.empty()) {
        return std::nullopt;
    }
    if (std::find(conflict.constraints.begin(), conflict.constraints.end(), conflict.cause) == conflict.constraints.end()) {
        conflict.cause = 0;
        conflict.isNew = false;
    }
    return conflict;
}

SketchData AfterFix(const SketchConflict& conflict, int constraint, ConflictFix fix) {
    SketchData out = conflict.sketch;
    if (fix == ConflictFix::Remove) {
        std::erase_if(out.constraints, [&](const auto& c) { return c.id == constraint; });
        return out;
    }
    for (auto& c : out.constraints) {
        if (c.id == constraint && document::IsDimension(c.kind)) {
            c.driven = true;
            c.formula.clear();
        }
    }
    return out;
}

} // namespace spark3d::sketch
