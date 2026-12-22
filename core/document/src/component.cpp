#include "spark3d/document/component.hpp"

#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <set>
#include <system_error>
#include <utility>

namespace spark3d::document {

namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;

std::shared_ptr<const ComponentPart> Unusable(ComponentPart part, std::string error) {
    part.shape = {};
    part.error = std::move(error);
    return std::make_shared<const ComponentPart>(std::move(part));
}

/// Joins the bodies of an open part into one shape and keeps the IDs of their faces and edges.
std::string TakeBodies(const DocumentSession& session, ComponentPart& part) {
    std::set<std::string> placed;
    for (const auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::Component && IsActive(f)) {
            placed.insert(f.outputBodyId);
            part.children.push_back({f.name, f.plane, f.component});
        }
    }
    std::vector<kernel::Shape> shapes;
    for (const auto& body : session.ListBodies()) {
        const auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            return shape.error;
        }
        shapes.push_back(shape.value);
        if (!placed.contains(body.id)) {
            part.ownVolume += body.volume;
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
    if (const auto error = TakeBodies(session, part); !error.empty()) {
        return Unusable(std::move(part), shown + " cannot be used: " + error);
    }
    entry.part = std::make_shared<const ComponentPart>(std::move(part));
    entries_[file] = entry;
    return entry.part;
}

bool UsesFile(const ComponentPart& part, const std::filesystem::path& file) {
    std::error_code failed;
    if (part.file == ComponentFileName(file) || std::filesystem::equivalent(ComponentPath(part.file), file, failed)) {
        return true;
    }
    return std::any_of(part.children.begin(), part.children.end(), [&](const auto& child) {
        return child.part && UsesFile(*child.part, file);
    });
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
