#include "connect_parts.hpp"
#include "course.hpp"
#include "free_space.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// Where the arms and the plate of the solid go.
namespace spark3d::connect::connecting {

namespace {

constexpr double kPi = std::numbers::pi;

std::vector<Vec3> Reversed(std::vector<Vec3> points) {
    std::reverse(points.begin(), points.end());
    return points;
}

/// The direction in which a set of points is thinnest.
Vec3 ThinDirection(const std::vector<Vec3>& points, const Vec3& usual) {
    // Two points and their directions span the plane best where the cross product is longest.
    Vec3 best{};
    for (std::size_t i = 1; i < points.size(); ++i) {
        for (std::size_t j = i + 1; j < points.size(); ++j) {
            Vec3 normal = Cross(points[i] - points[0], points[j] - points[0]);
            if (Dot(normal, best) < 0.0) {
                normal = normal * -1.0;
            }
            best = best + normal;
        }
    }
    double size = 0.0;
    for (const auto& p : points) {
        size = std::max(size, Length(p - points[0]));
    }
    return Length(best) > 1.0e-3 * size * size ? Unit(best) : usual;
}

/// Lets the flat arms keep one direction, as far as none of them would have to twist.
void SetFlat(Plan& plan) {
    for (auto& arm : plan.arms) {
        bool fits = true;
        for (int i = 0; i <= 20; ++i) {
            fits = fits && Length(Across(*plan.flat, arm.course.Direction(arm.course.Total() * i / 20.0))) > 0.5;
        }
        if (fits) {
            arm.flat = plan.flat;
        }
    }
}

/// How far from the middle of a hub the arms have to end, so that they do not run into each other, and how
/// large the hub has to be to hide their ends. `into` are the directions of the arms, `wide` is half the width
/// of an arm, and `far` the distance from its middle line to the farthest point of its end.
struct HubSize {
    double trim = 0.0;
    double radius = 0.0;
};

HubSize SizeOfHub(const std::vector<Vec3>& into, double wide, double distant, double growth) {
    double least = kPi;
    for (std::size_t i = 0; i < into.size(); ++i) {
        for (std::size_t j = i + 1; j < into.size(); ++j) {
            least = std::min(least, std::acos(std::clamp(Dot(into[i], into[j]), -1.0, 1.0)));
        }
    }
    constexpr double kCover = 1.06, kMost = 2.3;
    HubSize size;
    size.trim = std::max(wide / std::tan(std::max(0.5 * least, 0.05)), 0.4 * wide);
    size.radius = kCover * std::hypot(size.trim, distant);
    if (size.radius > kMost * distant) { // The arms run into each other outside of it then.
        size.radius = kMost * distant;
        size.trim = std::sqrt(size.radius * size.radius / (kCover * kCover) - distant * distant);
    }
    size.radius *= growth;
    return size;
}

} // namespace

namespace {

/// Finds the way of a connecting solid between faces
class Planning {
public:
    Planning(const std::vector<FaceToConnect>& faces, const std::vector<Shape>& avoid, const ConnectSpec& spec,
             const Variant& variant)
        : faces_(faces), avoid_(avoid), spec_(spec), variant_(variant) {}

    Result<Plan> Run();

private:
    using Out = Result<Plan>;

    struct Bent {
        Course course;
        double startStraight = 0.0, endStraight = 0.0; // How far it runs straight at its ends
        double startBend = 1.0e100, endBend = 1.0e100; // The radius of the first and of the last bend
    };

    double RadiusAt(std::size_t i);
    std::string CollectObstacles();
    bool KeepsAway(const Vec3& p);
    bool IsClear(const Vec3& from, const Vec3& to);
    std::string PlaceArms();
    /// Where each arm leaves its face
    std::string FindTerminals();
    /// More than three faces or none in a chain: all arms meet in one place
    Result<Plan> ConnectAtHub();
    /// Sets the plane in which the arms lie, as well as there is one, from the corners of their middle lines.
    void SetPlane(const std::vector<std::vector<Vec3>>& lines);
    /// From the start of arm `a` to a place, around what is in the way, with as few corners as possible.
    std::vector<kernel::Vec3> WayFrom(std::size_t a, const Vec3& to);
    /// The line through the corners with as wide a bend at each as the lines to it allow. A foot keeps some of its straight line. Somewhat tighter bends serve where the wide ones would come too near to a body.
    Bent CourseOf(const std::vector<Vec3>& corners, const Terminal* from, const Terminal* to, double liftFrom, double liftTo);
    void AddArm(std::vector<Vec3> corners, std::optional<std::size_t> from, std::optional<std::size_t> to);
    /// Shortens the last line of some corners by `trim`, but leaves most of it.
    static std::vector<kernel::Vec3> Trimmed(std::vector<Vec3> corners, double trim, double most);
    std::optional<Result<Plan>> ConnectTwo();
    std::optional<Result<Plan>> ConnectInChain();

    const std::vector<FaceToConnect>& faces_;
    const std::vector<Shape>& avoid_;
    const ConnectSpec& spec_;
    const Variant& variant_;
    Plan plan_;
    std::vector<Terminal>* terminals_ = nullptr;
    std::size_t count_ = 0;
    double least_ = 0.0;
    ConnectStyle style_{};
    double share_ = 0.0;
    double widest_ = 0.0;
    std::optional<FreeSpace> space_;
    std::optional<FreeSpace> withoutObstacles_;
    double needed_ = 0.0;
    std::vector<Vec3> starts_;
    std::vector<double>* lifts_ = nullptr;
    static constexpr const char* kNoWay =
        "There is no way between the faces that keeps the distance. Enter a smaller distance or less material";
    std::vector<FreeSpace::Ways> ways_;
    double wide_ = 0.0;
    double distant_ = 0.0;
};

Result<Plan> Planning::Run() {
    if (const std::string problem = FindTerminals(); !problem.empty()) {
        return Out::Failure(problem);
    }
    terminals_ = &plan_.terminals;
    count_ = terminals_->size();
    plan_.sinks.assign(count_, 0.0);
    least_ = terminals_->front().reach;
    double mean = 0.0;
    for (const auto& t : (*terminals_)) {
        least_ = std::min(least_, t.reach);
        mean += t.reach / static_cast<double>(count_);
    }
    style_ = spec_.style;
    // The arms of a plate are thinner.
    share_ = (0.18 + 0.55 * std::clamp(spec_.amount, 0.0, 1.0)) * (style_ == ConnectStyle::Web ? 0.75 : 1.0);
    plan_.radius = share_ * std::min(mean, 2.0 * least_);
    plan_.isTight = !avoid_.empty();
    plan_.rodRadius = std::max((plan_.isTight ? 0.17 : 0.24) * plan_.radius, 1.0e-3);
    plan_.girderRadius = (plan_.isTight ? 1.0 : 1.3) * plan_.radius;
    // How far the widest part of an arm is from its middle line
    widest_ = style_ == ConnectStyle::FlatArms ? 1.25 : 1.0;

    if (const std::string problem = CollectObstacles(); !problem.empty()) {
        return Out::Failure(problem);
    }

    // Each arm first leaves its face straight, as far as there is room.
    lifts_ = &plan_.lifts;
    if (const std::string problem = PlaceArms(); !problem.empty()) {
        return Out::Failure(problem);
    }
    for (const auto& s : starts_) {
        ways_.push_back(space_->WaysFrom(s));
    }
    // What a hub has to hide of an arm
    wide_ = plan_.radius;
    distant_ = plan_.radius;
    if (style_ == ConnectStyle::FlatArms) {
        wide_ = distant_ = std::hypot(0.62, 1.25) * plan_.radius;
    } else if (style_ == ConnectStyle::Frame) {
        wide_ = distant_ = 0.7 * std::numbers::sqrt2 * plan_.girderRadius;
    }

    if (auto early = ConnectTwo()) {
        return std::move(*early);
    }

    if (auto early = ConnectInChain()) {
        return std::move(*early);
    }

    return ConnectAtHub();
}

std::string Planning::FindTerminals() {
    std::vector<Vec3> middles;
    for (const auto& face : faces_) {
        const auto middle = MiddleOf(face);
        if (!middle) {
            return middle.error;
        }
        middles.push_back(middle.value);
    }
    for (std::size_t i = 0; i < faces_.size(); ++i) {
        Vec3 towards{};
        for (std::size_t j = 0; j < faces_.size(); ++j) {
            towards = towards + (j == i ? Vec3{} : middles[j] * (1.0 / static_cast<double>(faces_.size() - 1)));
        }
        auto terminal = MakeTerminal(faces_[i], towards);
        if (!terminal) {
            return terminal.error;
        }
        plan_.terminals.push_back(std::move(terminal.value));
    }
    return {};
}

Result<Plan> Planning::ConnectAtHub() {
    // The place with the shortest arms. The exact one serves when it is free, as it keeps symmetry.
    Vec3 exact{};
    for (const auto& s : starts_) {
        exact = exact + s * (1.0 / static_cast<double>(starts_.size()));
    }
    for (int i = 0; i < 100; ++i) {
        Vec3 sum{};
        double weights = 0.0;
        for (const auto& s : starts_) {
            const double weight = 1.0 / std::max(Length(s - exact), 1.0e-6);
            sum = sum + s * weight;
            weights += weight;
        }
        exact = sum * (1.0 / weights);
    }
    if (!std::all_of(starts_.begin(), starts_.end(), [&](const Vec3& s) { return IsClear(s, exact); })) {
        const auto place = space_->MeetingPlace(ways_);
        if (place.empty()) {
            return Out::Failure(kNoWay);
        }
        exact = place.front();
    }
    std::vector<std::vector<Vec3>> lines;
    std::vector<Vec3> into;
    for (std::size_t i = 0; i < count_; ++i) {
        auto line = WayFrom(i, exact);
        if (Length(exact - starts_[i]) < 0.5 * plan_.radius) { // The hub lies where this arm would bend. It stays straight.
            line = {(*terminals_)[i].center + (*terminals_)[i].out * Dot(exact - (*terminals_)[i].center, (*terminals_)[i].out)};
        }
        line.insert(line.begin(), (*terminals_)[i].center);
        into.push_back(Unit(line.back() - line[line.size() - 2]));
        lines.push_back(std::move(line));
    }
    SetPlane(lines);
    bool isLevel = style_ == ConnectStyle::FlatArms;
    for (const auto& line : lines) {
        for (std::size_t i = 0; i + 1 < line.size(); ++i) {
            isLevel = isLevel && std::abs(Dot(Unit(line[i + 1] - line[i]), *plan_.flat)) < 0.1;
        }
    }
    if (isLevel) { // Only the wide side counts between flat arms that lie in one plane.
        wide_ = distant_ = 1.25 * plan_.radius;
    }
    const HubSize size = SizeOfHub(into, wide_, distant_, variant_.hub);
    plan_.hubs.push_back({exact, size.radius, isLevel});
    for (std::size_t i = 0; i < count_; ++i) {
        const bool isShort = lines[i].size() == 2;
        AddArm(Trimmed(std::move(lines[i]), size.trim,
                       isShort ? 0.5 * (1.0 - (*terminals_)[i].depth / std::max((*lifts_)[i], 1.0e-9)) : 0.6),
               i, std::nullopt);
    }
    SetFlat(plan_);
    return Out::Success(std::move(plan_));
}

double Planning::RadiusAt(std::size_t i) {
    return share_ * std::min((*terminals_)[i].reach, 2.0 * least_);
}

std::string Planning::CollectObstacles() {
    // The room to look for ways in
    Vec3 low = terminals_->front().center;
    Vec3 high = low;
    const auto include = [&](const Vec3& p) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    };
    for (const auto& t : (*terminals_)) {
        for (const auto& p : t.outline) {
            include(p);
        }
    }
    std::vector<kernel::Triangles> meshes;
    for (std::size_t i = 0; i < avoid_.size(); ++i) {
        auto solid = MakeSolid(avoid_[i]);
        auto mesh = kernel::MeshFromShape(avoid_[i], 0.0);
        if (!solid || !mesh) {
            return "The bodies to avoid cannot be used";
        }
        include(solid.value.field->Low());
        include(solid.value.field->High());
        solid.value.index = i;
        plan_.obstacles.push_back(std::move(solid.value));
        meshes.push_back(std::move(mesh.value));
    }
    const double around = 0.25 * Length(high - low) + 2.0 * plan_.radius + spec_.clearance;
    space_.emplace(low - Vec3{around, around, around}, high + Vec3{around, around, around});
    for (const auto& face : faces_) {
        const TopoDS_Shape& shape = kernel::OcctShape(face.body);
        const auto known = std::find_if(plan_.bodies.begin(), plan_.bodies.end(), [&](const Solid& body) { return body.shape.IsSame(shape); });
        plan_.bodyOf.push_back(static_cast<std::size_t>(known - plan_.bodies.begin()));
        if (known != plan_.bodies.end()) {
            continue;
        }
        const auto mesh = kernel::MeshFromShape(face.body, 0.0);
        auto solid = MakeSolid(face.body);
        if (!mesh || !solid) {
            return mesh ? solid.error : mesh.error;
        }
        space_->Block(mesh.value, 0.9 * plan_.radius);
        plan_.bodies.push_back(std::move(solid.value));
    }
    for (const auto& t : (*terminals_)) {
        space_->Open(t.center, t.center + t.out * (t.depth + plan_.radius + 2.0 * space_->Side()), std::max(plan_.radius, 1.2 * space_->Side()));
    }
    withoutObstacles_ = space_;
    for (const auto& mesh : meshes) { // A way through the middles of free cubes can be half a cube nearer.
        space_->Block(mesh, spec_.clearance + widest_ * plan_.radius + 0.5 * space_->Side());
    }
    /// True when the middle line of an arm keeps the distance to the bodies to avoid at a place. The cubes are
    /// too coarse to tell: they take straight lines for blocked that only come near.
    needed_ = spec_.clearance + widest_ * plan_.radius;
    return {};
}

bool Planning::KeepsAway(const Vec3& p) {
    return std::none_of(plan_.obstacles.begin(), plan_.obstacles.end(), [&](const Solid& body) {
        return body.field->NearestTo(p, needed_).distance < needed_ || body.field->Winding(p) > 0.5;
    });
}

bool Planning::IsClear(const Vec3& from, const Vec3& to) {
    if (space_->IsFree(from, to)) {
        return true;
    }
    if (!withoutObstacles_->IsFree(from, to)) {
        return false;
    }
    const int steps = static_cast<int>(Length(to - from) / (0.25 * space_->Side())) + 1;
    for (int i = 0; i <= steps; ++i) {
        if (!KeepsAway(from + (to - from) * (static_cast<double>(i) / steps))) {
            return false;
        }
    }
    return true;
}

std::string Planning::PlaceArms() {
    for (const auto& t : (*terminals_)) {
        double nearest = FreeSpace::kFar;
        for (const auto& other : (*terminals_)) {
            if (&other != &t) {
                nearest = std::min(nearest, Length(other.center - t.center));
            }
        }
        const double shortest = t.depth + plan_.radius + space_->Side();
        double lift = std::max(shortest, std::min(t.depth + 1.1 * t.reach, 0.38 * nearest));
        while (lift > shortest && !IsClear(t.center + t.out * shortest, t.center + t.out * lift)) {
            lift = std::max(shortest, 0.8 * lift);
        }
        if (!IsClear(t.center + t.out * lift, t.center + t.out * lift)) {
            return "There is no room in front of one of the faces. Enter a smaller distance or less material";
        }
        starts_.push_back(t.center + t.out * lift);
        lifts_->push_back(lift);
    }
    return {};
}

void Planning::SetPlane(const std::vector<std::vector<Vec3>>& lines) {
    std::vector<Vec3> spread;
    for (const auto& t : (*terminals_)) {
        spread.push_back(t.center);
    }
    for (const auto& line : lines) {
        spread.insert(spread.end(), line.begin(), line.end());
    }
    plan_.flat = ThinDirection(spread, terminals_->front().xDir);
}

std::vector<kernel::Vec3> Planning::WayFrom(std::size_t a, const Vec3& to) {
    if (IsClear(starts_[a], to)) {
        return std::vector<Vec3>{starts_[a], to};
    }
    const auto all = Reversed(space_->WayTo(ways_[a], starts_[a], to));
    std::vector<Vec3> line{all.front()};
    for (std::size_t from = 0; from + 1 < all.size();) {
        std::size_t next = all.size() - 1;
        while (next > from + 1 && !IsClear(all[from], all[next])) {
            --next;
        }
        line.push_back(all[next]);
        from = next;
    }
    return line;
}

Planning::Bent Planning::CourseOf(const std::vector<Vec3>& corners, const Terminal* from, const Terminal* to, double liftFrom, double liftTo) {
    const std::size_t last = corners.size() - 1;
    const auto length = [&](std::size_t i) { return Length(corners[i + 1] - corners[i]); };
    const auto kept = [&](const Terminal* t, double all) { return t ? t->depth + 0.35 * std::max(all - t->depth, 0.0) : 0.2 * all; };
    Bent bent;
    Course& course = bent.course;
    for (double bend = variant_.bend;; bend *= 0.75) {
        std::vector<double> cuts(corners.size(), 0.0);
        for (std::size_t i = 1; i < last; ++i) {
            const double before = i == 1 ? length(0) - kept(from, length(0)) : 0.5 * length(i - 1);
            const double after = i + 1 == last ? length(i) - kept(to, length(i)) : 0.5 * length(i);
            cuts[i] = bend * std::max(0.0, std::min(before, after));
        }
        course = MakeCourse(corners, cuts);
        bool isFree = true;
        for (std::size_t i = 0; i < course.points.size(); ++i) {
            const double at = course.lengths[i];
            isFree = isFree && ((from && at < liftFrom) || (to && at > course.Total() - liftTo) || KeepsAway(course.points[i]));
        }
        if (isFree || bend < 0.7 * variant_.bend) {
            const auto radiusOf = [&](std::size_t i) {
                const double angle = std::acos(std::clamp(Dot(Unit(corners[i] - corners[i - 1]), Unit(corners[i + 1] - corners[i])), -1.0, 1.0));
                return angle < 1.0e-3 ? 1.0e100 : cuts[i] / std::tan(0.5 * angle);
            };
            if (last >= 2) {
                bent.startStraight = length(0) - cuts[1];
                bent.startBend = radiusOf(1);
                bent.endStraight = length(last - 1) - cuts[last - 1];
                bent.endBend = radiusOf(last - 1);
            } else {
                bent.startStraight = bent.endStraight = length(0);
            }
            return bent;
        }
    }
}

void Planning::AddArm(std::vector<Vec3> corners, std::optional<std::size_t> from, std::optional<std::size_t> to) {
    if (!from && to) { // A foot comes first.
        std::reverse(corners.begin(), corners.end());
        std::swap(from, to);
    }
    Arm arm;
    arm.start = from ? &(*terminals_)[*from] : nullptr;
    arm.end = to ? &(*terminals_)[*to] : nullptr;
    arm.startRadius = from ? RadiusAt(*from) : plan_.radius;
    arm.endRadius = to ? RadiusAt(*to) : plan_.radius;
    arm.startLift = from ? (*lifts_)[*from] : 0.0;
    arm.endLift = to ? (*lifts_)[*to] : 0.0;
    auto bent = CourseOf(corners, arm.start, arm.end, arm.startLift, arm.endLift);
    arm.course = std::move(bent.course);
    arm.startStraight = bent.startStraight;
    arm.endStraight = bent.endStraight;
    arm.startBend = bent.startBend;
    arm.endBend = bent.endBend;
    plan_.arms.push_back(std::move(arm));
}

std::vector<kernel::Vec3> Planning::Trimmed(std::vector<Vec3> corners, double trim, double most) {
    const Vec3& end = corners.back();
    const Vec3& before = corners[corners.size() - 2];
    const double length = Length(end - before);
    corners.back() = end - Unit(end - before) * std::min(trim, most * length);
    return corners;
}

std::optional<Result<Plan>> Planning::ConnectTwo() {
    if (count_ == 2) {
        std::vector<Vec3> corners = WayFrom(0, starts_[1]);
        if (space_->LengthTo(ways_[0], starts_[1]) == FreeSpace::kFar && !IsClear(starts_[0], starts_[1])) {
            return Out::Failure(kNoWay);
        }
        corners.insert(corners.begin(), (*terminals_)[0].center);
        corners.push_back((*terminals_)[1].center);
        SetPlane({corners});
        AddArm(std::move(corners), 0, 1);
        SetFlat(plan_);
        return Out::Success(std::move(plan_));
    }
    return std::nullopt;
}

std::optional<Result<Plan>> Planning::ConnectInChain() {
    if (style_ == ConnectStyle::Chain) {
        // The shortest ways that reach all faces. A face with more than one way gets a hub in front of it.
        std::vector<std::pair<std::size_t, std::size_t>> links;
        std::set<std::size_t> reached{0};
        while (reached.size() < count_) {
            double shortest = FreeSpace::kFar;
            std::pair<std::size_t, std::size_t> pair{};
            for (const auto i : reached) {
                for (std::size_t j = 0; j < count_; ++j) {
                    if (!reached.contains(j) && space_->LengthTo(ways_[i], starts_[j]) < shortest) {
                        shortest = space_->LengthTo(ways_[i], starts_[j]);
                        pair = {i, j};
                    }
                }
            }
            if (shortest == FreeSpace::kFar) {
                return Out::Failure(kNoWay);
            }
            links.push_back(pair);
            reached.insert(pair.second);
        }
        std::vector<std::vector<Vec3>> lines;
        std::vector<std::vector<Vec3>> into(count_); // The directions of the arms at each hub
        for (const auto& link : links) {
            lines.push_back(WayFrom(link.first, starts_[link.second]));
            const auto& line = lines.back();
            into[link.first].push_back(Unit(line.front() - line[1]));
            into[link.second].push_back(Unit(line.back() - line[line.size() - 2]));
        }
        SetPlane(lines);
        std::vector<double> trims(count_, 0.0);
        std::vector<char> hasHub(count_, 0);
        for (std::size_t i = 0; i < count_; ++i) {
            if (into[i].size() < 2) {
                continue;
            }
            into[i].push_back((*terminals_)[i].out);
            const HubSize size = SizeOfHub(into[i], wide_, distant_, variant_.hub);
            hasHub[i] = 1;
            trims[i] = size.trim;
            plan_.hubs.push_back({starts_[i], size.radius, false});
            AddArm(Trimmed({(*terminals_)[i].center, starts_[i]}, size.trim, 0.5 * (1.0 - (*terminals_)[i].depth / (*lifts_)[i])), i, std::nullopt);
        }
        for (std::size_t k = 0; k < links.size(); ++k) {
            const std::size_t a = links[k].first;
            const std::size_t b = links[k].second;
            auto line = lines[k];
            if (hasHub[b] != 0) {
                line = Trimmed(std::move(line), trims[b], 0.4);
            } else {
                line.push_back((*terminals_)[b].center);
            }
            std::reverse(line.begin(), line.end());
            if (hasHub[a] != 0) {
                line = Trimmed(std::move(line), trims[a], 0.4);
            } else {
                line.push_back((*terminals_)[a].center);
            }
            // The line now runs from `b` to `a`.
            AddArm(std::move(line), hasHub[b] != 0 ? std::nullopt : std::optional<std::size_t>(b),
                   hasHub[a] != 0 ? std::nullopt : std::optional<std::size_t>(a));
        }
        SetFlat(plan_);
        return Out::Success(std::move(plan_));
    }
    return std::nullopt;
}

} // namespace

Result<Plan> MakePlan(const std::vector<FaceToConnect>& faces, const std::vector<Shape>& avoid, const ConnectSpec& spec, const Variant& variant) {
    return Planning(faces, avoid, spec, variant).Run();
}

} // namespace spark3d::connect::connecting
