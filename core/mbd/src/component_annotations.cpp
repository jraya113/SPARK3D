#include "spark3d/mbd/component_annotations.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace spark3d::mbd {

namespace {

/// The way from the file of a part to its place in the assembly. None for a body with a shape of its own, such as the
/// opposite hand.
std::optional<kernel::Plane3> WayTo(const document::ComponentPart& file, const document::ICommandSession& session, const std::string& body) {
    const auto shape = session.GetBodyShape(body);
    return shape && !file.shape.IsNull() ? kernel::WayToCopy(file.shape, shape.value) : std::nullopt;
}

Vec3 Turned(const Vec3& v, const kernel::Plane3& way) {
    const auto& [origin, z, x] = way;
    const Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    return {v.x * x.x + v.y * y.x + v.z * z.x, v.x * x.y + v.y * y.y + v.z * z.y, v.x * x.z + v.y * y.z + v.z * z.z};
}

Vec3 Moved(const Vec3& p, const kernel::Plane3& way) {
    const Vec3 out = Turned(p, way);
    return {out.x + way.origin.x, out.y + way.origin.y, out.z + way.origin.z};
}

} // namespace

AnnotationSet OnBody(AnnotationSet set, const document::ComponentPart& file, const document::ICommandSession& session, const std::string& body) {
    const auto match = [](const std::vector<std::string>& ids, const auto& now) {
        std::map<std::string, std::string> out;
        if (ids.size() == now.size()) { // Otherwise the assembly has changed the part, for example with a hole.
            for (const auto& each : now) {
                if (each.currentIndex >= 0 && static_cast<std::size_t>(each.currentIndex) < ids.size()) {
                    out.emplace(ids[static_cast<std::size_t>(each.currentIndex)], each.id);
                }
            }
        }
        return out;
    };
    const auto faces = match(file.faceIds, session.ListFaces(body));
    const auto edges = match(file.edgeIds, session.ListEdges(body));
    const auto isLost = [&](Reference& on) {
        const auto& ids = on.edge ? edges : faces;
        const auto found = ids.find(on.item);
        if (found == ids.end()) {
            return true;
        }
        on = {body, found->second, on.edge};
        return false;
    };
    std::erase_if(set.items, [&](Annotation& item) {
        std::erase_if(item.also, isLost);
        return item.on.empty() || std::any_of(item.on.begin(), item.on.end(), isLost);
    });
    if (const auto way = WayTo(file, session, body)) {
        for (auto& item : set.items) {
            item.frame = {Turned(item.frame.right, *way), Turned(item.frame.up, *way)};
            item.tip = Moved(item.tip, *way);
            item.offset = Turned(item.offset, *way);
        }
    }
    return set;
}

std::vector<PartAnnotations> ComponentAnnotations(const document::ICommandSession& session) {
    std::vector<PartAnnotations> out;
    const auto features = session.ListFeatures();
    if (std::none_of(features.begin(), features.end(), [](const auto& f) { return f.component && f.component->records.contains(kAnnotationsRecord); })) {
        return out; // Most documents end here, so that nothing has to look at their bodies.
    }
    std::map<const document::ComponentPart*, std::optional<AnnotationSet>> read; // A file is often placed many times.
    for (const auto& body : session.ListBodies()) {
        const auto placed = document::ComponentOfBody(features, body.id);
        const auto* file = placed.component ? placed.component->component.get() : nullptr;
        if (!file) {
            continue;
        }
        auto [known, isNew] = read.try_emplace(file);
        if (const auto record = file->records.find(kAnnotationsRecord); isNew && record != file->records.end()) {
            if (auto own = Parse(record->second); own && own.value.shown) {
                std::erase_if(own.value.items, [](const auto& item) { return item.hidden || !item.weld.empty(); });
                known->second = std::move(own.value);
            }
        }
        if (known->second && WayTo(*file, session, body.id)) {
            if (auto set = OnBody(*known->second, *file, session, body.id); !set.items.empty()) {
                out.push_back({body.id, std::move(set)});
            }
        }
    }
    return out;
}

std::vector<drawing::ModelAnnotation> ShownOnParts(const document::ICommandSession& session, const PartFeatures& part) {
    std::vector<drawing::ModelAnnotation> out;
    for (const auto& [body, set] : ComponentAnnotations(session)) {
        for (auto& shown : Shown(set, part)) {
            shown.id = 0;
            out.push_back(std::move(shown));
        }
    }
    return out;
}

} // namespace spark3d::mbd
