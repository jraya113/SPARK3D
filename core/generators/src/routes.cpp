#include "spark3d/generators/routes.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <set>
#include <utility>

namespace spark3d::generators {

namespace {

using kernel::KernelAdapter;
using kernel::Plane3;
using kernel::Result;
using kernel::Shape;
using kernel::Vec3;

constexpr double kSame = 1.0e-4; // Points this close, in mm, are one
constexpr double kStraight = 1.0e-6;
constexpr double kDegrees = 180.0 / std::numbers::pi;

Vec3 Add(const Vec3& a, const Vec3& b, double s = 1.0) {
    return {a.x + s * b.x, a.y + s * b.y, a.z + s * b.z};
}
Vec3 Minus(const Vec3& a, const Vec3& b) {
    return Add(a, b, -1.0);
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Norm(const Vec3& v) {
    return std::sqrt(Dot(v, v));
}
Vec3 Unit(const Vec3& v) {
    const double n = Norm(v);
    return n > 1.0e-12 ? Vec3{v.x / n, v.y / n, v.z / n} : Vec3{};
}
double AngleBetween(const Vec3& a, const Vec3& b) {
    return std::atan2(Norm(Cross(a, b)), Dot(a, b));
}
Vec3 AnyAcross(const Vec3& d) {
    return Unit(Cross(std::abs(d.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, d));
}

/// A straight piece of a route, or a bend.
struct Piece {
    bool bend = false;
    Vec3 from{};
    Vec3 to{};
    Vec3 center{}; // Bends only
    Vec3 axis{};
    double angle = 0.0; // In radians
    double length = 0.0;
};

Vec3 DirectionAt(const FrameLine& l, const Vec3& at) {
    return l.arc ? Unit(Cross(l.axis, Minus(at, l.center))) : Unit(Minus(l.to, l.from));
}
FrameLine Reversed(FrameLine l) {
    std::swap(l.from, l.to);
    l.axis = Minus({}, l.axis);
    return l;
}
double ArcAngle(const FrameLine& l) {
    const Vec3 a = Minus(l.from, l.center);
    const Vec3 b = Minus(l.to, l.center);
    const double angle = std::atan2(Dot(Cross(a, b), Unit(l.axis)), Dot(a, b));
    return angle <= 1.0e-9 ? angle + 2.0 * std::numbers::pi : angle;
}

/// One end of one line.
struct End {
    std::size_t line = 0;
    int end = 0;
};

struct Network {
    std::vector<FrameLine> lines;
    std::vector<Vec3> nodes;
    std::vector<std::array<std::size_t, 2>> nodesOf; // By line
    std::vector<std::vector<End>> at;                // By node

    /// Out of the node, along the line.
    [[nodiscard]] Vec3 Leaving(const End& e) const {
        const FrameLine& l = lines[e.line];
        return e.end == 0 ? DirectionAt(l, l.from) : Minus({}, DirectionAt(l, l.to));
    }
};

Network Connect(const std::vector<FrameLine>& input) {
    Network net;
    // A line that ends on the side of another one divides it, so every branch lies at an end.
    for (const auto& line : input) {
        std::vector<double> cuts;
        const double length = Norm(Minus(line.to, line.from));
        const Vec3 along = Unit(Minus(line.to, line.from));
        for (const auto& other : input) {
            for (const Vec3& p : {other.from, other.to}) {
                const double s = Dot(Minus(p, line.from), along);
                if (!line.arc && s > kSame && s < length - kSame && Norm(Minus(p, Add(line.from, along, s))) < kSame) {
                    cuts.push_back(s);
                }
            }
        }
        std::sort(cuts.begin(), cuts.end());
        FrameLine rest = line;
        for (const double s : cuts) {
            const Vec3 p = Add(line.from, along, s);
            if (Norm(Minus(p, rest.from)) > kSame) {
                FrameLine part = rest;
                part.to = p;
                net.lines.push_back(part);
                rest.from = p;
            }
        }
        net.lines.push_back(rest);
    }
    for (std::size_t i = 0; i < net.lines.size(); ++i) {
        std::array<std::size_t, 2> own{};
        for (int end = 0; end < 2; ++end) {
            const Vec3 p = end == 0 ? net.lines[i].from : net.lines[i].to;
            const auto it =
                std::find_if(net.nodes.begin(), net.nodes.end(), [&](const Vec3& n) { return Norm(Minus(n, p)) < kSame; });
            own[static_cast<std::size_t>(end)] = static_cast<std::size_t>(it - net.nodes.begin());
            if (it == net.nodes.end()) {
                net.nodes.push_back(p);
                net.at.emplace_back();
            }
            net.at[own[static_cast<std::size_t>(end)]].push_back({i, end});
        }
        net.nodesOf.push_back(own);
    }
    return net;
}

/// Lines that follow each other, each in the direction of the run.
struct Run {
    std::vector<FrameLine> lines;
    std::size_t first = 0; // Its nodes at both ends
    std::size_t last = 0;
    bool closed = false;
};

/// Which line continues each line past a node: the straightest pair at a branch when `through` is
/// set, otherwise only at nodes of two lines.
std::vector<Run> Runs(const Network& net, bool through) {
    const std::size_t none = std::numeric_limits<std::size_t>::max();
    std::vector<std::array<End, 2>> next(net.lines.size(), {End{none, 0}, End{none, 0}});
    for (const auto& ends : net.at) {
        std::pair<std::size_t, std::size_t> best{0, 0};
        double straightest = 2.0;
        if (ends.size() == 2 || (through && ends.size() > 2)) {
            for (std::size_t a = 0; a < ends.size(); ++a) {
                for (std::size_t b = a + 1; b < ends.size(); ++b) {
                    const double c = Dot(net.Leaving(ends[a]), net.Leaving(ends[b]));
                    if (c < straightest) {
                        straightest = c;
                        best = {a, b};
                    }
                }
            }
            const End a = ends[best.first];
            const End b = ends[best.second];
            next[a.line][static_cast<std::size_t>(a.end)] = b;
            next[b.line][static_cast<std::size_t>(b.end)] = a;
        }
    }
    std::vector<Run> runs;
    std::vector<bool> done(net.lines.size(), false);
    for (std::size_t i = 0; i < net.lines.size(); ++i) {
        if (done[i]) {
            continue;
        }
        // Back to the start of the run, or once around when it is closed
        End start{i, 0};
        bool closed = false;
        for (End e = next[i][0]; e.line != none; e = next[e.line][static_cast<std::size_t>(1 - e.end)]) {
            if (e.line == i) {
                closed = true;
                start = {i, 0};
                break;
            }
            start = {e.line, 1 - e.end};
        }
        Run run;
        run.closed = closed;
        run.first = net.nodesOf[start.line][static_cast<std::size_t>(start.end)];
        End e = start;
        while (e.line != none && !done[e.line]) {
            done[e.line] = true;
            run.lines.push_back(e.end == 0 ? net.lines[e.line] : Reversed(net.lines[e.line]));
            run.last = net.nodesOf[e.line][static_cast<std::size_t>(1 - e.end)];
            e = next[e.line][static_cast<std::size_t>(1 - e.end)];
        }
        runs.push_back(std::move(run));
    }
    return runs;
}

Result<std::vector<Piece>> PiecesOf(Run run, double bendRadius) {
    using Out = Result<std::vector<Piece>>;
    if (run.closed && !run.lines.front().arc) { // Starts in the middle of a line, so that every corner can bend.
        FrameLine half = run.lines.front();
        const Vec3 middle = Add(half.from, Minus(half.to, half.from), 0.5);
        run.lines.front().from = middle;
        half.to = middle;
        run.lines.push_back(half);
    }
    std::vector<Piece> pieces;
    const std::size_t count = run.lines.size();
    double before = 0.0; // What the last bend takes from the start of the line
    for (std::size_t i = 0; i < count; ++i) {
        const FrameLine& line = run.lines[i];
        if (Norm(Minus(line.to, line.from)) < kSame && !line.arc) {
            return Out::Failure("A line of the route has no length");
        }
        Piece bend;
        double after = 0.0;
        if (i + 1 < count) {
            const Vec3 in = DirectionAt(line, line.to);
            const Vec3 out = DirectionAt(run.lines[i + 1], run.lines[i + 1].from);
            const double angle = AngleBetween(in, out);
            if (angle > kStraight) {
                if (line.arc || run.lines[i + 1].arc) {
                    return Out::Failure("An arc must run on smoothly into the next line");
                }
                if (angle > std::numbers::pi - 1.0e-3) {
                    return Out::Failure("The route turns back on itself");
                }
                after = bendRadius * std::tan(0.5 * angle);
                bend.bend = true;
                bend.from = Add(line.to, in, -after);
                bend.to = Add(line.to, out, after);
                bend.axis = Unit(Cross(in, out));
                bend.center = Add(bend.from, Cross(bend.axis, in), bendRadius);
                bend.angle = angle;
                bend.length = bendRadius * angle;
            }
        }
        if (line.arc) {
            const double angle = ArcAngle(line);
            pieces.push_back({true, line.from, line.to, line.center, Unit(line.axis), angle,
                              angle * Norm(Minus(line.from, line.center))});
        } else {
            const Vec3 along = DirectionAt(line, line.from);
            const double length = Norm(Minus(line.to, line.from)) - before - after;
            if (length < -kSame) {
                return Out::Failure("The bends are too large for the lines between them");
            }
            if (length > kSame) {
                const Vec3 from = Add(line.from, along, before);
                const Vec3 to = Add(line.to, along, -after);
                if (!pieces.empty() && !pieces.back().bend) { // Goes straight on
                    pieces.back().to = to;
                    pieces.back().length += length;
                } else {
                    pieces.push_back({false, from, to, {}, {}, 0.0, length});
                }
            }
        }
        if (bend.bend) {
            pieces.push_back(bend);
        }
        before = after;
    }
    return Out::Success(std::move(pieces));
}

TubeFacts FactsOf(const std::vector<Piece>& pieces) {
    TubeFacts facts;
    double feed = 0.0;
    Vec3 axis{};
    for (const auto& piece : pieces) {
        facts.length += piece.length;
        if (!piece.bend) {
            feed += piece.length;
            continue;
        }
        TubeBend bend{feed, 0.0, piece.angle * kDegrees};
        if (!facts.bends.empty()) {
            const Vec3 along = Unit(Cross(piece.axis, Minus(piece.from, piece.center)));
            bend.rotation = std::atan2(Dot(Cross(axis, piece.axis), along), Dot(axis, piece.axis)) * kDegrees;
        }
        axis = piece.axis;
        facts.bends.push_back(bend);
        feed = 0.0;
    }
    facts.last = feed;
    return facts;
}

/// A round bar along the piece, or a pipe when `inner` is more than 0.
Result<Shape> Sweep(const Piece& piece, double outer, double inner) {
    const Vec3 along = piece.bend ? Unit(Cross(piece.axis, Minus(piece.from, piece.center)))
                                  : Unit(Minus(piece.to, piece.from));
    std::vector<kernel::ProfileCurve> circles{{kernel::SketchCurveKind::Circle, {{0.0, 0.0}}, 0.5 * outer}};
    if (inner > 0.0) {
        circles.push_back({kernel::SketchCurveKind::Circle, {{0.0, 0.0}}, 0.5 * inner});
    }
    const auto face = kernel::MakeProfileFaces(circles, {piece.from, along, AnyAcross(along)});
    if (!face) {
        return face;
    }
    if (!piece.bend) {
        return kernel::ExtrudeFaces(face.value, Minus(piece.to, piece.from));
    }
    if (Norm(Minus(piece.from, piece.center)) <= 0.5 * outer + 1.0e-6) {
        return Result<Shape>::Failure("The bend is too tight for this diameter");
    }
    return kernel::RevolveFaces(face.value, {piece.center, piece.axis}, piece.angle * kDegrees);
}

Result<Shape> Cylinder(const Vec3& from, const Vec3& along, double length, double diameter) {
    return KernelAdapter::MakeCylinder(0.5 * diameter, length, {from, along});
}

/// A flange whose front lies at `end`, around a pipe that comes from behind.
Result<Shape> MakeFlange(const FlangeSize& size, double pipe, const Vec3& end, const Vec3& out) {
    const Plane3 back{Add(end, out, -size.thickness), out, AnyAcross(out)};
    std::vector<kernel::ProfileCurve> circles{{kernel::SketchCurveKind::Circle, {{0.0, 0.0}}, 0.5 * size.outer},
                                              {kernel::SketchCurveKind::Circle, {{0.0, 0.0}}, 0.5 * pipe}};
    for (int i = 0; i < size.bolts; ++i) { // No hole on the main axes, as flanges are always turned
        const double angle = 2.0 * std::numbers::pi * (i + 0.5) / size.bolts;
        circles.push_back({kernel::SketchCurveKind::Circle,
                           {{0.5 * size.boltCircle * std::cos(angle), 0.5 * size.boltCircle * std::sin(angle)}},
                           0.5 * size.hole});
    }
    const auto face = kernel::MakeProfileFaces(circles, back);
    return face ? kernel::ExtrudeFaces(face.value, Add({}, out, size.thickness)) : face;
}

bool Contains(const Piece& piece, const Vec3& at) {
    const Vec3 along = Unit(Minus(piece.to, piece.from));
    const double s = Dot(Minus(at, piece.from), along);
    return !piece.bend && s > -kSame && s < piece.length + kSame && Norm(Minus(at, Add(piece.from, along, s))) < kSame;
}

struct Built {
    Piece piece;
    Shape shape;
};

const std::vector<PipeSize> kEn10220{
    {"DN 15", 21.3, 2.0, 28, {95, 65, 4, 14, 14}},      {"DN 20", 26.9, 2.3, 29, {105, 75, 4, 14, 16}},
    {"DN 25", 33.7, 2.6, 38, {115, 85, 4, 14, 16}},     {"DN 32", 42.4, 2.6, 48, {140, 100, 4, 18, 18}},
    {"DN 40", 48.3, 2.6, 57, {150, 110, 4, 18, 18}},    {"DN 50", 60.3, 2.9, 76, {165, 125, 4, 18, 20}},
    {"DN 65", 76.1, 2.9, 95, {185, 145, 8, 18, 20}},    {"DN 80", 88.9, 3.2, 114, {200, 160, 8, 18, 20}},
    {"DN 100", 114.3, 3.6, 152, {220, 180, 8, 18, 22}}, {"DN 125", 139.7, 4.0, 190, {250, 210, 8, 18, 22}},
    {"DN 150", 168.3, 4.5, 229, {285, 240, 8, 22, 24}}, {"DN 200", 219.1, 6.3, 305, {340, 295, 12, 22, 26}}};
const std::vector<PipeSize> kSch40{
    {"NPS 1/2", 21.34, 2.77, 38.1, {}},   {"NPS 3/4", 26.67, 2.87, 38.1, {}}, {"NPS 1", 33.40, 3.38, 38.1, {}},
    {"NPS 1-1/4", 42.16, 3.56, 47.6, {}}, {"NPS 1-1/2", 48.26, 3.68, 57.2, {}}, {"NPS 2", 60.33, 3.91, 76.2, {}},
    {"NPS 2-1/2", 73.03, 5.16, 95.3, {}}, {"NPS 3", 88.90, 5.49, 114.3, {}},  {"NPS 4", 114.30, 6.02, 152.4, {}},
    {"NPS 5", 141.30, 6.55, 190.5, {}},   {"NPS 6", 168.28, 7.11, 228.6, {}}, {"NPS 8", 219.08, 8.18, 304.8, {}}};

} // namespace

const std::vector<PipeSize>& PipeSizes(PipeStandard standard) {
    return standard == PipeStandard::AsmeSch40 ? kSch40 : kEn10220;
}

Result<std::vector<TubeFacts>> DescribePipe(const std::vector<FrameLine>& lines, double bendRadius) {
    using Out = Result<std::vector<TubeFacts>>;
    if (lines.empty()) {
        return Out::Failure("Select the lines of the route");
    }
    std::vector<TubeFacts> facts;
    for (const auto& run : Runs(Connect(lines), true)) {
        const auto pieces = PiecesOf(run, bendRadius);
        if (!pieces) {
            return Out::Failure(pieces.error);
        }
        facts.push_back(FactsOf(pieces.value));
    }
    return Out::Success(std::move(facts));
}

Result<PipeRoute> MakePipe(const std::vector<FrameLine>& lines, const PipeSpec& spec) {
    using Out = Result<PipeRoute>;
    const double inner = spec.outer - 2.0 * spec.wall;
    if (spec.outer <= 0.0 || spec.wall <= 0.0 || inner <= 0.0) {
        return Out::Failure("The wall must be thinner than half the diameter");
    }
    if (spec.bendRadius <= 0.5 * spec.outer) {
        return Out::Failure("The bend radius must be more than half the diameter");
    }
    if (lines.empty()) {
        return Out::Failure("Select the lines of the route");
    }
    const Network net = Connect(lines);
    const auto runs = Runs(net, true);
    PipeRoute route;
    std::vector<std::vector<Built>> built;
    for (const auto& run : runs) {
        const auto pieces = PiecesOf(run, spec.bendRadius);
        if (!pieces) {
            return Out::Failure(pieces.error);
        }
        route.tubes.push_back(FactsOf(pieces.value));
        built.emplace_back();
        for (const auto& piece : pieces.value) {
            const auto shape = Sweep(piece, spec.outer, inner);
            if (!shape) {
                return Out::Failure(shape.error);
            }
            built.back().push_back({piece, shape.value});
        }
    }

    // Branches: their end follows the outside of the pipe that runs through, and that gets a hole.
    for (std::size_t n = 0; n < net.nodes.size(); ++n) {
        if (net.at[n].size() < 3) {
            continue;
        }
        const Vec3& node = net.nodes[n];
        Built* through = nullptr;
        for (std::size_t r = 0; r < runs.size() && !through; ++r) {
            for (auto& part : built[r]) {
                const bool atEnd = Norm(Minus(part.piece.from, node)) < kSame || Norm(Minus(part.piece.to, node)) < kSame;
                if (Contains(part.piece, node) && !atEnd) {
                    through = &part;
                    break;
                }
            }
        }
        if (!through) {
            return Out::Failure("A branch must leave a straight part of the pipe");
        }
        const Vec3 main = Unit(Minus(through->piece.to, through->piece.from));
        const auto body = Cylinder(through->piece.from, main, through->piece.length, spec.outer);
        for (std::size_t r = 0; r < runs.size(); ++r) {
            for (const bool atStart : {true, false}) {
                if ((atStart ? runs[r].first : runs[r].last) != n || runs[r].closed || built[r].empty()) {
                    continue;
                }
                Built& branch = atStart ? built[r].front() : built[r].back();
                const Vec3 out = Unit(atStart ? Minus(branch.piece.to, branch.piece.from)
                                              : Minus(branch.piece.from, branch.piece.to));
                const double sine = Norm(Cross(out, main));
                if (branch.piece.bend || sine < 0.2) {
                    return Out::Failure("A branch must leave the pipe with a straight part, at 12 degrees or more");
                }
                const double depth = spec.outer * (1.0 / sine + 1.0);
                if (branch.piece.length < 0.5 * depth) {
                    return Out::Failure("A branch is too short for this diameter");
                }
                const auto fitted =
                    body ? KernelAdapter::Boolean(branch.shape, body.value, kernel::BooleanOp::Cut) : body;
                const auto kept = fitted ? kernel::LargestSolid(fitted.value) : fitted;
                const auto drill = Cylinder(node, out, depth, inner);
                const auto drilled =
                    drill ? KernelAdapter::Boolean(through->shape, drill.value, kernel::BooleanOp::Cut) : drill;
                if (!kept || !drilled) {
                    return Out::Failure(kept ? drilled.error : kept.error);
                }
                branch.shape = kept.value;
                through->shape = drilled.value;
            }
        }
    }

    for (std::size_t r = 0; r < built.size(); ++r) {
        if (spec.pieces) {
            for (const auto& part : built[r]) {
                route.parts.push_back({part.piece.bend ? PipePart::Kind::Elbow : PipePart::Kind::Pipe, part.shape,
                                       part.piece.length, part.piece.angle * kDegrees});
            }
            continue;
        }
        std::vector<Shape> shapes;
        for (const auto& part : built[r]) {
            shapes.push_back(part.shape);
        }
        const auto tube = shapes.size() == 1 ? Result<Shape>::Success(shapes.front()) : kernel::UniteSolids(shapes);
        if (!tube) {
            return Out::Failure(tube.error);
        }
        if (KernelAdapter::Validate(tube.value).solidCount != 1) {
            return Out::Failure("The route could not be joined into one tube");
        }
        route.parts.push_back({PipePart::Kind::Tube, tube.value, route.tubes[r].length, 0.0});
    }
    if (spec.flange.bolts > 0) {
        for (std::size_t r = 0; r < runs.size(); ++r) {
            for (const bool atStart : {true, false}) {
                const std::size_t node = atStart ? runs[r].first : runs[r].last;
                if (runs[r].closed || net.at[node].size() != 1 || built[r].empty()) {
                    continue;
                }
                const End end = net.at[node].front();
                const auto flange =
                    MakeFlange(spec.flange, spec.outer, net.nodes[node], Minus({}, net.Leaving(end)));
                if (!flange) {
                    return Out::Failure(flange.error);
                }
                route.parts.push_back({PipePart::Kind::Flange, flange.value, 0.0, 0.0});
            }
        }
    }
    return Out::Success(std::move(route));
}

// --- Cable harness ---

const std::vector<WireSize>& WireSizes() {
    static const std::vector<WireSize> sizes{{0.35, 1.3}, {0.5, 1.6}, {0.75, 1.9}, {1.0, 2.1}, {1.5, 2.4}, {2.5, 3.0},
                                             {4.0, 3.7},  {6.0, 4.3}, {10.0, 6.0}, {16.0, 7.2}, {25.0, 8.7}};
    return sizes;
}

double WireDiameter(double area) {
    const auto& sizes = WireSizes();
    const auto it = std::find_if(sizes.begin(), sizes.end(), [&](const WireSize& s) { return s.area >= area - 1.0e-6; });
    return it == sizes.end() ? 0.0 : it->diameter;
}

double BundleDiameter(const std::vector<double>& diameters) {
    double squares = 0.0;
    for (const double d : diameters) {
        squares += d * d;
    }
    // Round wires fill about 70 % of the bundle.
    return diameters.size() == 1 ? diameters.front() : 1.2 * std::sqrt(squares);
}

std::vector<RouteEnd> RouteEnds(const std::vector<FrameLine>& lines) {
    const Network net = Connect(lines);
    std::vector<RouteEnd> ends;
    for (std::size_t n = 0; n < net.nodes.size(); ++n) {
        if (net.at[n].size() == 1) {
            const End& end = net.at[n].front();
            const FrameLine& line = net.lines[end.line];
            ends.push_back({net.nodes[n], Minus({}, net.Leaving(end)), line.arc ? 0.0 : Norm(Minus(line.to, line.from))});
        }
    }
    return ends;
}

std::vector<Vec3> HarnessEnds(const std::vector<FrameLine>& lines) {
    std::vector<Vec3> places;
    for (const auto& end : RouteEnds(lines)) {
        places.push_back(end.at);
    }
    return places;
}

namespace {

Result<Harness> BuildHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec, bool withShapes) {
    using Out = Result<Harness>;
    if (lines.empty()) {
        return Out::Failure("Select the lines of the route");
    }
    if (spec.wires.empty()) {
        return Out::Failure("Add at least one wire");
    }
    const Network net = Connect(lines);
    const auto runs = Runs(net, false);
    std::vector<std::size_t> ends;
    for (std::size_t n = 0; n < net.nodes.size(); ++n) {
        if (net.at[n].size() == 1) {
            ends.push_back(n);
        }
    }
    std::vector<double> lengths; // Of each run, with sharp corners. Only to find the shortest way
    for (const auto& run : runs) {
        double length = 0.0;
        for (const auto& line : run.lines) {
            length += line.arc ? ArcAngle(line) * Norm(Minus(line.from, line.center)) : Norm(Minus(line.to, line.from));
        }
        lengths.push_back(length);
    }

    std::vector<std::vector<double>> inRun(runs.size());
    std::vector<std::vector<int>> wiresIn(runs.size());
    std::vector<std::vector<std::size_t>> ways;
    for (std::size_t w = 0; w < spec.wires.size(); ++w) {
        const auto& wire = spec.wires[w];
        const std::string name = "Wire " + std::to_string(w + 1);
        const auto count = static_cast<int>(ends.size());
        if (wire.from < 0 || wire.to < 0 || wire.from >= count || wire.to >= count || wire.from == wire.to) {
            return Out::Failure(name + " needs two different ends of the route");
        }
        const double diameter = WireDiameter(wire.area);
        if (wire.area <= 0.0 || diameter <= 0.0) {
            return Out::Failure(name + " has no such size");
        }
        // Dijkstra, on a handful of nodes
        const double far = std::numeric_limits<double>::max();
        std::vector<double> distance(net.nodes.size(), far);
        std::vector<std::size_t> by(net.nodes.size(), runs.size());
        std::set<std::size_t> open;
        const std::size_t goal = ends[static_cast<std::size_t>(wire.to)];
        std::size_t here = ends[static_cast<std::size_t>(wire.from)];
        distance[here] = 0.0;
        open.insert(here);
        while (!open.empty()) {
            here = *std::min_element(open.begin(), open.end(),
                                     [&](std::size_t a, std::size_t b) { return distance[a] < distance[b]; });
            open.erase(here);
            for (std::size_t r = 0; r < runs.size(); ++r) {
                if (runs[r].first != here && runs[r].last != here) {
                    continue;
                }
                const std::size_t other = runs[r].first == here ? runs[r].last : runs[r].first;
                if (distance[here] + lengths[r] < distance[other]) {
                    distance[other] = distance[here] + lengths[r];
                    by[other] = r;
                    open.insert(other);
                }
            }
        }
        if (distance[goal] == far) {
            return Out::Failure("The route does not connect the ends of " + name);
        }
        ways.emplace_back();
        for (std::size_t n = goal; by[n] < runs.size() && distance[n] > 0.0;) {
            const std::size_t r = by[n];
            ways.back().push_back(r);
            inRun[r].push_back(diameter);
            wiresIn[r].push_back(static_cast<int>(w));
            n = runs[r].first == n ? runs[r].last : runs[r].first;
        }
    }

    Harness harness;
    std::vector<Shape> shapes;
    std::vector<double> real(runs.size(), 0.0);
    std::vector<double> thickestAt(net.nodes.size(), 0.0);
    for (std::size_t r = 0; r < runs.size(); ++r) {
        if (inRun[r].empty()) {
            continue; // No wire goes there.
        }
        const double diameter = BundleDiameter(inRun[r]) + 2.0 * spec.sleeve;
        auto pieces = PiecesOf(runs[r], std::max(0.51, spec.bendFactor) * diameter);
        if (!pieces) {
            return Out::Failure(pieces.error);
        }
        HarnessRun run{runs[r].first, runs[r].last, -1, -1, 0.0, diameter, wiresIn[r]};
        for (const bool atStart : {true, false}) {
            const auto end = std::find(ends.begin(), ends.end(), atStart ? runs[r].first : runs[r].last);
            const auto index = static_cast<std::size_t>(end - ends.begin());
            if (end != ends.end()) {
                (atStart ? run.firstEnd : run.lastEnd) = static_cast<int>(index);
            }
            if (end == ends.end() || index >= spec.connectors.size() || spec.connectors[index] == ConnectorKind::None) {
                continue;
            }
            Piece& piece = atStart ? pieces.value.front() : pieces.value.back();
            const double needed = ConnectorLength(spec.pitch);
            if (piece.bend || piece.length < needed + (runs[r].lines.size() == 1 ? needed : 0.0)) {
                return Out::Failure("The connector at end " + std::to_string(index + 1) +
                                    " needs a longer straight part of the cable");
            }
            const Vec3 out = Unit(atStart ? Minus(piece.from, piece.to) : Minus(piece.to, piece.from));
            const Vec3 front = atStart ? piece.from : piece.to;
            const int contacts = index < spec.contacts.size() ? spec.contacts[index] : 0;
            HarnessConnector connector{static_cast<int>(index),
                                       {spec.connectors[index], contacts > 0 ? contacts : static_cast<int>(inRun[r].size()), spec.pitch, diameter},
                                       {}};
            if (withShapes) {
                const auto shape = MakeConnector(connector.spec, front, out);
                if (!shape) {
                    return Out::Failure(shape.error);
                }
                connector.shape = shape.value;
            }
            harness.connectors.push_back(std::move(connector));
            // The bundle ends inside the connector. The wires go on to its contacts.
            (atStart ? piece.from : piece.to) = Add(front, out, -ConnectorDepth(spec.pitch));
        }
        for (const auto& piece : pieces.value) {
            real[r] += piece.length;
            if (!withShapes) {
                continue;
            }
            const auto shape = Sweep(piece, diameter, 0.0);
            if (!shape) {
                return Out::Failure(shape.error);
            }
            shapes.push_back(shape.value);
        }
        run.length = real[r];
        harness.runs.push_back(std::move(run));
        harness.thickest = std::max(harness.thickest, diameter);
        for (const std::size_t n : {runs[r].first, runs[r].last}) {
            thickestAt[n] = std::max(thickestAt[n], diameter);
        }
    }
    for (std::size_t n = 0; withShapes && n < net.nodes.size(); ++n) {
        if (net.at[n].size() > 2 && thickestAt[n] > 0.0) { // A knot where the branches part
            const auto knot = KernelAdapter::MakeSphere(0.55 * thickestAt[n], net.nodes[n]);
            if (!knot) {
                return Out::Failure(knot.error);
            }
            shapes.push_back(knot.value);
        }
    }
    if (withShapes) {
        const auto all = kernel::UniteSolids(shapes);
        if (!all) {
            return Out::Failure(all.error);
        }
        harness.shape = all.value;
    }
    for (const auto& way : ways) {
        double length = spec.slack;
        for (const std::size_t r : way) {
            length += real[r];
        }
        harness.wireLengths.push_back(length);
    }
    std::ranges::sort(harness.connectors, {}, &HarnessConnector::end);
    return Out::Success(std::move(harness));
}

} // namespace

Result<Harness> MakeHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec) {
    return BuildHarness(lines, spec, true);
}

Result<Harness> DescribeHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec) {
    return BuildHarness(lines, spec, false);
}

} // namespace spark3d::generators
