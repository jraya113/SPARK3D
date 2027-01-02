#include "spark3d/document/noted_threads.hpp"

#include "spark3d/assembly/line_through.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/bolts.hpp"
#include "spark3d/generators/hole_sizes.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/generators/threads.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string_view>

namespace spark3d::document {

namespace {

using kernel::Vec3;

constexpr double kSame = 1.0e-4;

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Moved(const Vec3& from, const Vec3& way, double by) { return {from.x + by * way.x, from.y + by * way.y, from.z + by * way.z}; }

double Value(const FeatureNode& f, const char* name, double otherwise) {
    const auto found = f.parameters.find(name);
    return found == f.parameters.end() ? otherwise : found->second;
}

/// A thread that a feature cuts or notes in the holes that it makes.
struct Tapping {
    double radius = 0.0;       // Of the wall
    NotedThread thread{};      // Its length counts from the start of the hole, and 0 is all of it
    double mouth = 0.0;        // How deep the wider start of the hole is
    std::optional<Vec3> into{}; // The way of the drill, when it is known
    bool hasTaper = false;      // The wall is a cone, and `radius` does not count
};

/// Whether a face with its middle on the axis closes an end of the wall: a flat bottom, or the cone that a drill leaves.
/// `out` is the way out of the wall there. Empty when that is not certain.
std::optional<bool> IsClosed(const kernel::Shape& body, const std::vector<FaceRef>& faces, double radius, const Vec3& end, const Vec3& out) {
    for (const auto& face : faces) {
        const Vec3 way{face.info.centroid.x - end.x, face.info.centroid.y - end.y, face.info.centroid.z - end.z};
        const double beyond = Dot(way, out);
        if (beyond < -kSame || beyond > 2.0 * radius || Dot(way, way) - beyond * beyond > kSame * kSame) {
            continue;
        }
        if (face.info.surfaceType == kernel::FaceSurfaceType::Plane && beyond < kSame) {
            return Dot(face.info.normal, out) < 0.0;
        }
        if (face.info.surfaceType == kernel::FaceSurfaceType::Cone) {
            const auto lean = kernel::DescribeConeLean(body, face.currentIndex);
            if (!lean) {
                return std::nullopt;
            }
            const double angle = lean.value * std::numbers::pi / 180.0;
            const bool isPoint = std::abs(beyond - radius / std::tan(angle) / 3.0) < 1.0e-3 * radius &&
                                 std::abs(face.info.area * std::sin(angle) / (std::numbers::pi * radius * radius) - 1.0) < 1.0e-3;
            return isPoint; // Or else a countersink
        }
        return std::nullopt;
    }
    return false;
}

/// Whether the wall of a hole starts where its axis points to. A blind hole has its bottom at the other end.
bool StartsAtFarEnd(const kernel::Shape& body, const kernel::CylinderFace& wall, const std::optional<Vec3>& into, const std::vector<FaceRef>& faces) {
    const Vec3& along = wall.axis.direction;
    // The line below looks at every face, which takes long for a plate with hundreds of holes.
    const auto atStart = IsClosed(body, faces, wall.radius, wall.axis.origin, {-along.x, -along.y, -along.z});
    const auto atEnd = IsClosed(body, faces, wall.radius, Moved(wall.axis.origin, along, wall.length), along);
    if (atStart && atEnd && *atStart != *atEnd) {
        return *atStart;
    }
    if (atStart && atEnd && !*atStart && into && std::abs(Dot(*into, along)) > 0.999) {
        return Dot(*into, along) < 0.0; // It goes through.
    }
    const Vec3 other = std::abs(along.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    Vec3 aside{along.y * other.z - along.z * other.y, along.z * other.x - along.x * other.z, along.x * other.y - along.y * other.x};
    const double size = std::sqrt(Dot(aside, aside));
    aside = {aside.x / size, aside.y / size, aside.z / size};
    // The tip of a drill leaves material close to the wall right behind its end.
    const double reach = 0.3 * wall.radius;
    const Vec3 start = Moved(Moved(wall.axis.origin, along, -reach), aside, 0.95 * wall.radius);
    if (const auto found = assembly::MaterialAlong(body, {start}, along, wall.length + 2.0 * reach); found && !found.value.empty()) {
        const auto& spans = found.value.front();
        const auto isMaterial = [&](double at) { return std::any_of(spans.begin(), spans.end(), [at](const auto& span) { return span.from < at && at < span.to; }); };
        const bool below = isMaterial(0.3 * reach);
        const bool above = isMaterial(wall.length + 1.7 * reach);
        if (below != above) {
            return below;
        }
    }
    return into && Dot(*into, along) < 0.0;
}

std::string ClassOf(const FeatureNode& f, bool unified, bool isHole) {
    const double grade = Value(f, param::kThreadClass, -1.0);
    const auto& classes = generators::ThreadClasses(unified, isHole);
    return grade < 0.0 || classes.empty() ? std::string() : classes[std::min(static_cast<std::size_t>(grade), classes.size() - 1)];
}

std::optional<Vec3> DrillWay(const FeatureNode& f, const ICommandSession& session, const std::vector<FeatureNode>& features) {
    const auto back = [](const Vec3& v) { return Vec3{-v.x, -v.y, -v.z}; };
    if (!f.referenceFeatureId.empty()) {
        const auto sketch = std::find_if(features.begin(), features.end(), [&](const FeatureNode& each) { return each.id == f.referenceFeatureId; });
        if (sketch == features.end()) {
            return std::nullopt;
        }
        return Value(f, param::kFlipped, 0.0) != 0.0 ? sketch->plane.normal : back(sketch->plane.normal);
    }
    for (const auto& face : session.ListFaces(f.targetBodyId)) {
        if (face.id == f.targetFaceId) {
            return back(face.info.normal);
        }
    }
    return std::nullopt;
}

constexpr double kPipeLean = 1.79; // The walls of pipe threads, in degrees: 1 in 16 across

bool HasPipeTaper(const kernel::Shape& body, const kernel::FaceInfo& face) {
    const auto lean = face.surfaceType == kernel::FaceSurfaceType::Cone ? kernel::DescribeConeLean(body, face.index) : kernel::Result<double>::Failure({});
    return lean && std::abs(lean.value - kPipeLean) < 0.02;
}

/// What a tapped hole gets.
std::optional<Tapping> TappingOf(const FeatureNode& f) {
    const auto value = [&f](const char* name, double otherwise) { return Value(f, name, otherwise); };
    Tapping out;
    if (f.type == FeatureType::BoltedJoint) {
        const auto* size = generators::FindBoltSize(value(param::kDiameter, 8.0));
        if (!size || value(param::kEnd, 0.0) != static_cast<double>(BoltEnd::ThreadedHole)) {
            return std::nullopt;
        }
        out.radius = 0.5 * generators::TapDrill(*size);
        out.thread.pitch = size->pitch;
        out.thread.unified = size->inch;
        out.thread.isCut = value(param::kModeled, 0.0) != 0.0;
        return out;
    }
    const auto kind = static_cast<int>(value(param::kKind, 0.0));
    const double pitch = value(param::kPitch, 1.0);
    if (f.type != FeatureType::Hole || value(param::kTapped, 0.0) == 0.0 ||
        kind == static_cast<int>(kernel::HoleType::Clearance) || pitch <= 0.0) {
        return std::nullopt;
    }
    if (value(param::kTaperThread, 0.0) != 0.0) {
        out.hasTaper = true;
        out.thread.pitch = pitch;
        out.thread.onlyShown = true; // Drawings only name it.
        return out;
    }
    const double diameter = value(param::kDiameter, 6.0);
    const double drill = generators::TapDrill(diameter, pitch);
    generators::ThreadSeries series{};
    out.radius = 0.5 * drill;
    out.thread.pitch = pitch;
    out.thread.isCut = value(param::kModeled, 0.0) != 0.0;
    out.thread.leftHanded = value(param::kLeftHanded, 0.0) != 0.0;
    out.thread.unified = generators::FindThread(diameter, pitch, &series) &&
                         (series == generators::ThreadSeries::Unc || series == generators::ThreadSeries::Unf);
    out.thread.tolerance = ClassOf(f, out.thread.unified, true);
    out.thread.length = value(param::kThreadDepth, 0.0);
    const double head = value(param::kHeadDiameter, 2.0 * drill);
    if (kind == static_cast<int>(kernel::HoleType::Countersink)) {
        const double half = 0.5 * value(param::kHeadAngleDeg, 90.0) * std::numbers::pi / 180.0;
        out.mouth = half > 0.0 ? std::max(0.0, 0.5 * (head - drill) / std::tan(half)) : 0.0;
    } else if (kind != static_cast<int>(kernel::HoleType::Simple)) {
        out.mouth = value(param::kHeadDepth, drill);
    }
    return out;
}

/// The thread on the shank of a screw, which ends at the far end of the axis or at its start.
std::optional<NotedThread> OnShank(const kernel::Shape& screw, double diameter, double pitch, double length, bool unified, const Vec3& toTip) {
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(screw)) {
        if (face.surfaceType != kernel::FaceSurfaceType::Cylinder) {
            continue;
        }
        const auto wall = kernel::DescribeCylinderFace(screw, face.index);
        if (!wall || std::abs(wall.value.radius - 0.5 * diameter) > kSame || kernel::IsHoleWall(screw, face.index)) {
            continue;
        }
        NotedThread out;
        out.face = face.index;
        out.pitch = pitch;
        out.unified = unified;
        out.length = length <= 0.0 || length > wall.value.length - kSame ? 0.0 : length;
        out.fromFarEnd = Dot(wall.value.axis.direction, toTip) > 0.0;
        return out;
    }
    return std::nullopt;
}

/// The thread in a nut, over all of its hole. An uncut one is as wide as the screw, so a drawing does without its lines.
std::optional<NotedThread> InNut(const kernel::Shape& nut, double diameter, double pitch, bool unified, bool isCut) {
    const double hole = isCut ? generators::CoreOfNut(diameter, pitch) : diameter;
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(nut)) {
        const auto wall = face.surfaceType == kernel::FaceSurfaceType::Cylinder ? kernel::DescribeCylinderFace(nut, face.index)
                                                                                : kernel::Result<kernel::CylinderFace>::Failure({});
        if (wall && std::abs(wall.value.radius - 0.5 * hole) < kSame && kernel::IsHoleWall(nut, face.index)) {
            NotedThread out;
            out.face = face.index;
            out.pitch = pitch;
            out.unified = unified;
            out.isCut = isCut;
            out.onlyShown = true;
            return out;
        }
    }
    return std::nullopt;
}

/// The cone at the point of a lag screw, where its thread goes on.
std::optional<int> PointOf(const kernel::Shape& screw) {
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(screw)) {
        const auto lean = face.surfaceType == kernel::FaceSurfaceType::Cone ? kernel::DescribeConeLean(screw, face.index) : kernel::Result<double>::Failure({});
        if (lean && lean.value < 30.0) {
            return face.index;
        }
    }
    return std::nullopt;
}

} // namespace

std::vector<NotedThread> ThreadsOfStandardPart(const kernel::Shape& shape, const generators::LibraryItem& item) {
    std::vector<NotedThread> out;
    if (const auto inNut = generators::ThreadOfNut(item)) {
        if (const auto found = InNut(shape, inNut->diameter, inNut->pitch, inNut->inch, item.modeledThread)) {
            out.push_back(*found);
        }
        return out;
    }
    const auto thread = generators::ThreadOfPart(item);
    auto on = thread ? OnShank(shape, thread->diameter, thread->pitch, thread->length, thread->inch, {0.0, 0.0, -1.0}) : std::nullopt;
    if (!on) {
        return out;
    }
    on->isCut = item.modeledThread && !thread->forWood;
    on->onlyShown = thread->forWood;
    out.push_back(*on);
    if (const auto point = thread->forWood ? PointOf(shape) : std::nullopt) {
        on->face = *point;
        on->length = 0.0;
        out.push_back(*on);
    }
    return out;
}

namespace {

/// Collects the threads that a document notes
class ThreadCollection {
public:
    explicit ThreadCollection(const ICommandSession& session) : session_(session) {}

    std::map<std::string, std::vector<NotedThread>> Run();

private:
    void FindTappings();
    static bool Noted(int face, std::vector<NotedThread>& threads);
    void AddHoleThreads(const BodySummary& body, const std::vector<FaceRef>& faces, const kernel::Result<kernel::Shape>& shape,
                        std::vector<NotedThread>& threads);
    void AddRodThreads(const BodySummary& body, const kernel::Result<kernel::Shape>& shape, std::vector<NotedThread>& threads);

    const ICommandSession& session_;
    std::vector<FeatureNode> features_;
    std::map<std::string, std::vector<Tapping>> tappings_; // By the feature that makes the holes
    bool hasPipes_ = false;
};

std::map<std::string, std::vector<NotedThread>> ThreadCollection::Run() {
    std::map<std::string, std::vector<NotedThread>> out;
    features_ = session_.ListFeatures();
    FindTappings();
    const bool hasThreads = std::any_of(features_.begin(), features_.end(),
                                        [](const FeatureNode& f) { return f.type == FeatureType::Thread && IsActive(f); });
    hasPipes_ = std::any_of(tappings_.begin(), tappings_.end(), [](const auto& each) {
        return std::any_of(each.second.begin(), each.second.end(), [](const Tapping& tapping) { return tapping.hasTaper; });
    });
    for (const auto& body : session_.ListBodies()) {
        const auto shape = session_.GetBodyShape(body.id);
        if (!shape) {
            continue;
        }
        auto& threads = out[body.id];
        if (const auto placed = ComponentOfBody(features_, body.id); placed.component && placed.component->component) {
            // A placed part has its faces in the same order, unless the assembly has changed it.
            const auto& part = *placed.component->component;
            if (!part.threads.empty() && part.faceIds.size() == static_cast<std::size_t>(std::max(0, body.faceCount))) {
                threads = part.threads;
                for (auto& thread : threads) {
                    thread.leftHanded = thread.leftHanded != placed.mirrored;
                }
            }
            continue;
        }
        const auto faces = tappings_.empty() && !hasThreads ? std::vector<FaceRef>{} : session_.ListFaces(body.id);
        AddHoleThreads(body, faces, shape, threads);
        AddRodThreads(body, shape, threads);
    }
    std::erase_if(out, [](const auto& each) { return each.second.empty(); });
    return out;
}

void ThreadCollection::FindTappings() {
    for (const auto& f : features_) {
        if (!IsActive(f)) {
            continue;
        }
        if (auto own = TappingOf(f)) {
            own->into = f.type == FeatureType::Hole ? DrillWay(f, session_, features_) : std::nullopt;
            tappings_[f.id].push_back(*own);
        } else if (f.type == FeatureType::PatternRectangular || f.type == FeatureType::PatternCircular || f.type == FeatureType::PatternSketch ||
                   f.type == FeatureType::PatternPath || f.type == FeatureType::Mirror) {
            for (const auto& id : f.referenceFeatureIds) {
                if (const auto copied = tappings_.find(id); copied != tappings_.end()) {
                    auto more = copied->second;
                    tappings_[f.id].insert(tappings_[f.id].end(), more.begin(), more.end());
                }
            }
        }
    }
}

bool ThreadCollection::Noted(int face, std::vector<NotedThread>& threads) {
    return std::any_of(threads.begin(), threads.end(), [face](const NotedThread& each) { return each.face == face; });
}

void ThreadCollection::AddHoleThreads(const BodySummary& body, const std::vector<FaceRef>& faces,
                                      const kernel::Result<kernel::Shape>& shape, std::vector<NotedThread>& threads) {
    for (const auto& f : features_) {
        if (f.type != FeatureType::Thread || f.targetBodyId != body.id || !IsActive(f)) {
            continue;
        }
        const auto face = std::find_if(faces.begin(), faces.end(), [&](const FaceRef& each) { return each.id == f.targetFaceId; });
        const double pitch = Value(f, param::kPitch, 1.0);
        const auto wall = face != faces.end() && pitch > 0.0 ? kernel::DescribeCylinderFace(shape.value, face->currentIndex)
                                                             : kernel::Result<kernel::CylinderFace>::Failure({});
        if (!wall) {
            continue; // A later step changed it.
        }
        NotedThread thread;
        thread.face = face->currentIndex;
        thread.pitch = pitch;
        const double length = Value(f, param::kLength, wall.value.length);
        thread.length = length > wall.value.length - 1.0e-3 ? 0.0 : length;
        thread.fromFarEnd = Value(f, param::kFlipped, 0.0) != 0.0;
        thread.isCut = Value(f, param::kModeled, 0.0) != 0.0;
        thread.unified = Value(f, param::kStandard, 0.0) == static_cast<double>(ThreadStandard::AnsiUnified);
        thread.leftHanded = Value(f, param::kLeftHanded, 0.0) != 0.0;
        thread.tolerance = ClassOf(f, thread.unified, kernel::IsHoleWall(shape.value, thread.face));
        threads.push_back(std::move(thread));
    }
    for (const auto& face : faces) {
        const bool hasTaper = hasPipes_ && HasPipeTaper(shape.value, face.info);
        if ((face.info.surfaceType != kernel::FaceSurfaceType::Cylinder && !hasTaper) || Noted(face.currentIndex, threads)) {
            continue;
        }
        for (const auto& [id, all] : tappings_) {
            if (!face.id.starts_with(body.id + "/face/" + id + "/")) {
                continue;
            }
            if (hasTaper) {
                if (const auto pipe = std::find_if(all.begin(), all.end(), [](const Tapping& each) { return each.hasTaper; }); pipe != all.end()) {
                    threads.push_back(pipe->thread);
                    threads.back().face = face.currentIndex;
                    break;
                }
                continue;
            }
            const auto wall = kernel::DescribeCylinderFace(shape.value, face.currentIndex);
            const auto match = std::find_if(all.begin(), all.end(), [&](const Tapping& each) {
                return wall && !each.hasTaper && std::abs(each.radius - wall.value.radius) < kSame;
            });
            if (match == all.end() || !kernel::IsHoleWall(shape.value, face.currentIndex)) {
                continue;
            }
            NotedThread thread = match->thread;
            thread.face = face.currentIndex;
            thread.fromFarEnd = StartsAtFarEnd(shape.value, wall.value, match->into, faces);
            if (thread.length > 0.0) {
                const double left = thread.length - match->mouth;
                if (left < thread.pitch) {
                    break; // It ends in front of this wall.
                }
                thread.depth = thread.length;
                thread.length = left > wall.value.length - 1.0e-3 ? 0.0 : left;
            }
            threads.push_back(std::move(thread));
            break;
        }
    }
}

void ThreadCollection::AddRodThreads(const BodySummary& body, const kernel::Result<kernel::Shape>& shape, std::vector<NotedThread>& threads) {
    for (const auto& f : features_) {
        const bool isNut = body.id.starts_with(f.outputBodyId + ".nut");
        if (f.type != FeatureType::BoltedJoint || !IsActive(f) ||
            (body.id != f.outputBodyId && !isNut && !body.id.starts_with(f.outputBodyId + ".bolt"))) {
            continue;
        }
        const auto* size = generators::FindBoltSize(Value(f, param::kDiameter, 8.0));
        const bool isCut = Value(f, param::kModeled, 0.0) != 0.0;
        if (isNut) { // Or a washer, whose hole is wider
            if (const auto inNut = size ? InNut(shape.value, size->diameter, size->pitch, size->inch, isCut) : std::nullopt) {
                threads.push_back(*inNut);
            }
            continue;
        }
        const auto cylinder = [&]() -> std::optional<NotedThread> {
            if (!size) {
                return std::nullopt;
            }
            // The end of a thread has a chamfer, so the smallest flat face square to the shank is at the tip.
            auto thread = OnShank(shape.value, size->diameter, size->pitch, 0.0, size->inch, {});
            if (!thread) {
                return std::nullopt;
            }
            const auto wall = kernel::DescribeCylinderFace(shape.value, thread->face);
            const Vec3 end = Moved(wall.value.axis.origin, wall.value.axis.direction, wall.value.length + 0.6 * size->pitch);
            bool isTipFar = false;
            for (const auto& face : kernel::KernelAdapter::EnumerateFaces(shape.value)) {
                const Vec3& at = face.centroid;
                isTipFar = isTipFar || (face.surfaceType == kernel::FaceSurfaceType::Plane &&
                                        std::hypot(at.x - end.x, at.y - end.y, at.z - end.z) < 1.0e-3);
            }
            const double shank = wall.value.length + 0.6 * size->pitch;
            const double length = generators::ThreadLength(size->diameter, shank, size->inch, Value(f, param::kKind, 0.0) != 0.0) - 0.6 * size->pitch;
            thread->fromFarEnd = isTipFar;
            thread->isCut = isCut;
            thread->length = length < wall.value.length - kSame ? length : 0.0;
            return thread;
        }();
        if (cylinder) {
            threads.push_back(*cylinder);
        }
    }
}

} // namespace

std::map<std::string, std::vector<NotedThread>> NotedThreads(const ICommandSession& session) {
    return ThreadCollection(session).Run();
}

} // namespace spark3d::document
