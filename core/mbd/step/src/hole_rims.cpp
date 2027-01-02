#include "hole_rims.hpp"

#include "spark3d/mbd/hole_callout.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>

#include <algorithm>
#include <cmath>
#include <optional>

namespace spark3d::mbd {

namespace {

constexpr double kNear = 2.0e-3;

/// A hole along its axis. All places are measured from the point of its narrowest wall.
class AlongHole {
public:
    AlongHole(const Reference& wall, const PartFeatures& part)
        : part_(part), wall_(wall), hole_(part.HoleAt(wall)), own_(part.Find(wall)) {
        for (const auto& face : hole_ != nullptr && own_ != nullptr ? FacesOfHole(wall, part) : std::vector<Reference>{}) {
            const auto& feature = *part.Find(face);
            if (feature.outline.empty()) {
                continue;
            }
            const auto [low, high] = std::minmax_element(feature.outline.begin(), feature.outline.end(), [&](const Vec3& a, const Vec3& b) { return At(a) < At(b); });
            faces_.push_back({face, At(*low), At(*high), feature.shape == Feature::Shape::Plane});
            if (SameRoundFeature(feature, *own_)) {
                wallLow_ = std::min(wallLow_.value_or(At(*low)), At(*low));
                wallHigh_ = std::max(wallHigh_.value_or(At(*high)), At(*high));
            }
        }
    }

    [[nodiscard]] HoleSpan Depth() const {
        if (!hole_ || !(hole_->depth > 0.0) || !wallLow_) {
            return {};
        }
        for (const auto& [mouth, end] : {std::pair{Lowest(), *wallHigh_}, std::pair{Highest(), *wallLow_}}) {
            if (std::abs(std::abs(mouth - end) - hole_->depth) < kNear && FloorsAt(mouth).empty()) {
                const auto floors = FloorsAt(end);
                return Whole(StartAt(mouth), floors.empty() ? RimsAt(end) : floors);
            }
        }
        return {};
    }

    [[nodiscard]] HoleSpan BoreDepth() const {
        if (!hole_ || !(hole_->boreDepth > 0.0) || faces_.empty()) {
            return {};
        }
        for (const auto& [mouth, step] : {std::pair{Lowest(), Lowest() + hole_->boreDepth}, std::pair{Highest(), Highest() - hole_->boreDepth}}) {
            if (const auto floors = FloorsAt(step); !floors.empty() && FloorsAt(mouth).empty()) {
                return Whole(StartAt(mouth), floors);
            }
        }
        return {};
    }

    [[nodiscard]] std::vector<kernel::Shape> SinkRim() const {
        if (!hole_ || !(hole_->sinkDiameter > 0.0) || faces_.empty()) {
            return {};
        }
        for (const double mouth : {Lowest(), Highest()}) {
            if (auto rims = RimsAt(mouth, 0.5 * hole_->sinkDiameter); !rims.empty()) {
                return rims;
            }
        }
        return {};
    }

private:
    struct Face {
        Reference face;
        double low = 0.0;
        double high = 0.0;
        bool isFlat = false;
    };

    static HoleSpan Whole(std::vector<kernel::Shape> from, std::vector<kernel::Shape> to) {
        return from.empty() || to.empty() ? HoleSpan{} : HoleSpan{std::move(from), std::move(to)};
    }

    [[nodiscard]] double At(const Vec3& p) const {
        const auto& o = own_->point;
        const auto& d = own_->direction;
        return (p.x - o.x) * d.x + (p.y - o.y) * d.y + (p.z - o.z) * d.z;
    }
    [[nodiscard]] double Lowest() const {
        return std::min_element(faces_.begin(), faces_.end(), [](const auto& a, const auto& b) { return a.low < b.low; })->low;
    }
    [[nodiscard]] double Highest() const {
        return std::max_element(faces_.begin(), faces_.end(), [](const auto& a, const auto& b) { return a.high < b.high; })->high;
    }

    /// The flat faces inside of the hole
    [[nodiscard]] std::vector<kernel::Shape> FloorsAt(double place) const {
        std::vector<kernel::Shape> out;
        for (const auto& each : faces_) {
            if (each.isFlat && std::abs(each.low - place) < kNear && std::abs(each.high - place) < kNear) {
                out.push_back(part_.ShapeOf(each.face));
            }
        }
        return out;
    }

    /// The whole circles of the round faces. An edge on a slanted or round face is none.
    [[nodiscard]] std::vector<kernel::Shape> RimsAt(double place, std::optional<double> radius = std::nullopt) const {
        std::vector<kernel::Shape> out;
        for (const auto& each : faces_) {
            for (TopExp_Explorer edges(kernel::OcctShape(part_.ShapeOf(each.face)), TopAbs_EDGE); !each.isFlat && edges.More(); edges.Next()) {
                const auto& edge = TopoDS::Edge(edges.Current());
                if (BRep_Tool::Degenerated(edge)) {
                    continue;
                }
                const BRepAdaptor_Curve curve(edge);
                if (curve.GetType() != GeomAbs_Circle) {
                    continue;
                }
                const auto center = curve.Circle().Location();
                if (std::abs(At({center.X(), center.Y(), center.Z()}) - place) < kNear && (!radius || std::abs(curve.Circle().Radius() - *radius) < kNear)) {
                    AddItems(out, {kernel::FromOcctShape(edge)});
                }
            }
        }
        return out;
    }

    [[nodiscard]] std::vector<kernel::Shape> StartAt(double place) const {
        const auto rims = RimsAt(place);
        for (const auto& face : rims.empty() ? std::vector<Reference>{} : part_.Faces()) {
            const auto* feature = face.body == wall_.body ? part_.Find(face) : nullptr;
            if (!feature || feature->shape != Feature::Shape::Plane || std::abs(At(feature->point) - place) > kNear) {
                continue;
            }
            auto shape = part_.ShapeOf(face);
            for (TopExp_Explorer edges(kernel::OcctShape(shape), TopAbs_EDGE); edges.More(); edges.Next()) {
                if (edges.Current().IsSame(kernel::OcctShape(rims.front()))) {
                    return {std::move(shape)};
                }
            }
        }
        return rims;
    }

    const PartFeatures& part_;
    const Reference& wall_;
    const drawing::Hole* hole_;
    const Feature* own_;
    std::vector<Face> faces_;
    std::optional<double> wallLow_;
    std::optional<double> wallHigh_;
};

} // namespace

HoleSpan DepthOfHole(const Reference& wall, const PartFeatures& part) { return AlongHole(wall, part).Depth(); }
HoleSpan DepthOfBore(const Reference& wall, const PartFeatures& part) { return AlongHole(wall, part).BoreDepth(); }
std::vector<kernel::Shape> RimOfSink(const Reference& wall, const PartFeatures& part) { return AlongHole(wall, part).SinkRim(); }

void AddItems(std::vector<kernel::Shape>& to, const std::vector<kernel::Shape>& more) {
    for (const auto& item : more) {
        if (std::none_of(to.begin(), to.end(), [&](const auto& known) { return kernel::OcctShape(known).IsSame(kernel::OcctShape(item)); })) {
            to.push_back(item);
        }
    }
}

} // namespace spark3d::mbd
