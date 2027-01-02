#include "spark3d/kernel/section_match.hpp"

#include "solid_helpers.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <Geom_Curve.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TopoDS_Edge.hxx>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr double kSame = 1.0e-4; // Places that are this near on an outline of length 1 are one
constexpr std::size_t kMostSets = 100;

/// An outline as sides that follow on each other. All positions count its length, which is 1 in total.
class Outline {
public:
    /// Empty when the shape is not one line.
    static std::optional<Outline> Of(const TopoDS_Shape& shape) {
        const ShapeMap wires = SubShapes(shape, TopAbs_WIRE);
        if (wires.Extent() != 1) {
            return std::nullopt;
        }
        Outline outline;
        for (BRepTools_WireExplorer it(TopoDS::Wire(CopyOf(wires.FindKey(1)))); it.More(); it.Next()) {
            Side side{BRepAdaptor_Curve(it.Current()), it.Current().Orientation() == TopAbs_REVERSED, 0.0};
            side.length = GCPnts_AbscissaPoint::Length(side.curve, 1.0e-7);
            if (side.length > kNear) {
                outline.sides_.push_back(side);
            }
        }
        if (outline.sides_.empty()) {
            return std::nullopt;
        }
        outline.starts_ = {0.0};
        for (const auto& side : outline.sides_) {
            outline.starts_.push_back(outline.starts_.back() + side.length);
        }
        const double whole = outline.starts_.back();
        for (auto& start : outline.starts_) {
            start /= whole;
        }
        outline.closed_ = outline.PointAt(0.0).Distance(outline.PointAt(1.0)) < 1.0e-4;
        return outline;
    }

    [[nodiscard]] bool IsClosed() const { return closed_; }
    [[nodiscard]] std::size_t SideCount() const { return sides_.size(); }
    /// Places next to a corner lie on it.
    [[nodiscard]] double PositionOf(double place) const {
        const double count = static_cast<double>(sides_.size());
        double inside = closed_ ? std::fmod(place, count) : std::clamp(place, 0.0, count);
        inside = inside < 0.0 ? inside + count : inside;
        const auto side = std::min(static_cast<std::size_t>(inside), sides_.size() - 1);
        const double position = starts_[side] + (starts_[side + 1] - starts_[side]) * (inside - static_cast<double>(side));
        for (const double start : starts_) {
            if (std::abs(position - start) < 2.0 * kSame) {
                return start;
            }
        }
        return position;
    }
    [[nodiscard]] gp_Pnt PointAt(double position) const {
        const auto side = SideAt(position);
        return sides_[side].curve.Value(ParameterAt(side, position));
    }
    /// The positions where its sides meet.
    [[nodiscard]] std::vector<double> Corners() const {
        return {starts_.begin() + (closed_ ? 0 : 1), starts_.end() - 1};
    }
    /// The area that it goes around, times two, as a vector. It tells which way it runs.
    [[nodiscard]] gp_Vec Turn() const {
        gp_Vec sum;
        const gp_Pnt middle = PointAt(0.0);
        gp_Vec before;
        for (const auto& side : sides_) {
            for (int i = 0; i <= 24; ++i) {
                const double t = side.reversed ? 1.0 - i / 24.0 : i / 24.0;
                const gp_Vec now(middle, side.curve.Value(side.curve.FirstParameter() + (side.curve.LastParameter() - side.curve.FirstParameter()) * t));
                sum += before.Crossed(now);
                before = now;
            }
        }
        return sum;
    }
    /// The part of one side that lies up to `half` from a position, as an edge.
    [[nodiscard]] TopoDS_Edge PartAround(double middle, double half, bool backwards) const {
        const auto index = SideAt(middle);
        const auto& side = sides_[index];
        double a = ParameterAt(index, middle - half);
        double b = ParameterAt(index, middle + half);
        if (a > b) {
            std::swap(a, b);
        }
        const occ::handle<Geom_Curve> whole = occ::down_cast<Geom_Curve>(side.curve.Curve().Curve()->Transformed(side.curve.Trsf()));
        if (side.reversed == backwards) {
            return BRepBuilderAPI_MakeEdge(whole, a, b).Edge();
        }
        return BRepBuilderAPI_MakeEdge(whole->Reversed(), whole->ReversedParameter(b), whole->ReversedParameter(a)).Edge();
    }

private:
    struct Side {
        BRepAdaptor_Curve curve;
        bool reversed = false;
        double length = 0.0;
    };
    [[nodiscard]] std::size_t SideAt(double position) const {
        std::size_t side = 0;
        while (side + 1 < sides_.size() && position > starts_[side + 1]) {
            ++side;
        }
        return side;
    }
    [[nodiscard]] double ParameterAt(std::size_t index, double position) const {
        const auto& side = sides_[index];
        double part = std::clamp((position - starts_[index]) / (starts_[index + 1] - starts_[index]), 0.0, 1.0);
        part = side.reversed ? 1.0 - part : part;
        const double first = side.curve.FirstParameter();
        const double last = side.curve.LastParameter();
        if (part < 1.0e-9 || part > 1.0 - 1.0e-9) {
            return part < 0.5 ? first : last;
        }
        const GCPnts_AbscissaPoint place(1.0e-7, side.curve, side.length * part, first);
        return place.IsDone() ? place.Parameter() : first + (last - first) * part;
    }

    std::vector<Side> sides_;
    std::vector<double> starts_; // One more than sides
    bool closed_ = false;
};

double Wrapped(double value) {
    const double part = value - std::floor(value);
    return part > 1.0 - 1.0e-9 ? 0.0 : part;
}

/// One section on its way to the loft: where its cuts are, seen in the direction of the first section.
struct Walk {
    Outline outline;
    bool backwards = false;
    double begin = 0.0;             // Where the walk starts on the outline
    std::vector<double> places{};   // Of the sets, from `begin` on
    std::vector<std::vector<double>> corners{}; // Between those places, as parts of the way

    [[nodiscard]] double Seen(double position) const {
        const double away = backwards ? begin - position : position - begin;
        return outline.IsClosed() ? Wrapped(away) : away;
    }
    [[nodiscard]] double OnOutline(double seen) const {
        const double position = backwards ? begin - seen : begin + seen;
        return outline.IsClosed() ? position - std::floor(position) : position;
    }
};

/// Whether the walk meets the sets one after the other.
bool InOrder(const std::vector<double>& places) {
    for (std::size_t i = 1; i < places.size(); ++i) {
        if (places[i] - places[i - 1] < kSame) {
            return false;
        }
    }
    return places.back() < 1.0 + kSame;
}

/// The place of a section that is a single point.
std::optional<Vec3> TipOf(const Shape& section) {
    if (section.IsNull() || UnwrapShape(section).ShapeType() != TopAbs_VERTEX) {
        return std::nullopt;
    }
    const gp_Pnt at = BRep_Tool::Pnt(TopoDS::Vertex(UnwrapShape(section)));
    return Vec3{at.X(), at.Y(), at.Z()};
}

} // namespace

namespace {

/// Divides sections so that they have the same number of edges
class SectionMatching {
public:
    SectionMatching(const std::vector<Shape>& sections, const std::vector<MatchedPlaces>& sets) : sections_(sections), sets_(sets) {}

    Result<std::vector<Shape>> Run();

private:
    using Out = Result<std::vector<Shape>>;

    std::string ReadSections();
    std::string AlignStarts();
    void DivideStretches();
    std::string MakeWires();

    const std::vector<Shape>& sections_;
    const std::vector<MatchedPlaces>& sets_;
    std::vector<std::optional<Walk>> walks_; // None for a section that is a point
    std::optional<bool> closed_;
    std::size_t stretches_ = 0;
    std::vector<Shape> matched_;
};

Result<std::vector<Shape>> SectionMatching::Run() {
    {
        if (const std::string problem = ReadSections(); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (!closed_) {
            return Out::Failure("A loft needs at least one section that is not a point");
        }

        if (const std::string problem = AlignStarts(); !problem.empty()) {
            return Out::Failure(problem);
        }

        // Stretches between neighboring sets, with the corners that lie in them
        for (auto& walk : walks_) {
            if (!walk) {
                continue;
            }
            auto& places = walk->places;
            if (!*closed_ && places.front() > kSame) {
                places.insert(places.begin(), 0.0);
            }
            if (places.back() < 1.0 - kSame) {
                places.push_back(1.0);
            }
            places.front() = 0.0;
            places.back() = 1.0;
            if (stretches_ != 0 && stretches_ != places.size() - 1) {
                return Out::Failure("A set of points lies at the end of one line, but not at the end of the others");
            }
            stretches_ = places.size() - 1;
            walk->corners.resize(stretches_);
            for (const double corner : walk->outline.Corners()) {
                const double seen = walk->Seen(corner);
                for (std::size_t i = 0; i < stretches_; ++i) {
                    if (seen > places[i] + kSame && seen < places[i + 1] - kSame) {
                        walk->corners[i].push_back((seen - places[i]) / (places[i + 1] - places[i]));
                    }
                }
            }
            for (auto& corners : walk->corners) {
                std::sort(corners.begin(), corners.end());
            }
        }
        DivideStretches();

        if (const std::string problem = MakeWires(); !problem.empty()) {
            return Out::Failure(problem);
        }
        return Out::Success(std::move(matched_));
    }
}

std::string SectionMatching::ReadSections() {
    if (sets_.empty() || sets_.size() > kMostSets) {
        return sets_.empty() ? "Add a set of points first" : "There are too many sets of points";
    }
    for (const auto& set : sets_) {
        if (set.size() != sections_.size() || !std::all_of(set.begin(), set.end(), [](double v) { return std::isfinite(v); })) {
            return "Each set of points needs one place on every section";
        }
    }
    for (const auto& section : sections_) {
        if (section.IsNull()) {
            return "A section is empty";
        }
        if (UnwrapShape(section).ShapeType() == TopAbs_VERTEX) {
            walks_.emplace_back();
            continue;
        }
        auto outline = Outline::Of(UnwrapShape(section));
        if (!outline) {
            return "Each section must be one line without branches or holes";
        }
        if (closed_ && *closed_ != outline->IsClosed()) {
            return "The sections must be all open or all closed";
        }
        closed_ = outline->IsClosed();
        walks_.emplace_back(Walk{std::move(*outline)});
    }
    return {};
}

std::string SectionMatching::AlignStarts() {
    // Each walk starts at the first set, or at the end of an open line, and all go the same way around.
    std::vector<std::size_t> order(sets_.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    const Walk* before = nullptr;
    for (std::size_t s = 0; s < walks_.size(); ++s) {
        if (!walks_[s]) {
            continue;
        }
        Walk& walk = *walks_[s];
        const auto look = [&](bool backwards) {
            walk.backwards = backwards;
            walk.begin = *closed_ ? walk.outline.PositionOf(sets_[order[0]][s]) : backwards ? 1.0
                                                                                            : 0.0;
            walk.places.clear();
            for (const auto set : order) {
                walk.places.push_back(walk.Seen(walk.outline.PositionOf(sets_[set][s])));
            }
            if (*closed_) {
                walk.places.front() = 0.0;
            }
        };
        if (before == nullptr) {
            look(false);
            const auto places = walk.places;
            std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return places[a] < places[b]; });
            look(false);
            if (!InOrder(walk.places)) {
                return "Two sets of points have the same place on a section";
            }
        } else {
            bool turned = false;
            if (*closed_) {
                const gp_Vec turn = before->outline.Turn() * (before->backwards ? -1.0 : 1.0);
                turned = turn.Dot(walk.outline.Turn()) < 0.0;
            } else {
                const auto end = [](const Walk& w, double seen) { return w.outline.PointAt(w.OnOutline(seen)); };
                look(false);
                turned = end(*before, 0.0).Distance(end(walk, 0.0)) + end(*before, 1.0).Distance(end(walk, 1.0)) >
                         end(*before, 0.0).Distance(end(walk, 1.0)) + end(*before, 1.0).Distance(end(walk, 0.0));
            }
            look(turned);
            if (!InOrder(walk.places)) {
                look(!turned); // The sets themselves tell the way.
                if (!InOrder(walk.places)) {
                    return "The sets of points cross each other. Each section must meet them in the same order";
                }
            }
        }
        before = &walk;
    }
    return {};
}

void SectionMatching::DivideStretches() {
    for (std::size_t i = 0; i < stretches_; ++i) {
        // Sections with as many corners as each other join corner to corner, and the smooth ones follow.
        std::size_t count = 0;
        bool isEven = true;
        for (const auto& walk : walks_) {
            if (walk && !walk->corners[i].empty()) {
                isEven = isEven && (count == 0 || count == walk->corners[i].size());
                count = walk->corners[i].size();
            }
        }
        std::vector<double> shared;
        if (isEven) {
            double with = 0.0;
            shared.assign(count, 0.0);
            for (const auto& walk : walks_) {
                if (walk && !walk->corners[i].empty()) {
                    with += 1.0;
                    for (std::size_t c = 0; c < count; ++c) {
                        shared[c] += walk->corners[i][c];
                    }
                }
            }
            for (auto& value : shared) {
                value /= with;
            }
        } else {
            for (const auto& walk : walks_) {
                if (walk) {
                    shared.insert(shared.end(), walk->corners[i].begin(), walk->corners[i].end());
                }
            }
            std::sort(shared.begin(), shared.end());
            shared.erase(std::unique(shared.begin(), shared.end(), [](double a, double b) { return b - a < 1.0e-3; }), shared.end());
        }
        for (auto& walk : walks_) {
            if (walk && !(isEven && !walk->corners[i].empty())) {
                std::vector<double> own = walk->corners[i];
                walk->corners[i] = shared;
                for (auto& value : walk->corners[i]) { // Stay exactly on its own corners.
                    for (const double corner : own) {
                        value = std::abs(value - corner) < 1.0e-3 ? corner : value;
                    }
                }
            }
        }
    }
}

std::string SectionMatching::MakeWires() {
    for (std::size_t s = 0; s < sections_.size(); ++s) {
        if (!walks_[s]) {
            matched_.push_back(sections_[s]);
            continue;
        }
        const Walk& walk = *walks_[s];
        std::vector<double> cuts;
        for (std::size_t i = 0; i < stretches_; ++i) {
            cuts.push_back(walk.places[i]);
            for (const double corner : walk.corners[i]) {
                cuts.push_back(walk.places[i] + corner * (walk.places[i + 1] - walk.places[i]));
            }
        }
        cuts.push_back(1.0);
        BRepBuilderAPI_MakeWire wire;
        for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
            wire.Add(walk.outline.PartAround(walk.OnOutline(0.5 * (cuts[i] + cuts[i + 1])), 0.5 * (cuts[i + 1] - cuts[i]), walk.backwards));
            if (!wire.IsDone()) {
                return "The sections could not be matched";
            }
        }
        matched_.push_back(WrapShape(wire.Wire()));
    }
    return {};
}

} // namespace

Result<std::vector<Shape>> MatchSections(const std::vector<Shape>& sections, const std::vector<MatchedPlaces>& sets) {
    return Guarded("The sections could not be matched", [&]() { return SectionMatching(sections, sets).Run(); });
}

Result<std::vector<OutlinePoint>> PointsOfOutline(const Shape& section) {
    using Out = Result<std::vector<OutlinePoint>>;
    return Guarded("The section could not be read", [&]() -> Out {
        if (const auto tip = TipOf(section)) {
            return Out::Success({{0.0, *tip, true}});
        }
        const auto outline = section.IsNull() ? std::nullopt : Outline::Of(UnwrapShape(section));
        if (!outline) {
            return Out::Failure("Each section must be one line without branches or holes");
        }
        std::vector<OutlinePoint> points;
        constexpr int kPieces = 24;
        for (std::size_t side = 0; side < outline->SideCount(); ++side) {
            for (int i = 0; i < kPieces; ++i) {
                const double place = static_cast<double>(side) + static_cast<double>(i) / kPieces;
                const gp_Pnt at = outline->PointAt(outline->PositionOf(place));
                points.push_back({place, {at.X(), at.Y(), at.Z()}, i == 0});
            }
        }
        const gp_Pnt end = outline->PointAt(1.0);
        points.push_back({static_cast<double>(outline->SideCount()), {end.X(), end.Y(), end.Z()}, true});
        return Out::Success(std::move(points));
    });
}

Result<Vec3> PointOnOutline(const Shape& section, double place) {
    using Out = Result<Vec3>;
    return Guarded("The section could not be read", [&]() -> Out {
        if (const auto tip = TipOf(section)) {
            return Out::Success(*tip);
        }
        const auto outline = section.IsNull() || !std::isfinite(place) ? std::nullopt : Outline::Of(UnwrapShape(section));
        if (!outline) {
            return Out::Failure("Each section must be one line without branches or holes");
        }
        const gp_Pnt at = outline->PointAt(outline->PositionOf(place));
        return Out::Success({at.X(), at.Y(), at.Z()});
    });
}

} // namespace spark3d::kernel
