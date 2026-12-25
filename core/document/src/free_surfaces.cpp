#include "spark3d/document/free_surfaces.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/scan_regions.hpp"
#include "spark3d/kernel/free_surface.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/related_items.hpp"
#include "spark3d/scan/regions.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace spark3d::document {

using kernel::Shape;
using kernel::Vec3;

namespace {

constexpr const char* kNoTriangles = "The scan has changed. Fit the freeform surface again";

template <typename Number>
std::optional<Number> NextNumber(std::string_view& text, int base = 10) {
    Number number{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number, base);
    if (error != std::errc{}) {
        return std::nullopt;
    }
    text.remove_prefix(static_cast<std::size_t>(end - text.data()));
    text.remove_prefix(text.empty() ? 0 : 1);
    return number;
}

std::vector<scan::Neighbor> NeighborsOf(const std::vector<Shape>& shapes) {
    std::vector<scan::Neighbor> neighbors;
    for (const auto& shape : shapes) {
        const auto box = kernel::KernelAdapter::ComputeBoundingBox(shape);
        const auto face = std::make_shared<kernel::NearestOnFace>(shape);
        scan::Neighbor neighbor;
        neighbor.nearest = [face](const Vec3& place) -> std::optional<scan::Neighbor::Foot> {
            kernel::NearestOnFace::Foot foot;
            if (!face->Find(place, foot)) {
                return std::nullopt;
            }
            return scan::Neighbor::Foot{foot.point, foot.normal};
        };
        if (box) {
            neighbor.low = box.value.min;
            neighbor.high = box.value.max;
        }
        neighbors.push_back(std::move(neighbor));
    }
    return neighbors;
}

/// The last scan and the surfaces that were fitted to it.
class LastScan {
public:
    static LastScan& Get() {
        static LastScan last;
        return last;
    }
    std::mutex busy;

    /// The mesh is prepared once, which takes about a second for a large scan.
    const scan::ScanMesh& MeshOf(const Shape& shape) {
        if (!mesh_ || !kernel::IsSameShape(shape, shape_)) {
            shape_ = shape;
            triangles_ = kernel::TrianglesOf(shape);
            mesh_ = std::make_unique<scan::ScanMesh>(triangles_);
            surfaces_.clear();
        }
        return *mesh_;
    }
    [[nodiscard]] const kernel::Triangles& Triangles() const { return triangles_; }
    [[nodiscard]] const FittedFree* Find(const std::string& key) const {
        const auto found = surfaces_.find(key);
        return found == surfaces_.end() ? nullptr : &found->second;
    }
    const FittedFree& Keep(const std::string& key, FittedFree surface) {
        constexpr std::size_t kMost = 1000;
        if (surfaces_.size() >= kMost) {
            surfaces_.clear();
        }
        return surfaces_.insert_or_assign(key, std::move(surface)).first->second;
    }

private:
    Shape shape_;
    kernel::Triangles triangles_;
    std::unique_ptr<scan::ScanMesh> mesh_;
    std::map<std::string, FittedFree> surfaces_;
};

std::string KeyOf(std::string_view triangles, const std::vector<Shape>& neighbors, const scan::FreeformOptions& options) {
    std::string key(triangles);
    for (const double value : {options.within, options.extend, static_cast<double>(options.meeting)}) {
        key += " " + std::to_string(std::bit_cast<std::uint64_t>(value));
    }
    for (const auto& shape : neighbors) {
        const auto text = kernel::KernelAdapter::SerializeBrep(shape);
        if (!text) {
            return {};
        }
        key += "\n" + text.value;
    }
    return key;
}

} // namespace

std::string TextOfTriangles(const kernel::Triangles& scan, std::vector<int> triangles) {
    std::sort(triangles.begin(), triangles.end());
    std::string text;
    {
        std::array<char, 16> digits{};
        text.assign(digits.data(), std::to_chars(digits.data(), digits.data() + digits.size(), MarkOf(scan), 16).ptr);
    }
    // How many are left out, and how many follow
    int next = 0;
    for (std::size_t i = 0; i < triangles.size();) {
        std::size_t count = 1;
        while (i + count < triangles.size() && triangles[i + count] == triangles[i] + static_cast<int>(count)) {
            ++count;
        }
        text += " " + std::to_string(triangles[i] - next) + "+" + std::to_string(count);
        next = triangles[i] + static_cast<int>(count);
        i += count;
    }
    return text;
}

std::vector<int> TrianglesOfText(const kernel::Triangles& scan, std::string_view text) {
    const auto mark = NextNumber<std::uint64_t>(text, 16);
    if (!mark || *mark != MarkOf(scan)) {
        return {};
    }
    std::vector<int> triangles;
    const std::size_t all = scan.corners.size();
    std::size_t next = 0;
    while (!text.empty()) {
        const auto gap = NextNumber<std::uint32_t>(text);
        const auto count = gap ? NextNumber<std::uint32_t>(text) : std::nullopt;
        if (!count || next + *gap + *count > all) { // A damaged file
            return {};
        }
        next += *gap;
        for (std::uint32_t i = 0; i < *count; ++i) {
            triangles.push_back(static_cast<int>(next++));
        }
    }
    return triangles;
}

kernel::Result<FittedFree> FitFreeSurface(const Shape& scan, std::string_view triangles, const std::vector<Shape>& neighbors,
                                          const scan::FreeformOptions& options) {
    using Out = kernel::Result<FittedFree>;
    auto& last = LastScan::Get();
    const std::scoped_lock lock(last.busy);
    const auto& mesh = last.MeshOf(scan);
    const std::string key = KeyOf(triangles, neighbors, options);
    if (const auto* known = key.empty() ? nullptr : last.Find(key)) {
        return Out::Success(*known);
    }
    const auto chosen = TrianglesOfText(last.Triangles(), triangles);
    if (chosen.empty()) {
        return Out::Failure(kNoTriangles);
    }
    auto surface = mesh.FitFreeform(chosen, NeighborsOf(neighbors), options);
    if (!surface) {
        return Out::Failure(surface.error);
    }
    auto shape = kernel::MakeFreeSurface(surface.value.surface);
    if (!shape) {
        return Out::Failure(shape.error);
    }
    FittedFree made{std::move(surface.value), std::move(shape.value)};
    if (!key.empty()) {
        return Out::Success(last.Keep(key, std::move(made)));
    }
    return Out::Success(std::move(made));
}

kernel::Result<FreeSurfaces> MakeFreeSurfaces(ICommandSession& session, const FreeSurfaceRequest& request, const std::atomic<bool>* stop,
                                              const std::function<void(double)>& progress) {
    using Out = kernel::Result<FreeSurfaces>;
    const auto scan = session.GetBodyShape(request.scanBodyId);
    if (!scan || !kernel::IsMesh(scan.value)) {
        return Out::Failure(scan ? "The scan has to be a mesh" : scan.error);
    }
    const auto mesh = kernel::TrianglesOf(scan.value);
    std::vector<std::string> ids;
    std::vector<Shape> shapes;
    if (request.options.meeting != scan::Meeting::Apart) {
        for (const auto& id : request.neighborBodyIds) {
            if (const auto shape = session.GetBodyShape(id); shape && !kernel::IsMesh(shape.value)) {
                ids.push_back(id);
                shapes.push_back(shape.value);
            }
        }
    }
    FreeSurfaces out;
    for (std::size_t i = 0; i < request.pieces.size(); ++i) {
        if (stop && *stop) {
            return Out::Failure("Cancelled");
        }
        if (progress) {
            progress(static_cast<double>(i) / static_cast<double>(request.pieces.size()));
        }
        const std::string text = TextOfTriangles(mesh, request.pieces[i]);
        const auto fail = [&out](const std::string& why) {
            ++out.failed;
            out.problem = why;
        };
        const auto first = FitFreeSurface(scan.value, text, shapes, request.options);
        if (!first) {
            fail(first.error);
            continue;
        }
        FeatureNode step;
        step.type = FeatureType::FreeSurface;
        step.name = "Freeform Surface";
        step.toolBodyId = request.scanBodyId;
        std::vector<Shape> used;
        for (const int n : first.value.surface.neighbors) { // Only these change it later.
            step.toolBodyIds.push_back(ids[static_cast<std::size_t>(n)]);
            used.push_back(shapes[static_cast<std::size_t>(n)]);
        }
        step.parameters = {{param::kKind, static_cast<double>(request.options.meeting)},
                           {param::kLimit, first.value.surface.within},
                           {param::kExtendBy, first.value.surface.extend}};
        step.text = text;
        const auto added = session.AddFeature(step);
        if (!added.ok || added.affectedBodyIds.empty()) {
            fail(added.error);
            continue;
        }
        const auto shape = session.GetBodyShape(added.affectedBodyIds.front());
        const auto again = FitFreeSurface(scan.value, text, used, {first.value.surface.within, request.options.meeting, first.value.surface.extend});
        const auto& fit = again ? again.value.surface : first.value.surface;
        out.made.push_back({added.affectedBodyIds.front(), fit.within, fit.usual, fit.most, fit.joined, fit.keepsLimit});
        if (shape && request.options.meeting != scan::Meeting::Apart) {
            ids.push_back(added.affectedBodyIds.front());
            shapes.push_back(shape.value);
        }
    }
    if (out.made.empty()) {
        return Out::Failure(out.problem.empty() ? "Select at least one freeform region" : out.problem);
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::document
