#include "spark3d/document/component.hpp"

#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"

#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_names.hpp"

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
constexpr std::string_view kCopy = "_copy";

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
    kernel::TopologyHistory cut; // Empty when the thread is not cut
    auto made = generators::MakeLibraryPart(*item, &cut);
    if (!made) {
        return Unusable(std::move(part), made.error);
    }
    part.shape = std::move(made.value);
    // The same part is always built the same way, and another length or size of one kind has its faces
    // in the same order, so a constraint finds its face again after a change of size. A cut thread keeps
    // the names of the part without it, and its own faces come after them.
    const auto number = [](std::vector<std::string>& ids, std::size_t count, const std::vector<std::vector<int>>& moved, char kind) {
        ids.resize(count);
        for (std::size_t i = 0; i < moved.size(); ++i) {
            if (!moved[i].empty() && static_cast<std::size_t>(moved[i].front()) < count) {
                ids[static_cast<std::size_t>(moved[i].front())] = kind + std::to_string(i + 1);
            }
        }
        std::size_t next = moved.size();
        for (auto& id : ids) {
            if (id.empty()) {
                id = kind + std::to_string(++next);
            }
        }
    };
    number(part.faceIds, kernel::KernelAdapter::EnumerateFaces(part.shape).size(), cut.faces, 'f');
    number(part.edgeIds, kernel::KernelAdapter::EnumerateEdges(part.shape).size(), cut.edges, 'e');
    if (const auto volume = kernel::KernelAdapter::ComputeVolume(part.shape)) {
        part.ownVolume = volume.value;
    }
    part.threads = ThreadsOfStandardPart(part.shape, *item);
    const auto* material = materials::Find(generators::MaterialOfPart(*item));
    part.properties["material"] = material ? material->name : std::string(kStandardPartMaterial);
    if (const auto* size = generators::FindLibrarySize(*item); size && size->bought) {
        ProjectProperties about;
        about.partNumber = size->bought->number;
        about.description = size->bought->about;
        about.vendor = size->bought->maker;
        about.link = size->bought->link;
        part.records[std::string(kProjectRecord)] = ProjectPropertiesText(about);
        part.weighedKg = generators::WeightFromMaker(*item);
    }
    return std::make_shared<const ComponentPart>(std::move(part));
}

bool IsNoPlace(const kernel::Plane3& frame) {
    return frame.normal.x == 0.0 && frame.normal.y == 0.0 && frame.normal.z == 0.0;
}

/// The sketches, joint origins, patterns and sources of the steps of an open part
void TakeFeatures(const std::vector<FeatureNode>& features, ComponentPart& part) {
    for (const auto& f : features) {
        if (f.type == FeatureType::Sketch && f.sketch && IsActive(f)) {
            // Formulas and projected edges belong to the file. Here only their result counts.
            SketchData sketch = *f.sketch;
            for (auto& c : sketch.constraints) {
                c.formula.clear();
            }
            for (auto& p : sketch.points) {
                p.source.clear();
            }
            for (auto& c : sketch.curves) {
                c.sourceBodyId.clear();
                c.sourceEdgeId.clear();
            }
            part.sketches.push_back({f.id, f.name, f.plane, std::make_shared<const SketchData>(std::move(sketch))});
        }
        if (f.type == FeatureType::JointOrigin && IsActive(f)) {
            part.jointOrigins.push_back({f.id, f.name, f.plane});
        }
        const bool isPattern = f.type == FeatureType::PatternRectangular || f.type == FeatureType::PatternCircular ||
                               f.type == FeatureType::PatternSketch || f.type == FeatureType::PatternPath;
        if (isPattern && IsActive(f) && !f.frames.empty()) {
            part.patterns.push_back({f.id, f.name, f.frames});
        }
        if (f.type == FeatureType::Mirror && IsActive(f) && f.frames.size() == f.referenceFeatureIds.size()) {
            for (std::size_t i = 0; i < f.frames.size(); ++i) { // Each hole moves in its own way.
                const auto hole = std::find_if(features.begin(), features.end(), [&](const auto& each) { return each.id == f.referenceFeatureIds[i]; });
                if (hole != features.end() && !IsNoPlace(f.frames[i])) {
                    part.patterns.push_back({f.id + "/" + hole->id, f.name + " (" + hole->name + ")", {f.frames[i]}});
                }
            }
        }
        if (IsDerived(f) && f.component) {
            part.sources.push_back(f.component);
        }
    }
}

/// Joins the shapes of an open part. Returns what went wrong.
std::string JoinShapes(const std::vector<kernel::Shape>& shapes, ComponentPart& part) {
    if (shapes.empty()) {
        part.isEmpty = true;
        return {};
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
        part.threads.clear();
        part.decals.clear();
    }
    if (kernel::KernelAdapter::EnumerateEdges(part.shape).size() != part.edgeIds.size()) {
        part.edgeIds.clear();
    }
    return {};
}

/// Joins the bodies of an open part into one shape and keeps the IDs of their faces and edges.
std::string TakeBodies(const DocumentSession& session, ComponentPart& part) {
    const auto features = session.ListFeatures();
    const auto materials = BodyMaterials(session);
    TakeFeatures(features, part);
    for (const auto& datum : ListDatums(session)) {
        if (!datum.id.starts_with("origin/")) {
            part.workFeatures.push_back({datum.id, datum.name, datum.kind, datum.place});
        }
    }
    for (const auto& p : session.ListGlobalParameters()) {
        part.parameters[p.name] = p.value;
    }
    part.sizes = ParametersOfPart(session);
    std::vector<kernel::Shape> shapes;
    const auto threads = NotedThreads(session);
    const auto decals = DecalsOf(session);
    const auto notes = ReadBrowserNotes(session);
    for (const auto& body : session.ListBodies()) {
        const auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            return shape.error;
        }
        shapes.push_back(shape.value);
        int child = -1;
        if (const auto placed = ComponentOfBody(features, body.id); placed.component) {
            child = static_cast<int>(part.children.size());
            part.children.push_back({placed.component->name, placed.component->component, placed.mirrored});
        } else {
            part.ownVolume += body.volume;
            if (const auto own = materials.find(body.id); own != materials.end()) {
                part.otherMaterials[own->second] += body.volume;
            }
        }
        const auto idsOf = [](const auto& refs) {
            std::vector<std::string> ids(refs.size());
            for (const auto& ref : refs) {
                const auto index = static_cast<std::size_t>(ref.currentIndex);
                if (index < refs.size()) {
                    ids[index] = ref.id;
                }
            }
            return ids;
        };
        const auto append = [](auto& ids, const auto& more) { ids.insert(ids.end(), more.begin(), more.end()); };
        part.bodies.push_back({body.id, body.name, shape.value, idsOf(session.ListFaces(body.id)), idsOf(session.ListEdges(body.id)),
                               BodyName(notes, body.id), child});
        if (const auto own = threads.find(body.id); own != threads.end()) {
            for (auto thread : own->second) {
                thread.face += static_cast<int>(part.faceIds.size());
                part.threads.push_back(std::move(thread));
            }
        }
        for (auto decal : decals) {
            if (decal.bodyId == body.id) {
                for (int& face : decal.faces) {
                    face += static_cast<int>(part.faceIds.size());
                }
                part.decals.push_back(std::move(decal));
            }
        }
        append(part.faceIds, part.bodies.back().faceIds);
        append(part.edgeIds, part.bodies.back().edgeIds);
    }
    return JoinShapes(shapes, part);
}

/// With its own parts as they are now
kernel::Result<DocumentState> OfDraft(DocumentState state, ComponentLibrary& library) {
    for (auto& f : state.features) {
        if (!f.componentFile.empty() && !f.notLoaded && f.component) {
            f.component = library.Load(f);
        }
    }
    return kernel::Result<DocumentState>::Success(std::move(state));
}

PlacedPart Among(std::span<const FeatureNode> features, std::string_view bodyId) {
    for (std::size_t i = 0; i < features.size(); ++i) {
        const FeatureNode& f = features[i];
        if (f.type == FeatureType::Component && f.outputBodyId == bodyId) {
            return {&f, nullptr, false};
        }
        // Asked for every body of a large assembly, so nothing is put together here.
        if (bodyId.starts_with(f.id) && bodyId.substr(f.id.size()).starts_with(kCopy) &&
            bodyId.find_first_not_of("0123456789", f.id.size() + kCopy.size()) == std::string_view::npos) {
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

std::filesystem::path PresentPath(std::string_view file) {
    return package::PresentFile(ComponentPath(file));
}

ComponentLibrary ComponentLibrary::OnlyFrom(const std::filesystem::path& folder, bool keepsFaults) {
    ComponentLibrary library;
    library.store_->only = ComponentPath(ComponentFileName(folder));
    library.store_->keepsFaults = keepsFaults;
    return library;
}

bool ComponentLibrary::Takes(const std::filesystem::path& file) const {
    if (!store_->only) {
        return true;
    }
    const auto inside = ComponentPath(ComponentFileName(file)).lexically_relative(*store_->only);
    return !inside.empty() && *inside.begin() != ".." && *inside.begin() != ".";
}

std::string FirstFault(std::span<const FeatureNode> features) {
    const auto fault = std::find_if(features.begin(), features.end(), [](const auto& f) { return !f.suppressed && !f.rolledBack && !f.error.empty(); });
    return fault == features.end() ? std::string() : fault->name.empty() ? fault->error : fault->name + ": " + fault->error;
}

bool ComponentLibrary::IsCurrent(const Key& key) const {
    const auto entry = store_->entries.find(key);
    if (entry == store_->entries.end()) {
        return false;
    }
    if (generators::IsLibraryKey(key.file)) {
        return true;
    }
    if ((key.copy.empty() ? store_->drafts.StampOf(key.file) : package::StampOf(PresentPath(key.copy))) != entry->second.stamp) {
        return false;
    }
    const auto isCurrent = [this](const std::shared_ptr<const ComponentPart>& used) {
        if (!used || !IsUsable(*used)) {
            return false; // It may have come back. This also ends a circle of files.
        }
        const Key its = KeyOf(*used);
        const auto now = store_->entries.find(its);
        return IsCurrent(its) && now->second.part == used;
    };
    const auto& part = *entry->second.part;
    return std::all_of(part.children.begin(), part.children.end(), [&](const auto& child) { return isCurrent(child.part); }) &&
           std::all_of(part.sources.begin(), part.sources.end(), isCurrent);
}

std::shared_ptr<const ComponentPart> ComponentLibrary::Load(const std::string& file, const std::string& configuration, const std::string& copy) {
    const Key key{file, copy, configuration};
    if (IsCurrent(key)) {
        return store_->entries.at(key).part;
    }
    store_->entries.erase(key);
    if (generators::IsLibraryKey(file)) {
        return store_->entries.insert_or_assign(key, Entry{{}, StandardPart(file)}).first->second.part;
    }

    const auto path = copy.empty() ? PresentPath(file) : ComponentPath(copy);
    ComponentPart part;
    part.file = file;
    part.copy = copy;
    part.configuration = configuration;
    const auto name = path.stem().u8string();
    part.name.assign(name.begin(), name.end());
    const auto fileName = path.filename().u8string();
    const std::string shown(fileName.begin(), fileName.end());

    if (std::find(store_->loading.begin(), store_->loading.end(), key.ReadFrom()) != store_->loading.end()) {
        return Unusable(std::move(part), shown + " contains itself");
    }
    if (!Takes(path)) {
        return Unusable(std::move(part), shown + " does not belong to these files");
    }
    Entry entry;
    const auto draft = copy.empty() ? store_->drafts.Find(file) : nullptr;
    entry.stamp = draft ? store_->drafts.StampOf(file) : package::StampOf(path);
    if (!entry.stamp) {
        return Unusable(std::move(part), shown + " was not found");
    }

    store_->loading.push_back(key.ReadFrom());
    const auto state = draft ? OfDraft(*draft, *this) : LoadDocument(path, this);
    store_->loading.pop_back();
    if (!state) {
        return Unusable(std::move(part), shown + " cannot be used: " + state.error);
    }
    DocumentSession session;
    session.SetPartLoader([this](const std::string& other, const std::string& version) { return Load(other, version); });
    if (const auto opened = session.LoadState(state.value); !opened.ok) {
        return Unusable(std::move(part), shown + " cannot be used: " + opened.error);
    }
    part.properties = state.value.properties;
    auto table = session.Configurations();
    for (const auto& row : table.rows) {
        part.configurations.push_back(row.name);
    }
    if (!configuration.empty() && !table.Find(configuration)) {
        return Unusable(std::move(part), shown + " has no version '" + configuration + "'");
    }
    if (!configuration.empty() && configuration != table.active) {
        if (const auto changed = session.ActivateConfiguration(configuration); !changed.ok) {
            return Unusable(std::move(part), shown + " cannot be used: " + changed.error);
        }
        table.active = configuration;
    }
    if (const auto fault = RefusesFaults() ? FirstFault(session.ListFeatures()) : std::string(); !fault.empty()) {
        return Unusable(std::move(part), shown + " cannot be used: " + fault);
    }
    if (const auto* row = table.Find(table.active)) {
        part.shownConfiguration = row->name;
        const auto material = row->properties.find(kMaterialColumn);
        if (material != row->properties.end() && !material->second.empty() && material->second != part.properties[kMaterialColumn]) {
            part.properties.erase(kAppearanceColumn); // It belongs to the material of the document.
        }
        for (const auto& [property, text] : row->properties) {
            if (!text.empty() && IsLookColumn(property)) {
                part.properties[property] = text;
                part.hasVersionLook = true;
            }
        }
    }
    part.records = state.value.records;
    if (std::any_of(table.properties.begin(), table.properties.end(), [](const auto& column) { return !IsLookColumn(column); })) {
        auto& record = part.records[std::string(kProjectRecord)];
        record = ProjectPropertiesText(OfVersion(ParseProjectProperties(record), table)); // Each version has its own part number.
    }
    if (const auto error = TakeBodies(session, part); !error.empty()) {
        return Unusable(std::move(part), shown + " cannot be used: " + error);
    }
    if (part.isEmpty) {
        part.error = shown + " has no bodies yet";
    }
    part.stamp = entry.stamp;
    entry.part = std::make_shared<const ComponentPart>(std::move(part));
    store_->entries[key] = entry;
    return entry.part;
}

double DensityOfPart(const ComponentPart& part, double ofMaterial) {
    return part.weighedKg > 0.0 && part.ownVolume > 0.0 ? part.weighedKg / (part.ownVolume * 1.0e-9) : ofMaterial;
}

bool IsAsRead(const ComponentPart& part) {
    if (generators::IsLibraryKey(part.file)) {
        return true;
    }
    return part.stamp && part.copy.empty() && package::StampOf(PresentPath(part.file)) == part.stamp &&
           std::all_of(part.children.begin(), part.children.end(), [](const auto& child) { return child.part && IsAsRead(*child.part); }) &&
           std::all_of(part.sources.begin(), part.sources.end(), [](const auto& source) { return source && IsAsRead(*source); });
}

bool ComponentLibrary::HasChanged(const ComponentPart& part) const {
    if (generators::IsLibraryKey(part.file) || !IsUsable(part)) {
        return false;
    }
    if (!part.copy.empty()) {
        return package::IsThere(PresentPath(part.file));
    }
    const auto stamp = store_->drafts.StampOf(part.file);
    if (!stamp) {
        return false;
    }
    const auto entry = store_->entries.find(KeyOf(part));
    if (entry == store_->entries.end() || entry->second.part.get() != &part || entry->second.stamp != stamp) {
        return true;
    }
    return std::any_of(part.children.begin(), part.children.end(), [this](const auto& child) { return child.part && HasChanged(*child.part); }) ||
           std::any_of(part.sources.begin(), part.sources.end(), [this](const auto& source) { return source && HasChanged(*source); });
}

void ComponentLibrary::DraftWasSaved(const std::string& file) {
    const auto before = store_->drafts.StampOf(file);
    store_->drafts.Drop(file);
    const auto now = store_->drafts.StampOf(file);
    for (auto& [key, entry] : store_->entries) {
        if (key.copy.empty() && entry.stamp && entry.stamp == before) {
            entry.stamp = now;
        }
    }
}

void ComponentLibrary::ReadSavedDrafts() {
    std::erase_if(store_->entries, [](const auto& each) {
        const auto& [key, entry] = each;
        return key.copy.empty() && entry.stamp && entry.part->stamp != entry.stamp;
    });
}

std::shared_ptr<const ComponentPart> ComponentLibrary::StandIn(const FeatureNode& f) const {
    ComponentPart part;
    part.file = f.componentFile;
    part.copy = f.componentCopy;
    part.configuration = f.componentConfiguration;
    const auto name = ComponentPath(f.componentFile).stem().u8string();
    part.name.assign(name.begin(), name.end());
    part.error = part.name + " is not loaded";
    // What was read holds on to parts, so this must not hold on to it.
    part.read = [store = std::weak_ptr<Store>(store_), file = f.componentFile, configuration = f.componentConfiguration, copy = f.componentCopy]() {
        ComponentLibrary library;
        if (auto shared = store.lock()) {
            library.store_ = std::move(shared);
        }
        return library.Load(file, configuration, copy);
    };
    return std::make_shared<const ComponentPart>(std::move(part));
}

bool UsesFile(const ComponentPart& part, const std::filesystem::path& file) {
    if (generators::IsLibraryKey(part.file)) {
        return false;
    }
    std::error_code failed;
    if (part.file == ComponentFileName(file) || std::filesystem::equivalent(PresentPath(part.file), file, failed)) {
        return true;
    }
    return std::any_of(part.children.begin(), part.children.end(), [&](const auto& child) {
        return child.part && UsesFile(*child.part, file);
    }) || std::any_of(part.sources.begin(), part.sources.end(), [&](const auto& source) { return UsesFile(*source, file); });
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
    double inner = edge.radius;
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(body)) {
        const auto& n = face.normal;
        if (face.surfaceType != kernel::FaceSurfaceType::Plane ||
            std::abs(n.x * edge.axis.x + n.y * edge.axis.y + n.z * edge.axis.z) < 1.0 - 1.0e-6) {
            continue;
        }
        const auto around = kernel::EdgesOfFace(body, face.index);
        if (std::find(around.begin(), around.end(), edgeIndex) != around.end()) {
            normal = n;
            for (const int other : around) {
                const auto& ring = edges[static_cast<std::size_t>(other)];
                if (ring.curveType == kernel::EdgeCurveType::Circle &&
                    std::hypot(ring.center.x - edge.center.x, ring.center.y - edge.center.y, ring.center.z - edge.center.z) < 1.0e-6) {
                    inner = std::min(inner, ring.radius);
                }
            }
            break;
        }
    }
    return Seat{{edge.center, normal, AnyAcross(normal)}, 2.0 * edge.radius, 2.0 * inner};
}

std::optional<Seat> SeatOnFace(const kernel::Shape& body, int faceIndex) {
    const auto faces = kernel::KernelAdapter::EnumerateFaces(body);
    if (faceIndex < 0 || static_cast<std::size_t>(faceIndex) >= faces.size()) {
        return std::nullopt;
    }
    const auto& face = faces[static_cast<std::size_t>(faceIndex)];
    if (face.surfaceType == kernel::FaceSurfaceType::Plane) {
        return Seat{{face.centroid, face.normal, AnyAcross(face.normal)}, 0.0, 0.0};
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
    const double diameter = 2.0 * cylinder.value.radius;
    return best ? best : Seat{{axis.origin, axis.direction, AnyAcross(axis.direction)}, diameter, diameter};
}

PlacedPart ComponentOfBody(std::span<const FeatureNode> features, std::string_view bodyId) {
    return Among(features, bodyId);
}

std::string CopyBodyId(const FeatureNode& pattern, std::size_t index) {
    return pattern.id + std::string(kCopy) + std::to_string(index + 1);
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

kernel::Vec3 PointIn(const kernel::Plane3& place, const kernel::Vec3& point) {
    const auto& [o, z, x] = place;
    const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    return {o.x + point.x * x.x + point.y * y.x + point.z * z.x, o.y + point.x * x.y + point.y * y.y + point.z * z.y,
            o.z + point.x * x.z + point.y * y.z + point.z * z.z};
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
