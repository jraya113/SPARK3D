// Lines that stand for threads. The solids are smooth there, so the search for hidden lines does not find them.

#include "thread_lines.hpp"

#include "spark3d/drawing/feature_notes.hpp"
#include "spark3d/drawing/paper.hpp"
#include "vec.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Standard_Real.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>

namespace spark3d::drawing::detail {

namespace {

constexpr double kOff = 1.0e-3; // How far beside a face a ray starts

Vec3 From(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }
gp_Pnt Point(const Vec3& p) { return {p.x, p.y, p.z}; }
gp_Dir Direction(const Vec3& d) { return {d.x, d.y, d.z}; }

enum class Seen { No,
                  Hidden,
                  Yes };

/// Finds the pieces of one line that can be seen.
class Finder {
public:
    Finder(const TopoDS_Shape& all, const Frame& frame, const std::vector<Opening>& openings) : frame_(frame), openings_(openings) { hits_.Load(all, 1.0e-6); }

    void Add(const PlacedThread& thread) {
        thread_ = &thread;
        const double facing = Dot(thread.along, toward_);
        for (std::size_t i = 0; i < openings_.size(); ++i) {
            opening_ = i;
            if (openings_[i].isSlanted) {
                continue;
            }
            if (std::abs(facing) > 1.0 - 1.0e-9) {
                AddRound();
            } else if (std::abs(facing) < 1.0e-6) {
                AddSide();
            }
        }
    }

    std::vector<ThreadLine> found{};

private:
    [[nodiscard]] Vec3 InModel(const Vec2& at, double level) const {
        return drawing::detail::Add(drawing::detail::Add(Mul(frame_.right, at.u), Mul(frame_.up, at.v)), Mul(toward_, level));
    }

    [[nodiscard]] bool IsHere(const Vec2& at) const {
        const auto covers = [&](std::size_t i) { return !openings_[i].isHere || openings_[i].isHere(at); };
        if (!covers(opening_)) {
            return false;
        }
        for (std::size_t i = opening_ + 1; i < openings_.size(); ++i) {
            if (covers(i)) {
                return false;
            }
        }
        return true;
    }

    /// Whether a ray from the point to the viewer, or away from it, meets a face within `reach`.
    [[nodiscard]] bool Meets(const Vec3& from, bool toViewer, double reach) {
        hits_.PerformNearest(gp_Lin(Point(from), Direction(toViewer ? toward_ : Mul(toward_, -1.0))), 0.0, reach);
        return hits_.IsDone() && hits_.NbPnt() > 0;
    }

    /// `clear` is how far in front of the line nothing counts. `onFace`: the line only exists on a face.
    [[nodiscard]] Seen Look(const Vec2& at, double level, double clear, bool onFace) {
        if (!IsHere(at)) {
            return Seen::No;
        }
        if (onFace && !Meets(InModel(at, level + kOff), false, 3.0 * kOff)) {
            return Seen::No;
        }
        return Meets(InModel(at, level + clear), true, RealLast()) ? Seen::Hidden : Seen::Yes;
    }

    /// Divides a line from 0 to 1 where it goes out of sight.
    template <class State, class Make>
    void Divide(int steps, ThreadLine::Kind kind, const State& state, const Make& make) {
        const auto middle = [steps](int i) { return (i + 0.5) / steps; };
        double start = 0.0;
        Seen now = state(middle(0));
        const auto close = [&](double end) {
            if (now != Seen::No && end > start) {
                found.push_back({make(start, end), kind, now == Seen::Hidden});
            }
            start = end;
        };
        for (int i = 1; i < steps; ++i) {
            const Seen next = state(middle(i));
            if (next == now) {
                continue;
            }
            double low = middle(i - 1);
            double high = middle(i);
            for (int turn = 0; turn < 12; ++turn) {
                const double half = 0.5 * (low + high);
                (state(half) == now ? low : high) = half;
            }
            close(0.5 * (low + high));
            now = next;
        }
        close(1.0);
    }

    void AddRound() {
        const double one = Dot(thread_->from, toward_);
        const double two = Dot(thread_->to, toward_);
        double level = std::max(one, two);
        double clear = kOff;
        const auto& cut = openings_[opening_].level;
        if (cut && *cut < level) {
            if (*cut <= std::min(one, two)) {
                return; // All of it is cut away.
            }
            level = *cut;
        } else {
            clear += 1.5 * thread_->pitch; // Looks past the chamfer at the end.
        }
        const Vec2 center = Project(frame_, thread_->at);
        const double radius = 0.5 * thread_->other;
        Divide(
            24, ThreadLine::Kind::Round, [&](double t) { return Look(Polar(center, radius, 2.0 * kPi * t), level, clear, false); },
            [&](double from, double to) { return Arc(center, radius, 2.0 * kPi * from, 2.0 * kPi * (to - from)); });
    }

    void AddSide() {
        const Vec2 from = Project(frame_, thread_->from);
        const Vec2 to = Project(frame_, thread_->to);
        const Vec2 aside = Left(Unit(Sub(to, from)));
        const double axis = Dot(thread_->at, toward_);
        const double radius = 0.5 * thread_->diameter;
        const double other = 0.5 * thread_->other;
        const double outside = std::max(radius, other);
        const auto& cut = openings_[opening_].level;
        const double apart = cut ? *cut - axis : outside; // How far the cut is in front of the axis
        if (apart <= -outside) {
            return; // All of it is cut away.
        }
        const bool isOpen = cut && std::abs(apart) < radius;
        const double across = isOpen ? *cut : axis;
        const auto wide = [&](double r) { return isOpen ? std::sqrt(std::max(0.0, r * r - apart * apart)) : r; };
        // Where the front of a shaft is, `x` beside its axis
        const auto front = [&](double x) { return isOpen ? *cut : axis + std::sqrt(std::max(0.0, radius * radius - x * x)); };
        const double half = wide(other);
        if (half > 0.0) {
            for (const double side : {-1.0, 1.0}) {
                const Vec2 shift = Mul(aside, side * half);
                const auto at = [&](double t) { return drawing::detail::Add(drawing::detail::Add(from, Mul(Sub(to, from), t)), shift); };
                const double level = thread_->isHole ? across : front(half);
                Divide(
                    12, ThreadLine::Kind::Side, [&](double t) { return Look(at(t), level, kOff, isOpen || !thread_->isHole); },
                    [&](double a, double b) { return Line(at(a), at(b)); });
            }
        }
        if (thread_->stops) {
            const double reach = wide(outside);
            const auto x = [reach](double t) { return (2.0 * t - 1.0) * reach; };
            Divide(
                12, ThreadLine::Kind::End,
                [&](double t) { return Look(drawing::detail::Add(to, Mul(aside, x(t))), thread_->isHole ? across : front(x(t)), kOff, false); },
                [&](double a, double b) { return Line(drawing::detail::Add(to, Mul(aside, x(a))), drawing::detail::Add(to, Mul(aside, x(b)))); });
        }
    }

    const Frame& frame_;
    const std::vector<Opening>& openings_;
    Vec3 toward_ = TowardViewer(frame_);
    IntCurvesFace_ShapeIntersector hits_{};
    const PlacedThread* thread_ = nullptr;
    std::size_t opening_ = 0;
};

} // namespace

void PlacedThread::Move(const gp_Trsf& motion) {
    for (auto* point : {&at, &from, &to}) {
        *point = From(Point(*point).Transformed(motion).XYZ());
    }
    along = From(Direction(along).Transformed(motion).XYZ());
}

Vec3 PlacedThread::Middle() const { return Mul(Add(from, to), 0.5); }

std::vector<PlacedThread> PlacedThreads(const TopoDS_Shape& shape, const std::vector<ModelThread>& threads) {
    std::vector<PlacedThread> out;
    if (threads.empty()) {
        return out;
    }
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(shape, TopAbs_FACE, faces);
    for (const auto& thread : threads) {
        if (thread.face < 0 || thread.face >= faces.Extent()) {
            continue;
        }
        const TopoDS_Face& face = TopoDS::Face(faces.FindKey(thread.face + 1));
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Cylinder) {
            continue;
        }
        const gp_Cylinder cylinder = surface.Cylinder();
        PlacedThread placed;
        placed.diameter = 2.0 * cylinder.Radius();
        placed.isHole = (face.Orientation() == TopAbs_REVERSED) == cylinder.Position().Direct();
        placed.name = ThreadName(placed.diameter, placed.isHole, thread);
        placed.at = From(cylinder.Axis().Location().XYZ());
        placed.along = From(cylinder.Axis().Direction().XYZ());
        placed.length = thread.length;
        placed.depth = thread.depth;
        placed.isCut = thread.isCut;
        placed.pitch = thread.pitch;
        // The height of a basic profile of 60 degrees, without its flat crests and roots
        placed.other = placed.diameter + (placed.isHole ? 1.0825 : -1.0825) * thread.pitch;
        const double low = surface.FirstVParameter();
        const double high = surface.LastVParameter();
        const bool isShorter = thread.length > 0.0 && thread.length < high - low - kOff;
        const double start = thread.fromFarEnd ? high : low;
        const double way = thread.fromFarEnd ? -1.0 : 1.0;
        const double end = start + way * (isShorter ? thread.length : high - low);
        placed.from = Add(placed.at, Mul(placed.along, start));
        placed.to = Add(placed.at, Mul(placed.along, end));
        placed.stops = isShorter;
        if (!isShorter && placed.isHole) {
            // The bottom of a blind hole
            const Vec3 beside = From(cylinder.Position().XDirection().XYZ());
            const Vec3 behind = Add(Add(placed.to, Mul(placed.along, way * 10.0 * kOff)), Mul(beside, 0.25 * (placed.diameter + placed.other)));
            BRepClass3d_SolidClassifier inside(shape, Point(behind), kOff);
            placed.stops = inside.State() == TopAbs_IN;
        }
        out.push_back(std::move(placed));
    }
    return out;
}

std::vector<ThreadLine> ThreadLinesOf(const std::vector<PlacedThread>& threads, const TopoDS_Shape& all, const Frame& frame, const std::vector<Opening>& openings) {
    if (std::all_of(threads.begin(), threads.end(), [](const PlacedThread& thread) { return thread.isCut; })) {
        return {};
    }
    Finder finder(all, frame, openings);
    for (const auto& thread : threads) {
        if (!thread.isCut && thread.other > 0.0) {
            finder.Add(thread);
        }
    }
    return std::move(finder.found);
}

} // namespace spark3d::drawing::detail
