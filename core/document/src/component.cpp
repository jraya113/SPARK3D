#include "spark3d/document/component.hpp"

#include "spark3d/document/body_materials.hpp"

#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>
#include <system_error>
#include <utility>

namespace spark3d::document {

namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr char kCopy[] = "_copy";

std::shared_ptr<const ComponentPart> Unusable(ComponentPart part, std::string error) {
    part.shape = {};
    part.error = std::move(error);
    return std::make_shared<const ComponentPart>(std::move(part));
}

/// A direction at a right angle to this one, along X where that is possible.
kernel::Vec3 AnyAcross(const kernel::Vec3& n) {
    const kernel::Vec3 start = std::abs(n.x) < 0.9 ? kernel::Vec3{1.0, 0.0, 0.0} : kernel::Vec3{0.0, 1.0, 0.0};
    const double along = start.x * n.x + start.y * n.y + start.z * n.z;
    const kernel::Vec3 flat{start.x - along * n.x, start.y - along * n.y, start.z - along * n.z};
    const double length = std::sqrt(flat.x * flat.x + flat.y * flat.y + flat.z * flat.z);
    return {flat.x / length, flat.y / length, flat.z / length};
}

/// A standard part. It has no file: its key says how to build it.
std::shared_ptr<const ComponentPart> StandardPart(const std::string& key) {
    ComponentPart part;
    part.file = key;
    const auto item = generators::ReadLibraryKey(key);
    if (!item) {
        return Unusable(std::move(part), "\"" + key + "\" is not a part of the library");
    }
    part.name = generators::LibraryPartName(*item);
    auto made = generators::MakeLibraryPart(*item);
    if (!made) {
        return Unusable(std::move(part), made.error);
    }
    part.shape = std::move(made.value);
    // The same part is always built the same way, and another length or size of one kind has its faces
    // in the same order, so a constraint finds its face again after a change of size.
    const auto number = [](std::vector<std::string>& ids, std::size_t count, char kind) {
        for (std::size_t i = 0; i < count; ++i) {
            ids.push_back(kind + std::to_string(i + 1));
        }
    };
    number(part.faceIds, kernel::KernelAdapter::EnumerateFaces(part.shape).size(), 'f');
    number(part.edgeIds, kernel::KernelAdapter::EnumerateEdges(part.shape).size(), 'e');
    if (const auto volume = kernel::KernelAdapter::ComputeVolume(part.shape)) {
        part.ownVolume = volume.value;
    }
    part.properties["material"] = "Steel, Mild";
    return std::make_shared<const ComponentPart>(std::move(part));
}

/// Joins the bodies of an open part into one shape and keeps the IDs of their faces and edges.
std::string TakeBodies(const DocumentSession& session, ComponentPart& part) {
    const auto features = session.ListFeatures();
    const auto materials = BodyMaterials(part.records);
    std::vector<kernel::Shape> shapes;
    for (const auto& body : session.ListBodies()) {
        const auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            return shape.error;
        }
        shapes.push_back(shape.value);
        if (const auto placed = ComponentOfBody(features, body.id); placed.component) {
            part.children.push_back({placed.component->name, placed.component->component, placed.mirrored});
        } else {
            part.ownVolume += body.volume;
            if (const auto own = materials.find(body.id); own != materials.end()) {
                part.otherMaterials[own->second] += body.volume;
            }
        }
        const auto append = [](auto& ids, const auto& refs) {
            const std::size_t first = ids.size();
            ids.resize(first + refs.size());
            for (const auto& ref : refs) {
                const auto index = static_cast<std::size_t>(ref.currentIndex);
                if (index < refs.size()) {
                    ids[first + index] = ref.id;
                }
            }
        };
        append(part.faceIds, session.ListFaces(body.id));
        append(part.edgeIds, session.ListEdges(body.id));
    }
    if (shapes.empty()) {
        return "it has no bodies";
    }
    auto whole = shapes.size() == 1 ? kernel::Result<kernel::Shape>::Success(shapes.front())
                                    : kernel::MakeCompound(shapes);
    if (!whole) {
        return whole.error;
    }
    part.shape = std::move(whole.value);
    if (const auto bounds = kernel::KernelAdapter::ComputeBoundingBox(part.shape)) {
        part.bounds = bounds.value;
    }
    // Bodies that share a face count it once in the joined shape, which shifts all later ones.
    if (kernel::KernelAdapter::EnumerateFaces(part.shape).size() != part.faceIds.size()) {
        part.faceIds.clear();
    }
    if (kernel::KernelAdapter::EnumerateEdges(part.shape).size() != part.edgeIds.size()) {
        part.edgeIds.clear();
    }
    return {};
}

PlacedPart Among(std::span<const FeatureNode> features, std::string_view bodyId) {
    for (std::size_t i = 0; i < features.size(); ++i) {
        const FeatureNode& f = features[i];
        if (f.type == FeatureType::Component && f.outputBodyId == bodyId) {
            return {&f, nullptr, false};
        }
        const std::string prefix = f.id + kCopy;
        if (bodyId.starts_with(prefix) && bodyId.find_first_not_of("0123456789", prefix.size()) == std::string_view::npos) {
            // Only older features can hold the original, so this ends.
            PlacedPart original = Among(features.first(i), f.targetBodyId);
            original.pattern = original.component ? &f : nullptr;
            original.mirrored = original.mirrored != (f.type == FeatureType::Mirror);
            return original;
        }
    }
    return {};
}

} // namespace

std::string ComponentFileName(const std::filesystem::path& path) {
    std::error_code failed;
    const auto absolute = std::filesystem::absolute(path, failed);
    const auto text = (failed ? path : absolute).lexically_normal().generic_u8string();
    return {text.begin(), text.end()};
}

std::filesystem::path ComponentPath(std::string_view file) {
    return {std::u8string(file.begin(), file.end())};
}

bool ComponentLibrary::IsCurrent(const std::string& file) const {
    const auto entry = entries_.find(file);
    if (entry == entries_.end()) {
        return false;
    }
    if (generators::IsLibraryKey(file)) {
        return true;
    }
    std::error_code failed;
    const auto path = ComponentPath(file);
    if (std::filesystem::last_write_time(path, failed) != entry->second.changed || failed ||
        std::filesystem::file_size(path, failed) != entry->second.size || failed) {
        return false;
    }
    const auto& children = entry->second.part->children;
    return std::all_of(children.begin(), children.end(), [this](const auto& child) {
        if (child.part->shape.IsNull()) {
            return false; // It may have come back. This also ends a circle of files.
        }
        const auto now = entries_.find(child.part->file);
        return IsCurrent(child.part->file) && now->second.part == child.part;
    });
}

std::shared_ptr<const ComponentPart> ComponentLibrary::Load(const std::string& file) {
    if (IsCurrent(file)) {
        return entries_.at(file).part;
    }
    entries_.erase(file);
    if (generators::IsLibraryKey(file)) {
        return entries_.insert_or_assign(file, Entry{{}, 0, StandardPart(file)}).first->second.part;
    }

    const auto path = ComponentPath(file);
    ComponentPart part;
    part.file = file;
    const auto name = path.stem().u8string();
    part.name.assign(name.begin(), name.end());
    const auto fileName = path.filename().u8string();
    const std::string shown(fileName.begin(), fileName.end());

    if (std::find(loading_.begin(), loading_.end(), file) != loading_.end()) {
        return Unusable(std::move(part), shown + " contains itself");
    }
    Entry entry;
    std::error_code failed;
    entry.changed = std::filesystem::last_write_time(path, failed);
    if (!failed) {
        entry.size = std::filesystem::file_size(path, failed);
    }
    if (failed) {
        return Unusable(std::move(part), shown + " was not found");
    }

    loading_.push_back(file);
    const auto state = LoadDocument(path, this);
    loading_.pop_back();
    if (!state) {
        return Unusable(std::move(part), shown + " cannot be used: " + state.error);
    }
    DocumentSession session;
    if (const auto opened = session.LoadState(state.value); !opened.ok) {
        return Unusable(std::move(part), shown + " cannot be used: " + opened.error);
    }
    part.properties = state.value.properties;
    part.records = state.value.records;
    if (const auto error = TakeBodies(session, part); !error.empty()) {
        return Unusable(std::move(part), shown + " cannot be used: " + error);
    }
    entry.part = std::make_shared<const ComponentPart>(std::move(part));
    entries_[file] = entry;
    return entry.part;
}

bool UsesFile(const ComponentPart& part, const std::filesystem::path& file) {
    if (generators::IsLibraryKey(part.file)) {
        return false;
    }
    std::error_code failed;
    if (part.file == ComponentFileName(file) || std::filesystem::equivalent(ComponentPath(part.file), file, failed)) {
        return true;
    }
    return std::any_of(part.children.begin(), part.children.end(), [&](const auto& child) {
        return child.part && UsesFile(*child.part, file);
    });
}

std::optional<Seat> SeatOnEdge(const kernel::Shape& body, int edgeIndex) {
    const auto edges = kernel::KernelAdapter::EnumerateEdges(body);
    if (edgeIndex < 0 || static_cast<std::size_t>(edgeIndex) >= edges.size()) {
        return std::nullopt;
    }
    const auto& edge = edges[static_cast<std::size_t>(edgeIndex)];
    if (edge.curveType != kernel::EdgeCurveType::Circle) {
        return std::nullopt;
    }
    kernel::Vec3 normal = edge.axis;
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(body)) {
        const auto& n = face.normal;
        if (face.surfaceType != kernel::FaceSurfaceType::Plane ||
            std::abs(n.x * edge.axis.x + n.y * edge.axis.y + n.z * edge.axis.z) < 1.0 - 1.0e-6) {
            continue;
        }
        const auto around = kernel::EdgesOfFace(body, face.index);
        if (std::find(around.begin(), around.end(), edgeIndex) != around.end()) {
            normal = n;
            break;
        }
    }
    return Seat{{edge.center, normal, AnyAcross(normal)}, 2.0 * edge.radius};
}

std::optional<Seat> SeatOnFace(const kernel::Shape& body, int faceIndex) {
    const auto faces = kernel::KernelAdapter::EnumerateFaces(body);
    if (faceIndex < 0 || static_cast<std::size_t>(faceIndex) >= faces.size()) {
        return std::nullopt;
    }
    const auto& face = faces[static_cast<std::size_t>(faceIndex)];
    if (face.surfaceType == kernel::FaceSurfaceType::Plane) {
        return Seat{{face.centroid, face.normal, AnyAcross(face.normal)}, 0.0};
    }
    const auto cylinder = kernel::DescribeCylinderFace(body, faceIndex);
    if (!cylinder) {
        return std::nullopt;
    }
    // The end that faces up is the likely one for a part that goes in from outside.
    std::optional<Seat> best;
    for (const int edge : kernel::EdgesOfFace(body, faceIndex)) {
        const auto seat = SeatOnEdge(body, edge);
        const auto height = [](const Seat& s) { return s.place.normal.z + 0.1 * s.place.normal.y - 0.01 * s.place.normal.x; };
        if (seat && (!best || height(*seat) > height(*best))) {
            best = seat;
        }
    }
    const auto& axis = cylinder.value.axis;
    return best ? best : Seat{{axis.origin, axis.direction, AnyAcross(axis.direction)}, 2.0 * cylinder.value.radius};
}

PlacedPart ComponentOfBody(const std::vector<FeatureNode>& features, std::string_view bodyId) {
    return Among(features, bodyId);
}

std::string CopyBodyId(const FeatureNode& pattern, std::size_t index) {
    return pattern.id + kCopy + std::to_string(index + 1);
}

kernel::Plane3 PlaceFromAngles(const kernel::Vec3& origin, const kernel::Vec3& anglesDeg) {
    const double cx = std::cos(anglesDeg.x / kDegrees);
    const double sx = std::sin(anglesDeg.x / kDegrees);
    const double cy = std::cos(anglesDeg.y / kDegrees);
    const double sy = std::sin(anglesDeg.y / kDegrees);
    const double cz = std::cos(anglesDeg.z / kDegrees);
    const double sz = std::sin(anglesDeg.z / kDegrees);
    // The first and the last column of Rz * Ry * Rx
    return {origin,
            {cz * sy * cx + sz * sx, sz * sy * cx - cz * sx, cy * cx},
            {cz * cy, sz * cy, -sy}};
}

kernel::Plane3 MotionBetween(const kernel::Plane3& from, const kernel::Plane3& to) {
    using Rows = std::array<kernel::Vec3, 3>;
    const auto axes = [](const kernel::Plane3& p) -> Rows {
        const auto& x = p.xDir;
        const auto& z = p.normal;
        return {x, {z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x}, z};
    };
    const Rows a = axes(from);
    const Rows b = axes(to);
    // Each axis of `from` turns into the same one of `to`.
    const auto turn = [&](const kernel::Vec3& v) {
        kernel::Vec3 out{};
        for (std::size_t i = 0; i < 3; ++i) {
            const double along = v.x * a[i].x + v.y * a[i].y + v.z * a[i].z;
            out = {out.x + along * b[i].x, out.y + along * b[i].y, out.z + along * b[i].z};
        }
        return out;
    };
    const kernel::Vec3 start = turn(from.origin);
    return {{to.origin.x - start.x, to.origin.y - start.y, to.origin.z - start.z}, turn({0, 0, 1}), turn({1, 0, 0})};
}

kernel::Vec3 AnglesOf(const kernel::Plane3& place) {
    const auto& x = place.xDir;
    const auto& z = place.normal;
    const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    const double turnY = std::asin(std::clamp(-x.z, -1.0, 1.0));
    if (std::abs(x.z) > 1.0 - 1.0e-12) {
        return {0.0, turnY * kDegrees, std::atan2(-y.x, y.y) * kDegrees}; // X and Z turn the same way here.
    }
    return {std::atan2(y.z, z.z) * kDegrees, turnY * kDegrees, std::atan2(x.y, x.x) * kDegrees};
}

} // namespace spark3d::document
