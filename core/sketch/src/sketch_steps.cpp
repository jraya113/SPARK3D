#include "spark3d/sketch/sketch_steps.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

namespace spark3d::sketch {

namespace {

using document::CommandResult;
using document::FeatureNode;
using document::ICommandSession;
using document::LaterFailures;
using document::SketchConstraint;
using document::SketchData;

/// Whether the items are the same ones. `same` compares two with the same ID.
template <typename Item, typename Same>
bool AreSame(const std::vector<Item>& a, const std::vector<Item>& b, const Same& same) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](const Item& x, const Item& y) { return x.id == y.id && same(x, y); });
}

bool IsAt(const kernel::Vec2& a, const kernel::Vec2& b) {
    return a.u == b.u && a.v == b.v;
}

/// The constraints without the sizes that are only measured, because those change with every move
bool HasSameConstraints(const SketchData& a, const SketchData& b) {
    return AreSame(a.constraints, b.constraints, [](const SketchConstraint& x, const SketchConstraint& y) {
        return x.driven == y.driven && (x.driven || x.value == y.value) && x.formula == y.formula;
    });
}

bool HasSamePlaces(const SketchData& a, const SketchData& b) {
    return AreSame(a.points, b.points, [](const auto& x, const auto& y) { return IsAt(x.at, y.at) && x.fixed == y.fixed && x.source == y.source; }) &&
           AreSame(a.curves, b.curves, [](const auto& x, const auto& y) { return x.radius == y.radius; }) &&
           AreSame(a.constraints, b.constraints, [](const auto& x, const auto& y) { return x.placed == y.placed && IsAt(x.place, y.place); });
}

bool HasSameRest(const SketchData& a, const SketchData& b) {
    const auto equation = [](const auto& c) { return std::tie(c.equation.kind, c.equation.first, c.equation.second, c.equation.from, c.equation.to); };
    return AreSame(a.curves, b.curves, [&](const auto& x, const auto& y) {
               return x.kind == y.kind && x.points == y.points && x.construction == y.construction && x.centerline == y.centerline &&
                      x.fixed == y.fixed && x.sourceEdgeId == y.sourceEdgeId && equation(x) == equation(y);
           }) &&
           AreSame(a.texts, b.texts, [](const auto& x, const auto& y) {
               return x.anchor == y.anchor && x.text == y.text && x.font == y.font && x.height == y.height && x.angleDegrees == y.angleDegrees;
           }) &&
           AreSame(a.images, b.images, [](const auto& x, const auto& y) { return x.data == y.data && x.opacity == y.opacity && x.line == y.line; }) &&
           AreSame(a.constraints, b.constraints, [](const auto& x, const auto& y) { return x.flipped == y.flipped; });
}

int CountOf(const SketchData& sketch, bool dimensions) {
    return static_cast<int>(std::count_if(sketch.constraints.begin(), sketch.constraints.end(),
                                          [&](const auto& c) { return document::IsDimension(c.kind) == dimensions; }));
}

/// What the user can tell of the model: the names of everything that later features refer to, and what failed.
struct ModelMark {
    std::vector<std::string> names;

    explicit ModelMark(const ICommandSession& session) {
        for (const auto& f : session.ListFeatures()) {
            names.push_back(f.id);
            names.push_back(f.error);
        }
        for (const auto& body : session.ListBodies()) {
            names.push_back(body.id);
            for (const auto& face : session.ListFaces(body.id)) {
                names.push_back(face.id);
            }
            for (const auto& edge : session.ListEdges(body.id)) {
                names.push_back(edge.id);
            }
        }
    }
    friend bool operator==(const ModelMark&, const ModelMark&) = default;
};

/// Puts one version of the sketch into the document.
CommandResult Take(ICommandSession& session, FeatureNode sketch, const SketchData& version, bool isLast) {
    sketch.sketch = std::make_shared<const SketchData>(version);
    if (!session.GetFeature(sketch.id)) {
        return session.AddFeature(sketch);
    }
    auto done = isLast ? session.UpdateFeature(sketch) : session.UpdateFeature(sketch, LaterFailures::Keep);
    if (!done.ok && isLast) {
        done = session.UpdateFeature(sketch, LaterFailures::Keep); // The user has agreed to it before.
    }
    return done;
}

/// How many steps fit when one of them takes `each` seconds
std::size_t CountFor(const StepLimits& limits, double each) {
    return static_cast<std::size_t>(std::clamp(limits.seconds / std::max(each, 1.0e-6), 0.0, static_cast<double>(std::max(limits.most, 0))));
}

/// The versions that make a difference, each against the one before it
std::vector<const SketchData*> Different(const std::vector<SketchData>& versions, const SketchData& last, bool isNew) {
    std::vector<const SketchData*> out;
    // The first version is the document itself, or an empty sketch.
    for (std::size_t i = 1; i < versions.size(); ++i) {
        const SketchData& before = out.empty() ? versions.front() : *out.back();
        const bool isEmpty = isNew && versions[i].points.empty();
        if (!isEmpty && ChangeBetween(before, versions[i]) != SketchChange::None) {
            out.push_back(&versions[i]);
        }
    }
    while (!out.empty() && ChangeBetween(*out.back(), last) == SketchChange::None) {
        out.pop_back();
    }
    return out;
}

} // namespace

SketchChange ChangeBetween(const SketchData& before, const SketchData& after) {
    const auto grown = [](const auto& a, const auto& b) { return static_cast<int>(b.size()) - static_cast<int>(a.size()); };
    if (grown(before.images, after.images) > 0) {
        return SketchChange::AddedPicture; // With its line
    }
    if (grown(before.texts, after.texts) > 0) {
        return SketchChange::AddedText;
    }
    if (const int curves = grown(before.curves, after.curves); curves > 0) {
        return curves == 1 ? SketchChange::AddedCurve : SketchChange::AddedCurves;
    } else if (curves < 0 || grown(before.texts, after.texts) < 0 || grown(before.images, after.images) < 0) {
        return SketchChange::Removed;
    }
    const int dimensions = CountOf(after, true) - CountOf(before, true);
    const int constraints = CountOf(after, false) - CountOf(before, false);
    if (dimensions != 0) {
        return dimensions > 0 ? SketchChange::AddedDimension : SketchChange::RemovedDimension;
    }
    if (const int points = grown(before.points, after.points); points != 0) {
        return points > 0 ? SketchChange::AddedPoint : SketchChange::Removed;
    }
    if (constraints != 0) {
        return constraints > 0 ? SketchChange::AddedConstraint : SketchChange::RemovedConstraint;
    }
    if (!HasSameRest(before, after)) {
        return SketchChange::Other;
    }
    if (!HasSameConstraints(before, after)) {
        return SketchChange::ChangedDimension;
    }
    return HasSamePlaces(before, after) ? SketchChange::None : SketchChange::Moved;
}

kernel::Result<int> PutStepsInHistory(ICommandSession& session, const std::string& sketchId, const std::vector<SketchData>& versions,
                                      const StepLimits& limits) {
    using Out = kernel::Result<int>;
    using Clock = std::chrono::steady_clock;
    const auto finished = session.GetFeature(sketchId);
    if (!finished || !finished->sketch || versions.empty() || !session.CanUndo() || CountFor(limits, limits.each) == 0) {
        return Out::Success(0); // A slow model is not built again for nothing.
    }
    const SketchData last = *finished->sketch;
    const ModelMark wanted(session);
    if (!session.Undo().ok) {
        return Out::Success(0);
    }
    auto steps = Different(versions, last, !session.GetFeature(sketchId));
    if (steps.empty()) {
        session.Redo();
        return Out::Success(0);
    }
    double each = limits.each;
    if (each <= 0.0) { // Measure it with an attempt that is taken back.
        const auto start = Clock::now();
        if (Take(session, *finished, last, true).ok) {
            each = std::chrono::duration<double>(Clock::now() - start).count();
            session.Undo();
        }
    }
    const auto most = CountFor(limits, each);
    steps.erase(steps.begin(), steps.end() - static_cast<std::ptrdiff_t>(std::min(most, steps.size())));
    int added = 0;
    for (const auto* step : steps) {
        added += Take(session, *finished, *step, false).ok ? 1 : 0; // A version that the document refuses is left out.
    }
    auto done = Take(session, *finished, last, true);
    if (done.ok && ModelMark(session) == wanted) {
        return Out::Success(added);
    }
    for (int i = done.ok ? -1 : 0; i < added; ++i) {
        session.Undo();
    }
    done = Take(session, *finished, last, true);
    return done.ok ? Out::Success(0) : Out::Failure(done.error);
}

} // namespace spark3d::sketch
