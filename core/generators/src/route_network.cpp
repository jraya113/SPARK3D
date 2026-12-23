#include "route_network.hpp"

#include "spark3d/kernel/sketch_profile.hpp"

#include <algorithm>
#include <limits>
#include <numbers>
#include <utility>

namespace spark3d::generators::route {

using kernel::Result;
using kernel::Shape;

namespace {

constexpr double kStraight = 1.0e-6;
constexpr double kDegrees = 180.0 / std::numbers::pi;

FrameLine Reversed(FrameLine l) {
    std::swap(l.from, l.to);
    l.axis = Minus({}, l.axis);
    return l;
}

} // namespace

Vec3 DirectionAt(const FrameLine& l, const Vec3& at) {
    return l.arc ? Unit(Cross(l.axis, Minus(at, l.center))) : Unit(Minus(l.to, l.from));
}
double ArcAngle(const FrameLine& l) {
    const Vec3 a = Minus(l.from, l.center);
    const Vec3 b = Minus(l.to, l.center);
    const double angle = std::atan2(Dot(Cross(a, b), Unit(l.axis)), Dot(a, b));
    return angle <= 1.0e-9 ? angle + 2.0 * std::numbers::pi : angle;
}

Vec3 Network::Leaving(const End& e) const {
    const FrameLine& l = lines[e.line];
    return e.end == 0 ? DirectionAt(l, l.from) : Minus({}, DirectionAt(l, l.to));
}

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

} // namespace spark3d::generators::route
