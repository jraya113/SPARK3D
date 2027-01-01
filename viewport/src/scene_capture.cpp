// What the 3D view takes from a document, and the names of what it can select.
#include "spark3d/viewport/model_scene.hpp"

#include "display_shape.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/space_curves.hpp"
#include "spark3d/mbd/annotation_views.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/component_annotations.hpp"
#include "spark3d/mbd/sketch_sizes.hpp"
#include "spark3d/mbd/weld_symbols.hpp"

#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <TopoDS_Shape.hxx>
#include <vtkNew.h>

#include <algorithm>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace spark3d::viewport {

std::vector<BodyGeometry> CaptureBodies(const document::ICommandSession& session) {
    std::vector<BodyGeometry> out;
    auto threads = document::NotedThreads(session);
    std::map<std::string, document::FeatureNode> welds;
    for (auto& f : session.ListFeatures()) {
        if (f.type == document::FeatureType::Weld) {
            welds.emplace(f.outputBodyId, std::move(f));
        }
    }
    for (const auto& summary : session.ListBodies()) {
        const auto shape = session.GetBodyShape(summary.id);
        if (!shape || shape.value.IsNull()) {
            continue;
        }
        out.push_back({summary.id, shape.value, session.ListFaces(summary.id), session.ListEdges(summary.id), {}, {}});
        if (const auto own = threads.find(summary.id); own != threads.end()) {
            out.back().threads = std::move(own->second);
        }
        if (const auto weld = welds.find(summary.id); weld != welds.end()) {
            if (auto facts = document::DescribeWeld(session, weld->second)) {
                out.back().bead = std::move(facts.value.sections);
            }
        }
    }
    return out;
}

void PrepareForDisplay(std::vector<BodyGeometry>& bodies) {
    EnsureMesher();
    std::unordered_map<const kernel::ShapeImpl*, kernel::Shape> originals;
    for (auto& body : bodies) {
        const auto* origin = kernel::OriginOf(body.shape);
        if (origin && originals.contains(origin->original.Impl().get())) {
            body.display = originals.at(origin->original.Impl().get());
            continue;
        }
        const TopoDS_Shape occt = CopyForDisplay(origin ? origin->original : body.shape);
        if (occt.IsNull()) {
            continue;
        }
        // The same source as in the scene, so that the triangles are as fine.
        vtkNew<IVtkTools_ShapeDataSource> source;
        source->SetShape(new IVtkOCC_Shape(occt));
        source->Update();
        body.display = kernel::FromOcctShape(occt);
        if (origin) {
            originals.emplace(origin->original.Impl().get(), body.display);
        }
    }
}

std::vector<drawing::ModelAnnotation> CaptureAnnotations(const document::ICommandSession& session) {
    const auto features = session.ListFeatures();
    const bool hasWelds = std::any_of(features.begin(), features.end(), [](const auto& f) { return f.type == document::FeatureType::Weld; });
    std::vector<drawing::ModelAnnotation> out;
    if (hasWelds || !session.Record(mbd::kAnnotationsRecord).empty()) {
        const mbd::PartFeatures part(session);
        if (const auto set = mbd::AnnotationsOf(session, part); set && set.value.shown) {
            const auto representations = document::ReadRepresentations(session);
            out = mbd::Shown(mbd::InView(set.value, representations.ActiveView()), part);
            if (set.value.partsShown) {
                const auto onParts = mbd::ShownOnParts(session, part);
                out.insert(out.end(), onParts.begin(), onParts.end());
            }
        }
    }
    const auto sizes = mbd::SketchSizes(session);
    out.insert(out.end(), sizes.begin(), sizes.end());
    return out;
}

SelectionInfo AreaItem(const std::string& sketchId, int index) {
    return {SelectionKind::Area, sketchId, std::to_string(index), index, sketchId};
}

SelectionInfo VertexItem(const std::string& bodyId, int index) {
    const std::string name = "vertex/" + std::to_string(index);
    return {SelectionKind::Vertex, bodyId, name, index, name};
}

SelectionInfo SketchItem(const std::string& sketchId) {
    return {SelectionKind::Sketch, sketchId, {}, -1, sketchId};
}

std::vector<SelectionInfo> Toggled(std::vector<SelectionInfo> items, const SelectionInfo& item) {
    if (const auto it = std::find(items.begin(), items.end(), item); it != items.end()) {
        items.erase(it);
        return items;
    }
    std::erase_if(items, [&](const auto& other) {
        const bool anyBody = item.kind == SelectionKind::Body || item.kind == SelectionKind::Sketch;
        return other.kind != item.kind || (!anyBody && other.bodyId != item.bodyId);
    });
    items.push_back(item);
    return items;
}

bool operator==(const SketchGeometry& a, const SketchGeometry& b) {
    const auto samePoint = [](const kernel::Vec3& p, const kernel::Vec3& q) {
        return p.x == q.x && p.y == q.y && p.z == q.z;
    };
    return a.id == b.id && std::equal(a.lines.begin(), a.lines.end(), b.lines.begin(), b.lines.end(),
                                      [&](const auto& s, const auto& t) {
                                          return std::equal(s.begin(), s.end(), t.begin(), t.end(), samePoint);
                                      });
}

std::vector<SketchGeometry> CaptureSketches(const document::ICommandSession& session) {
    const auto features = session.ListFeatures();
    const auto notes = document::ReadBrowserNotes(session);
    std::vector<SketchGeometry> out;
    for (const auto& feature : features) {
        if (feature.type == document::FeatureType::Sketch3D && document::IsActive(feature) &&
            document::IsSketchShown(notes, features, feature.id)) {
            out.push_back({feature.id, kernel::SampleEdges(feature.curves)});
            continue;
        }
        if (feature.type != document::FeatureType::Sketch || !feature.sketch || feature.suppressed ||
            !document::IsSketchShown(notes, features, feature.id)) {
            continue;
        }
        const kernel::Vec3& o = feature.plane.origin;
        const kernel::Vec3& n = feature.plane.normal;
        const kernel::Vec3& x = feature.plane.xDir;
        const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
        SketchGeometry sketch{feature.id, {}};
        for (const auto& curve : document::ProfileOf(*feature.sketch)) {
            std::vector<kernel::Vec3> line;
            for (const auto& p : kernel::SampleCurve(curve)) {
                line.push_back({o.x + p.u * x.x + p.v * y.x, o.y + p.u * x.y + p.v * y.y,
                                o.z + p.u * x.z + p.v * y.z});
            }
            sketch.lines.push_back(std::move(line));
        }
        out.push_back(std::move(sketch));
    }
    return out;
}

} // namespace spark3d::viewport
