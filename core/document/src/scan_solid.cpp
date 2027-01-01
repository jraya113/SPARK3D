#include "spark3d/document/scan_solid.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/scan_cover.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/solid_on_mesh.hpp"
#include "spark3d/meshedit/distance_field.hpp"
#include "surface_operations.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::document {

using kernel::Shape;
using kernel::Vec3;

namespace {

constexpr double kClosed = 0.005;      // A solid with less than this share open is good. Rounded edges alone leave about 0.003.
constexpr double kMostOpen = 0.1;      // With more than this it would not be the part any more.
constexpr double kWorse = 0.002;       // A rounded edge brings the volume closer to that of the scan, or hardly changes it.
constexpr double kFills = 0.01;        // From this share on, the solid follows the scan instead.
constexpr double kHelps = 0.0005;     // A freeform surface that closes less than this share is left out.
constexpr double kMostSeconds = 60.0; // For trying freeform surfaces one by one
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

    /// How far the farthest surface has been moved away from the scan as a whole.
    [[nodiscard]] double FarthestFrom(const std::vector<Shape>& surfaces) const {
        double farthest = 0.0;
        for (const auto& surface : surfaces) {
            const auto mesh = kernel::MeshFromShape(surface, 1.0e-2 * size_);
            if (!mesh || mesh.value.corners.empty()) {
                continue;
            }
            double nearest = 2.0 * size_;
            for (const auto& corner : mesh.value.corners) {
                const auto at = [&](std::size_t k) { return mesh.value.points[static_cast<std::size_t>(corner[k])]; };
                const Vec3 a = at(0), b = at(1), c = at(2);
                for (const Vec3& p : {a, b, c, Vec3{(a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0, (a.z + b.z + c.z) / 3.0}}) {
                    nearest = std::min(nearest, field_.NearestTo(p, nearest).distance);
                }
            }
            farthest = std::max(farthest, nearest);
        }
        return farthest;
    }

    /// Like Join, for surfaces that may have changed since the known spaces were found.
    [[nodiscard]] kernel::Result<kernel::Joined> JoinAgain(const std::vector<Shape>& surfaces, const kernel::JoinSpec& spec,
                                                           const std::atomic<bool>* stop) const {
        auto joined = Join(surfaces, spec, stop);
        const auto lost = [&spec](const kernel::Result<kernel::Joined>& each) {
            return std::count_if(spec.known.begin(), spec.known.end(), [&each](const auto& space) {
                return space.second && !(each.ok && each.value.spaces.contains(space.first));
            });
        };
        const auto before = lost(joined);
        if (before == 0 || IsStopped(stop)) {
            return joined;
        }
        // The others may no longer reach a surface that was moved outwards.
        const double moved = FarthestFrom(surfaces);
        if (moved <= spec.tolerance) {
            return joined;
        }
        auto wider = spec;
        wider.extend += moved;
        auto again = Join(surfaces, wider, stop);
        return again.ok && lost(again) < before ? again : joined;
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
    double width = 0.0, area = 0.0;
    bool isFree = false; // Not flat or round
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
        Item item{id, {}, shape.value, shape.value, 0.0, 0.0, false};
        const FeatureNode* maker = nullptr;
        bool isChanged = false;
        for (const auto& f : features) {
            item.isFree = item.isFree || (f.outputBodyId == id && f.type == FeatureType::FreeSurface);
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
            item.area = area.value;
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
    EdgeRounder(ICommandSession& session, std::string bodyId, std::vector<Shape> surfaces, double tolerance, double scanVolume)
        : session_(session), bodyId_(std::move(bodyId)), surfaces_(std::move(surfaces)), tolerance_(tolerance), scanVolume_(scanVolume) {}

    /// Rounds the edges together, or one after the other when that fails. Returns those that were made.
    std::vector<kernel::Rounding> Round(const std::vector<kernel::Rounding>& group, double radius) {
        if (Add(group, radius)) {
            return group;
        }
        std::vector<kernel::Rounding> made;
        std::vector<std::string> steps;
        for (const auto& one : group) {
            if (group.size() > 1 && Add({one}, radius)) {
                made.push_back(one);
                steps.push_back(last_);
            }
        }
        if (made.size() > 1) { // Those that work also share one step, unless that fails.
            Remove(steps);
            if (!Add(made, radius)) {
                std::erase_if(made, [&](const auto& one) { return !Add({one}, radius); });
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
        const double before = Apart();
        if (fillet.targetEdgeIds.size() != edges.size()) {
            return false;
        }
        const auto added = session_.AddFeature(fillet);
        if (!added.ok || added.affectedFeatureIds.empty()) {
            return false;
        }
        last_ = added.affectedFeatureIds.front();
        if (Apart() <= before + kWorse * scanVolume_) {
            return true;
        }
        Remove({last_}); // It was no rounding of an edge after all.
        return false;
    }
    void Remove(const std::vector<std::string>& steps) {
        for (auto it = steps.rbegin(); it != steps.rend(); ++it) {
            static_cast<void>(session_.RemoveFeature(*it));
        }
    }
    [[nodiscard]] double Apart() const {
        const auto volume = session_.GetBodyVolume(bodyId_);
        return volume ? std::abs(volume.value - scanVolume_) : std::numeric_limits<double>::max();
    }

    ICommandSession& session_;
    std::string bodyId_;
    std::vector<Shape> surfaces_;
    double tolerance_, scanVolume_;
    std::string last_; // The step that was added last
};

bool IsSame(const kernel::Triangles& a, const kernel::Triangles& b) {
    return a.corners == b.corners && a.points.size() == b.points.size() &&
           std::equal(a.points.begin(), a.points.end(), b.points.begin(),
                      [](const Vec3& p, const Vec3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; });
}

/// The last solids. Every change of a document rebuilds all of its steps, and joining takes seconds for a large part.
class LastSolids {
public:
    struct Entry {
        std::string surfaces; // All that the result depends on, besides the scan
        kernel::Triangles scan;
        kernel::Joined joined;
    };
    static LastSolids& Get() {
        static LastSolids all;
        return all;
    }
    std::optional<kernel::Joined> Find(const std::string& surfaces, const kernel::Triangles& scan) {
        const std::scoped_lock lock(mutex_);
        const auto found = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.surfaces == surfaces && IsSame(e.scan, scan); });
        if (found == entries_.end()) {
            return std::nullopt;
        }
        std::rotate(entries_.begin(), found, found + 1);
        return entries_.front().joined;
    }
    void Keep(Entry entry) {
        const std::scoped_lock lock(mutex_);
        entries_.insert(entries_.begin(), std::move(entry));
        if (entries_.size() > kMost) {
            entries_.pop_back();
        }
    }

private:
    static constexpr std::size_t kMost = 4;
    std::mutex mutex_;
    std::vector<Entry> entries_;
};

} // namespace

kernel::Result<kernel::Joined> JoinAroundScan(const std::vector<Shape>& surfaces, const kernel::Triangles& scan,
                                              const kernel::JoinSpec& spec, const std::atomic<bool>* stop) {
    if (scan.corners.empty()) {
        return kernel::Result<kernel::Joined>::Failure("The scan has to be a mesh");
    }
    std::string key = std::to_string(std::bit_cast<std::uint64_t>(spec.extend)) + " " + std::to_string(std::bit_cast<std::uint64_t>(spec.tolerance)) + " " +
                      TextOf(spec.known);
    for (std::size_t i = 0; i < surfaces.size(); ++i) {
        const auto text = kernel::KernelAdapter::SerializeBrep(surfaces[i]);
        if (!text) {
            return ScanSpace(scan).JoinAgain(surfaces, spec, stop);
        }
        key += "\n" + (i < spec.names.size() ? spec.names[i] : std::string()) + "\n" + text.value;
    }
    if (auto known = LastSolids::Get().Find(key, scan)) {
        return kernel::Result<kernel::Joined>::Success(std::move(*known));
    }
    auto joined = ScanSpace(scan).JoinAgain(surfaces, spec, stop);
    if (joined) {
        LastSolids::Get().Keep({std::move(key), scan, joined.value});
    }
    return joined;
}

namespace {

/// The key of a solid in the cache. Nothing when a surface can't be written.
std::string KeyOf(const std::vector<Shape>& surfaces, const std::vector<std::string>& names, const std::string& text) {
    std::string key = text;
    for (std::size_t i = 0; i < surfaces.size(); ++i) {
        const auto shape = kernel::KernelAdapter::SerializeBrep(surfaces[i]);
        if (!shape) {
            return {};
        }
        key += "\n" + (i < names.size() ? names[i] : std::string()) + "\n" + shape.value;
    }
    return key;
}

} // namespace

kernel::Result<kernel::Joined> FollowScan(const std::vector<Shape>& surfaces, const std::vector<std::string>& names, const kernel::Triangles& scan,
                                          const std::string& text, const std::atomic<bool>* stop) {
    using Out = kernel::Result<kernel::Joined>;
    auto key = KeyOf(surfaces, names, text);
    if (!key.empty()) {
        if (auto known = LastSolids::Get().Find(key, scan)) {
            return Out::Success(std::move(*known));
        }
    }
    const auto cover = ScanCoverOf(text, scan);
    if (!cover) {
        return Out::Failure("The scan has changed. Make the solid again");
    }
    auto made = MakeSolidAlongScan(scan, *cover, surfaces, names, stop);
    if (!made) {
        return Out::Failure(made.error);
    }
    if (!key.empty()) {
        LastSolids::Get().Keep({std::move(key), scan, made.value.solid});
    }
    return Out::Success(std::move(made.value.solid));
}

std::string TextOf(const kernel::KnownSpaces& spaces) {
    std::string text;
    for (const auto& [key, isPart] : spaces) {
        std::array<char, 16> digits{};
        const auto end = std::to_chars(digits.data(), digits.data() + digits.size(), key, 16).ptr;
        text += (text.empty() ? "" : " ") + std::string(isPart ? "+" : "-") + std::string(digits.data(), end);
    }
    return text;
}

kernel::KnownSpaces KnownSpacesOf(std::string_view text) {
    kernel::KnownSpaces spaces;
    while (!text.empty()) {
        const auto word = text.substr(0, text.find(' '));
        text.remove_prefix(std::min(text.size(), word.size() + 1));
        std::uint64_t key = 0;
        if (word.size() > 1 && (word.front() == '+' || word.front() == '-') &&
            std::from_chars(word.data() + 1, word.data() + word.size(), key, 16).ptr == word.data() + word.size()) {
            spaces[key] = word.front() == '+';
        }
    }
    return spaces;
}

kernel::Result<OpenPlaces> FindOpenPlaces(const kernel::Triangles& scan, const std::vector<Shape>& surfaces, double reach,
                                          const std::atomic<bool>* stop) {
    using Out = kernel::Result<OpenPlaces>;
    kernel::Triangles all;
    for (const auto& surface : surfaces) {
        if (IsStopped(stop)) {
            return Out::Failure("Cancelled");
        }
        const auto mesh = kernel::MeshFromShape(surface, 0.25 * reach);
        if (!mesh) {
            continue;
        }
        const auto first = static_cast<std::uint32_t>(all.points.size());
        all.points.insert(all.points.end(), mesh.value.points.begin(), mesh.value.points.end());
        for (const auto& corner : mesh.value.corners) {
            all.corners.push_back({corner[0] + first, corner[1] + first, corner[2] + first});
        }
    }
    OpenPlaces out;
    out.isOpen.assign(scan.corners.size(), 1);
    out.share = scan.corners.empty() ? 0.0 : 1.0;
    if (all.corners.empty()) {
        return Out::Success(std::move(out));
    }
    const meshedit::DistanceField field(all);
    double open = 0.0, whole = 0.0;
    for (std::size_t i = 0; i < scan.corners.size(); ++i) {
        if (i % 1024 == 0 && IsStopped(stop)) {
            return Out::Failure("Cancelled");
        }
        const auto at = [&](std::size_t k) { return scan.points[static_cast<std::size_t>(scan.corners[i][k])]; };
        const Vec3 a = at(0), b = at(1), c = at(2);
        const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z}, v{c.x - a.x, c.y - a.y, c.z - a.z};
        const double area = 0.5 * std::hypot(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x);
        const Vec3 middle{(a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0, (a.z + b.z + c.z) / 3.0};
        out.isOpen[i] = field.NearestTo(middle, 1.01 * reach).distance > reach ? 1 : 0;
        whole += area;
        open += out.isOpen[i] ? area : 0.0;
    }
    out.share = whole > 0.0 ? open / whole : 0.0;
    return Out::Success(std::move(out));
}

namespace {

/// Adds a solid that follows the scan where it has no surface.
kernel::Result<ScanSolid> MakeFilled(ICommandSession& session, const ScanSolidRequest& request, const kernel::Triangles& scan, double scanVolume,
                                     const std::atomic<bool>* stop) {
    using Out = kernel::Result<ScanSolid>;
    if (auto reason = kernel::WhyNotClosed(scan); !reason.empty()) {
        return Out::Failure(std::move(reason));
    }
    auto covered = CoverScan(session, request.scanBodyId, request.surfaceBodyIds, [stop](double) { return !IsStopped(stop); });
    if (!covered) {
        return Out::Failure(covered.error);
    }
    auto& [cover, used] = covered.value;
    if (used.empty()) {
        return Out::Failure("None of the surfaces lies on the scan");
    }
    std::vector<Shape> surfaces;
    for (const auto& id : used) {
        const auto shape = session.GetBodyShape(id);
        if (!shape) {
            return Out::Failure(shape.error);
        }
        surfaces.push_back(shape.value);
    }
    auto made = MakeSolidAlongScan(scan, cover, surfaces, used, stop);
    if (!made) {
        return Out::Failure(made.error);
    }
    cover.covering.of = std::move(made.value.of); // So that a rebuild does not try again what failed.
    const auto text = TextOf(cover, scan);
    ScanSolid out;
    out.scanVolume = scanVolume;
    out.volume = made.value.solid.volume;
    out.isFilled = true;
    out.faces = made.value.solid.faceNames.size();
    out.facets = made.value.facets;
    out.surfacesLeft = static_cast<int>(request.surfaceBodyIds.size() - used.size());
    if (auto key = KeyOf(surfaces, used, text); !key.empty()) { // The new step asks for it right away.
        LastSolids::Get().Keep({std::move(key), scan, std::move(made.value.solid)});
    }
    FeatureNode solid;
    solid.type = FeatureType::ScanSolid;
    solid.name = "Solid from Scan";
    solid.toolBodyId = request.scanBodyId;
    solid.toolBodyIds = used;
    solid.text = text;
    const auto added = session.AddFeature(solid);
    if (!added.ok) {
        return Out::Failure(added.error);
    }
    for (const auto& id : added.affectedBodyIds) {
        if (id != request.scanBodyId && std::find(used.begin(), used.end(), id) == used.end()) {
            out.bodyId = id;
        }
    }
    return Out::Success(std::move(out));
}

} // namespace

namespace {

/// Makes a solid from a scan
class ScanSolidMaking {
public:
    ScanSolidMaking(ICommandSession& session, const ScanSolidRequest& request, const std::atomic<bool>* stop)
        : session_(session), request_(request), stop_(stop) {}

    kernel::Result<ScanSolid> Run();

private:
    using Out = kernel::Result<ScanSolid>;

    // Surfaces have to cross to close a solid, but far ones cut the space into many narrow parts.
    struct Try {
        double extend, narrowest; // As shares of the size of the scan
    };

    struct Best {
        Try how{};
        double open = std::numeric_limits<double>::max();
        std::vector<std::string> used, narrow;
        kernel::KnownSpaces spaces;
    };
    Best best;

    using Clock = std::chrono::steady_clock;

    static double Since(Clock::time_point start);
    /// Joins what `isUsed` says. Returns whether that closes the solid better than `atLeast` over the best one so far.
    bool Attempt(const Try how, const std::function<bool(const Item&)>& isUsed, double atLeast);
    std::optional<kernel::Result<ScanSolid>> Search();
    void Search(const std::function<bool(const Item&)>& isUsed, std::size_t most);
    std::string AddSolid();
    std::string AddRoundings();

    ICommandSession& session_;
    const ScanSolidRequest& request_;
    const std::atomic<bool>* stop_;
    kernel::Result<std::vector<Item>> items_;
    kernel::Triangles scan_;
    std::optional<ScanSpace> space_;
    std::vector<kernel::Rounding> roundings_;
    std::set<int> isRounding_;
    Best best_;
    std::string problem_;
    std::set<std::pair<double, std::vector<std::string>>> done_;
    std::chrono::steady_clock::time_point begun_;
    std::vector<const Item*> freeform_;
    ScanSolid out_;
    std::vector<kernel::Rounding> edges_;
    std::vector<kernel::Rounding> corners_;
    std::vector<kernel::Rounding> made_;
};

kernel::Result<ScanSolid> ScanSolidMaking::Run() {
    const auto scanBody = session_.GetBodyShape(request_.scanBodyId);
    if (!scanBody || !kernel::IsMesh(scanBody.value)) {
        return Out::Failure(scanBody ? "The scan has to be a mesh" : scanBody.error);
    }
    items_ = ItemsOf(session_, request_.surfaceBodyIds);
    if (!items_) {
        return Out::Failure(items_.error);
    }
    scan_ = kernel::TrianglesOf(scanBody.value);
    space_.emplace(scan_);
    if (!(space_->Volume() > 0.0)) {
        return Out::Failure("The scan encloses no volume");
    }

    if (request_.roundings) {
        if (auto found = kernel::FindRoundings(OwnShapes(items_.value), request_.tolerance)) {
            roundings_ = std::move(found.value);
        }
        std::erase_if(roundings_, [&](const auto& r) { return items_.value[static_cast<std::size_t>(r.surface)].featureId.empty(); });
    }
    for (const auto& rounding : roundings_) {
        isRounding_.insert(rounding.surface);
    }

    problem_ = "Select the surfaces of the scan";
    if (auto early = Search()) {
        return std::move(*early);
    }

    if (const std::string problem = AddSolid(); !problem.empty()) {
        return Out::Failure(problem);
    }

    if (const std::string problem = AddRoundings(); !problem.empty()) {
        return Out::Failure(problem);
    }
    out_.roundings = static_cast<int>(made_.size());
    out_.roundingsLeft = static_cast<int>(edges_.size() - made_.size());
    if (out_.roundingsLeft == 0) {
        made_.insert(made_.end(), corners_.begin(), corners_.end());
    }
    for (const auto& rounding : made_) { // The Fillet step holds the size now.
        static_cast<void>(session_.RemoveFeature(items_.value[static_cast<std::size_t>(rounding.surface)].featureId));
    }
    if (const auto volume = session_.GetBodyVolume(out_.bodyId)) {
        out_.volume = volume.value;
    }
    return Out::Success(std::move(out_));
}

double ScanSolidMaking::Since(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

bool ScanSolidMaking::Attempt(const Try how, const std::function<bool(const Item&)>& isUsed, double atLeast) {
    std::vector<Shape> shapes;
    std::vector<std::string> used;
    std::vector<std::string> narrow;
    for (std::size_t i = 0; i < items_.value.size(); ++i) {
        const auto& item = items_.value[i];
        if (isRounding_.contains(static_cast<int>(i)) || !isUsed(item)) {
            continue;
        }
        if (item.width < how.narrowest * space_->Size()) {
            narrow.push_back(item.bodyId);
            continue;
        }
        shapes.push_back(item.shape);
        used.push_back(item.bodyId);
    }
    if (shapes.empty() || !done_.emplace(how.extend, used).second) {
        return false;
    }
    const auto joined = space_->Join(shapes, {how.extend * space_->Size(), request_.tolerance, used}, stop_);
    if (!joined) {
        problem_ = joined.error;
        return false;
    }
    const double open = (joined.value.doubtful + std::max(0.0, space_->Volume() - joined.value.covered)) / space_->Volume();
    if (!(open < best_.open - atLeast)) {
        return false;
    }
    best_ = {how, open, std::move(used), std::move(narrow), joined.value.spaces};
    return true;
}

std::optional<kernel::Result<ScanSolid>> ScanSolidMaking::Search() {
    begun_ = Clock::now();
    for (const auto& item : items_.value) {
        if (item.isFree) {
            freeform_.push_back(&item);
        }
    }
    constexpr std::size_t kFewFree = 10; // More than that hardly ever fit together at once.
    if (freeform_.size() <= kFewFree) {
        Search([](const Item&) { return true; }, freeform_.empty() ? 7 : 2);
    }
    if (!freeform_.empty() && best_.open >= kClosed && !IsStopped(stop_)) {
        // One freeform surface that does not fit can keep all others from closing. So start without them, and add those that help.
        Search([](const Item& item) { return !item.isFree; }, 7);
        std::stable_sort(freeform_.begin(), freeform_.end(), [](const Item* a, const Item* b) { return a->area > b->area; });
        const auto started = Clock::now();
        for (const auto* one : freeform_) {
            if (request_.fill || best_.open < kClosed || Since(started) > kMostSeconds || IsStopped(stop_)) { // Filling is faster.
                break;
            }
            const std::set<std::string> now(best_.used.begin(), best_.used.end());
            if (!now.contains(one->bodyId)) {
                const Try how = best_.used.empty() ? Try{0.05, 0.0} : best_.how;
                static_cast<void>(Attempt(
                    how, [&](const Item& item) { return now.contains(item.bodyId) || (now.empty() && !item.isFree) || &item == one; }, kHelps));
            }
        }
    }
    if (IsStopped(stop_)) {
        return Out::Failure("Cancelled");
    }
    std::string notFilled;
    if (request_.fill && !request_.surfaceBodyIds.empty() && (best_.used.empty() || best_.open > kFills)) {
        auto filled = MakeFilled(session_, request_, scan_, space_->Volume(), stop_);
        if (filled || IsStopped(stop_)) {
            return filled;
        }
        problem_ = best_.used.empty() ? filled.error : problem_;
        notFilled = ". The solid can't follow the scan there: " + filled.error;
    }
    if (best_.used.empty()) {
        return Out::Failure(problem_);
    }
    if (best_.open > kMostOpen) {
        return Out::Failure("The surfaces leave too much of the part open: about " +
                            std::to_string(static_cast<int>(std::lround(100.0 * std::min(1.0, best_.open)))) + " % of it" + notFilled);
    }
    return std::nullopt;
}

void ScanSolidMaking::Search(const std::function<bool(const Item&)>& isUsed, std::size_t most) {
    const std::array<Try, 7> tries{Try{0.02, 0.0}, Try{0.05, 0.0}, Try{0.02, 0.01}, Try{0.05, 0.01}, Try{0.1, 0.0}, Try{0.1, 0.01}, Try{0.2, 0.01}};
    for (std::size_t i = 0; i < std::min(most, tries.size()) && !IsStopped(stop_); ++i) {
        const auto started = Clock::now();
        static_cast<void>(Attempt(tries[i], isUsed, 0.0));
        if (best_.open < kClosed || Since(started) > kSlowSeconds || (request_.fill && Since(begun_) > kSlowSeconds)) {
            break;
        }
    }
}

std::string ScanSolidMaking::AddSolid() {
    FeatureNode solid;
    solid.type = FeatureType::ScanSolid;
    solid.name = "Solid from Scan";
    solid.toolBodyId = request_.scanBodyId;
    solid.toolBodyIds = best_.used;
    solid.parameters = {{param::kExtendBy, best_.how.extend * space_->Size()}, {param::kGap, request_.tolerance}};
    solid.text = TextOf(best_.spaces); // The scan can't tell any more once a surface is far from it.
    const auto added = session_.AddFeature(solid);
    if (!added.ok || added.affectedBodyIds.empty()) {
        return added.error;
    }
    out_.scanVolume = space_->Volume();
    out_.open = best_.open;
    out_.tooNarrow = std::move(best_.narrow);
    for (const auto* one : freeform_) {
        out_.freeLeft += std::find(best_.used.begin(), best_.used.end(), one->bodyId) == best_.used.end() ? 1 : 0;
    }
    for (const auto& body : session_.ListBodies()) {
        if (std::find(added.affectedBodyIds.begin(), added.affectedBodyIds.end(), body.id) != added.affectedBodyIds.end() &&
            body.id != request_.scanBodyId) {
            out_.bodyId = body.id;
        }
    }
    return {};
}

std::string ScanSolidMaking::AddRoundings() {
    // Large ones first, because a small rounding can run around a large one, but not the other way.

    std::partition_copy(roundings_.begin(), roundings_.end(), std::back_inserter(corners_), std::back_inserter(edges_),
                        [](const auto& r) { return r.second < 0; });
    std::stable_sort(edges_.begin(), edges_.end(), [](const auto& a, const auto& b) { return a.radius > b.radius; });
    EdgeRounder rounder(session_, out_.bodyId, OwnShapes(items_.value), request_.tolerance, space_->Volume());
    for (std::size_t from = 0; from < edges_.size();) {
        if (IsStopped(stop_)) {
            return "Cancelled";
        }
        std::vector<kernel::Rounding> group;
        std::vector<double> radii;
        const double largest = edges_[from].radius;
        for (; from < edges_.size() && largest - edges_[from].radius <= std::max(0.08 * largest, request_.tolerance); ++from) {
            group.push_back(edges_[from]);
            radii.push_back(edges_[from].radius);
        }
        const auto rounded = rounder.Round(group, RadiusFor(radii, request_.tolerance, request_.steps));
        made_.insert(made_.end(), rounded.begin(), rounded.end());
    }
    return {};
}

} // namespace

kernel::Result<ScanSolid> MakeScanSolid(ICommandSession& session, const ScanSolidRequest& request, const std::atomic<bool>* stop) {
    return ScanSolidMaking(session, request, stop).Run();
}

} // namespace spark3d::document
