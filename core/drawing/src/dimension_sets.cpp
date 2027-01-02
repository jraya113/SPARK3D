#include "spark3d/drawing/arrange.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kSame = 1.0e-4;

double Along(const Vec2& p, bool level) { return level ? p.u : p.v; }

struct Pick {
    Anchor anchor;
    Vec2 at;
};

/// Whether the numbers go from left to right. Nothing when the picked lines do not agree.
std::optional<bool> IsLevel(const std::vector<AnchorPlace>& places, const Vec2& text) {
    bool upright = false; // Lines among them
    bool level = false;
    Vec2 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    Vec2 high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
    for (const auto& place : places) {
        if (place.kind == AnchorPlace::Kind::Line) {
            const Vec2 way = Unit(Sub(place.to, place.from));
            upright = upright || std::abs(way.u) < 1.0e-6;
            level = level || std::abs(way.v) < 1.0e-6;
            if (std::abs(way.u) >= 1.0e-6 && std::abs(way.v) >= 1.0e-6) {
                return std::nullopt;
            }
        }
        for (const auto& p : {place.from, place.to}) {
            low = {std::min(low.u, p.u), std::min(low.v, p.v)};
            high = {std::max(high.u, p.u), std::max(high.v, p.v)};
        }
    }
    if (upright && level) {
        return std::nullopt;
    }
    if (upright || level) {
        return upright;
    }
    const double aside = std::max({low.u - text.u, text.u - high.u, 0.0});
    const double above = std::max({low.v - text.v, text.v - high.v, 0.0});
    const bool wide = high.u - low.u >= high.v - low.v;
    const bool byText = std::abs(aside - above) < kSame ? wide : above > aside;
    // In a row of points, only one direction has distances.
    return high.u - low.u < kSame ? false : high.v - low.v < kSame ? true : byText;
}

/// The same as below, once the direction is known.
kernel::Result<std::vector<Dimension>> MakeSet(const View& view, const ViewGeometry& geometry, const std::vector<Anchor>& picked,
                                               const std::vector<AnchorPlace>& places, bool level, const Vec2& textAt, SetKind kind) {
    using Out = kernel::Result<std::vector<Dimension>>;
    std::vector<Pick> picks;
    for (std::size_t i = 0; i < picked.size(); ++i) {
        Pick pick{picked[i], places[i].from};
        if (places[i].kind == AnchorPlace::Kind::Circle) {
            pick.anchor.kind = AnchorKind::Center;
        } else if (places[i].kind == AnchorPlace::Kind::Line) {
            // The end that is closer to the numbers. All points of the line are at the same distance.
            const bool first = Distance(places[i].from, textAt) <= Distance(places[i].to, textAt);
            const bool side = geometry.Find(picked[i].body, picked[i].edge)->kind == SourceEdge::Kind::SideCircle;
            pick.anchor.kind = side ? (first ? AnchorKind::Low : AnchorKind::High) : (first ? AnchorKind::Start : AnchorKind::End);
            pick.at = first ? places[i].from : places[i].to;
        }
        picks.push_back(pick);
    }
    const Pick origin = picks.front();
    std::sort(picks.begin(), picks.end(), [level](const Pick& a, const Pick& b) { return Along(a.at, level) < Along(b.at, level); });
    picks.erase(std::unique(picks.begin(), picks.end(), [level](const Pick& a, const Pick& b) { return std::abs(Along(a.at, level) - Along(b.at, level)) < kSame; }),
                picks.end());
    if (picks.size() < 2) {
        return Out::Failure("There is no distance between these");
    }

    const double line = Along(textAt, !level);
    const auto text = [&](double along, double across) { return level ? Vec2{along, across} : Vec2{across, along}; };
    std::vector<Dimension> out;
    const auto add = [&](DimensionKind made, const Pick& from, const Pick& to, const Vec2& at) {
        Dimension d;
        d.view = view.id;
        d.kind = made;
        d.anchors = {from.anchor, to.anchor};
        d.textAt = at;
        out.push_back(std::move(d));
    };
    const DimensionKind straight = level ? DimensionKind::Horizontal : DimensionKind::Vertical;
    if (kind == SetKind::Chain) {
        for (std::size_t i = 0; i + 1 < picks.size(); ++i) {
            add(straight, picks[i], picks[i + 1], text(0.5 * (Along(picks[i].at, level) + Along(picks[i + 1].at, level)), line));
        }
    } else if (kind == SetKind::Baseline) {
        double middle = 0.0;
        for (const auto& pick : picks) {
            middle += Along(pick.at, !level) / static_cast<double>(picks.size());
        }
        const double step = (line < middle ? -1.0 : 1.0) * kDimensionStep / view.scale;
        const double from = Along(origin.at, level);
        // On each side of the origin, the closest one comes first.
        std::array<int, 2> rows{0, 0};
        std::vector<Pick> nearest = picks;
        std::sort(nearest.begin(), nearest.end(), [&](const Pick& a, const Pick& b) { return std::abs(Along(a.at, level) - from) < std::abs(Along(b.at, level) - from); });
        for (const auto& pick : nearest) {
            const double to = Along(pick.at, level);
            if (std::abs(to - from) < kSame) {
                continue;
            }
            const int row = rows[to < from ? 0 : 1]++;
            add(straight, origin, pick, text(0.5 * (from + to), line + row * step));
        }
    } else {
        // The numbers stay readable when places are close together.
        const double apart = 1.45 * kTextHeight / view.scale;
        std::vector<double> spread;
        for (const auto& pick : picks) {
            spread.push_back(Along(pick.at, level));
        }
        for (int round = 0; round < 200; ++round) {
            bool moved = false;
            for (std::size_t i = 0; i + 1 < spread.size(); ++i) {
                const double missing = apart - (spread[i + 1] - spread[i]);
                if (missing > 1.0e-6 * apart) {
                    spread[i] -= 0.5 * missing;
                    spread[i + 1] += 0.5 * missing;
                    moved = true;
                }
            }
            if (!moved) {
                break;
            }
        }
        for (std::size_t i = 0; i < picks.size(); ++i) {
            add(level ? DimensionKind::OrdinateX : DimensionKind::OrdinateY, origin, picks[i], text(spread[i], line));
        }
    }
    return Out::Success(std::move(out));
}

} // namespace

kernel::Result<std::vector<Dimension>> MakeDimensionSet(const View& view, const ViewGeometry& geometry, const std::vector<Anchor>& picked,
                                                        const Vec2& textAt, SetKind kind) {
    using Out = kernel::Result<std::vector<Dimension>>;
    if (view.pictorial) {
        return Out::Failure("Lengths in an isometric view are not true. Use a straight view for dimensions");
    }
    std::vector<AnchorPlace> places;
    for (const auto& anchor : picked) {
        const auto place = Locate(geometry, anchor);
        if (!place) {
            return Out::Failure("This edge is no longer in the model");
        }
        places.push_back(*place);
    }
    if (places.size() < 2) {
        return Out::Failure("Pick at least two edges or points");
    }
    const auto direction = IsLevel(places, textAt);
    if (!direction) {
        return Out::Failure("These dimensions need edges that are all upright or all level, or points");
    }
    return MakeSet(view, geometry, picked, places, *direction, textAt, kind);
}

namespace {

/// Whether two dimensions say the same.
bool IsSame(const ViewGeometry& geometry, const Dimension& a, const Dimension& b) {
    if (a.view != b.view || (a.kind != b.kind && !(IsRound(a.kind) && IsRound(b.kind)))) {
        return false;
    }
    const auto one = PlacesOf(geometry, a);
    const auto two = PlacesOf(geometry, b);
    if (!one || !two) {
        return false;
    }
    if (IsRound(a.kind)) { // One size is enough for all circles that have it.
        return std::abs(one->front().radius - two->front().radius) < kSame;
    }
    const bool level = a.kind == DimensionKind::Horizontal || a.kind == DimensionKind::OrdinateX;
    if (!level && a.kind != DimensionKind::Vertical && a.kind != DimensionKind::OrdinateY) {
        return false;
    }
    const auto ends = [level](const std::vector<AnchorPlace>& places) {
        return std::minmax({Along(places[0].from, level), Along(places[1].from, level)});
    };
    const auto [low, high] = ends(*one);
    const auto [otherLow, otherHigh] = ends(*two);
    return std::abs(low - otherLow) < kSame && std::abs(high - otherHigh) < kSame;
}

} // namespace

bool IsSeam(const ViewGeometry& geometry, const SourceEdge& edge) {
    if (edge.kind != SourceEdge::Kind::Line) {
        return false;
    }
    const auto ends = [&](const Vec2& at) { // At a rim, which looks like a line from this side
        return std::any_of(geometry.edges.begin(), geometry.edges.end(), [&](const SourceEdge& rim) {
            return rim.body == edge.body && rim.kind == SourceEdge::Kind::SideCircle && rim.sweep > 2.0 * kPi - 1.0e-6 &&
                   std::abs(Distance(rim.low, at) + Distance(at, rim.high) - Distance(rim.low, rim.high)) < kSame;
        });
    };
    return ends(edge.start) && ends(edge.end);
}

std::vector<const SourceEdge*> BoltCirclesOf(const ViewGeometry& geometry) {
    std::vector<const SourceEdge*> out;
    for (const auto& ring : geometry.holeCircles) {
        const bool isAround = std::any_of(geometry.edges.begin(), geometry.edges.end(), [&](const SourceEdge& edge) {
            return edge.visible && edge.kind == SourceEdge::Kind::Circle && edge.sweep > 2.0 * kPi - 1.0e-6 && Distance(edge.center, ring.center) < 1.0e-3;
        });
        if (isAround) {
            out.push_back(&ring);
        }
    }
    return out;
}

namespace {

using Places = std::vector<std::pair<double, Anchor>>;

/// Whether the view shows this edge only as a line where faces meet smoothly, such as beside a rounded corner.
bool IsSmooth(const ViewGeometry& geometry, const SourceEdge& edge) {
    const Vec2 at = Middle(edge.start, Middle(edge.start, edge.end));
    return std::none_of(geometry.curves.begin(), geometry.curves.end(), [&](const DrawnCurve& drawn) {
        const auto& points = drawn.curve.points;
        if (drawn.line == LineClass::Tangent || drawn.curve.kind != Curve::Kind::Line) {
            return false;
        }
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            if (Distance(at, Closest(at, points[i], points[i + 1])) < 2.0e-3) {
                return true;
            }
        }
        return false;
    });
}

/// Steps at even distances, such as the fins of a heat sink
struct Row {
    std::size_t first = 0;  // Index of its first step
    std::size_t each = 0;   // Steps in one period
    std::size_t times = 0;  // How many periods there are between its first and its last step
};

/// The longest row in these steps, which are in order.
std::optional<Row> RowIn(const Places& steps) {
    constexpr std::size_t kLeast = 3;
    std::optional<Row> best;
    for (std::size_t each = 1; each <= 4; ++each) {
        for (std::size_t first = 0; first + each < steps.size();) {
            const double period = steps[first + each].first - steps[first].first;
            std::size_t last = first + each;
            while (last + 1 < steps.size() && std::abs(steps[last + 1].first - steps[last + 1 - each].first - period) < 1.0e-3) {
                ++last;
            }
            const std::size_t times = (last - first) / each;
            if (times >= kLeast && (!best || times * each > best->times * best->each)) {
                best = Row{first, each, times};
            }
            first = std::max(first + 1, last + 1 - each);
        }
    }
    return best;
}

/// Finds dimensions for a view
class DimensionFinding {
public:
    DimensionFinding(const View& view, const ViewGeometry& geometry, const std::vector<Dimension>& have,
                     const AutoOptions& options)
        : view_(view), geometry_(geometry), have_(have), options_(options) {}

    std::vector<Dimension> Run();

private:
    bool IsKnown(const Dimension& made);
    void Keep(Dimension made);
    void AddPlaces(bool level);
    void CollectPlaces(bool level, Places& holes, Places& steps) const;
    void AddRow(bool level, Places& steps);
    void AddSet(const std::vector<Anchor>& anchors, bool level, SetKind kind, const std::string& prefix);
    void AddOverall();
    void AddRounds();

    const View& view_;
    const ViewGeometry& geometry_;
    const std::vector<Dimension>& have_;
    const AutoOptions& options_;
    std::vector<Dimension> out_;
};

std::vector<Dimension> DimensionFinding::Run() {
    if (view_.pictorial || !geometry_.error.empty()) {
        return out_;
    }

    if (options_.places) {
        for (const bool level : {true, false}) {
            AddPlaces(level);
        }
    }
    if (!options_.onlyHidden) {
        AddOverall();
        AddRounds();
    }
    std::vector<Dimension> all = have_; // The new ones go around those that are there.
    std::erase_if(all, [&](const Dimension& d) { return d.view != view_.id; });
    const auto before = static_cast<std::ptrdiff_t>(all.size());
    all.insert(all.end(), out_.begin(), out_.end());
    ArrangeDimensions(all, view_, geometry_, true);
    return {all.begin() + before, all.end()};
}

bool DimensionFinding::IsKnown(const Dimension& made) {
    const auto same = [&](const Dimension& other) { return IsSame(geometry_, made, other); };
    return std::any_of(have_.begin(), have_.end(), same) || std::any_of(out_.begin(), out_.end(), same);
}

void DimensionFinding::Keep(Dimension made) {
    if (!IsKnown(made)) {
        out_.push_back(std::move(made));
    }
}

void DimensionFinding::CollectPlaces(bool level, Places& holes, Places& steps) const {
    const auto collect = [](Places& into, double at, const Anchor& anchor) {
        if (std::none_of(into.begin(), into.end(), [at](const auto& each) { return std::abs(each.first - at) < kSame; })) {
            into.emplace_back(at, anchor);
        }
    };
    const auto rings = BoltCirclesOf(geometry_);
    const auto isOnRing = [&](const Vec2& at) {
        return std::any_of(rings.begin(), rings.end(), [&](const SourceEdge* ring) { return std::abs(Distance(at, ring->center) - ring->radius) < 1.0e-3; });
    };
    for (const auto& edge : geometry_.edges) {
        if (options_.onlyHidden ? edge.visible || !edge.hidden : !edge.visible) {
            continue;
        }
        // The round end of a slot counts like a hole.
        if (edge.kind == SourceEdge::Kind::Circle && edge.sweep > kPi - 1.0e-6) {
            if (!options_.onlyHidden && !isOnRing(edge.center)) {
                collect(holes, Along(edge.center, level), {edge.body, edge.edge, AnchorKind::Center, edge.center});
            }
        } else if (edge.kind == SourceEdge::Kind::Line && std::abs(Along(edge.start, level) - Along(edge.end, level)) < kSame &&
                   !IsSeam(geometry_, edge) && !IsSmooth(geometry_, edge)) {
            collect(steps, Along(edge.start, level), {edge.body, edge.edge, AnchorKind::Start, edge.start});
        } else if (edge.kind == SourceEdge::Kind::SideCircle && edge.sweep > 2.0 * kPi - 1.0e-6 &&
                   std::abs(Along(edge.low, level) - Along(edge.high, level)) < kSame && !(options_.onlyHidden && options_.knownHoles.contains(std::llround(edge.radius * 1.0e3)))) {
            collect(steps, Along(edge.low, level), {edge.body, edge.edge, AnchorKind::Low, edge.low});
        }
    }
}

void DimensionFinding::AddSet(const std::vector<Anchor>& anchors, bool level, SetKind kind, const std::string& prefix) {
    if (anchors.size() < 2) {
        return;
    }
    const double away = kDimensionStart / view_.scale;
    const Vec2 text = level ? Vec2{geometry_.Center().u, geometry_.low.v - away} : Vec2{geometry_.low.u - away, geometry_.Center().v};
    std::vector<AnchorPlace> places;
    for (const auto& anchor : anchors) {
        places.push_back(*Locate(geometry_, anchor));
    }
    for (auto& each : MakeSet(view_, geometry_, anchors, places, level, text, kind).value) {
        each.prefix = prefix + each.prefix;
        Keep(std::move(each));
    }
}

/// One size for all distances in a row, and one for the thickness of what repeats.
void DimensionFinding::AddRow(bool level, Places& steps) {
    std::sort(steps.begin(), steps.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const auto row = RowIn(steps);
    if (!row) {
        return;
    }
    const auto at = [&](std::size_t i) { return steps.begin() + static_cast<std::ptrdiff_t>(i); };
    AddSet({at(row->first)->second, at(row->first + row->each)->second}, level, SetKind::Chain, std::to_string(row->times) + "x ");
    for (std::size_t i = 0; i + 1 < row->each; ++i) {
        AddSet({at(row->first + i)->second, at(row->first + i + 1)->second}, level, SetKind::Chain, std::to_string(row->times + 1) + "x ");
    }
    const double low = Along(geometry_.low, level);
    const double high = Along(geometry_.high, level);
    const std::size_t last = row->first + row->each * (row->times + 1);
    for (std::size_t i = std::min(last, steps.size()); i-- > row->first + 1;) {
        if (std::abs(at(i)->first - low) > kSame && std::abs(at(i)->first - high) > kSame) {
            steps.erase(at(i));
        }
    }
}

void DimensionFinding::AddPlaces(bool level) {
    Places holes;
    Places steps;
    CollectPlaces(level, holes, steps);
    const double low = Along(geometry_.low, level);
    const double high = Along(geometry_.high, level);
    Places ends = steps;
    if (options_.onlyHidden) {
        constexpr std::size_t kFew = 6; // Otherwise only a section can show the inside.
        if (steps.empty() || steps.size() > kFew) {
            return;
        }
        auto visible = options_;
        visible.onlyHidden = false;
        Places none;
        ends.clear();
        DimensionFinding(view_, geometry_, have_, visible).CollectPlaces(level, none, ends);
    } else if (options_.places == SetKind::Baseline) {
        AddRow(level, steps);
    }
    auto start = std::find_if(ends.begin(), ends.end(), [&](const auto& each) { return std::abs(each.first - low) < kSame; });
    const auto end = std::find_if(ends.begin(), ends.end(), [&](const auto& each) { return std::abs(each.first - high) < kSame; });
    const bool isFromEnd = start == ends.end() && end != ends.end(); // Such as a block with a round lower side
    if (isFromEnd) {
        start = end;
    } else if (start == ends.end()) {
        if (holes.size() < 2) {
            return; // Such as a round part. There is no edge to measure from.
        }
        start = std::min_element(holes.begin(), holes.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    }
    const double from = start->first;
    std::vector<Anchor> picked{start->second};
    std::vector<Anchor> fromEnd; // Steps close to the other end say how thick the part is there.
    constexpr std::size_t kMost = 14; // More than these would only be a black mass of lines.
    for (const auto* group : {&holes, &steps}) {
        for (const auto& [at, anchor] : *group) {
            const bool isEnd = std::abs(at - high) < kSame && options_.places != SetKind::Ordinate;
            if ((isFromEnd ? at >= from - kSame : at <= from + kSame) || isEnd || picked.size() + fromEnd.size() >= kMost) {
                continue;
            }
            const bool isNearEnd = !isFromEnd && group == &steps && options_.places == SetKind::Baseline && end != ends.end() && 2.0 * (high - at) < at - low;
            if (isNearEnd && fromEnd.empty()) {
                fromEnd.push_back(end->second);
            }
            (isNearEnd ? fromEnd : picked).push_back(anchor);
        }
    }
    AddSet(picked, level, *options_.places, "");
    AddSet(fromEnd, level, *options_.places, "");
}

void DimensionFinding::AddOverall() {
    if (options_.overall) {
        const bool covered = options_.places == SetKind::Ordinate; // The last number is the overall size.
        for (auto& each : OverallDimensions(view_, geometry_)) {
            const bool level = each.kind == DimensionKind::Horizontal;
            const bool hasOrdinates = std::any_of(out_.begin(), out_.end(), [&](const Dimension& d) {
                return d.kind == (level ? DimensionKind::OrdinateX : DimensionKind::OrdinateY);
            });
            if (!covered || !hasOrdinates) {
                Keep(std::move(each));
            }
        }
    }
}

void DimensionFinding::AddRounds() {
    if (options_.holes || options_.radii) {
        // Circles of one size share a dimension that says how many there are.
        std::map<std::pair<bool, long long>, std::vector<const SourceEdge*>> sizes;
        for (const auto& edge : geometry_.edges) {
            if (!edge.visible || edge.kind != SourceEdge::Kind::Circle) {
                continue;
            }
            const bool whole = edge.sweep > kPi + 1.0e-6;
            if (whole ? !options_.holes : !options_.radii) {
                continue;
            }
            auto& same = sizes[{whole, std::llround(edge.radius * 1.0e4)}];
            const bool isDouble = std::any_of(same.begin(), same.end(), [&](const SourceEdge* other) {
                return Distance(other->center, edge.center) < kSame && (whole || Distance(other->middle, edge.middle) < kSame);
            });
            if (!isDouble) {
                same.push_back(&edge);
            }
        }
        std::vector<Vec2> centers;
        int arcs = 0;
        for (const auto& [size, edges] : sizes) {
            constexpr std::size_t kTeeth = 16; // Radii of so many arcs belong to teeth, and a table gives those.
            if (!size.first && edges.size() > kTeeth) {
                continue;
            }
            // The one that is closest to the upper right corner, where the text has room.
            const auto* edge = *std::max_element(edges.begin(), edges.end(), [](const SourceEdge* a, const SourceEdge* b) {
                return a->center.u + a->center.v < b->center.u + b->center.v;
            });
            Vec2 way = size.first ? Unit(Vec2{1.0, 1.0}) : Unit(Sub(edge->middle, edge->center));
            if (size.first) { // Circles around one center, such as of a counterbore, point their sizes to different sides.
                const auto turns = static_cast<double>(std::count_if(centers.begin(), centers.end(), [&](const Vec2& c) { return Distance(c, edge->center) < kSame; }));
                way = Polar({0.0, 0.0}, 1.0, 0.25 * kPi - 0.4 * kPi * turns);
                centers.push_back(edge->center);
            }
            const double apart = std::abs(way.u) > 0.8 ? 22.0 : 8.0; // Texts are wider than high.
            const double reach = edge->radius + (size.first ? 11.0 : 9.0 + apart * arcs) / view_.scale;
            arcs += size.first ? 0 : 1;
            auto made = MakeDimension(view_, geometry_, {{edge->body, edge->edge, AnchorKind::Whole, edge->center}},
                                      Add(edge->center, Mul(way, reach)));
            if (made) {
                if (!size.first && edges.size() > 1) { // Such as the two ends of a slot
                    made.value.kind = DimensionKind::Radius;
                }
                if (edges.size() > 1) {
                    made.value.prefix = std::to_string(edges.size()) + "x " + (made.value.kind == DimensionKind::Radius ? "R" : made.value.prefix);
                }
                Keep(std::move(made.value));
            }
        }
    }
}

} // namespace

std::vector<Dimension> AutoDimensions(const View& view, const ViewGeometry& geometry, const std::vector<Dimension>& have,
                                      const AutoOptions& options) {
    return DimensionFinding(view, geometry, have, options).Run();
}

} // namespace spark3d::drawing
