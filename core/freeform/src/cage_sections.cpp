// Forms from sketches: outlines that are pulled, turned, swept or joined.
#include "spark3d/freeform/cage_sections.hpp"

#include "measured_line.hpp"
#include "spark3d/freeform/cage_edit.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "subdivision.hpp"

#include <Standard_Failure.hxx>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace spark3d::freeform {

using kernel::Vec3;
using Out = kernel::Result<Cage>;

namespace {

constexpr int kMostAround = 64;
constexpr int kMostAlong = 32;

std::size_t At(int index) {
    return static_cast<std::size_t>(index);
}

/// Points of an outline that the surface goes through.
struct Section {
    std::vector<Vec3> points; // A closed one does not repeat its first point.
    std::vector<bool> isCorner;
};

Vec3 MiddleOf(const std::vector<Vec3>& points) {
    Vec3 sum{};
    for (const auto& p : points) {
        sum = Plus(sum, p, 1.0 / static_cast<double>(points.size()));
    }
    return sum;
}

/// How far two rows of points lie apart, without how far their middles do.
double Apart(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    const Vec3 shift = Minus(MiddleOf(b), MiddleOf(a));
    double sum = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const Vec3 apart = Minus(Minus(b[i], a[i]), shift);
        sum += Dot(apart, apart);
    }
    return sum;
}

/// Where the parts of an outline between two corners begin, and in the end where the last one ends.
/// `start` turns a closed outline, and `turn` is -1 to go the other way.
std::vector<double> PartsOf(const MeasuredLine& line, bool useCorners, double start, double turn) {
    std::vector<double> parts;
    if (line.IsClosed()) {
        for (const double c : line.Corners()) {
            if (useCorners) {
                const double from = turn * (c - start);
                parts.push_back(from - std::floor(from + 1.0e-9));
            }
        }
        if (parts.empty()) {
            parts.push_back(0.0);
        }
        std::sort(parts.begin(), parts.end());
        parts.push_back(parts.front() + 1.0);
        return parts;
    }
    parts.push_back(0.0);
    for (const double c : line.Corners()) {
        if (useCorners) {
            parts.push_back(turn > 0.0 ? c : 1.0 - c);
        }
    }
    parts.push_back(1.0);
    std::sort(parts.begin(), parts.end());
    return parts;
}

/// Divides lines into sections with the same number of points
class SectionReading {
public:
    SectionReading(const std::vector<kernel::Shape>& outlines, int around) : outlines_(outlines), around_(around) {}

    kernel::Result<std::vector<Section>> Run();

private:
    using Sections = kernel::Result<std::vector<Section>>;

    // Each outline is turned until it lies like the one before it.
    struct Pose {
        double start = 0.0;
        double turn = 1.0;
    };

    static std::vector<kernel::Vec3> Rough(const MeasuredLine& line, const Pose& pose);
    /// Turns the sections so that their starts lie beside each other
    void TurnAlike();

    const std::vector<kernel::Shape>& outlines_;
    int around_;
    std::vector<MeasuredLine> lines_;
    bool useCorners_ = false;
    std::vector<Pose> poses_;
};

kernel::Result<std::vector<Section>> SectionReading::Run() {
    if (around_ < 1 || around_ > kMostAround) {
        return Sections::Failure("A form can have 1 to " + std::to_string(kMostAround) + " faces along the outline");
    }
    for (const auto& outline : outlines_) {
        lines_.emplace_back(kernel::OcctShape(outline));
        if (lines_.back().Length() <= 0.0) {
            return Sections::Failure("The lines of the sketch have to join end to end, in one row");
        }
        if (lines_.back().IsClosed() != lines_.front().IsClosed()) {
            return Sections::Failure("The outlines must all be closed, or all be open");
        }
    }
    const auto& first = lines_.front();
    const std::size_t corners = first.Corners().size();
    useCorners_ = std::all_of(lines_.begin(), lines_.end(), [&](const auto& l) { return l.Corners().size() == corners; });

    poses_ = std::vector<Pose>(lines_.size());
    if (first.IsClosed() && useCorners_ && corners > 0) {
        poses_[0].start = first.Corners().front();
    }
    TurnAlike();

    // How many faces each part between two corners gets, by its length
    std::vector<std::vector<double>> parts;
    for (std::size_t s = 0; s < lines_.size(); ++s) {
        parts.push_back(PartsOf(lines_[s], useCorners_, poses_[s].start, poses_[s].turn));
    }
    const std::size_t count = parts.front().size() - 1;
    std::vector<int> faces(count, 1);
    std::vector<double> share(count);
    for (std::size_t i = 0; i < count; ++i) {
        for (const auto& own : parts) {
            share[i] += (own[i + 1] - own[i]) / static_cast<double>(parts.size());
        }
    }
    const int least = first.IsClosed() ? std::max(3, around_) : around_;
    for (int left = least - static_cast<int>(count); left > 0; --left) {
        std::size_t longest = 0;
        for (std::size_t i = 1; i < count; ++i) {
            if (share[i] / faces[i] > share[longest] / faces[longest] * (1.0 + 1.0e-9)) {
                longest = i;
            }
        }
        ++faces[longest];
    }

    std::vector<Section> out;
    for (std::size_t s = 0; s < lines_.size(); ++s) {
        const auto& line = lines_[s];
        Section section;
        const auto add = [&](double t, bool corner) {
            section.points.push_back(line.PointAt(line.IsClosed() || poses_[s].turn > 0.0 ? poses_[s].start + poses_[s].turn * t : 1.0 - t));
            section.isCorner.push_back(corner);
        };
        const bool hasCorners = useCorners_ && corners > 0;
        for (std::size_t i = 0; i < count; ++i) {
            for (int k = 0; k < faces[i]; ++k) {
                const double t = static_cast<double>(k) / faces[i];
                add(parts[s][i] + t * (parts[s][i + 1] - parts[s][i]), k == 0 && hasCorners && (line.IsClosed() || i > 0));
            }
        }
        if (!line.IsClosed()) {
            add(1.0, false);
        }
        out.push_back(std::move(section));
    }
    return Sections::Success(std::move(out));
}

std::vector<kernel::Vec3> SectionReading::Rough(const MeasuredLine& line, const Pose& pose) {
    constexpr int kSamples = 24;
    std::vector<Vec3> points;
    for (int i = 0; i < kSamples; ++i) {
        const double t = static_cast<double>(i) / (line.IsClosed() ? kSamples : kSamples - 1);
        points.push_back(line.PointAt(line.IsClosed() || pose.turn > 0.0 ? pose.start + pose.turn * t : 1.0 - t));
    }
    return points;
}

void SectionReading::TurnAlike() {
    for (std::size_t s = 1; s < lines_.size(); ++s) {
        const auto before = Rough(lines_[s - 1], poses_[s - 1]);
        std::vector<double> starts{0.0};
        if (lines_[s].IsClosed()) {
            starts = useCorners_ ? lines_[s].Corners() : std::vector<double>{};
            if (starts.empty()) {
                for (int i = 0; i < 48; ++i) {
                    starts.push_back(i / 48.0);
                }
            }
        }
        double least = std::numeric_limits<double>::max();
        for (const double start : starts) {
            for (const double turn : {1.0, -1.0}) {
                const double apart = Apart(before, Rough(lines_[s], {start, turn}));
                if (apart < least * (1.0 - 1.0e-9)) {
                    least = apart;
                    poses_[s] = {start, turn};
                }
            }
        }
    }
}

/// The same number of points on every outline, so that point i of one belongs to point i of the next.
kernel::Result<std::vector<Section>> SectionsOf(const std::vector<kernel::Shape>& outlines, int around) {
    return SectionReading(outlines, around).Run();
}

/// Makes the faces between the rows
std::set<CageEdge> JoinRows(std::size_t n, const std::vector<Section>& rows, double size, std::vector<std::vector<int>>& index,
                            Cage& cage, std::map<int, Vec3>& places, bool isRing, bool closed) {
    for (std::size_t i = 0; i < n; ++i) {
        // A point that does not move, such as one on the axis of a revolution, is there only once.
        const Vec3& start = rows.front().points[i];
        const bool stays = std::all_of(rows.begin(), rows.end(), [&](const auto& row) { return LengthOf(Minus(row.points[i], start)) < 1.0e-7 * size; });
        for (std::size_t r = 0; r < rows.size(); ++r) {
            if (stays && r > 0) {
                index[r][i] = index[0][i];
                continue;
            }
            index[r][i] = static_cast<int>(cage.points.size());
            places[index[r][i]] = rows[r].points[i];
            cage.points.push_back(rows[r].points[i]);
        }
    }
    std::set<CageEdge> creases;
    for (std::size_t r = 0; r + (isRing ? 0 : 1) < rows.size(); ++r) {
        const auto& here = index[r];
        const auto& there = index[(r + 1) % rows.size()];
        for (std::size_t i = 0; i < n; ++i) {
            if (rows.front().isCorner[i] && here[i] != there[i]) {
                creases.insert(EdgeOf(here[i], there[i]));
            }
            if (!closed && i + 1 == n) {
                continue;
            }
            const std::size_t j = (i + 1) % n;
            std::vector<int> face;
            for (const int p : {here[i], here[j], there[j], there[i]}) {
                if (face.empty() || (p != face.back() && p != face.front())) {
                    face.push_back(p);
                }
            }
            if (face.size() > 2) {
                cage.faces.push_back(std::move(face));
            }
        }
    }
    return creases;
}

/// Makes the faces at both ends
std::optional<Out> CloseEnds(bool closed, bool isRing, bool closeEnds, std::vector<std::vector<int>>& index,
                             const std::vector<int>& now, Cage& tidy, const std::vector<CageEdge>& edges) {
    if (closed && !isRing && closeEnds) {
        CageEdit fill;
        fill.action = CageAction::Fill;
        for (const auto& row : {index.front(), index.back()}) {
            const auto edge = EdgeOf(now[At(row[0])], now[At(row[1])]);
            const auto open = [&](const CageEdge& e) { return Net(tidy).EdgeBetween(e[0], e[1]).faces.size() == 1; };
            if (edge[0] >= 0 && std::binary_search(edges.begin(), edges.end(), edge) && open(edge)) {
                fill.selection.edges.push_back(edge);
            }
        }
        std::set<CageEdge> rims;
        const Net net(tidy);
        for (const auto& edge : net.Edges()) {
            if (edge.faces.size() == 1) {
                rims.insert(edge.points);
            }
        }
        if (!fill.selection.IsEmpty()) {
            auto filled = Edit(tidy, fill);
            if (!filled) {
                return filled;
            }
            tidy = std::move(filled.value);
            for (const auto& edge : rims) {
                tidy.creases.push_back(edge);
            }
            std::sort(tidy.creases.begin(), tidy.creases.end());
            tidy.creases.erase(std::unique(tidy.creases.begin(), tidy.creases.end()), tidy.creases.end());
        }
    }
    return std::nullopt;
}

void TurnOutwards(Cage& tidy) {
    if (IsClosed(tidy)) { // Its faces have to look outwards.
        double volume = 0.0;
        for (const auto& face : tidy.faces) {
            for (std::size_t i = 1; i + 1 < face.size(); ++i) {
                volume += Dot(tidy.points[At(face[0])], Cross(tidy.points[At(face[i])], tidy.points[At(face[i + 1])]));
            }
        }
        if (volume < 0.0) {
            for (auto& face : tidy.faces) {
                std::reverse(face.begin(), face.end());
            }
        }
    }
}

/// Faces between rows of points. The last row joins the first one again when `isRing`.
Out FormOf(const std::vector<Section>& rows, bool closed, bool isRing, bool closeEnds) {
    Cage cage;
    const std::size_t n = rows.front().points.size();
    std::map<int, Vec3> places;
    std::vector<std::vector<int>> index(rows.size(), std::vector<int>(n));
    double size = 0.0;
    for (const auto& row : rows) {
        for (const auto& p : row.points) {
            size = std::max(size, LengthOf(Minus(p, rows.front().points.front())));
        }
    }
    auto creases = JoinRows(n, rows, size, index, cage, places, isRing, closed);
    // Points on the axis between two others have no face.
    std::vector<int> now(cage.points.size(), -1);
    Cage tidy;
    std::map<int, Vec3> kept;
    for (auto& face : cage.faces) {
        for (int& p : face) {
            if (now[At(p)] < 0) {
                now[At(p)] = static_cast<int>(tidy.points.size());
                kept[now[At(p)]] = places.at(p);
                tidy.points.push_back(cage.points[At(p)]);
            }
            p = now[At(p)];
        }
    }
    tidy.faces = std::move(cage.faces);
    const auto edges = EdgesOf(tidy);
    for (const auto& [a, b] : creases) {
        if (now[At(a)] >= 0 && now[At(b)] >= 0 && std::binary_search(edges.begin(), edges.end(), EdgeOf(now[At(a)], now[At(b)]))) {
            tidy.creases.push_back(EdgeOf(now[At(a)], now[At(b)]));
        }
    }
    std::sort(tidy.creases.begin(), tidy.creases.end());
    if (const auto problem = CheckCage(tidy); !problem.empty()) {
        return Out::Failure(problem);
    }
    PullThrough(tidy, kept);

    if (auto early = CloseEnds(closed, isRing, closeEnds, index, now, tidy, edges)) {
        return std::move(*early);
    }
    TurnOutwards(tidy);
    if (const auto problem = CheckCage(tidy); !problem.empty()) {
        return Out::Failure(problem);
    }
    return Out::Success(std::move(tidy));
}

std::string ProblemOf(const SectionOptions& options) {
    return options.along >= 1 && options.along <= kMostAlong ? std::string()
                                                              : "A form can have 1 to " + std::to_string(kMostAlong) + " rows of faces";
}

Section Changed(Section section, const std::function<Vec3(const Vec3&)>& change) {
    std::transform(section.points.begin(), section.points.end(), section.points.begin(), change);
    return section;
}

Vec3 TurnedAround(const Vec3& v, const Vec3& axis, double angle) {
    return Plus(Plus(Times(std::cos(angle), v), Cross(axis, v), std::sin(angle)), axis, (1.0 - std::cos(angle)) * Dot(axis, v));
}

/// Runs `make` and turns what Open CASCADE throws into a reason.
Out Guarded(const std::function<Out()>& make) {
    try {
        return make();
    } catch (const Standard_Failure& failure) {
        return Out::Failure(std::string("The sketch cannot be made into a form: ") + failure.what());
    }
}

} // namespace

Out FormFromExtrusion(const kernel::Shape& outline, const Vec3& way, const SectionOptions& options) {
    return Guarded([&]() -> Out {
        if (const auto problem = ProblemOf(options); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (!(LengthOf(way) > 1.0e-3)) {
            return Out::Failure("The length must not be 0");
        }
        const auto section = SectionsOf({outline}, options.around);
        if (!section) {
            return Out::Failure(section.error);
        }
        std::vector<Section> rows;
        for (int k = 0; k <= options.along; ++k) {
            rows.push_back(Changed(section.value.front(), [&](const Vec3& p) { return Plus(p, way, static_cast<double>(k) / options.along); }));
        }
        return FormOf(rows, MeasuredLine(kernel::OcctShape(outline)).IsClosed(), false, options.closeEnds);
    });
}

Out FormFromRevolution(const kernel::Shape& outline, const kernel::Axis3& axis, double degrees, const SectionOptions& options) {
    return Guarded([&]() -> Out {
        if (const auto problem = ProblemOf(options); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (!(std::abs(degrees) > 0.1 && std::abs(degrees) <= 360.0)) {
            return Out::Failure("The angle must be up to 360 degrees");
        }
        const auto section = SectionsOf({outline}, options.around);
        if (!section) {
            return Out::Failure(section.error);
        }
        const Vec3 along = UnitOf(axis.direction);
        double farthest = 0.0;
        std::optional<Vec3> side;
        for (const auto& p : section.value.front().points) {
            const Vec3 out = Minus(Minus(p, axis.origin), Times(Dot(Minus(p, axis.origin), along), along));
            const double away = LengthOf(out);
            farthest = std::max(farthest, away);
            if (away > 1.0e-6 && side && Dot(*side, out) < 0.0) {
                return Out::Failure("The outline must lie on one side of the axis");
            }
            if (away > 1.0e-6 && !side) {
                side = out;
            }
        }
        if (farthest < 1.0e-6) {
            return Out::Failure("The outline lies on the axis");
        }
        const bool isRing = std::abs(degrees) > 360.0 - 1.0e-6;
        const int steps = isRing ? std::max(3, options.along) : options.along;
        std::vector<Section> rows;
        for (int k = 0; k < steps + (isRing ? 0 : 1); ++k) {
            const double angle = degrees * std::numbers::pi / 180.0 * k / steps;
            rows.push_back(Changed(section.value.front(), [&](const Vec3& p) {
                const Vec3 from = Minus(p, axis.origin);
                const Vec3 up = Times(Dot(from, along), along);
                const Vec3 out = Minus(from, up);
                return Plus(axis.origin, Plus(up, LengthOf(out) < 1.0e-6 ? Vec3{} : TurnedAround(out, along, angle)));
            }));
        }
        return FormOf(rows, MeasuredLine(kernel::OcctShape(outline)).IsClosed(), isRing, options.closeEnds);
    });
}

Out FormFromSweep(const kernel::Shape& outline, const kernel::Shape& path, const SectionOptions& options) {
    return Guarded([&]() -> Out {
        if (const auto problem = ProblemOf(options); !problem.empty()) {
            return Out::Failure(problem);
        }
        const auto section = SectionsOf({outline}, options.around);
        if (!section) {
            return Out::Failure(section.error);
        }
        const MeasuredLine line(kernel::OcctShape(path));
        if (line.Length() <= 0.0) {
            return Out::Failure("The lines of the path have to join end to end, in one row");
        }
        // The outline starts at the end of the path that is closer to it.
        const Vec3 middle = MiddleOf(section.value.front().points);
        const bool backwards = !line.IsClosed() && LengthOf(Minus(line.PointAt(1.0), middle)) < LengthOf(Minus(line.PointAt(0.0), middle));
        const auto placeOf = [&](double t) { return line.PointAt(backwards ? 1.0 - t : t); };
        const auto directionOf = [&](double t) { return Times(backwards ? -1.0 : 1.0, line.DirectionAt(backwards ? 1.0 - t : t)); };

        const int steps = line.IsClosed() ? std::max(3, options.along) : options.along;
        constexpr int kFine = 16; // Small steps, so that the outline does not twist
        const Vec3 start = placeOf(0.0);
        std::vector<Vec3> now;
        for (const auto& p : section.value.front().points) {
            now.push_back(Minus(p, start));
        }
        const auto before = now;
        Vec3 direction = directionOf(0.0);
        const Vec3 first = direction;
        std::vector<std::vector<Vec3>> turned{now};
        for (int k = 1; k <= steps * kFine; ++k) {
            const Vec3 next = directionOf(static_cast<double>(k) / (steps * kFine));
            const Vec3 axis = Cross(direction, next);
            const double sine = LengthOf(axis);
            if (sine > 1.0e-12) {
                const double angle = std::atan2(sine, Dot(direction, next));
                for (auto& p : now) {
                    p = TurnedAround(p, Times(1.0 / sine, axis), angle);
                }
            }
            direction = next;
            if (k % kFine == 0) {
                turned.push_back(now);
            }
        }
        double twist = 0.0; // What a closed path in space is off by when it comes back
        if (line.IsClosed()) {
            double sine = 0.0;
            double cosine = 0.0;
            for (std::size_t i = 0; i < now.size(); ++i) {
                sine += Dot(Cross(now[i], before[i]), first);
                cosine += Dot(now[i], before[i]) - Dot(now[i], first) * Dot(before[i], first);
            }
            twist = std::atan2(sine, cosine);
        }
        std::vector<Section> rows;
        for (int k = 0; k < steps + (line.IsClosed() ? 0 : 1); ++k) {
            const double t = static_cast<double>(k) / steps;
            Section row = section.value.front();
            for (std::size_t i = 0; i < row.points.size(); ++i) {
                row.points[i] = Plus(placeOf(t), TurnedAround(turned[At(k)][i], directionOf(t), twist * t));
            }
            rows.push_back(std::move(row));
        }
        return FormOf(rows, MeasuredLine(kernel::OcctShape(outline)).IsClosed(), line.IsClosed(), options.closeEnds);
    });
}

Out FormFromLoft(const std::vector<kernel::Shape>& outlines, const SectionOptions& options) {
    return Guarded([&]() -> Out {
        if (const auto problem = ProblemOf(options); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (outlines.size() < 2) {
            return Out::Failure("Select at least two outlines");
        }
        const auto sections = SectionsOf(outlines, options.around);
        if (!sections) {
            return Out::Failure(sections.error);
        }
        const auto& given = sections.value;
        std::vector<Section> rows;
        for (std::size_t s = 0; s + 1 < given.size(); ++s) {
            for (int k = 0; k < options.along; ++k) {
                // A smooth curve through the matching points of all outlines (Catmull and Rom)
                const double t = static_cast<double>(k) / options.along;
                Section row = given[s];
                for (std::size_t i = 0; i < row.points.size(); ++i) {
                    const Vec3& a = given[s].points[i];
                    const Vec3& b = given[s + 1].points[i];
                    const Vec3 in = s > 0 ? Times(0.5, Minus(b, given[s - 1].points[i])) : Minus(b, a);
                    const Vec3 out = s + 2 < given.size() ? Times(0.5, Minus(given[s + 2].points[i], a)) : Minus(b, a);
                    Vec3 p = Plus(Times(1.0 + t * t * (2.0 * t - 3.0), a), b, t * t * (3.0 - 2.0 * t));
                    p = Plus(p, in, t * (1.0 - t) * (1.0 - t));
                    row.points[i] = Plus(p, out, -t * t * (1.0 - t));
                }
                rows.push_back(std::move(row));
            }
        }
        rows.push_back(given.back());
        return FormOf(rows, MeasuredLine(kernel::OcctShape(outlines.front())).IsClosed(), false, options.closeEnds);
    });
}

} // namespace spark3d::freeform
