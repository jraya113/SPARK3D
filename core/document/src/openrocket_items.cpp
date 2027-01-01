// What sits in and on the body of a rocket: fins, lugs, buttons, parachutes and other loads.
#include "openrocket_importer.hpp"

#include "openrocket_parts.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <utility>
#include <vector>

namespace spark3d::document::openrocket {

namespace {

constexpr double kUsualDrag = 0.8;        // What OpenRocket takes for a parachute on "auto"

} // namespace

void RocketImporter::AddLoad(const Item& item, RocketLoadKind kind) {
    if (item.mass <= 1.0e-9 && kind != RocketLoadKind::Parachute) {
        return;
    }
    const double middle = item.start + 0.5 * item.length;
    std::size_t at = 0;
    while (at + 1 < pieces_.size() && middle > pieces_[at].End()) {
        ++at;
    }
    const Piece& host = pieces_[at];
    const double from = std::clamp(item.start, host.start, host.End());
    const double to = std::clamp(item.start + item.length, from, host.End());
    auto f = Part(FeatureType::RocketLoad, NameOf(*item.node), host.bodyId);
    auto& v = f.parameters;
    v[param::kKind] = static_cast<double>(kind);
    v[param::kMass] = std::max(1.0e-6, kGrams * item.mass);
    v[param::kLength] = kMm * (to - from);
    v[param::kOffset] = kMm * (from - host.start);
    if (kind == RocketLoadKind::Parachute) {
        v[param::kCanopy] = kMm * item.node->Number("diameter", 0.0);
        const double drag = item.node->Number("cd", kUsualDrag);
        v[param::kDragCoefficient] = drag > 0.0 ? drag : kUsualDrag;
        SetOpening(Configured(*item.node, "deploymentconfiguration"), f);
    }
    if (const auto problem = Add(std::move(f)); !problem.empty()) {
        Note("Left out: " + NameOf(*item.node) + ". " + problem + ".");
    }
}

void RocketImporter::NoteTypedValues(const Node& n) {
    if (n.Number("overridecg") || n.Number("overridecd")) {
        Note("The center of gravity and the drag are calculated, not taken from the values typed in OpenRocket.");
    }
    if (const auto finish = n.Text("finish"); !finish.empty() && finish != "normal") {
        Note("The surface counts as regular paint, not as smooth or rough as in the design. This changes the drag.");
    }
}

void RocketImporter::JoinSingleFins() {
    for (std::size_t i = 0; i < items_.size(); ++i) {
        Item& first = items_[i];
        if (first.used || !IsFins(*first.node) || FinsOf(*first.node).count != 1) {
            continue;
        }
        const auto same = [&first](const Item& other) {
            const auto a = FinsOf(*first.node);
            const auto b = FinsOf(*other.node);
            return !other.used && other.piece == first.piece && other.node->name == first.node->name && b.count == 1 &&
                   std::abs(other.start - first.start) < 1.0e-4 && std::abs(other.mass - first.mass) < 0.01 * first.mass &&
                   std::abs(a.thickness - b.thickness) < 1.0e-5 && a.crossSection == b.crossSection &&
                   std::equal(a.outline.begin(), a.outline.end(), b.outline.begin(), b.outline.end(),
                              [](const auto& p, const auto& q) { return std::hypot(p.x - q.x, p.y - q.y) < 1.0e-4; });
        };
        std::vector<Item*> set{&first};
        for (std::size_t j = i + 1; j < items_.size(); ++j) {
            if (IsFins(*items_[j].node) && same(items_[j])) {
                set.push_back(&items_[j]);
            }
        }
        if (set.size() < 2) {
            continue;
        }
        const double step = 360.0 / static_cast<double>(set.size());
        std::set<int> places;
        for (const auto* item : set) {
            const double steps = (TurnOf(*item->node, 0.0) - TurnOf(*first.node, 0.0)) / step;
            if (std::abs(steps - std::round(steps)) * step < 1.0) {
                const int count = static_cast<int>(set.size());
                places.insert((static_cast<int>(std::lround(steps)) % count + count) % count);
            }
        }
        if (places.size() != set.size()) {
            continue;
        }
        for (auto* item : set) {
            item->used = item != &first;
        }
        first.sets = static_cast<int>(set.size());
        first.mass *= first.sets;
    }
}

void RocketImporter::AddItem(const Item& item) {
    const Node& n = *item.node;
    NoteTypedValues(n);
    if (IsFins(n)) {
        AddFins(item);
    } else if (Is(n, "launchlug")) {
        AddLugs(item);
    } else if (Is(n, "railbutton")) {
        AddButtons(item);
    } else if (Is(n, "parachute") && n.Number("diameter", 0.0) > 0.0) {
        AddLoad(item, RocketLoadKind::Parachute);
    } else {
        if (Is(n, "tubefinset")) {
            Note(NameOf(n) + " counts with its weight only. Spark Designer has no fins made of tubes, so the rocket is less stable here.");
        } else if (Is(n, "streamer")) {
            Note(NameOf(n) + " counts with its weight only. It does not slow the rocket down here.");
        }
        AddLoad(item);
    }
}

void RocketImporter::AddFins(const Item& item) {
    const Node& n = *item.node;
    const Piece& host = pieces_[item.piece];
    auto f = Part(FeatureType::RocketFins, NameOf(n), host.bodyId);
    auto& v = f.parameters;
    auto fins = FinsOf(n);
    fins.count *= item.sets;
    Trapezoid t{n.Number("rootchord", 0.0), n.Number("tipchord", 0.0), n.Number("sweeplength", 0.0), n.Number("height", 0.0)};
    const bool elliptical = Is(n, "ellipticalfinset");
    const bool freeForm = Is(n, "freeformfinset");
    const bool keepsOutline = freeForm && rocketry::OutlineProblem(fins.outline).empty();
    if (keepsOutline) {
        for (const auto& p : fins.outline) {
            f.polygon.push_back({kMm * p.x, kMm * p.y});
        }
        t.root = fins.RootChord();
        t.span = fins.Span();
    } else if (freeForm) {
        t = LikeOutline(fins.outline);
        fins.outline = rocketry::TrapezoidalFin(t.root, t.tip, t.sweep, t.span);
    }
    v[param::kKind] = static_cast<double>(elliptical     ? FinOutline::Elliptical
                                          : keepsOutline ? FinOutline::Free
                                                         : FinOutline::Trapezoid);
    v[param::kCount] = fins.count;
    if (!keepsOutline) {
        v[param::kRootChord] = kMm * t.root;
        v[param::kSpan] = kMm * t.span;
    }
    if (!elliptical && !keepsOutline) {
        v[param::kTipChord] = kMm * t.tip;
        v[param::kSweep] = kMm * t.sweep;
    }
    v[param::kThickness] = kMm * fins.thickness;
    v[param::kEdge] = static_cast<double>(fins.crossSection);
    v[param::kTurnDeg] = TurnOf(n, 0.0);
    const double offset = host.End() - item.start - t.root;
    const double fitting = std::clamp(offset, 0.0, std::max(0.0, host.section.length - t.root));
    v[param::kOffset] = kMm * fitting;
    if (const int material = MaterialOf(n); material >= 0) {
        f.parameters[param::kMaterial] = material; // Its stiffness counts too.
    }
    SetWeight(f, Density(n), t.span > 0.0 ? Volume(fins) : 0.0, item.mass);
    if (const auto problem = Add(std::move(f)); !problem.empty()) {
        Note(NameOf(n) + " counts with its weight only. " + problem + ".");
        AddLoad(item);
        return;
    }
    if (freeForm && !keepsOutline) {
        Note(NameOf(n) + " has an outline that can't be used here. It became a trapezoid with the same root, height, area and center.");
    }
    if (std::abs(offset - fitting) > 1.0e-4) {
        Note(NameOf(n) + " reaches past its tube in the design. Here it ends with the tube.");
    }
    if (std::abs(n.Number("cant", 0.0)) > 1.0e-6) {
        Note(NameOf(n) + " stands at an angle in the design. Here it is straight, so the rocket does not spin.");
    }
}

void RocketImporter::AddLugs(const Item& item) {
    const Node& n = *item.node;
    const Piece& host = pieces_[item.piece];
    const int count = Instances(n);
    const double outer = n.Number("radius", 0.0);
    const double inner = outer - n.Number("thickness", 0.0);
    for (int i = 0; i < count; ++i) {
        Item one = item;
        one.start += i * n.Number("instanceseparation", 0.0);
        one.mass /= count;
        auto f = Part(FeatureType::RocketLug, NameOf(n), host.bodyId);
        auto& v = f.parameters;
        v[param::kLength] = kMm * one.length;
        v[param::kInnerDiameter] = 2.0 * kMm * inner;
        v[param::kThickness] = kMm * (outer - inner);
        v[param::kTurnDeg] = TurnOf(n, 60.0);
        v[param::kOffset] = kMm * std::clamp(host.End() - one.start - one.length, 0.0,
                                             std::max(0.0, host.section.length - one.length));
        SetWeight(f, Density(n), TubeVolume(one.length, outer, inner), one.mass);
        if (const auto problem = Add(std::move(f)); !problem.empty()) {
            Note(NameOf(n) + " counts with its weight only. " + problem + ".");
            AddLoad(one);
        }
    }
}

void RocketImporter::AddButtons(const Item& item) {
    const Node& n = *item.node;
    const Piece& host = pieces_[item.piece];
    const int count = Instances(n);
    const double spacing = n.Number("instanceseparation", 0.0);
    auto f = Part(FeatureType::RocketLug, NameOf(n), host.bodyId);
    auto& v = f.parameters;
    v[param::kKind] = static_cast<double>(RocketGuideKind::Buttons);
    v[param::kCount] = count;
    if (count > 1) {
        v[param::kSpacing] = kMm * std::abs(spacing);
    }
    v[param::kOuterDiameter] = kMm * n.Number("outerdiameter", 0.0);
    v[param::kInnerDiameter] = kMm * n.Number("innerdiameter", 0.0);
    v[param::kHeight] = kMm * n.Number("height", 0.0);
    v[param::kBaseThickness] = kMm * n.Number("baseheight", 0.0);
    v[param::kRimThickness] = kMm * n.Number("flangeheight", 0.0);
    v[param::kTurnDeg] = TurnOf(n, 180.0);
    v[param::kOffset] = kMm * (host.End() - item.start - std::max(0.0, (count - 1) * spacing));
    v[param::kMass] = std::max(1.0e-6, kGrams * item.mass); // With its screw and nut
    if (const auto problem = Add(std::move(f)); !problem.empty()) {
        Note(NameOf(n) + " counts with its weight only. " + problem + ".");
        AddLoad(item);
    }
}

} // namespace spark3d::document::openrocket
