#include "first_drawing_sizes.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kSame = 1.0e-3;
constexpr int kManySizes = 40; // A view with more than these is no longer readable

long long Rounded(double size) { return std::llround(size * 1.0e3); }

bool IsWhole(const SourceEdge& edge) { return edge.sweep > 2.0 * kPi - 1.0e-6; }

/// A round face that a view shows from the side
struct Barrel {
    bool level = false; // Its axis
    double axis = 0.0;  // Where that is, across it
    double radius = 0.0;
    std::vector<const SourceEdge*> rims;
};

/// Those that the view draws, or the ones that lie inside, at least in part.
std::vector<Barrel> BarrelsOf(const ViewGeometry& geometry, bool inside) {
    std::map<std::tuple<bool, long long, long long>, Barrel> found;
    for (const auto& edge : geometry.edges) {
        if ((!edge.visible && !(inside && edge.hidden)) || edge.kind != SourceEdge::Kind::SideCircle || !IsWhole(edge)) {
            continue;
        }
        const bool isLevel = std::abs(edge.high.u - edge.low.u) < kSame; // The rim stands upright.
        if (!isLevel && std::abs(edge.high.v - edge.low.v) > kSame) {
            continue;
        }
        const double axis = isLevel ? edge.center.v : edge.center.u;
        auto& barrel = found[{isLevel, Rounded(axis), Rounded(edge.radius)}];
        barrel.level = isLevel;
        barrel.axis = axis;
        barrel.radius = edge.radius;
        barrel.rims.push_back(&edge);
    }
    std::vector<Barrel> out;
    for (auto& [key, barrel] : found) {
        const auto along = [&](const SourceEdge* rim) { return barrel.level ? rim->center.u : rim->center.v; };
        const auto [low, high] = std::minmax_element(barrel.rims.begin(), barrel.rims.end(), [&](const SourceEdge* a, const SourceEdge* b) { return along(a) < along(b); });
        const bool isInside = std::any_of(barrel.rims.begin(), barrel.rims.end(), [](const SourceEdge* rim) { return !rim->visible; });
        if (along(*high) - along(*low) > kSame && (!inside || isInside)) { // One rim alone belongs to a chamfer.
            out.push_back(std::move(barrel));
        }
    }
    return out;
}

/// Adds the sizes of a first drawing to its sheet
class SizeMaking {
public:
    SizeMaking(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, const Model& model, const AutoOptions& options)
        : drawing_(drawing), sheet_(sheet), views_(views), model_(model), options_(options) {}

    void Run();

private:
    [[nodiscard]] const View& ViewOf(int id) const { return *FindView(std::as_const(sheet_), id); }
    [[nodiscard]] std::shared_ptr<const ViewGeometry> Shown(int id) const { return model_.Geometry(sheet_, ViewOf(id)); }
    void ReadNotes();
    void AddPlain(int id);
    void DropNotedHoles();
    void AddBarrels(int id, bool inside);
    void DropLeaning(int id);
    void DropSaidDiameters();
    void AddBoltCircles(int id);
    void AddAngles(int id);
    void AddInside(int id);
    void Arrange(int id);

    Drawing& drawing_;
    Sheet& sheet_;
    const std::vector<int>& views_;
    const Model& model_;
    const AutoOptions& options_;
    std::set<long long> noted_;     // Radii that hole notes say
    std::set<long long> barrels_;   // Radii that views from the side say
    std::set<long long> angles_;
    bool isTurned_ = false;
};

void SizeMaking::ReadNotes() {
    for (const auto& note : sheet_.notes) {
        const View* view = FindView(std::as_const(sheet_), note.view);
        if (!view || note.anchors.empty()) { // It was on the sheet before.
            continue;
        }
        const auto geometry = model_.Geometry(sheet_, *view);
        const auto* rim = geometry->Find(note.anchors.front().body, note.anchors.front().edge);
        for (const auto& hole : geometry->holes) {
            if (rim && Distance(hole.at, rim->center) < 2.0 * kSame) {
                noted_.insert({Rounded(0.5 * hole.diameter), Rounded(0.5 * hole.boreDiameter), Rounded(0.5 * hole.sinkDiameter)});
            }
        }
    }
}

void SizeMaking::AddPlain(int id) {
    const std::vector<Dimension> before = sheet_.dimensions;
    if (DimensionViews(drawing_, sheet_, {id}, model_, options_) > kManySizes) {
        sheet_.dimensions = before;
        auto fewer = options_;
        fewer.places.reset();
        fewer.radii = false;
        static_cast<void>(DimensionViews(drawing_, sheet_, {id}, model_, fewer));
    }
}

/// A hole with a note does not need its diameter once more.
void SizeMaking::DropNotedHoles() {
    std::erase_if(sheet_.dimensions, [&](const Dimension& d) {
        if (d.kind != DimensionKind::Diameter || d.anchors.empty()) {
            return false;
        }
        const auto geometry = Shown(d.view);
        const auto* rim = geometry->Find(d.anchors.front().body, d.anchors.front().edge);
        const bool isHole = rim && std::any_of(geometry->holes.begin(), geometry->holes.end(), [&](const Hole& hole) { return Distance(hole.at, rim->center) < 2.0 * kSame; });
        return isHole && noted_.contains(Rounded(rim->radius));
    });
}

/// Diameters beside the lengths of a turned part. Other round faces get theirs only when no view shows their circle.
void SizeMaking::AddBarrels(int id, bool inside) {
    const View view = ViewOf(id);
    const auto geometry = Shown(id);
    const auto all = BarrelsOf(*geometry, inside);
    constexpr std::size_t kFew = 6;
    if (inside && all.size() > kFew) {
        return; // Only a section can show this.
    }
    for (const auto& barrel : all) {
        // An overall size can already be this diameter.
        const auto isIt = [&](const Dimension& d) {
            if (d.view != id || d.kind != (barrel.level ? DimensionKind::Vertical : DimensionKind::Horizontal)) {
                return false;
            }
            const auto places = PlacesOf(*geometry, d);
            const auto across = [&](const Vec2& at) { return barrel.level ? at.v : at.u; };
            return places && std::abs(across((*places)[0].from) + across((*places)[1].from) - 2.0 * barrel.axis) < kSame &&
                   std::abs(std::abs(across((*places)[0].from) - across((*places)[1].from)) - 2.0 * barrel.radius) < kSame;
        };
        const auto have = std::find_if(sheet_.dimensions.begin(), sheet_.dimensions.end(), isIt);
        if (have != sheet_.dimensions.end()) {
            if (!barrels_.insert(Rounded(barrel.radius)).second && isTurned_) {
                sheet_.dimensions.erase(have); // Another view has it.
            } else if (have->prefix.empty()) {
                have->prefix = "\u00d8";
            }
            continue;
        }
        const bool isSaid = std::any_of(sheet_.dimensions.begin(), sheet_.dimensions.end(), [&](const Dimension& d) {
            return d.kind == DimensionKind::Diameter && std::abs(Measure(*Shown(d.view), d).value_or(0.0) - 2.0 * barrel.radius) < kSame;
        });
        if (barrels_.contains(Rounded(barrel.radius)) || noted_.contains(Rounded(barrel.radius)) || (isSaid && (inside || !isTurned_))) {
            continue;
        }
        // At the end of the part that is closer, so that the lines cross less of it
        const auto along = [&](const Vec2& at) { return barrel.level ? at.u : at.v; };
        const double low = along(geometry->low);
        const double high = along(geometry->high);
        const SourceEdge* best = nullptr;
        double least = 0.0;
        bool isHigh = false;
        for (const auto* rim : barrel.rims) {
            const double toLow = along(rim->center) - low;
            const double toHigh = high - along(rim->center);
            if (!best || std::min(toLow, toHigh) < least - kSame) {
                best = rim;
                least = std::min(toLow, toHigh);
                isHigh = toHigh < toLow;
            }
        }
        const double at = isHigh ? high + kDimensionStart / view.scale : low - kDimensionStart / view.scale;
        auto made = MakeDimension(view, *geometry, {{best->body, best->edge, AnchorKind::Low, best->low}, {best->body, best->edge, AnchorKind::High, best->high}},
                                  barrel.level ? Vec2{at, barrel.axis} : Vec2{barrel.axis, at});
        if (made.ok) {
            made.value.kind = barrel.level ? DimensionKind::Vertical : DimensionKind::Horizontal;
            AddDimension(drawing_, sheet_, std::move(made.value));
            barrels_.insert(Rounded(barrel.radius));
        }
    }
}

/// Each diameter once: what stands beside the lengths is left out at the circles.
void SizeMaking::DropSaidDiameters() {
    std::erase_if(sheet_.dimensions, [&](const Dimension& d) {
        return d.kind == DimensionKind::Diameter && barrels_.contains(Rounded(0.5 * Measure(*Shown(d.view), d).value_or(0.0)));
    });
}

void SizeMaking::AddBoltCircles(int id) {
    const View view = ViewOf(id);
    const auto geometry = Shown(id);
    std::set<long long> said;
    for (const auto* ring : BoltCirclesOf(*geometry)) {
        if (!said.insert(Rounded(ring->radius)).second) {
            continue;
        }
        // Between the directions of the other diameters, which start at the upper right
        const Vec2 way = Polar({}, 1.0, 0.85 * kPi);
        auto made = MakeDimension(view, *geometry, {{ring->body, ring->edge, AnchorKind::Whole, ring->center}},
                                  Add(ring->center, Mul(way, std::max(ring->radius, 0.5 * (geometry->high.u - geometry->low.u)) + 11.0 / view.scale)));
        if (made.ok) {
            AddDimension(drawing_, sheet_, std::move(made.value));
            FindView(sheet_, id)->centers.patterns = true;
        }
    }
}

/// Where a slanted wall ends is no size that a view from another side needs: the front says how it leans.
void SizeMaking::DropLeaning(int id) {
    const auto front = Shown(views_.front());
    const View view = ViewOf(id);
    const View first = ViewOf(views_.front());
    const auto geometry = Shown(id);
    const bool sharesLevel = Dot(view.frame.right, first.frame.right) > 1.0 - 1.0e-9;
    std::vector<double> leaning;
    std::vector<double> straight;
    for (const auto& edge : front->edges) {
        if (edge.kind != SourceEdge::Kind::Line || !edge.visible) {
            continue;
        }
        const auto across = [&](const Vec2& at) { return sharesLevel ? at.u : at.v; };
        const bool isStraight = std::abs(edge.end.u - edge.start.u) < kSame || std::abs(edge.end.v - edge.start.v) < kSame;
        auto& into = isStraight ? straight : leaning;
        into.push_back(across(edge.start));
        into.push_back(across(edge.end));
    }
    const auto has = [](const std::vector<double>& all, double at) { return std::any_of(all.begin(), all.end(), [at](double each) { return std::abs(each - at) < kSame; }); };
    std::erase_if(sheet_.dimensions, [&](const Dimension& d) {
        if (d.view != id || d.kind != (sharesLevel ? DimensionKind::Horizontal : DimensionKind::Vertical)) {
            return false;
        }
        const auto places = PlacesOf(*geometry, d);
        return places && std::any_of(places->begin(), places->end(), [&](const AnchorPlace& place) {
                   const double at = sharesLevel ? place.from.u : place.from.v;
                   const double low = sharesLevel ? geometry->low.u : geometry->low.v;
                   const double high = sharesLevel ? geometry->high.u : geometry->high.v;
                   return at > low + kSame && at < high - kSame && has(leaning, at) && !has(straight, at);
               });
    });
}

/// How far edges lean, for the few directions that a part usually has.
void SizeMaking::AddAngles(int id) {
    constexpr std::size_t kMost = 3;
    const View view = ViewOf(id);
    const auto geometry = Shown(id);
    const auto isStraight = [](const SourceEdge& edge) { return std::abs(edge.end.u - edge.start.u) < kSame || std::abs(edge.end.v - edge.start.v) < kSame; };
    struct Lean {
        const SourceEdge* edge = nullptr;
        const SourceEdge* other = nullptr;
        Vec2 corner{};
        Vec2 way{};
    };
    std::map<long long, Lean> leans; // By the angle, in hundredths of a degree
    for (const auto& edge : geometry->edges) {
        const double length = Distance(edge.start, edge.end);
        if (!edge.visible || edge.kind != SourceEdge::Kind::Line || isStraight(edge) || length * view.scale < 6.0) {
            continue;
        }
        for (const auto& other : geometry->edges) {
            if (!other.visible || other.kind != SourceEdge::Kind::Line || !isStraight(other) || Distance(other.start, other.end) < kSame) {
                continue;
            }
            for (const auto& [corner, end] : {std::pair{edge.start, edge.end}, std::pair{edge.end, edge.start}}) {
                const bool atStart = Distance(other.start, corner) < kSame;
                if (!atStart && Distance(other.end, corner) > kSame) {
                    continue;
                }
                const Vec2 one = Unit(Sub(end, corner));
                const Vec2 two = Unit(Sub(atStart ? other.end : other.start, corner));
                const double angle = std::acos(std::clamp(Dot(one, two), -1.0, 1.0)) * 180.0 / kPi;
                auto& lean = leans[std::llround(angle * 100.0)];
                if (!lean.edge || length > Distance(lean.edge->start, lean.edge->end) + kSame) {
                    lean = {&edge, &other, corner, Unit(Add(one, two))};
                }
            }
        }
    }
    std::map<long long, int> equal; // Lines of one length, such as the sides of a hexagon
    for (const auto& edge : geometry->edges) {
        if (edge.visible && edge.kind == SourceEdge::Kind::Line && !isStraight(edge)) {
            ++equal[Rounded(Distance(edge.start, edge.end))];
        }
    }
    std::erase_if(leans, [&](const auto& lean) { return equal[Rounded(Distance(lean.second.edge->start, lean.second.edge->end))] >= 4; });
    if (leans.size() > 2 * kMost) {
        return; // Such as the spokes of a wheel
    }
    for (const auto& [angle, lean] : leans) {
        // An angle and what it lacks to 180 or 90 degrees say the same.
        const long long least = std::min(angle % 9000, 9000 - angle % 9000);
        if (angles_.size() >= kMost || !angles_.insert(least).second) {
            continue;
        }
        const Vec2 at = Add(lean.corner, Mul(lean.way, 14.0 / view.scale));
        auto made = MakeDimension(view, *geometry, {{lean.edge->body, lean.edge->edge, AnchorKind::Whole, lean.corner}, {lean.other->body, lean.other->edge, AnchorKind::Whole, lean.corner}}, at);
        if (!made.ok || made.value.kind != DimensionKind::Angle) {
            continue;
        }
        AddDimension(drawing_, sheet_, std::move(made.value));
        // A long wall on a slant gets its length too, on the side that the angle leaves free.
        const Vec2 size = Sub(geometry->high, geometry->low);
        const Vec2 along = Sub(lean.edge->end, lean.edge->start);
        if (Length(along) > 0.5 * std::max(size.u, size.v) && least != 4500) {
            const double side = Dot(Left(along), lean.way) > 0.0 ? -1.0 : 1.0;
            const Vec2 beside = Add(Middle(lean.edge->start, lean.edge->end), Mul(Unit(Left(along)), side * 12.0 / view.scale));
            auto length = MakeDimension(view, *geometry, {{lean.edge->body, lean.edge->edge, AnchorKind::Whole, lean.corner}}, beside);
            if (length.ok) {
                length.value.kind = DimensionKind::Aligned;
                AddDimension(drawing_, sheet_, std::move(length.value));
            }
        }
    }
}

/// Places that no view shows from outside, such as the floor of a box.
void SizeMaking::AddInside(int id) {
    AutoOptions inside = options_;
    inside.onlyHidden = true;
    inside.knownHoles = noted_;
    static_cast<void>(DimensionViews(drawing_, sheet_, {id}, model_, inside));
}

void SizeMaking::Arrange(int id) {
    ArrangeDimensions(sheet_.dimensions, ViewOf(id), *Shown(id), false, drawing_.standard, options_.unit, drawing_.styles);
}

void SizeMaking::Run() {
    ReadNotes();
    for (const int id : views_) {
        AddPlain(id);
        if (id != views_.front() && options_.places) {
            DropLeaning(id);
        }
        isTurned_ = isTurned_ || IsRoundOutline(*Shown(id));
    }
    DropNotedHoles();
    if (!options_.places) {
        return;
    }
    for (const int id : views_) {
        AddBarrels(id, false);
    }
    DropSaidDiameters();
    for (const int id : views_) {
        AddBoltCircles(id);
        AddAngles(id);
    }
    if (ViewOf(views_.front()).hiddenLines) {
        for (const int id : views_) {
            AddInside(id);
            if (id != views_.front()) {
                DropLeaning(id);
            }
            AddBarrels(id, true);
        }
    }
    for (const int id : views_) {
        Arrange(id);
    }
}

} // namespace

bool IsRoundOutline(const ViewGeometry& geometry) {
    const Vec2 size = Sub(geometry.high, geometry.low);
    const Vec2 middle = geometry.Center();
    return std::any_of(geometry.edges.begin(), geometry.edges.end(), [&](const SourceEdge& edge) {
        return edge.kind == SourceEdge::Kind::Circle && IsWhole(edge) && Distance(edge.center, middle) < 1.0e-2 && std::abs(2.0 * edge.radius - size.u) < 1.0e-2 &&
               std::abs(2.0 * edge.radius - size.v) < 1.0e-2;
    });
}

void AddFirstSizes(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, const Model& model, const AutoOptions& options) {
    SizeMaking(drawing, sheet, views, model, options).Run();
}

} // namespace spark3d::drawing
