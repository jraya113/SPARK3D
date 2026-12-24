#include "spark3d/document/scan_solid.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/meshedit/distance_field.hpp"
#include "surface_operations.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::document {

using kernel::Shape;
using kernel::Vec3;

namespace {

constexpr double kClosed = 0.005;      // A solid with less than this share open is good. Rounded edges alone leave about 0.003.
constexpr double kMostOpen = 0.1;      // With more than this it would not be the part any more.
constexpr double kSlowSeconds = 20.0;  // After a try that took this long, no further one is made.

double SizeOf(const Vec3& low, const Vec3& high) { return std::hypot(high.x - low.x, high.y - low.y, high.z - low.z); }

bool IsStopped(const std::atomic<bool>* stop) { return stop && *stop; }

double VolumeOf(const kernel::Triangles& mesh, const Vec3& from) {
    double sum = 0.0;
    for (const auto& corner : mesh.corners) {
        const auto at = [&](std::size_t i) {
            const Vec3& p = mesh.points[static_cast<std::size_t>(corner[i])];
            return Vec3{p.x - from.x, p.y - from.y, p.z - from.z};
        };
        const Vec3 a = at(0), b = at(1), c = at(2);
        sum += (a.x * (b.y * c.z - b.z * c.y) + a.y * (b.z * c.x - b.x * c.z) + a.z * (b.x * c.y - b.y * c.x)) / 6.0;
    }
    return sum;
}

class ScanSpace {
public:
    explicit ScanSpace(const kernel::Triangles& mesh)
        : field_(mesh), size_(SizeOf(field_.Low(), field_.High())),
          volume_(VolumeOf(mesh, {0.5 * (field_.Low().x + field_.High().x), 0.5 * (field_.Low().y + field_.High().y),
                                  0.5 * (field_.Low().z + field_.High().z)})) {}

    [[nodiscard]] double Size() const { return size_; }
    [[nodiscard]] double Volume() const { return std::abs(volume_); }

    /// How much of a closed space is inside the scan, from 0 to 1.
    [[nodiscard]] double ShareInside(const Shape& space) const {
        const auto mesh = kernel::MeshFromShape(space, 1.0e-3 * size_);
        if (!mesh) {
            return 0.0;
        }
        const meshedit::DistanceField own(mesh.value);
        const Vec3 low = own.Low(), high = own.High();
        constexpr int kEnough = 30;
        int inside = 0, all = 0;
        for (const int n : {8, 16, 32}) {
            inside = all = 0;
            const auto at = [n](double from, double to, int i) { return from + (to - from) * (i + 0.5) / n; };
            for (int i = 0; i < n * n * n; ++i) {
                const Vec3 p{at(low.x, high.x, i % n), at(low.y, high.y, i / n % n), at(low.z, high.z, i / (n * n))};
                if (own.Winding(p) > 0.5) {
                    ++all;
                    inside += std::abs(field_.Winding(p)) > 0.5 ? 1 : 0; // Below 0 when the triangles are inside out
                }
            }
            if (all >= kEnough) {
                break;
            }
        }
        return all > 0 ? static_cast<double>(inside) / all : 0.0;
    }

    [[nodiscard]] kernel::Result<kernel::Joined> Join(const std::vector<Shape>& surfaces, const kernel::JoinSpec& spec,
                                                      const std::atomic<bool>* stop) const {
        return kernel::JoinSurfaces(surfaces, spec, [this](const Shape& space) { return ShareInside(space); }, stop);
    }

private:
    meshedit::DistanceField field_;
    double size_ = 0.0, volume_ = 0.0;
};

/// One body of a surface, and the step that made it
struct Item {
    std::string bodyId;
    std::string featureId; // Only of an exact surface that nothing has changed since
    Shape shape;           // As it is in the document
    Shape own;             // Without the part that it was extended by
    double width = 0.0;
};

kernel::Result<std::vector<Item>> ItemsOf(const ICommandSession& session, const std::vector<std::string>& bodyIds) {
    using Out = kernel::Result<std::vector<Item>>;
    const auto features = session.ListFeatures();
    std::vector<Item> items;
    for (const auto& id : bodyIds) {
        const auto shape = session.GetBodyShape(id);
        if (!shape) {
            return Out::Failure(shape.error);
        }
        Item item{id, {}, shape.value, shape.value, 0.0};
        const FeatureNode* maker = nullptr;
        bool isChanged = false;
        for (const auto& f : features) {
            maker = f.outputBodyId == id && f.type == FeatureType::FittedSurface ? &f : maker;
            isChanged = isChanged || f.targetBodyId == id || f.toolBodyId == id || std::find(f.toolBodyIds.begin(), f.toolBodyIds.end(), id) != f.toolBodyIds.end();
        }
        if (maker && !isChanged) {
            item.featureId = maker->id;
            auto plain = *maker;
            plain.parameters[param::kExtendBy] = 0.0;
            if (const auto made = ShapeOfFitted(plain)) {
                item.own = made.value;
            }
        }
        const auto area = kernel::KernelAdapter::ComputeSurfaceArea(item.own);
        const auto box = kernel::KernelAdapter::ComputeBoundingBox(item.own);
        if (area && box) {
            item.width = area.value / std::max(SizeOf(box.value.min, box.value.max), 1.0e-9);
        }
        items.push_back(std::move(item));
    }
    return Out::Success(std::move(items));
}

std::vector<Shape> OwnShapes(const std::vector<Item>& items) {
    std::vector<Shape> shapes;
    for (const auto& item : items) {
        shapes.push_back(item.own);
    }
    return shapes;
}

/// Edges that differ only by the error of the scan get one radius.
double RadiusFor(const std::vector<double>& radii, double tolerance, const std::vector<double>& steps) {
    double sum = 0.0;
    for (const double radius : radii) {
        sum += radius;
    }
    const double mean = sum / static_cast<double>(radii.size());
    if (radii.front() - radii.back() < 1.0e-6) {
        return radii.front();
    }
    for (const double step : steps) {
        const double round = step > 0.0 ? std::round(mean / step) * step : 0.0;
        if (round > 0.0 && std::abs(round - mean) <= std::max(0.02 * mean, 0.5 * tolerance)) {
            return round;
        }
    }
    return mean;
}

class EdgeRounder {
public:
    EdgeRounder(ICommandSession& session, std::string bodyId, std::vector<Shape> surfaces, double tolerance)
        : session_(session), bodyId_(std::move(bodyId)), surfaces_(std::move(surfaces)), tolerance_(tolerance) {}

    /// Rounds the edges together, or one after the other when that fails. Returns those that were made.
    std::vector<kernel::Rounding> Round(const std::vector<kernel::Rounding>& group, double radius) {
        if (Add(group, radius)) {
            return group;
        }
        std::vector<kernel::Rounding> made;
        for (const auto& one : group) {
            if (group.size() > 1 && Add({one}, radius)) {
                made.push_back(one);
            }
        }
        return made;
    }

private:
    bool Add(const std::vector<kernel::Rounding>& group, double radius) {
        const auto solid = session_.GetBodyShape(bodyId_);
        if (!solid) {
            return false;
        }
        std::set<int> edges;
        for (const auto& rounding : group) {
            const auto found = kernel::EdgesOfRounding(solid.value, surfaces_, rounding, tolerance_);
            if (!found || found.value.empty()) {
                return false;
            }
            edges.insert(found.value.begin(), found.value.end());
        }
        FeatureNode fillet;
        fillet.type = FeatureType::Fillet;
        fillet.name = "Fillet";
        fillet.targetBodyId = bodyId_;
        fillet.parameters[param::kRadius] = radius;
        for (const auto& edge : session_.ListEdges(bodyId_)) {
            if (edges.contains(edge.currentIndex)) {
                fillet.targetEdgeIds.push_back(edge.id);
            }
        }
        return fillet.targetEdgeIds.size() == edges.size() && session_.AddFeature(fillet).ok;
    }

    ICommandSession& session_;
    std::string bodyId_;
    std::vector<Shape> surfaces_;
    double tolerance_;
};

} // namespace

kernel::Result<kernel::Joined> JoinAroundScan(const std::vector<Shape>& surfaces, const kernel::Triangles& scan,
                                              const kernel::JoinSpec& spec, const std::atomic<bool>* stop) {
    if (scan.corners.empty()) {
        return kernel::Result<kernel::Joined>::Failure("The scan has to be a mesh");
    }
    return ScanSpace(scan).Join(surfaces, spec, stop);
}

kernel::Result<ScanSolid> MakeScanSolid(ICommandSession& session, const ScanSolidRequest& request, const std::atomic<bool>* stop) {
    using Out = kernel::Result<ScanSolid>;
    const auto scanBody = session.GetBodyShape(request.scanBodyId);
    if (!scanBody || !kernel::IsMesh(scanBody.value)) {
        return Out::Failure(scanBody ? "The scan has to be a mesh" : scanBody.error);
    }
    const auto items = ItemsOf(session, request.surfaceBodyIds);
    if (!items) {
        return Out::Failure(items.error);
    }
    const ScanSpace space(kernel::TrianglesOf(scanBody.value));
    if (!(space.Volume() > 0.0)) {
        return Out::Failure("The scan encloses no volume");
    }

    std::vector<kernel::Rounding> roundings;
    if (request.roundings) {
        if (auto found = kernel::FindRoundings(OwnShapes(items.value), request.tolerance)) {
            roundings = std::move(found.value);
        }
        std::erase_if(roundings, [&](const auto& r) { return items.value[static_cast<std::size_t>(r.surface)].featureId.empty(); });
    }
    std::set<int> isRounding;
    for (const auto& rounding : roundings) {
        isRounding.insert(rounding.surface);
    }

    // Surfaces have to cross to close a solid, but far ones cut the space into many narrow parts.
    struct Try {
        double extend, narrowest; // As shares of the size of the scan
    };
    struct Best {
        Try how{};
        double open = std::numeric_limits<double>::max();
        std::vector<std::string> used, narrow;
    } best;
    std::string problem = "Select the surfaces of the scan";
    std::set<std::pair<double, std::size_t>> done;
    for (const Try how : {Try{0.02, 0.0}, Try{0.05, 0.0}, Try{0.02, 0.01}, Try{0.05, 0.01}, Try{0.1, 0.0}, Try{0.1, 0.01}, Try{0.2, 0.01}}) {
        std::vector<Shape> shapes;
        std::vector<std::string> used, narrow;
        for (std::size_t i = 0; i < items.value.size(); ++i) {
            const auto& item = items.value[i];
            if (isRounding.contains(static_cast<int>(i))) {
                continue;
            }
            if (item.width < how.narrowest * space.Size()) {
                narrow.push_back(item.bodyId);
                continue;
            }
            shapes.push_back(item.shape);
            used.push_back(item.bodyId);
        }
        if (shapes.empty() || !done.emplace(how.extend, used.size()).second) {
            continue;
        }
        const auto started = std::chrono::steady_clock::now();
        const auto joined = space.Join(shapes, {how.extend * space.Size(), request.tolerance}, stop);
        if (IsStopped(stop)) {
            return Out::Failure("Cancelled");
        }
        if (joined) {
            const double open = (joined.value.doubtful + std::max(0.0, space.Volume() - joined.value.covered)) / space.Volume();
            if (open < best.open) {
                best = {how, open, std::move(used), std::move(narrow)};
            }
        } else {
            problem = joined.error;
        }
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - started;
        if (best.open < kClosed || took.count() > kSlowSeconds) {
            break;
        }
    }
    if (best.used.empty()) {
        return Out::Failure(problem);
    }
    if (best.open > kMostOpen) {
        return Out::Failure("The surfaces leave too much of the part open: about " +
                            std::to_string(static_cast<int>(std::lround(100.0 * std::min(1.0, best.open)))) + " % of it");
    }

    FeatureNode solid;
    solid.type = FeatureType::ScanSolid;
    solid.name = "Solid from Scan";
    solid.toolBodyId = request.scanBodyId;
    solid.toolBodyIds = best.used;
    solid.parameters = {{param::kExtendBy, best.how.extend * space.Size()}, {param::kGap, request.tolerance}};
    const auto added = session.AddFeature(solid);
    if (!added.ok || added.affectedBodyIds.empty()) {
        return Out::Failure(added.error);
    }
    ScanSolid out;
    out.scanVolume = space.Volume();
    out.open = best.open;
    out.tooNarrow = std::move(best.narrow);
    for (const auto& body : session.ListBodies()) {
        if (std::find(added.affectedBodyIds.begin(), added.affectedBodyIds.end(), body.id) != added.affectedBodyIds.end() &&
            body.id != request.scanBodyId) {
            out.bodyId = body.id;
        }
    }

    // Large ones first, because a small rounding can run around a large one, but not the other way.
    std::vector<kernel::Rounding> edges, corners;
    std::partition_copy(roundings.begin(), roundings.end(), std::back_inserter(corners), std::back_inserter(edges),
                        [](const auto& r) { return r.second < 0; });
    std::stable_sort(edges.begin(), edges.end(), [](const auto& a, const auto& b) { return a.radius > b.radius; });
    EdgeRounder rounder(session, out.bodyId, OwnShapes(items.value), request.tolerance);
    std::vector<kernel::Rounding> made;
    for (std::size_t from = 0; from < edges.size();) {
        if (IsStopped(stop)) {
            return Out::Failure("Cancelled");
        }
        std::vector<kernel::Rounding> group;
        std::vector<double> radii;
        const double largest = edges[from].radius;
        for (; from < edges.size() && largest - edges[from].radius <= std::max(0.05 * largest, request.tolerance); ++from) {
            group.push_back(edges[from]);
            radii.push_back(edges[from].radius);
        }
        const auto rounded = rounder.Round(group, RadiusFor(radii, request.tolerance, request.steps));
        made.insert(made.end(), rounded.begin(), rounded.end());
    }
    out.roundings = static_cast<int>(made.size());
    out.roundingsLeft = static_cast<int>(edges.size() - made.size());
    if (out.roundingsLeft == 0) {
        made.insert(made.end(), corners.begin(), corners.end());
    }
    for (const auto& rounding : made) { // The Fillet step holds the size now.
        static_cast<void>(session.RemoveFeature(items.value[static_cast<std::size_t>(rounding.surface)].featureId));
    }
    if (const auto volume = session.GetBodyVolume(out.bodyId)) {
        out.volume = volume.value;
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::document
