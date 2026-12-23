#include "route_network.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::generators {

namespace {

using namespace route;
using kernel::KernelAdapter;
using kernel::Plane3;
using kernel::ProfileCurve;
using kernel::Result;
using kernel::Shape;
using kernel::SketchCurveKind;
using kernel::Vec2;
using kernel::Vec3;

constexpr double kDegrees = 180.0 / std::numbers::pi;

Result<Shape> Cylinder(const Vec3& from, const Vec3& along, double length, double diameter) {
    return KernelAdapter::MakeCylinder(0.5 * diameter, length, {from, along});
}

/// Turns an outline around `out`. Its first coordinate counts from `at` along `out`, the second is
/// the distance from the axis.
Result<Shape> Turned(const std::vector<ProfileCurve>& outline, const Vec3& at, const Vec3& out) {
    const Plane3 plane{at, Unit(Cross(out, AnyAcross(out))), out};
    const auto face = kernel::MakeProfileFaces(outline, plane);
    return face ? kernel::RevolveFaces(face.value, {at, out}, 360.0) : face;
}

/// A flange whose front lies at `end`, around a pipe that comes from behind.
Result<Shape> MakeFlange(const FlangeSize& size, double pipe, const Vec3& end, const Vec3& out) {
    const Plane3 back{Add(end, out, -size.thickness), out, AnyAcross(out)};
    std::vector<ProfileCurve> circles{{SketchCurveKind::Circle, {{0.0, 0.0}}, 0.5 * size.outer},
                                      {SketchCurveKind::Circle, {{0.0, 0.0}}, 0.5 * pipe}};
    for (int i = 0; i < size.bolts; ++i) { // No hole on the main axes, as flanges are always turned
        const double angle = 2.0 * std::numbers::pi * (i + 0.5) / size.bolts;
        circles.push_back({SketchCurveKind::Circle,
                           {{0.5 * size.boltCircle * std::cos(angle), 0.5 * size.boltCircle * std::sin(angle)}},
                           0.5 * size.hole});
    }
    const auto face = kernel::MakeProfileFaces(circles, back);
    return face ? kernel::ExtrudeFaces(face.value, Add({}, out, size.thickness)) : face;
}

/// A cap whose top lies at `end`. Its head has a crown of 0.8 and a knuckle of 0.154 diameters.
Result<Shape> MakeCap(double outer, double wall, double length, const Vec3& end, const Vec3& out) {
    const double knuckle = 0.154 * outer;
    const double crown = 0.8 * outer;
    const double aside = 0.5 * outer - knuckle; // The middle of the knuckle, from the axis
    const double between = std::sqrt((crown - knuckle) * (crown - knuckle) - aside * aside);
    const double start = length - (crown - between); // Where the straight part ends
    if (start < 0.0 || wall >= knuckle) {
        return Result<Shape>::Failure("There is no cap for this wall");
    }
    const Vec2 middle{start, aside};
    const Vec2 center{start - between, 0.0};
    const Vec2 toward{(middle.u - center.u) / (crown - knuckle), (middle.v - center.v) / (crown - knuckle)};
    const auto on = [&](double inside) { return Vec2{center.u + (crown - inside) * toward.u, (crown - inside) * toward.v}; };
    const auto side = [&](double inside) { return Vec2{start, 0.5 * outer - inside}; };
    const auto top = [&](double inside) { return Vec2{length - inside, 0.0}; };
    const std::vector<ProfileCurve> outline{
        {SketchCurveKind::Line, {{0.0, 0.5 * outer - wall}, {0.0, 0.5 * outer}}},
        {SketchCurveKind::Line, {{0.0, 0.5 * outer}, side(0.0)}},
        {SketchCurveKind::Arc, {middle, on(0.0), side(0.0)}},
        {SketchCurveKind::Arc, {center, top(0.0), on(0.0)}},
        {SketchCurveKind::Line, {top(0.0), top(wall)}},
        {SketchCurveKind::Arc, {center, top(wall), on(wall)}},
        {SketchCurveKind::Arc, {middle, on(wall), side(wall)}},
        {SketchCurveKind::Line, {side(wall), {0.0, 0.5 * outer - wall}}}};
    return Turned(outline, Add(end, out, -length), out);
}

/// A reducer whose small end lies at `end`.
Result<Shape> MakeReducer(double outer, double wall, const ReducerSize& to, const Vec3& end, const Vec3& out) {
    const std::array<Vec2, 4> corners{Vec2{0.0, 0.5 * outer - wall}, Vec2{0.0, 0.5 * outer}, Vec2{to.length, 0.5 * to.outer},
                                      Vec2{to.length, 0.5 * to.outer - to.wall}};
    std::vector<ProfileCurve> outline;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        outline.push_back({SketchCurveKind::Line, {corners[i], corners[(i + 1) % corners.size()]}});
    }
    return Turned(outline, Add(end, out, -to.length), out);
}

/// Where another pipe leaves a straight pipe, `at` from the start of that one.
struct Tee {
    double at = 0.0;
    Vec3 node{};
    std::vector<Vec3> out;
};
struct Drill {
    double at = 0.0;
    double reach = 0.0; // Half the length that the hole can take from the pipe
    Shape shape;
};

/// A straight pipe or an elbow, with what fittings take away from it.
struct Part {
    Piece piece;
    double before = 0.0;
    double after = 0.0;
    std::vector<Tee> tees;
    std::vector<Drill> drills;
    std::vector<Shape> cutStart; // The outside of the pipe that this one stands on
    std::vector<Shape> cutEnd;
};

/// A run and its size.
struct Line {
    std::vector<Part> parts;
    bool branch = false;
    double outer = 0.0;
    double wall = 0.0;
};

bool Contains(const Piece& piece, const Vec3& at) {
    const Vec3 along = Unit(Minus(piece.to, piece.from));
    const double s = Dot(Minus(at, piece.from), along);
    return !piece.bend && s > -kSame && s < piece.length + kSame && Norm(Minus(at, Add(piece.from, along, s))) < kSame;
}

/// Runs that start or end on the side of another one.
bool IsBranch(const Network& net, const Run& run) {
    return !run.closed && (net.at[run.first].size() > 2 || net.at[run.last].size() > 2);
}

double BendOf(const PipeSpec& spec, bool branch) {
    return branch && spec.branch ? spec.branch->bendRadius : spec.bendRadius;
}

Result<Shape> MakeTee(const Tee& tee, const Vec3& main, const PipeSpec& spec, double outer, double wall) {
    const Vec3 start = Add(tee.node, main, -spec.tee.run);
    std::vector<Shape> bodies;
    std::vector<Shape> bores;
    for (std::size_t i = 0; i <= tee.out.size(); ++i) {
        const bool through = i == 0;
        const Vec3 from = through ? start : tee.node;
        const Vec3 along = through ? main : tee.out[i - 1];
        const double length = through ? 2.0 * spec.tee.run : spec.tee.outlet;
        const double wide = through ? spec.outer : outer;
        const double hole = through ? spec.outer - 2.0 * spec.wall : outer - 2.0 * wall;
        auto body = Cylinder(from, along, length, wide);
        auto bore = Cylinder(from, along, length, hole);
        if (!body || !bore) {
            return body ? bore : body;
        }
        bodies.push_back(std::move(body.value));
        bores.push_back(std::move(bore.value));
    }
    auto shape = kernel::UniteSolids(bodies);
    for (std::size_t i = 0; shape && i < bores.size(); ++i) {
        shape = KernelAdapter::Boolean(shape.value, bores[i], kernel::BooleanOp::Cut);
    }
    return shape;
}

/// Finds the pipe that runs through the node, and fits every other one that ends there.
std::string FitBranches(const Network& net, std::size_t n, const std::vector<Run>& runs, std::vector<Line>& lines,
                        const PipeSpec& spec) {
    const Vec3& node = net.nodes[n];
    Part* through = nullptr;
    const Line* carrier = nullptr;
    for (std::size_t r = 0; r < runs.size() && !through; ++r) {
        for (auto& part : lines[r].parts) {
            const bool atEnd = Norm(Minus(part.piece.from, node)) < kSame || Norm(Minus(part.piece.to, node)) < kSame;
            if (Contains(part.piece, node) && !atEnd) {
                through = &part;
                carrier = &lines[r];
                break;
            }
        }
    }
    if (!through) {
        return "A branch must leave a straight part of the pipe";
    }
    const Vec3 main = Unit(Minus(through->piece.to, through->piece.from));
    const double at = Dot(Minus(node, through->piece.from), main);
    Tee tee{at, node, {}};
    for (std::size_t r = 0; r < runs.size(); ++r) {
        for (const bool atStart : {true, false}) {
            if ((atStart ? runs[r].first : runs[r].last) != n || runs[r].closed || lines[r].parts.empty()) {
                continue;
            }
            const Line& line = lines[r];
            Part& branch = atStart ? lines[r].parts.front() : lines[r].parts.back();
            const Vec3 out = Unit(atStart ? Minus(branch.piece.to, branch.piece.from)
                                          : Minus(branch.piece.from, branch.piece.to));
            const double sine = Norm(Cross(out, main));
            if (branch.piece.bend || sine < 0.2) {
                return "A branch must leave the pipe with a straight part, at 12 degrees or more";
            }
            if (line.outer > carrier->outer + 1.0e-6) {
                return "A branch cannot be larger than the pipe that it leaves";
            }
            // Tees are for a right angle. The little that a line slopes to drain does not matter.
            if (spec.pieces && spec.tee.outlet > 0.0 && !carrier->branch && sine > 0.998) {
                (atStart ? branch.before : branch.after) = spec.tee.outlet;
                tee.out.push_back(out);
                continue;
            }
            const double depth = carrier->outer * (1.0 / sine + 1.0);
            if (branch.piece.length < 0.5 * depth) {
                return "A branch is too short for this diameter";
            }
            const auto body = Cylinder(through->piece.from, main, through->piece.length, carrier->outer);
            const auto drill = Cylinder(node, out, depth, line.outer - 2.0 * line.wall);
            if (!body || !drill) {
                return body ? drill.error : body.error;
            }
            (atStart ? branch.cutStart : branch.cutEnd).push_back(body.value);
            through->drills.push_back({at, 0.5 * line.outer / sine, drill.value});
        }
    }
    if (!tee.out.empty()) {
        through->tees.push_back(std::move(tee));
    }
    return {};
}

/// The pipes between the tees of a straight part, and those tees.
std::string BuildStraight(const Part& part, const Line& line, const PipeSpec& spec, std::vector<PipePart>& parts) {
    const Vec3 along = Unit(Minus(part.piece.to, part.piece.from));
    auto tees = part.tees;
    std::ranges::sort(tees, {}, &Tee::at);
    double from = part.before;
    for (std::size_t i = 0; i <= tees.size(); ++i) {
        const bool last = i == tees.size();
        const double to = last ? part.piece.length - part.after : tees[i].at - spec.tee.run;
        if (to < from - kSame) {
            return last && tees.empty() ? "A pipe is too short for the fittings at its ends"
                                        : "The tees are too close to each other or to a bend. Each reaches " +
                                              std::to_string(std::lround(spec.tee.run)) + " mm to both sides";
        }
        if (to > from + kSame) {
            const Piece piece{false, Add(part.piece.from, along, from), Add(part.piece.from, along, to), {}, {}, 0.0,
                              to - from};
            auto shape = Sweep(piece, line.outer, line.outer - 2.0 * line.wall);
            for (const auto& drill : part.drills) {
                if (shape && drill.at > from - drill.reach && drill.at < to + drill.reach) {
                    if (drill.at - drill.reach < from || drill.at + drill.reach > to) {
                        return "A branch is too close to a fitting";
                    }
                    shape = KernelAdapter::Boolean(shape.value, drill.shape, kernel::BooleanOp::Cut);
                }
            }
            for (const auto* cutters : {i == 0 ? &part.cutStart : nullptr, last ? &part.cutEnd : nullptr}) {
                for (std::size_t c = 0; cutters && shape && c < cutters->size(); ++c) {
                    shape = KernelAdapter::Boolean(shape.value, (*cutters)[c], kernel::BooleanOp::Cut);
                    shape = shape ? kernel::LargestSolid(shape.value) : shape;
                }
            }
            if (!shape) {
                return shape.error;
            }
            parts.push_back({PipePart::Kind::Pipe, std::move(shape.value), piece.length, 0.0, line.branch});
        }
        if (!last) {
            const double outer = spec.branch ? spec.branch->outer : spec.outer;
            const double wall = spec.branch ? spec.branch->wall : spec.wall;
            auto shape = MakeTee(tees[i], along, spec, outer, wall);
            if (!shape) {
                return shape.error;
            }
            parts.push_back({tees[i].out.size() > 1 ? PipePart::Kind::Cross : PipePart::Kind::Tee, std::move(shape.value),
                             0.0, 0.0, false});
            from = tees[i].at + spec.tee.run;
        }
    }
    return {};
}

std::string CheckSize(double outer, double wall, double bendRadius) {
    if (outer <= 0.0 || wall <= 0.0 || outer - 2.0 * wall <= 0.0) {
        return "The wall must be thinner than half the diameter";
    }
    return bendRadius <= 0.5 * outer ? "The bend radius must be more than half the diameter" : "";
}

} // namespace

Result<std::vector<TubeFacts>> DescribePipe(const std::vector<FrameLine>& lines, const PipeSpec& spec) {
    using Out = Result<std::vector<TubeFacts>>;
    if (lines.empty()) {
        return Out::Failure("Select the lines of the route");
    }
    std::vector<TubeFacts> facts;
    const Network net = Connect(lines);
    for (const auto& run : Runs(net, true)) {
        const auto pieces = PiecesOf(run, BendOf(spec, IsBranch(net, run)));
        if (!pieces) {
            return Out::Failure(pieces.error);
        }
        facts.push_back(FactsOf(pieces.value));
    }
    return Out::Success(std::move(facts));
}

Result<std::vector<TubeFacts>> DescribePipe(const std::vector<FrameLine>& lines, double bendRadius) {
    PipeSpec spec;
    spec.bendRadius = bendRadius;
    return DescribePipe(lines, spec);
}

Result<PipeRoute> MakePipe(const std::vector<FrameLine>& input, const PipeSpec& spec) {
    using Out = Result<PipeRoute>;
    std::string error = CheckSize(spec.outer, spec.wall, spec.bendRadius);
    if (error.empty() && spec.branch) {
        error = CheckSize(spec.branch->outer, spec.branch->wall, spec.branch->bendRadius);
    }
    if (!error.empty()) {
        return Out::Failure(error);
    }
    if (input.empty()) {
        return Out::Failure("Select the lines of the route");
    }
    const Network net = Connect(input);
    const auto runs = Runs(net, true);
    PipeRoute route;
    std::vector<Line> lines;
    for (const auto& run : runs) {
        Line line;
        line.branch = spec.branch && IsBranch(net, run);
        line.outer = line.branch ? spec.branch->outer : spec.outer;
        line.wall = line.branch ? spec.branch->wall : spec.wall;
        const auto pieces = PiecesOf(run, BendOf(spec, line.branch));
        if (!pieces) {
            return Out::Failure(pieces.error);
        }
        route.tubes.push_back(FactsOf(pieces.value));
        for (const auto& piece : pieces.value) {
            line.parts.push_back({piece, 0.0, 0.0, {}, {}, {}, {}});
        }
        lines.push_back(std::move(line));
    }
    for (std::size_t n = 0; n < net.nodes.size(); ++n) {
        if (net.at[n].size() > 2) {
            error = FitBranches(net, n, runs, lines, spec);
            if (!error.empty()) {
                return Out::Failure(error);
            }
        }
    }

    // What closes the open ends. Each takes its length from the pipe behind it.
    std::vector<PipePart> ends;
    for (std::size_t r = 0; r < runs.size(); ++r) {
        for (const bool atStart : {true, false}) {
            const std::size_t node = atStart ? runs[r].first : runs[r].last;
            const Line& line = lines[r];
            const FlangeSize& flange = line.branch ? spec.branch->flange : spec.flange;
            const double cap = line.branch ? spec.branch->cap : spec.cap;
            const bool reduces = spec.reducer && spec.reducer->outer < line.outer - 1.0e-6;
            if (runs[r].closed || net.at[node].size() != 1 || line.parts.empty() ||
                (flange.bolts == 0 && cap <= 0.0 && !reduces)) {
                continue;
            }
            const Vec3& at = net.nodes[node];
            const Vec3 out = Minus({}, net.Leaving(net.at[node].front()));
            PipePart part;
            part.branch = line.branch;
            Result<Shape> shape;
            double length = 0.0;
            if (flange.bolts > 0) {
                part.kind = PipePart::Kind::Flange;
                shape = MakeFlange(flange, line.outer, at, out);
            } else if (cap > 0.0) {
                part.kind = PipePart::Kind::Cap;
                length = cap;
                shape = MakeCap(line.outer, line.wall, length, at, out);
            } else {
                part.kind = PipePart::Kind::Reducer;
                ReducerSize size = *spec.reducer;
                size.length = line.branch ? spec.branch->reducerLength : size.length;
                length = size.length;
                shape = MakeReducer(line.outer, line.wall, size, at, out);
            }
            if (!shape) {
                return Out::Failure(shape.error);
            }
            part.shape = std::move(shape.value);
            ends.push_back(std::move(part));
            Part& behind = atStart ? lines[r].parts.front() : lines[r].parts.back();
            if (length > 0.0 && behind.piece.bend) {
                return Out::Failure("A cap or a reducer needs a straight end of the pipe");
            }
            (atStart ? behind.before : behind.after) = length;
        }
    }

    for (std::size_t r = 0; r < lines.size(); ++r) {
        std::vector<PipePart> parts;
        for (const auto& part : lines[r].parts) {
            if (!part.piece.bend) {
                error = BuildStraight(part, lines[r], spec, parts);
                if (!error.empty()) {
                    return Out::Failure(error);
                }
                continue;
            }
            auto shape = Sweep(part.piece, lines[r].outer, lines[r].outer - 2.0 * lines[r].wall);
            if (!shape) {
                return Out::Failure(shape.error);
            }
            parts.push_back({PipePart::Kind::Elbow, std::move(shape.value), part.piece.length,
                             part.piece.angle * kDegrees, lines[r].branch});
        }
        if (spec.pieces) {
            std::ranges::move(parts, std::back_inserter(route.parts));
            continue;
        }
        std::vector<Shape> shapes;
        for (const auto& part : parts) {
            shapes.push_back(part.shape);
        }
        const auto tube = shapes.size() == 1 ? Result<Shape>::Success(shapes.front()) : kernel::UniteSolids(shapes);
        if (!tube) {
            return Out::Failure(tube.error);
        }
        if (KernelAdapter::Validate(tube.value).solidCount != 1) {
            return Out::Failure("The route could not be joined into one tube");
        }
        route.parts.push_back({PipePart::Kind::Tube, tube.value, route.tubes[r].length, 0.0, false});
    }
    std::ranges::move(ends, std::back_inserter(route.parts));
    return Out::Success(std::move(route));
}

} // namespace spark3d::generators
