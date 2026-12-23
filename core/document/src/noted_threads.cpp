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
};

/// Whether the wall of a hole starts where its axis points to. A blind hole has its bottom at the other end.
bool StartsAtFarEnd(const kernel::Shape& body, const kernel::CylinderFace& wall, const std::optional<Vec3>& into) {
    const Vec3& along = wall.axis.direction;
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

/// What a tapped hole gets. Pipe threads have a taper, and drawings only note them.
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
        return out;
    }
    const auto kind = static_cast<int>(value(param::kKind, 0.0));
    const double pitch = value(param::kPitch, 1.0);
    if (f.type != FeatureType::Hole || value(param::kTapped, 0.0) == 0.0 || value(param::kTaperThread, 0.0) != 0.0 ||
        kind == static_cast<int>(kernel::HoleType::Clearance) || pitch <= 0.0) {
        return std::nullopt;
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

} // namespace

std::vector<NotedThread> ThreadsOfStandardPart(const kernel::Shape& shape, const generators::LibraryItem& item) {
    const auto thread = generators::ThreadOfPart(item);
    const auto on = thread ? OnShank(shape, thread->diameter, thread->pitch, thread->length, thread->inch, {0.0, 0.0, -1.0}) : std::nullopt;
    return on ? std::vector{*on} : std::vector<NotedThread>{};
}

std::map<std::string, std::vector<NotedThread>> NotedThreads(const ICommandSession& session) {
    std::map<std::string, std::vector<NotedThread>> out;
    const auto features = session.ListFeatures();
    std::map<std::string, std::vector<Tapping>> tappings; // By the feature that makes the holes
    for (const auto& f : features) {
        if (!IsActive(f)) {
            continue;
        }
        if (auto own = TappingOf(f)) {
            own->into = f.type == FeatureType::Hole ? DrillWay(f, session, features) : std::nullopt;
            tappings[f.id].push_back(*own);
        } else if (f.type == FeatureType::PatternRectangular || f.type == FeatureType::PatternCircular || f.type == FeatureType::PatternSketch ||
                   f.type == FeatureType::PatternPath || f.type == FeatureType::Mirror) {
            for (const auto& id : f.referenceFeatureIds) {
                if (const auto copied = tappings.find(id); copied != tappings.end()) {
                    auto more = copied->second;
                    tappings[f.id].insert(tappings[f.id].end(), more.begin(), more.end());
                }
            }
        }
    }
    const bool hasThreads = std::any_of(features.begin(), features.end(), [](const FeatureNode& f) { return f.type == FeatureType::Thread && IsActive(f); });
    for (const auto& body : session.ListBodies()) {
        const auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            continue;
        }
        auto& threads = out[body.id];
        if (const auto placed = ComponentOfBody(features, body.id); placed.component && placed.component->component) {
            // A placed part has its faces in the same order, unless the assembly has changed it.
            const auto& part = *placed.component->component;
            if (!part.threads.empty() && kernel::KernelAdapter::EnumerateFaces(part.shape).size() == static_cast<std::size_t>(std::max(0, body.faceCount))) {
                threads = part.threads;
                for (auto& thread : threads) {
                    thread.leftHanded = thread.leftHanded != placed.mirrored;
                }
            }
            continue;
        }
        const auto noted = [&](int face) { return std::any_of(threads.begin(), threads.end(), [face](const NotedThread& each) { return each.face == face; }); };
        const auto faces = tappings.empty() && !hasThreads ? std::vector<FaceRef>{} : session.ListFaces(body.id);
        for (const auto& f : features) {
            if (f.type != FeatureType::Thread || f.targetBodyId != body.id || !IsActive(f)) {
                continue;
            }
            const auto face = std::find_if(faces.begin(), faces.end(), [&](const FaceRef& each) { return each.id == f.targetFaceId; });
            const double pitch = Value(f, param::kPitch, 1.0);
            const auto wall = face != faces.end() && pitch > 0.0 ? kernel::DescribeCylinderFace(shape.value, face->currentIndex) : kernel::Result<kernel::CylinderFace>::Failure({});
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
            if (face.info.surfaceType != kernel::FaceSurfaceType::Cylinder || noted(face.currentIndex)) {
                continue;
            }
            for (const auto& [id, all] : tappings) {
                if (!face.id.starts_with(body.id + "/face/" + id + "/")) {
                    continue;
                }
                const auto wall = kernel::DescribeCylinderFace(shape.value, face.currentIndex);
                const auto match = std::find_if(all.begin(), all.end(), [&](const Tapping& each) { return wall && std::abs(each.radius - wall.value.radius) < kSame; });
                if (match == all.end() || !kernel::IsHoleWall(shape.value, face.currentIndex)) {
                    continue;
                }
                NotedThread thread = match->thread;
                thread.face = face.currentIndex;
                thread.fromFarEnd = StartsAtFarEnd(shape.value, wall.value, match->into);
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
        for (const auto& f : features) {
            if (f.type != FeatureType::BoltedJoint || !IsActive(f) || (body.id != f.outputBodyId && !body.id.starts_with(f.outputBodyId + ".bolt"))) {
                continue;
            }
            const auto* size = generators::FindBoltSize(Value(f, param::kDiameter, 8.0));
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
                    isTipFar = isTipFar || (face.surfaceType == kernel::FaceSurfaceType::Plane && std::hypot(at.x - end.x, at.y - end.y, at.z - end.z) < 1.0e-3);
                }
                const double shank = wall.value.length + 0.6 * size->pitch;
                const double length = generators::ThreadLength(size->diameter, shank, size->inch, Value(f, param::kKind, 0.0) != 0.0) - 0.6 * size->pitch;
                thread->fromFarEnd = isTipFar;
                thread->length = length < wall.value.length - kSame ? length : 0.0;
                return thread;
            }();
            if (cylinder) {
                threads.push_back(*cylinder);
            }
        }
    }
    std::erase_if(out, [](const auto& each) { return each.second.empty(); });
    return out;
}

} // namespace spark3d::document
