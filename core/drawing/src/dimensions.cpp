#include "spark3d/drawing/dimensions.hpp"

#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kSame = 1.0e-6;

using Result = kernel::Result<Dimension>;

bool IsHalfCircleOrMore(const SourceEdge& edge) {
    return edge.sweep >= kPi - 1.0e-6;
}

/// How many arcs in the view have the radius of this one. In a section, one fillet around a round part shows on both sides.
std::size_t EqualArcs(const ViewGeometry& geometry, const SourceEdge& arc) {
    std::vector<const SourceEdge*> equal{&arc};
    for (const auto& edge : geometry.edges) {
        const bool isSame = edge.visible && edge.kind == SourceEdge::Kind::Circle && edge.sweep <= kPi + 1.0e-6 && std::abs(edge.radius - arc.radius) < 1.0e-4;
        if (isSame && geometry.cuts.empty() && std::none_of(equal.begin(), equal.end(), [&](const SourceEdge* other) {
                return Distance(other->center, edge.center) < 1.0e-3 && Distance(other->middle, edge.middle) < 1.0e-3;
            })) {
            equal.push_back(&edge);
        }
    }
    return equal.size();
}

bool Parallel(const AnchorPlace& a, const AnchorPlace& b) {
    return std::abs(Cross(Unit(Sub(a.to, a.from)), Unit(Sub(b.to, b.from)))) < 1.0e-6;
}

/// Between two points: level, upright or straight, depending on which side the text is.
DimensionKind KindBetween(const Vec2& a, const Vec2& b, const Vec2& text) {
    if (std::abs(a.v - b.v) < kSame) {
        return DimensionKind::Horizontal;
    }
    if (std::abs(a.u - b.u) < kSame) {
        return DimensionKind::Vertical;
    }
    const bool withinWidth = text.u > std::min(a.u, b.u) && text.u < std::max(a.u, b.u);
    const bool withinHeight = text.v > std::min(a.v, b.v) && text.v < std::max(a.v, b.v);
    if (withinWidth && !withinHeight) {
        return DimensionKind::Horizontal;
    }
    if (withinHeight && !withinWidth) {
        return DimensionKind::Vertical;
    }
    return DimensionKind::Aligned;
}

} // namespace

std::optional<AnchorPlace> Locate(const ViewGeometry& geometry, const Anchor& anchor) {
    if (anchor.body == kSizeBody) {
        const auto size = std::find_if(geometry.sizes.begin(), geometry.sizes.end(), [&](const ViewSize& each) { return each.id == anchor.edge; });
        if (size == geometry.sizes.end() || size->isCircle != (anchor.kind == AnchorKind::Whole)) {
            return std::nullopt;
        }
        const auto& [from, to] = size->places[anchor.kind == AnchorKind::End ? 1 : 0];
        if (size->isCircle) {
            return AnchorPlace{AnchorPlace::Kind::Circle, from, from, size->radius, size->start, size->sweep};
        }
        return AnchorPlace{Distance(from, to) < kSame ? AnchorPlace::Kind::Point : AnchorPlace::Kind::Line, from, to, 0.0};
    }
    const SourceEdge* edge = geometry.Find(anchor.body, anchor.edge);
    if (!edge) {
        return std::nullopt;
    }
    using Kind = SourceEdge::Kind;
    const auto point = [](const Vec2& at) { return AnchorPlace{AnchorPlace::Kind::Point, at, at, 0.0}; };
    switch (anchor.kind) {
    case AnchorKind::Start:
        return point(edge->start);
    case AnchorKind::End:
        return point(edge->end);
    case AnchorKind::Middle:
        return point(edge->middle);
    case AnchorKind::Center:
        if (edge->radius > 0.0) {
            return point(edge->center);
        }
        break;
    case AnchorKind::Low:
    case AnchorKind::High:
        if (edge->kind == Kind::SideCircle || edge->kind == Kind::SideArc) {
            return point(anchor.kind == AnchorKind::Low ? edge->low : edge->high);
        }
        break;
    case AnchorKind::Whole:
        if (edge->kind == Kind::Line) {
            return AnchorPlace{AnchorPlace::Kind::Line, edge->start, edge->end, 0.0};
        }
        if (edge->kind == Kind::SideCircle) {
            return AnchorPlace{AnchorPlace::Kind::Line, edge->low, edge->high, edge->radius};
        }
        if (edge->kind == Kind::SideArc) {
            return AnchorPlace{AnchorPlace::Kind::Line, edge->low, edge->high, 0.0};
        }
        if (edge->kind == Kind::Circle) {
            // An arc goes from its start over its middle to its end, in one direction or the other.
            const bool isLeftTurn = Cross(Sub(edge->middle, edge->start), Sub(edge->end, edge->middle)) >= 0.0;
            const Vec2 first = Sub(isLeftTurn ? edge->start : edge->end, edge->center);
            return AnchorPlace{AnchorPlace::Kind::Circle, edge->center, edge->center, edge->radius, std::atan2(first.v, first.u), edge->sweep};
        }
        break;
    case AnchorKind::Nearest:
    case AnchorKind::Farthest:
        if (edge->kind == Kind::Circle) {
            return AnchorPlace{AnchorPlace::Kind::Circle, edge->center, edge->center, edge->radius, 0.0, edge->sweep};
        }
        break;
    }
    return std::nullopt;
}

bool IsOnCircle(const ViewGeometry& geometry, const Anchor& anchor) {
    const SourceEdge* edge = geometry.Find(anchor.body, anchor.edge);
    return edge && edge->kind == SourceEdge::Kind::Circle &&
           (anchor.kind == AnchorKind::Center || anchor.kind == AnchorKind::Nearest || anchor.kind == AnchorKind::Farthest);
}

std::optional<std::vector<AnchorPlace>> PlacesOf(const ViewGeometry& geometry, const Dimension& dimension) {
    std::vector<AnchorPlace> places;
    for (const auto& anchor : dimension.anchors) {
        const auto place = Locate(geometry, anchor);
        if (!place) {
            return std::nullopt;
        }
        places.push_back(*place);
    }
    if (places.size() != 2) {
        return places;
    }
    const std::array centers{places[0].from, places[1].from};
    for (std::size_t i = 0; i < 2; ++i) {
        const auto kind = dimension.anchors[i].kind;
        if (kind != AnchorKind::Nearest && kind != AnchorKind::Farthest) {
            continue;
        }
        const auto& other = places[1 - i];
        Vec2 way = Sub(centers[1 - i], centers[i]);
        if (dimension.kind == DimensionKind::Horizontal || dimension.kind == DimensionKind::OrdinateX) {
            way = {way.u, 0.0};
        } else if (dimension.kind == DimensionKind::Vertical || dimension.kind == DimensionKind::OrdinateY) {
            way = {0.0, way.v};
        } else if (other.kind == AnchorPlace::Kind::Line) {
            const Vec2 across = Left(Unit(Sub(other.to, other.from)));
            way = Mul(across, Dot(way, across));
        }
        if (Length(way) < kSame) { // The centers are at the same place.
            way = dimension.kind == DimensionKind::Vertical || dimension.kind == DimensionKind::OrdinateY ? Vec2{0.0, 1.0} : Vec2{1.0, 0.0};
        }
        auto& place = places[i];
        place.from = Add(place.from, Mul(Unit(way), kind == AnchorKind::Nearest ? place.radius : -place.radius));
        place.to = place.from;
        place.kind = AnchorPlace::Kind::Point;
        place.radius = 0.0;
    }
    return places;
}

Vec2 NearestOn(const SourceEdge& edge, const Vec2& at) {
    Vec2 best = edge.start;
    for (std::size_t i = 0; i + 1 < edge.points.size(); ++i) {
        const Vec2 place = Closest(at, edge.points[i], edge.points[i + 1]);
        if (Distance(at, place) < Distance(at, best)) {
            best = place;
        }
    }
    return best;
}

namespace {

/// Keeps what is closest to a click. Hidden lines often run right beside visible ones, such as the inside
/// of a tube, and cannot be told apart on the screen. So a visible line wins unless a hidden one is much closer.
template <typename T>
class ClosestPick {
public:
    explicit ClosestPick(double reach) : reach_(reach), visible_{reach, {}}, hidden_{reach, {}} {}

    void Offer(bool visible, double distance, const T& what) {
        auto& pick = visible ? visible_ : hidden_;
        if (distance < pick.distance) {
            pick = {distance, what};
        }
    }

    [[nodiscard]] const std::optional<T>& Best() const {
        constexpr double kMuchCloser = 0.5; // Of the reach
        const bool isHidden = !visible_.what || (hidden_.what && hidden_.distance + kMuchCloser * reach_ < visible_.distance);
        return isHidden ? hidden_.what : visible_.what;
    }

private:
    struct Pick {
        double distance;
        std::optional<T> what;
    };
    double reach_;
    Pick visible_;
    Pick hidden_;
};

/// Whether a longer line runs over all of this one, such as the edge of a flange over that of the web behind it.
/// On the sheet nothing shows that there are two.
bool IsCovered(const ViewGeometry& geometry, const SourceEdge& edge) {
    constexpr double kOn = 1.0e-4;
    if (edge.kind != SourceEdge::Kind::Line) {
        return false;
    }
    const double length = Distance(edge.start, edge.end);
    return std::any_of(geometry.edges.begin(), geometry.edges.end(), [&](const SourceEdge& other) {
        return other.visible && other.kind == SourceEdge::Kind::Line && Distance(other.start, other.end) > length + kOn &&
               Distance(NearestOn(other, edge.start), edge.start) < kOn && Distance(NearestOn(other, edge.end), edge.end) < kOn;
    });
}

} // namespace

std::optional<Anchor> PickAnchor(const ViewGeometry& geometry, const Vec2& at, double reach, bool hidden, PickFirst first) {
    ClosestPick<Anchor> points(reach);
    // A point of an edge takes at most this much of what is around it. Without a
    // limit, the ends of a short edge would leave nothing of the edge to pick.
    const auto zoneOf = [&](const SourceEdge& edge) {
        constexpr double kShare = 0.6;
        constexpr double kOfEdge = 0.3;
        if (first == PickFirst::Points) {
            return reach;
        }
        return std::min(kShare * reach, kOfEdge * Distance(edge.start, edge.end));
    };
    const auto tryPoint = [&](const SourceEdge& edge, AnchorKind kind, const Vec2& place, double zone) {
        if (const double distance = Distance(at, place); distance < zone && !IsCovered(geometry, edge)) {
            points.Offer(edge.visible, distance, Anchor{edge.body, edge.edge, kind, place});
        }
    };
    const auto usable = [hidden](const SourceEdge& edge) { return edge.visible || (hidden && edge.hidden); };
    for (const auto& edge : geometry.edges) {
        if (!usable(edge)) {
            continue;
        }
        switch (edge.kind) {
        case SourceEdge::Kind::SideCircle:
            tryPoint(edge, AnchorKind::Low, edge.low, reach);
            tryPoint(edge, AnchorKind::High, edge.high, reach);
            break;
        case SourceEdge::Kind::Circle:
            tryPoint(edge, AnchorKind::Center, edge.center, reach);
            [[fallthrough]];
        case SourceEdge::Kind::Line:
        case SourceEdge::Kind::SideArc:
        case SourceEdge::Kind::Other:
            if (edge.sweep < 2.0 * kPi - 1.0e-6) { // The seam of a full circle is no corner.
                tryPoint(edge, AnchorKind::Start, edge.start, zoneOf(edge));
                tryPoint(edge, AnchorKind::End, edge.end, zoneOf(edge));
            }
            break;
        }
    }
    if (points.Best()) {
        return points.Best();
    }
    ClosestPick<Anchor> lines(reach);
    for (const auto* edges : {&geometry.edges, &geometry.sides}) { // An edge wins over a side in the same place.
        for (const auto& edge : *edges) {
            if (!usable(edge) || edge.kind == SourceEdge::Kind::Other) {
                continue;
            }
            const Vec2 place = NearestOn(edge, at);
            if (const double distance = Distance(at, place); distance < reach && !IsCovered(geometry, edge)) {
                lines.Offer(edge.visible, distance, Anchor{edge.body, edge.edge, AnchorKind::Whole, place});
            }
        }
    }
    return lines.Best();
}

std::optional<Anchor> PickHoleCircle(const ViewGeometry& geometry, const Vec2& at, double reach) {
    std::optional<Anchor> best;
    double closest = reach;
    for (const auto& circle : geometry.holeCircles) {
        if (const double distance = std::abs(Distance(at, circle.center) - circle.radius); distance < closest) {
            closest = distance;
            best = Anchor{circle.body, circle.edge, AnchorKind::Whole, NearestOn(circle, at)};
        }
    }
    return best;
}

const SourceEdge* PickEdge(const ViewGeometry& geometry, const Vec2& at, double reach, bool hidden) {
    ClosestPick<const SourceEdge*> lines(reach);
    for (const auto* edges : {&geometry.edges, &geometry.sides}) {
        for (const auto& edge : *edges) {
            if (edge.visible || (hidden && edge.hidden)) {
                lines.Offer(edge.visible, Distance(at, NearestOn(edge, at)), &edge);
            }
        }
    }
    return lines.Best().value_or(nullptr);
}

kernel::Result<Dimension> MakeDimension(const View& view, const ViewGeometry& geometry,
                                        const std::vector<Anchor>& picked, const Vec2& textAt) {
    if (view.pictorial) {
        return Result::Failure("Lengths in an isometric view are not true. Use a straight view for dimensions");
    }
    Dimension out;
    out.view = view.id;
    out.textAt = textAt;
    out.anchors = picked;
    std::vector<AnchorPlace> places;
    for (const auto& anchor : picked) {
        const auto place = Locate(geometry, anchor);
        if (!place) {
            return Result::Failure("This edge is no longer in the model");
        }
        places.push_back(*place);
    }

    if (picked.size() == 1) {
        const SourceEdge* edge = geometry.Find(picked[0].body, picked[0].edge);
        if (places[0].kind == AnchorPlace::Kind::Circle) {
            out.kind = IsHalfCircleOrMore(*edge) ? DimensionKind::Diameter : DimensionKind::Radius;
            out.prefix = out.kind == DimensionKind::Diameter ? "\u00d8" : "R";
            if (const auto count = out.kind == DimensionKind::Radius ? EqualArcs(geometry, *edge) : 1; count > 1) {
                out.prefix = std::to_string(count) + "x " + out.prefix;
            }
            return Result::Success(std::move(out));
        }
        if (places[0].kind == AnchorPlace::Kind::Point) {
            return Result::Failure("Pick a second point or line");
        }
        const bool isRound = edge->kind == SourceEdge::Kind::SideCircle;
        const bool isArc = edge->kind == SourceEdge::Kind::SideArc;
        out.anchors = {picked[0], picked[0]};
        out.anchors[0].kind = isRound || isArc ? AnchorKind::Low : AnchorKind::Start;
        out.anchors[1].kind = isRound || isArc ? AnchorKind::High : AnchorKind::End;
        out.kind = KindBetween(places[0].from, places[0].to, textAt);
        if (isRound) {
            out.prefix = "\u00d8";
        }
        return Result::Success(std::move(out));
    }
    if (picked.size() != 2) {
        return Result::Failure("Pick one or two edges or points");
    }
    for (std::size_t i = 0; i < 2; ++i) {
        if (places[i].kind == AnchorPlace::Kind::Circle) { // Distances to a circle go to its center.
            out.anchors[i].kind = AnchorKind::Center;
            places[i].kind = AnchorPlace::Kind::Point;
        }
    }
    const bool lineA = places[0].kind == AnchorPlace::Kind::Line;
    const bool lineB = places[1].kind == AnchorPlace::Kind::Line;
    if (lineA && lineB && !Parallel(places[0], places[1])) {
        out.kind = DimensionKind::Angle;
        out.suffix = "\u00b0";
        return Result::Success(std::move(out));
    }
    if (lineA || lineB) {
        out.kind = DimensionKind::Aligned;
        // The two sides of one round face give its diameter. One of them can also be the edge where the face closes.
        const auto areSides = [&](const Anchor& side, const Anchor& other) {
            const std::string begin = kSideOfFace;
            if (!side.edge.starts_with(begin) || side.edge.size() <= begin.size()) {
                return false;
            }
            std::string name = side.edge;
            name[begin.size()] = name[begin.size()] == '+' ? '-' : '+';
            const auto* across = geometry.Find(side.body, name);
            const auto* line = geometry.Find(other.body, other.edge);
            return across && line && (across == line || (Distance(NearestOn(*across, line->start), line->start) < 1.0e-3 && Distance(NearestOn(*across, line->end), line->end) < 1.0e-3));
        };
        if (lineA && lineB && (areSides(picked[0], picked[1]) || areSides(picked[1], picked[0]))) {
            out.prefix = "\u00d8";
        }
    } else {
        // The ends of a circle seen from the side give its diameter.
        const bool isRound = out.anchors[0].edge == out.anchors[1].edge && out.anchors[0].body == out.anchors[1].body &&
                             (out.anchors[0].kind == AnchorKind::Low || out.anchors[0].kind == AnchorKind::High);
        out.prefix = isRound ? "\u00d8" : "";
        out.kind = KindBetween(places[0].from, places[1].from, textAt);
    }
    const auto size = Measure(geometry, out);
    if (!size || *size < kSame) {
        return Result::Failure("There is no distance between these two");
    }
    return Result::Success(std::move(out));
}

std::vector<Dimension> OverallDimensions(const View& view, const ViewGeometry& geometry) {
    constexpr double kAway = 12.0; // mm on the sheet
    std::vector<Dimension> out;
    for (const bool level : {true, false}) {
        const double low = level ? geometry.low.u : geometry.low.v;
        const double high = level ? geometry.high.u : geometry.high.v;
        std::optional<Anchor> first;
        std::optional<Anchor> last;
        for (const auto& edge : geometry.edges) {
            const bool isRound = edge.kind == SourceEdge::Kind::SideCircle;
            if (!edge.visible) {
                continue;
            }
            for (const auto& [kind, at] : {std::pair{isRound ? AnchorKind::Low : AnchorKind::Start, isRound ? edge.low : edge.start},
                                           std::pair{isRound ? AnchorKind::High : AnchorKind::End, isRound ? edge.high : edge.end}}) {
                const double place = level ? at.u : at.v;
                if (!first && std::abs(place - low) < 1.0e-4) {
                    first = Anchor{edge.body, edge.edge, kind, at};
                } else if (!last && std::abs(place - high) < 1.0e-4) {
                    last = Anchor{edge.body, edge.edge, kind, at};
                }
            }
        }
        if (!first || !last) {
            continue;
        }
        Dimension d;
        d.view = view.id;
        d.kind = level ? DimensionKind::Horizontal : DimensionKind::Vertical;
        d.anchors = {*first, *last};
        const double away = kAway / view.scale;
        d.textAt = level ? Vec2{geometry.Center().u, geometry.low.v - away} : Vec2{geometry.low.u - away, geometry.Center().v};
        out.push_back(std::move(d));
    }
    return out;
}

std::optional<double> AngleAt(const AnchorPlace& a, const AnchorPlace& b, const Vec2& at) {
    if (a.kind != AnchorPlace::Kind::Line || b.kind != AnchorPlace::Kind::Line || Parallel(a, b)) {
        return std::nullopt;
    }
    const Vec2 meet = Add(a.from, Mul(Sub(a.to, a.from),
                                      Cross(Sub(b.from, a.from), Sub(b.to, b.from)) / Cross(Sub(a.to, a.from), Sub(b.to, b.from))));
    // The two lines make four angles. `at` says which one is meant.
    Vec2 one = Unit(Sub(a.to, a.from));
    Vec2 two = Unit(Sub(b.to, b.from));
    const Vec2 text = Sub(at, meet);
    const double turn = Cross(one, two);
    if (Cross(text, two) * turn < 0.0) {
        one = Mul(one, -1.0);
    }
    if (Cross(one, text) * Cross(one, two) < 0.0) {
        two = Mul(two, -1.0);
    }
    return std::acos(std::clamp(Dot(one, two), -1.0, 1.0)) * 180.0 / kPi;
}

std::optional<double> Measure(const ViewGeometry& geometry, const Dimension& dimension) {
    const auto found = PlacesOf(geometry, dimension);
    if (!found) {
        return std::nullopt;
    }
    const auto& places = *found;
    using Kind = AnchorPlace::Kind;
    if (IsRound(dimension.kind)) {
        if (places.size() != 1 || places[0].kind != Kind::Circle) {
            return std::nullopt;
        }
        if (dimension.kind == DimensionKind::ArcLength) {
            return places[0].radius * places[0].sweep;
        }
        return places[0].radius * (dimension.kind == DimensionKind::Diameter ? 2.0 : 1.0);
    }
    if (places.size() != 2) {
        return std::nullopt;
    }
    const auto& a = places[0];
    const auto& b = places[1];
    if (dimension.kind == DimensionKind::Angle) {
        return AngleAt(a, b, dimension.textAt);
    }
    const Vec2 way = Sub(b.from, a.from);
    switch (dimension.kind) {
    case DimensionKind::Horizontal:
    case DimensionKind::OrdinateX:
        return std::abs(way.u);
    case DimensionKind::Vertical:
    case DimensionKind::OrdinateY:
        return std::abs(way.v);
    default:
        break;
    }
    if (a.kind == Kind::Line && b.kind == Kind::Line && !Parallel(a, b)) {
        return std::nullopt; // They were parallel when the dimension was made.
    }
    if (a.kind == Kind::Line || b.kind == Kind::Line) {
        const auto& line = a.kind == Kind::Line ? a : b;
        return std::abs(Cross(Unit(Sub(line.to, line.from)), way));
    }
    return Length(way);
}

Dimension DimensionFor(const View& view, const ViewSize& size) {
    constexpr double kAway = 12.0; // mm on the sheet
    Dimension out = size.text;
    out.view = view.id;
    if (size.isCircle) {
        out.anchors = {{kSizeBody, size.id, AnchorKind::Whole, size.places[0].first}};
    } else {
        out.anchors = {{kSizeBody, size.id, AnchorKind::Start, Middle(size.places[0].first, size.places[0].second)},
                       {kSizeBody, size.id, AnchorKind::End, Middle(size.places[1].first, size.places[1].second)}};
    }
    const Vec2 way = Length(size.away) > kSame ? Unit(size.away) : Vec2{0.0, 1.0};
    out.textAt = Add(size.middle, Mul(way, size.radius + kAway / view.scale));
    return out;
}

std::string ModelSizeOf(const Dimension& dimension) {
    return !dimension.anchors.empty() && dimension.anchors.front().body == kSizeBody ? dimension.anchors.front().edge : std::string();
}

void RememberPlaces(const ViewGeometry& geometry, std::vector<Anchor>& anchors) {
    for (auto& anchor : anchors) {
        if (const auto place = Locate(geometry, anchor)) {
            anchor.last = place->kind == AnchorPlace::Kind::Line ? Middle(place->from, place->to) : place->from;
        }
    }
}

} // namespace spark3d::drawing
