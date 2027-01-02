#include "spark3d/mbd/control_check.hpp"

#include "spark3d/mbd/hole_callout.hpp"

#include "spark3d/mbd/checks.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace spark3d::mbd {

namespace {

using drawing::Characteristic;
using drawing::GeometricTolerance;
using Shape = Feature::Shape;

/// What is known about a face, or about all faces of one hole
struct Known {
    std::vector<Reference> faces;
    const Feature* feature = nullptr;
    bool isWritten = false;  // Anything at all is about it
    bool isDatum = false;
    bool hasSize = false;    // A diameter or radius
    bool hasForm = false;    // Form, direction, or both
    bool isPlaced = false;   // By a tolerance with datums
    bool isProfiled = false; // By a profile with datums, which also holds size and form
    std::vector<std::pair<std::size_t, Vec3>> links{}; // Faces at a toleranced distance or angle, and along which way
    bool isHeld = false;
    std::optional<std::size_t> hole{}; // The narrowest wall of the hole whose callout gives the size of this step
};

class ControlCheck {
public:
    ControlCheck(const AnnotationSet& set, const PartFeatures& part)
        : set_(set), part_(part) {}

    std::vector<FaceControl> Run() {
        Gather();
        for (const auto& item : set_.items) {
            if (const auto* size = std::get_if<Size>(&item.content)) {
                TakeSize(OnEqualHoles(item, part_), *size);
            } else if (const auto* sign = std::get_if<drawing::Sign>(&item.content)) {
                TakeSign(item, *sign);
            }
        }
        Spread();
        std::vector<FaceControl> out;
        for (const auto& face : part_.Faces()) {
            if (const auto at = at_.find(face); at != at_.end()) {
                out.push_back(Judge(face, all_[at->second]));
            }
        }
        return out;
    }

private:
    static double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

    void Gather() {
        for (const auto& face : part_.Faces()) {
            const auto* feature = part_.Find(face);
            if (!feature) {
                continue;
            }
            const auto same = std::find_if(all_.begin(), all_.end(), [&](const Known& one) {
                return one.feature->shape == Shape::Cylinder && one.faces.front().body == face.body && one.feature->inside == feature->inside &&
                       SameRoundFeature(*one.feature, *feature) && part_.AreOnOnePiece(one.faces.front(), face);
            });
            if (feature->shape == Shape::Cylinder && same != all_.end()) {
                same->faces.push_back(face);
                at_[face] = static_cast<std::size_t>(same - all_.begin());
            } else {
                at_[face] = all_.size();
                all_.push_back({{face}, feature});
            }
        }
    }

    /// The faces that an annotation is about, with the other equal ones
    std::vector<std::size_t> Of(const Annotation& item) const {
        std::vector<std::size_t> out;
        const auto add = [&](const Reference& on) {
            if (const auto at = at_.find(on); at != at_.end()) {
                out.push_back(at->second);
            }
        };
        std::for_each(item.on.begin(), item.on.end(), add);
        std::for_each(item.also.begin(), item.also.end(), add);
        return out;
    }

    void TakeSize(const Annotation& item, const Size& size) {
        const auto of = Of(item);
        const auto nominal = Nominal(item, part_);
        if (size.tolerance == SizeTolerance::Reference || of.empty() || !nominal) {
            return;
        }
        const bool isHeld = size.tolerance != SizeTolerance::Exact && LimitsOf(size, *nominal, set_, part_.Unit());
        for (const auto i : of) {
            all_[i].isWritten = true;
            all_[i].hasSize = all_[i].hasSize || (isHeld && (size.kind == SizeKind::Diameter || size.kind == SizeKind::Radius));
        }
        for (const auto* walls : {&item.on, &item.also}) {
            for (const auto& wall : WholeHoleOf(item, part_) ? *walls : std::vector<Reference>{}) {
                TakeHole(wall);
            }
        }
        if (isHeld && (size.kind == SizeKind::Distance || size.kind == SizeKind::Angle) && item.on.size() == 2 && of.size() >= 2 && of[0] != of[1]) {
            const auto way = WayOf(all_[of[0]], all_[of[1]]);
            all_[of[0]].links.emplace_back(of[1], way);
            all_[of[1]].links.emplace_back(of[0], way);
        }
    }

    /// The note gives the sizes of all steps. They lie where the hole does, and their depths count from the face that it starts in.
    void TakeHole(const Reference& wall) {
        const auto hole = at_.at(wall);
        const bool isHeld = LimitsOf(Size{}, 1.0, set_, part_.Unit()).has_value();
        for (const auto& face : FacesOfHole(wall, part_)) {
            const auto i = at_.at(face);
            all_[i].isWritten = true;
            if (i != hole) {
                all_[i].hasSize = all_[i].hasSize || isHeld;
                all_[i].hole = isHeld ? std::optional(hole) : all_[i].hole;
            }
        }
    }

    /// Along which a distance between them is measured
    static Vec3 WayOf(const Known& a, const Known& b) {
        for (const auto* one : {a.feature, b.feature}) {
            if (one->shape == Shape::Plane) {
                return one->direction;
            }
        }
        const Vec3 between{b.feature->point.x - a.feature->point.x, b.feature->point.y - a.feature->point.y, b.feature->point.z - a.feature->point.z};
        const double along = Dot(between, a.feature->direction);
        const Vec3 square{between.x - along * a.feature->direction.x, between.y - along * a.feature->direction.y, between.z - along * a.feature->direction.z};
        const double length = std::sqrt(Dot(square, square));
        return length > 0.0 ? Vec3{square.x / length, square.y / length, square.z / length} : a.feature->direction;
    }

    void TakeSign(const Annotation& item, const drawing::Sign& sign) {
        const auto of = Of(item);
        if (std::holds_alternative<drawing::Datum>(sign)) {
            for (const auto i : of) {
                all_[i].isWritten = all_[i].isDatum = true;
            }
            return;
        }
        const auto* tolerance = std::get_if<GeometricTolerance>(&sign);
        if (!tolerance || !ToleranceValue(tolerance->value, part_.Unit())) {
            return;
        }
        const bool isProfile = tolerance->characteristic == Characteristic::SurfaceProfile;
        if (isProfile && tolerance->reach == drawing::ToleranceReach::AllOver) {
            for (auto& one : all_) { // Its datums place the faces. Without any, it still holds them to each other.
                one.isWritten = one.isProfiled = true;
            }
            return;
        }
        for (const auto i : tolerance->reach == drawing::ToleranceReach::AllAround ? Around(of) : of) {
            auto& one = all_[i];
            one.isWritten = one.hasForm = true;
            one.isProfiled = one.isProfiled || (isProfile && !tolerance->datums.empty());
            one.isPlaced = one.isPlaced || (!tolerance->datums.empty() && Places(tolerance->characteristic));
        }
    }

    static bool Places(Characteristic what) {
        return what == Characteristic::Position || what == Characteristic::Concentricity || what == Characteristic::Symmetry || what == Characteristic::Runout ||
               what == Characteristic::TotalRunout;
    }

    /// The walls that stand on the outline of a face, for a profile that goes all around
    std::vector<std::size_t> Around(const std::vector<std::size_t>& of) const {
        std::set<std::size_t> out(of.begin(), of.end());
        for (const auto start : of) {
            const auto& face = all_[start];
            for (std::size_t i = 0; i < all_.size(); ++i) {
                constexpr double kTouching = 1.0e-3;
                const auto& other = all_[i];
                const auto touches = std::count_if(face.feature->outline.begin(), face.feature->outline.end(), [&](const Vec3& p) {
                    const Vec3 near = part_.Nearest(other.faces.front(), p);
                    return std::hypot(near.x - p.x, near.y - p.y, near.z - p.z) < kTouching;
                });
                if (touches > 1 && other.faces.front().body == face.faces.front().body) {
                    out.insert(i);
                }
            }
        }
        return {out.begin(), out.end()};
    }

    /// From the datums along the sizes
    void Spread() {
        const auto start = [](const Known& one) { return one.isDatum || one.isProfiled; };
        if (std::none_of(all_.begin(), all_.end(), start)) {
            const auto most = std::max_element(all_.begin(), all_.end(), [](const auto& a, const auto& b) { return a.links.size() < b.links.size(); });
            if (most != all_.end() && !most->links.empty()) {
                most->isDatum = true;
            }
        }
        for (auto& one : all_) {
            one.isHeld = start(one) || one.isPlaced;
        }
        for (bool again = true; again;) {
            again = false;
            for (auto& one : all_) {
                if (!one.isHeld && ((one.hole && all_[*one.hole].isHeld) || IsHeldBySizes(one))) {
                    one.isHeld = again = true;
                }
            }
        }
    }

    /// A flat face needs one distance. An axis needs two that are not along each other.
    bool IsHeldBySizes(const Known& one) const {
        std::vector<Vec3> ways;
        for (const auto& [to, way] : one.links) {
            const bool isNew = std::none_of(ways.begin(), ways.end(), [&, w = way](const Vec3& old) { return std::abs(Dot(old, w)) > 0.999; });
            if (all_[to].isHeld && isNew) {
                ways.push_back(way);
            }
        }
        return ways.size() >= (one.feature->HasAxis() ? 2U : 1U);
    }

    [[nodiscard]] static FaceControl Judge(const Reference& face, const Known& one) {
        FaceControl out{face, Control::Open, {}};
        if (one.isProfiled) {
            out.control = Control::Fully;
            return out;
        }
        if (one.hole && one.isHeld) {
            out.control = Control::Fully;
            return out;
        }
        const auto shape = one.feature->shape;
        // A rounding follows the faces beside it, so its radius says all.
        const bool isRounding = shape == Shape::Torus || (shape == Shape::Cylinder && one.feature->sweep < 3.2 && one.links.empty() && !one.isPlaced);
        const bool needsSize = one.feature->IsRound();
        const bool hasSize = !needsSize || one.hasSize;
        const bool hasPlace = one.isHeld || (isRounding && one.hasSize);
        if (shape == Shape::Other || shape == Shape::Cone) {
            out.missing = "It needs a profile of a surface.";
        } else if (!hasSize && !hasPlace) {
            out.missing = "Its size and its place are missing.";
        } else if (!hasSize) {
            out.missing = "Its size is missing.";
        } else if (!hasPlace) {
            out.missing = shape == Shape::Plane ? "Nothing says where it is, seen from a datum." : "Its place is missing, such as a position with datums.";
        } else {
            out.control = Control::Fully;
            return out;
        }
        out.control = one.isWritten ? Control::Partly : Control::Open;
        return out;
    }

    const AnnotationSet& set_;
    const PartFeatures& part_;
    std::vector<Known> all_;
    std::map<Reference, std::size_t> at_;
};

} // namespace

std::vector<FaceControl> CheckControl(const AnnotationSet& set, const PartFeatures& part) { return ControlCheck(set, part).Run(); }

} // namespace spark3d::mbd
