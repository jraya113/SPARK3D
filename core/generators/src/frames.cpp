#include "spark3d/generators/frames.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <string>
#include <utility>

namespace spark3d::generators {

namespace {

using kernel::KernelAdapter;
using kernel::Plane3;
using kernel::Result;
using kernel::Shape;
using kernel::Vec2;
using kernel::Vec3;
using Members = Result<std::vector<FrameMember>>;

constexpr double kSame = 1.0e-4; // Ends this close, in mm, are one corner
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
/// The part of `v` at a right angle to the unit vector `d`, with length 1.
Vec3 Across(const Vec3& v, const Vec3& d) {
    return Unit(Add(v, d, -Dot(v, d)));
}

/// What is left of a member lies on the side that the normal points to.
struct Cut {
    Vec3 at{};
    Vec3 keep{};
};

struct Line {
    FrameLine in;
    bool reversed = false; // Runs against its input, so that the members around a corner match
    Vec3 startDir{};       // Along the line at its start and at its end
    Vec3 endDir{};
    std::vector<Vec3> corners[2]{}; // Of the box around the section, from the line, at both ends
    Plane3 frame[2]{};              // Where the section stands at both ends
    std::vector<Cut> cuts[2]{};

    [[nodiscard]] Vec3 End(int end) const { return end == 0 ? in.from : in.to; }
    /// From the end into the member.
    [[nodiscard]] Vec3 Inward(int end) const { return end == 0 ? startDir : Minus({}, endDir); }
};

struct End {
    std::size_t line = 0;
    int end = 0;
};

Vec3 ArcDirection(const FrameLine& l, const Vec3& at) {
    return Unit(Cross(l.axis, Minus(at, l.center)));
}

double ArcDegrees(const FrameLine& l) {
    const Vec3 a = Minus(l.from, l.center);
    const Vec3 b = Minus(l.to, l.center);
    const double angle = std::atan2(Dot(Cross(a, b), Unit(l.axis)), Dot(a, b)) * kDegrees;
    return angle <= 1.0e-9 ? angle + 360.0 : angle;
}

void Reverse(Line& line) {
    std::swap(line.in.from, line.in.to);
    line.in.axis = Minus({}, line.in.axis);
    line.reversed = !line.reversed;
}

/// Lets each chain of members run in one direction. Otherwise a section that isn't symmetric would
/// change sides at a corner.
void Orient(std::vector<Line>& lines) {
    std::vector<bool> done(lines.size(), false);
    const auto follow = [&](std::size_t from, int end) {
        for (std::size_t steps = 0; steps < lines.size(); ++steps) {
            const Vec3 node = lines[from].End(end);
            std::vector<End> next;
            for (std::size_t i = 0; i < lines.size(); ++i) {
                for (int e = 0; i != from && e < 2; ++e) {
                    if (Norm(Minus(lines[i].End(e), node)) < kSame) {
                        next.push_back({i, e});
                    }
                }
            }
            if (next.size() != 1 || done[next.front().line]) {
                return;
            }
            const auto [line, touches] = next.front();
            if (touches == end) {
                Reverse(lines[line]);
            }
            done[line] = true;
            from = line;
        }
    };
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (!done[i]) {
            done[i] = true;
            follow(i, 1);
            follow(i, 0);
        }
    }
}

/// Where the section stands: its origin on the line, the normal along it and xDir across.
Plane3 SectionFrame(const Vec3& at, const Vec3& along, const Vec3& up, double turnDegrees) {
    Vec3 v = Across(up, along);
    if (Norm(v) < 0.5) { // The line runs along `up` itself.
        v = Across(std::abs(along.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0}, along);
    }
    const Vec3 u = Cross(v, along);
    const double turn = turnDegrees / kDegrees;
    return {at, along, Add({u.x * std::cos(turn), u.y * std::cos(turn), u.z * std::cos(turn)}, v, std::sin(turn))};
}

Vec3 InFrame(const Plane3& frame, const Vec2& p) {
    const Vec3 v = Cross(frame.normal, frame.xDir);
    return Add(Add({}, frame.xDir, p.u), v, p.v);
}

/// How far the section reaches in a direction.
double Reach(const std::vector<Vec3>& corners, const Vec3& direction) {
    double most = -std::numeric_limits<double>::max();
    for (const auto& corner : corners) {
        most = std::max(most, Dot(corner, direction));
    }
    return most;
}

/// Ends a member at the side of another one that runs through.
void StopAt(Line& member, int end, const Line& through, int throughEnd, double gap) {
    const Vec3 along = through.Inward(throughEnd);
    const Vec3 side = Across(member.Inward(end), along);
    if (Norm(side) < 0.5) {
        return; // In line with each other
    }
    member.cuts[end].push_back(
        {Add(member.End(end), side, Reach(through.corners[throughEnd], side) + gap), side});
}

/// Lets a member run on to the far side of the one that stops at it.
void RunPast(Line& member, int end, const Line& other, int otherEnd) {
    const Vec3 side = Across(member.Inward(end), other.Inward(otherEnd));
    if (Norm(side) >= 0.5) {
        member.cuts[end].push_back({Add(member.End(end), side, -Reach(other.corners[otherEnd], Minus({}, side))), side});
    }
}

std::string MeetAtCorner(std::vector<Line>& lines, const std::vector<End>& ends, const FrameSpec& spec) {
    Line& a = lines[ends[0].line];
    Line& b = lines[ends[1].line];
    const Vec3 intoA = a.Inward(ends[0].end);
    const Vec3 intoB = b.Inward(ends[1].end);
    if (Dot(intoA, intoB) > 1.0 - 1.0e-9) {
        return "Two lines of the frame lie on each other";
    }
    const bool straight = Dot(intoA, intoB) < -1.0 + 1.0e-9;
    if (spec.corner == FrameCorner::Miter || straight) {
        const Vec3 keep = Unit(Minus(intoA, intoB));
        a.cuts[ends[0].end].push_back({Add(a.End(ends[0].end), keep, 0.5 * spec.gap), keep});
        b.cuts[ends[1].end].push_back({Add(b.End(ends[1].end), keep, -0.5 * spec.gap), Minus({}, keep)});
    } else {
        const bool firstRuns = spec.corner == FrameCorner::FirstRuns;
        const End& runs = firstRuns ? ends[0] : ends[1];
        const End& stops = firstRuns ? ends[1] : ends[0];
        RunPast(lines[runs.line], runs.end, lines[stops.line], stops.end);
        StopAt(lines[stops.line], stops.end, lines[runs.line], runs.end, spec.gap);
    }
    for (std::size_t k = 2; k < ends.size(); ++k) { // Any further member ends at the sides of the first two.
        for (std::size_t j = 0; j < 2; ++j) {
            StopAt(lines[ends[k].line], ends[k].end, lines[ends[j].line], ends[j].end, spec.gap);
        }
    }
    return {};
}

/// The first and last place along a member where its sides cross the plane of a cut.
std::pair<double, double> Crossings(const Line& line, int end, const Cut& cut, double roundDiameter) {
    const Vec3 along = line.startDir;
    const double slope = Dot(along, cut.keep);
    if (roundDiameter > 0.0) {
        const Vec3 middle = Add(line.in.from, Add(line.corners[end][0], line.corners[end][2]), 0.5);
        const double s = Dot(Minus(cut.at, middle), cut.keep) / slope;
        const double reach = 0.5 * roundDiameter * std::sqrt(std::max(0.0, 1.0 - slope * slope)) / std::abs(slope);
        return {s - reach, s + reach};
    }
    double least = std::numeric_limits<double>::max();
    double most = -least;
    for (const auto& corner : line.corners[end]) {
        const double s = Dot(Minus(cut.at, Add(line.in.from, corner)), cut.keep) / slope;
        least = std::min(least, s);
        most = std::max(most, s);
    }
    return {least, most};
}

Result<Shape> CutOff(const Shape& shape, const Cut& cut, double size) {
    // The block that is taken away stands on the plane, on the side that isn't kept.
    const Vec3 down = Minus({}, cut.keep);
    const Vec3 x = Across(std::abs(down.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0}, down);
    const auto block = KernelAdapter::MakeBox(2.0 * size, 2.0 * size, size, {-size, -size, 0.0});
    const auto placed = block ? kernel::PlaceOnFrame(block.value, {cut.at, down, x}) : block;
    return placed ? KernelAdapter::Boolean(shape, placed.value, kernel::BooleanOp::Cut) : placed;
}

} // namespace

namespace {

/// Makes the members of a frame
class FrameMaking {
public:
    FrameMaking(const std::vector<FrameLine>& input, const FrameSpec& spec) : input_(input), spec_(spec) {}

    Members Run();

private:
    static std::string Number(std::size_t i);
    std::string JoinLines();
    std::string CutEnds(const Line& line, std::vector<Cut>& skew, double& tipFrom, double& tipTo, double& from, double& to, std::size_t i);

    const std::vector<FrameLine>& input_;
    const FrameSpec& spec_;
    std::vector<Line> lines_;
    double w_ = 0.0;
    double h_ = 0.0;
    Vec2 shift_;
    bool round_ = false;
};

Members FrameMaking::Run() {
    if (input_.empty()) {
        return Members::Failure("Select the lines of the frame");
    }
    if (spec_.size.width <= 0.0 || spec_.size.height <= 0.0) {
        return Members::Failure("Choose a section for the frame");
    }
    for (std::size_t i = 0; i < input_.size(); ++i) {
        if (Norm(Minus(input_[i].to, input_[i].from)) < kSame && !input_[i].arc) {
            return Members::Failure(Number(i) + " has no length");
        }
        lines_.push_back({input_[i]});
    }
    Orient(lines_);

    w_ = 0.5 * spec_.size.width;
    h_ = 0.5 * spec_.size.height;
    shift_ = Vec2{-w_ * spec_.alignU, -h_ * spec_.alignV};
    if (const std::string problem = JoinLines(); !problem.empty()) {
        return Members::Failure(problem);
    }

    const auto outline = OutlineOf(spec_.family, spec_.size);
    std::vector<kernel::ProfileCurve> curves = outline.outer;
    for (const auto& hollow : outline.inner) {
        curves.insert(curves.end(), hollow.begin(), hollow.end());
    }
    for (auto& curve : curves) {
        for (auto& p : curve.points) {
            p = {p.u + shift_.u, p.v + shift_.v};
        }
    }

    round_ = spec_.family == ProfileFamily::RoundTube || spec_.family == ProfileFamily::RoundBar;
    std::vector<FrameMember> members;
    for (std::size_t i = 0; i < lines_.size(); ++i) {
        const Line& line = lines_[i];
        const double size = 4.0 * (spec_.size.width + spec_.size.height) + 2.0 * Norm(Minus(line.in.to, line.in.from));
        std::vector<Cut> skew;
        double from = 0.0;
        double to = Norm(Minus(line.in.to, line.in.from));
        double tipFrom = 0.0;
        double tipTo = to;
        if (const std::string problem = CutEnds(line, skew, tipFrom, tipTo, from, to, i); !problem.empty()) {
            return Members::Failure(problem);
        }
        Plane3 start = line.frame[0];
        start.origin = Add(start.origin, line.startDir, from);
        const auto face = kernel::MakeProfileFaces(curves, start);
        if (!face) {
            return Members::Failure(face.error);
        }
        Result<Shape> solid =
            line.in.arc ? kernel::RevolveFaces(face.value, {line.in.center, line.in.axis}, ArcDegrees(line.in))
                        : kernel::ExtrudeFaces(face.value, Add({}, line.startDir, to - from));
        if (!solid && line.in.arc) {
            return Members::Failure(Number(i) + " has a bend that is too tight for its section");
        }
        for (const auto& cut : skew) {
            solid = solid ? CutOff(solid.value, cut, size) : solid;
        }
        if (!solid) {
            return Members::Failure(Number(i) + ": " + solid.error);
        }
        if (KernelAdapter::Validate(solid.value).solidCount != 1) {
            return Members::Failure(Number(i) + " is too short for its corners");
        }
        const double length = line.in.arc
                                  ? ArcDegrees(line.in) / kDegrees * Norm(Minus(line.in.from, line.in.center))
                                  : tipTo - tipFrom;
        members.push_back({solid.value, length});
    }
    return Members::Success(std::move(members));
}

std::string FrameMaking::Number(std::size_t i) {
    return "Member " + std::to_string(i + 1);
}

std::string FrameMaking::JoinLines() {
    for (auto& line : lines_) {
        const bool arc = line.in.arc;
        line.startDir = arc ? ArcDirection(line.in, line.in.from) : Unit(Minus(line.in.to, line.in.from));
        line.endDir = arc ? ArcDirection(line.in, line.in.to) : line.startDir;
        for (int end = 0; end < 2; ++end) {
            line.frame[end] =
                SectionFrame(line.End(end), end == 0 ? line.startDir : line.endDir, line.in.up, spec_.turnDegrees);
            for (const Vec2& corner : {Vec2{-w_, -h_}, Vec2{w_, -h_}, Vec2{w_, h_}, Vec2{-w_, h_}}) {
                line.corners[end].push_back(InFrame(line.frame[end], {corner.u + shift_.u, corner.v + shift_.v}));
            }
        }
    }

    // Corners, and ends that lie on the side of another member
    std::vector<std::vector<End>> nodes;
    for (std::size_t i = 0; i < lines_.size(); ++i) {
        for (int end = 0; end < 2; ++end) {
            const Vec3 at = lines_[i].End(end);
            const auto node = std::find_if(nodes.begin(), nodes.end(), [&](const std::vector<End>& n) {
                return Norm(Minus(lines_[n.front().line].End(n.front().end), at)) < kSame;
            });
            if (node == nodes.end()) {
                nodes.push_back({{i, end}});
            } else {
                node->push_back({i, end});
            }
        }
    }
    for (const auto& node : nodes) {
        if (spec_.corner == FrameCorner::None) {
            break;
        }
        const Vec3 at = lines_[node.front().line].End(node.front().end);
        const auto through = std::find_if(lines_.begin(), lines_.end(), [&](const Line& line) {
            if (line.in.arc) {
                return false;
            }
            const double along = Dot(Minus(at, line.in.from), line.startDir);
            const double length = Norm(Minus(line.in.to, line.in.from));
            return along > kSame && along < length - kSame &&
                   Norm(Minus(at, Add(line.in.from, line.startDir, along))) < kSame;
        });
        if (through != lines_.end()) {
            for (const auto& end : node) {
                StopAt(lines_[end.line], end.end, *through, 0, spec_.gap);
            }
        } else if (node.size() > 1) {
            if (const auto error = MeetAtCorner(lines_, node, spec_); !error.empty()) {
                return error;
            }
        }
    }
    return {};
}

std::string FrameMaking::CutEnds(const Line& line, std::vector<Cut>& skew, double& tipFrom, double& tipTo, double& from, double& to, std::size_t i) {
    if (!line.in.arc) {
        // The member starts out long enough for its longest side. A square cut is just its length.
        for (int end = 0; end < 2; ++end) {
            double tip = end == 0 ? -std::numeric_limits<double>::max() : std::numeric_limits<double>::max();
            bool isSkew = false;
            for (const auto& cut : line.cuts[end]) {
                const auto [least, most] = Crossings(line, end, cut, round_ ? spec_.size.width : 0.0);
                tip = end == 0 ? std::max(tip, least) : std::min(tip, most);
                if (most - least > 1.0e-7) {
                    skew.push_back(cut);
                    isSkew = true;
                }
            }
            if (!line.cuts[end].empty()) {
                (end == 0 ? tipFrom : tipTo) = tip;
                (end == 0 ? from : to) = tip + (isSkew ? (end == 0 ? -1.0 : 1.0) : 0.0);
            }
        }
        if (tipTo - tipFrom < kSame) {
            return Number(i) + " is too short for its corners";
        }
    } else {
        for (const auto& cuts : line.cuts) {
            for (const auto& cut : cuts) {
                const bool square = std::abs(Dot(cut.keep, &cuts == &line.cuts[0] ? line.startDir : line.endDir)) >
                                    1.0 - 1.0e-9;
                if (!square || spec_.gap > 0.0) {
                    skew.push_back(cut); // A bent member never grows, it is only cut.
                }
            }
        }
    }
    return {};
}

} // namespace

Members MakeFrame(const std::vector<FrameLine>& input, const FrameSpec& spec) {
    return FrameMaking(input, spec).Run();
}

MemberFacts MeasureMember(const Shape& member, const Vec3& direction) {
    const Vec3 along = Unit(direction);
    double least = std::numeric_limits<double>::max();
    double most = -least;
    for (const auto& edge : KernelAdapter::EnumerateEdges(member)) {
        std::vector<Vec3> points{edge.start, edge.end};
        if (edge.curveType != kernel::EdgeCurveType::Line) {
            if (const auto sampled = KernelAdapter::SampleEdge(member, edge.index)) {
                points = sampled.value;
            }
        }
        for (const auto& p : points) {
            least = std::min(least, Dot(p, along));
            most = std::max(most, Dot(p, along));
        }
    }
    MemberFacts facts;
    facts.length = std::max(0.0, most - least);
    double first = 0.0; // The largest flat face at each end says how it is cut.
    double last = 0.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(member)) {
        const double facing = Dot(Unit(face.normal), along);
        if (face.surfaceType != kernel::FaceSurfaceType::Plane || std::abs(facing) < 1.0e-3) {
            continue;
        }
        const double angle = std::acos(std::min(1.0, std::abs(facing))) * kDegrees;
        if (facing < 0.0 && face.area > first) {
            first = face.area;
            facts.startAngle = angle;
        } else if (facing > 0.0 && face.area > last) {
            last = face.area;
            facts.endAngle = angle;
        }
    }
    return facts;
}

} // namespace spark3d::generators
