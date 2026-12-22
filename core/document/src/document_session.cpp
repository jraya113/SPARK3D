#include "spark3d/document/document_session.hpp"

#include "feature_operations.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDataStd_Integer.hxx>
#include <TDataStd_Name.hxx>
#include <TDataStd_Real.hxx>
#include <TDF_Label.hxx>
#include <TDocStd_Application.hxx>
#include <TDocStd_Document.hxx>
#include <TNaming_Builder.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace spark3d::document {

namespace {

constexpr int kUndoLimit = 100;
constexpr double kPi = 3.14159265358979323846;

double ParamOr(const FeatureNode& f, const char* key, double fallback) {
    const auto it = f.parameters.find(key);
    return it == f.parameters.end() ? fallback : it->second;
}

double VecDot(const kernel::Vec3& a, const kernel::Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

TopoDS_Shape ShapeToOcctViaBrep(const kernel::Shape& shape) {
    const auto brep = kernel::KernelAdapter::SerializeBrep(shape);
    if (!brep) {
        return TopoDS_Shape();
    }
    std::istringstream iss(brep.value);
    TopoDS_Shape out;
    BRep_Builder builder;
    BRepTools::Read(out, iss, builder);
    return out;
}

struct BodyRecord {
    std::string id;
    std::string name;
    kernel::Shape shape;
    std::vector<FaceRef> faces;
    std::vector<EdgeRef> edges;
    std::set<std::string> usedIds; // Every ID ever given out, so a lost one is never reused
};

/// Everything that undo and rollback restore. Copies are cheap: shapes are immutable and
/// shared, so a copy holds references to geometry instead of duplicating it.
struct DocumentSnapshot {
    std::vector<FeatureNode> features;
    std::vector<BodyRecord> bodies;
    std::vector<BoundaryGroupBinding> boundaryGroups;
    ParameterTable globalParams;
    std::vector<ParameterBinding> paramBindings;
    int nextFeatureNum = 1;
    int nextBodyNum = 1;
    std::uint64_t contentId = 0;
};

kernel::Vec3 NormalizeOrDefault(const kernel::Vec3& v, const kernel::Vec3& fallback) {
    const double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len <= 1.0e-12) {
        return fallback;
    }
    return {v.x / len, v.y / len, v.z / len};
}

/// Empty if features of this type read `name`, otherwise a message that lists the valid names.
std::string UnknownParameterError(FeatureType type, std::string_view name) {
    if (IsKnownParameter(type, name)) {
        return {};
    }
    std::string message = "Unknown parameter '" + std::string(name) + "'. ";
    const auto& allowed = AllowedParameters(type);
    if (allowed.empty()) {
        return message + "This feature has no parameters.";
    }
    message += "This feature has: ";
    for (std::size_t i = 0; i < allowed.size(); ++i) {
        message += (i == 0 ? "" : ", ") + std::string(allowed[i]);
    }
    return message;
}

double Distance(const kernel::Vec3& a, const kernel::Vec3& b) {
    const kernel::Vec3 d{a.x - b.x, a.y - b.y, a.z - b.z};
    return std::sqrt(VecDot(d, d));
}

double Diagonal(const kernel::BoundingBox& box) {
    return Distance(box.min, box.max);
}

double SizeOf(const kernel::FaceInfo& face) { return face.area; }
double SizeOf(const kernel::EdgeInfo& edge) { return edge.length; }
kernel::Vec3 CenterOf(const kernel::FaceInfo& face) { return face.centroid; }
kernel::Vec3 CenterOf(const kernel::EdgeInfo& edge) { return edge.midpoint; }

/// Whether two faces could be the same one, going by shape alone.
bool LooksAlike(const kernel::FaceInfo& a, const kernel::FaceInfo& b) {
    return a.surfaceType == b.surfaceType &&
           (a.surfaceType != kernel::FaceSurfaceType::Plane || VecDot(a.normal, b.normal) >= 0.99);
}

bool LooksAlike(const kernel::EdgeInfo& a, const kernel::EdgeInfo& b) {
    const auto direction = [](const kernel::EdgeInfo& e) {
        return NormalizeOrDefault(
            {e.bounds.SizeX(), e.bounds.SizeY(), e.bounds.SizeZ()}, {1.0, 0.0, 0.0});
    };
    return VecDot(direction(a), direction(b)) >= 0.85;
}

/// For bodies that were replaced without a history: pairs each old item with the nearest similar
/// new one, but never further away than its own size.
template <typename Ref, typename Info>
std::vector<std::vector<int>> MatchByPosition(
    const std::vector<Ref>& oldRefs, const std::vector<Info>& newInfos) {
    struct Candidate {
        double distance;
        std::size_t oldItem;
        std::size_t newItem;
    };
    std::vector<Candidate> candidates;
    for (std::size_t o = 0; o < oldRefs.size(); ++o) {
        for (std::size_t n = 0; n < newInfos.size(); ++n) {
            const double distance = Distance(CenterOf(oldRefs[o].info), CenterOf(newInfos[n]));
            if (distance <= Diagonal(oldRefs[o].info.bounds) &&
                LooksAlike(oldRefs[o].info, newInfos[n])) {
                candidates.push_back({distance, o, n});
            }
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.distance < b.distance;
    });
    std::vector<std::vector<int>> links(oldRefs.size());
    std::vector<bool> taken(newInfos.size(), false);
    for (const auto& c : candidates) {
        if (links[c.oldItem].empty() && !taken[c.newItem]) {
            links[c.oldItem].push_back(static_cast<int>(c.newItem));
            taken[c.newItem] = true;
        }
    }
    return links;
}

/// Gives every new face or edge an ID. `links[i]` lists what old item `i` became.
/// - An old item passes its ID to one new item. The nearest one gets it after a split, and the
///   largest old item wins after a merge.
/// - The other pieces of a split get the old ID with ".s0", ".s1" and so on.
/// - All else is new, and is named after the feature that made it.
template <typename Ref, typename Info>
std::vector<Ref> AssignIds(
    const std::vector<Ref>& oldRefs,
    const std::vector<Info>& newInfos,
    const std::vector<std::vector<int>>& links,
    const std::string& newIdPrefix,
    const std::string& sourceFeatureId,
    std::set<std::string>& usedIds) {
    std::vector<std::size_t> bySize(oldRefs.size());
    for (std::size_t i = 0; i < bySize.size(); ++i) {
        bySize[i] = i;
    }
    std::stable_sort(bySize.begin(), bySize.end(), [&](std::size_t a, std::size_t b) {
        return SizeOf(oldRefs[a].info) > SizeOf(oldRefs[b].info) * (1.0 + 1.0e-9);
    });

    std::vector<Ref> refs(newInfos.size());
    for (const std::size_t o : bySize) {
        Ref* nearest = nullptr;
        double nearestDistance = std::numeric_limits<double>::max();
        for (const int n : links[o]) {
            const auto index = static_cast<std::size_t>(n);
            const double distance = Distance(CenterOf(oldRefs[o].info), CenterOf(newInfos[index]));
            if (refs[index].id.empty() && distance < nearestDistance - 1.0e-9) {
                nearest = &refs[index];
                nearestDistance = distance;
            }
        }
        if (nearest != nullptr) {
            nearest->id = oldRefs[o].id;
            nearest->parentId = oldRefs[o].parentId;
            nearest->role = TopoRole::Modified;
        }
    }
    const auto nextFreeId = [&usedIds](const std::string& prefix) {
        int number = 0;
        std::string id;
        do {
            id = prefix + std::to_string(number++);
        } while (!usedIds.insert(id).second);
        return id;
    };
    for (const std::size_t o : bySize) {
        for (const int n : links[o]) {
            Ref& ref = refs[static_cast<std::size_t>(n)];
            if (ref.id.empty()) {
                ref.id = nextFreeId(oldRefs[o].id + ".s");
                ref.parentId = oldRefs[o].id;
                ref.role = TopoRole::Split;
            }
        }
    }
    for (std::size_t n = 0; n < refs.size(); ++n) {
        Ref& ref = refs[n];
        if (ref.id.empty()) {
            ref.id = nextFreeId(newIdPrefix);
            ref.role = TopoRole::Generated;
        }
        ref.sourceFeatureId = sourceFeatureId;
        ref.currentIndex = newInfos[n].index;
        ref.info = newInfos[n];
    }
    return refs;
}

/// Puts `newShape` into `body` and carries the IDs of its faces and edges over. `history` comes
/// from the kernel operation that made `newShape` out of the body's current shape.
void UpdateTopologyIds(
    BodyRecord& body,
    const kernel::Shape& newShape,
    const std::string& sourceFeatureId,
    const kernel::TopologyHistory* history = nullptr) {
    const auto newFaces = kernel::KernelAdapter::EnumerateFaces(newShape);
    const auto newEdges = kernel::KernelAdapter::EnumerateEdges(newShape);
    // Naming later items after their feature keeps their IDs the same when an earlier feature
    // gains or loses faces.
    const std::string owner = body.faces.empty() ? "" : sourceFeatureId + "/";
    body.faces = AssignIds(
        body.faces, newFaces, history ? history->faces : MatchByPosition(body.faces, newFaces),
        body.id + "/face/" + owner, sourceFeatureId, body.usedIds);
    body.edges = AssignIds(
        body.edges, newEdges, history ? history->edges : MatchByPosition(body.edges, newEdges),
        body.id + "/edge/" + owner, sourceFeatureId, body.usedIds);
    body.shape = newShape;
}

/// Puts a body at another place. Every face and edge keeps its ID, also when it now points in
/// another direction.
void MoveBody(BodyRecord& body, const kernel::Shape& movedShape) {
    const auto faces = kernel::KernelAdapter::EnumerateFaces(movedShape);
    const auto edges = kernel::KernelAdapter::EnumerateEdges(movedShape);
    for (auto& f : body.faces) {
        f.info = faces.at(static_cast<std::size_t>(f.currentIndex));
    }
    for (auto& e : body.edges) {
        e.info = edges.at(static_cast<std::size_t>(e.currentIndex));
    }
    body.shape = movedShape;
}

} // namespace

struct DocumentSession::Impl : DocumentSnapshot {
    Handle(TDocStd_Application) app;
    Handle(TDocStd_Document) doc;

    // 1-to-1 mirror stacks aligned with OCAF's Undo / Redo delta list.
    std::vector<DocumentSnapshot> undoStack;
    std::vector<DocumentSnapshot> redoStack;

    bool inTransaction = false;
    std::uint64_t lastContentId = 0;
    int ocafRevision = 0;

    /// OCCT form of each body's current shape, reused while the shape is unchanged so that
    /// OCAF's undo history shares geometry too.
    struct OcafShape {
        std::shared_ptr<const kernel::ShapeImpl> source;
        TopoDS_Shape shape;
    };
    std::unordered_map<std::string, OcafShape> ocafShapes;

    Impl() {
        app = new TDocStd_Application();
        app->NewDocument("MDTV-Standard", doc);
        doc->SetUndoLimit(kUndoLimit);
    }

    BodyRecord* FindBody(std::string_view id) {
        for (auto& b : bodies) {
            if (b.id == id) {
                return &b;
            }
        }
        return nullptr;
    }

    const BodyRecord* FindBody(std::string_view id) const {
        for (const auto& b : bodies) {
            if (b.id == id) {
                return &b;
            }
        }
        return nullptr;
    }

    FeatureNode* FindFeature(std::string_view id) {
        for (auto& f : features) {
            if (f.id == id) {
                return &f;
            }
        }
        return nullptr;
    }

    const FeatureNode* FindFeature(std::string_view id) const {
        for (const auto& f : features) {
            if (f.id == id) {
                return &f;
            }
        }
        return nullptr;
    }

    [[nodiscard]] DocumentSnapshot Capture() const { return *this; }

    void Restore(const DocumentSnapshot& snapshot) {
        static_cast<DocumentSnapshot&>(*this) = snapshot;
    }

    const TopoDS_Shape& OcafShapeOf(const BodyRecord& body) {
        OcafShape& cached = ocafShapes[body.id];
        if (cached.source != body.shape.Impl()) {
            cached = {body.shape.Impl(), ShapeToOcctViaBrep(body.shape)};
        }
        return cached.shape;
    }

    void SyncToOcaf() {
        std::erase_if(ocafShapes, [&](const auto& entry) { return !FindBody(entry.first); });

        const TDF_Label root = doc->Main();
        // OCAF records no undo step for a command that leaves its labels alone, such as a
        // global parameter edit. The revision keeps its undo list in step with ours.
        TDataStd_Integer::Set(root, ++ocafRevision);

        const TDF_Label featuresLabel = root.FindChild(1, true);
        const TDF_Label bodiesLabel = root.FindChild(2, true);

        featuresLabel.ForgetAllAttributes(true);
        bodiesLabel.ForgetAllAttributes(true);

        TDataStd_Name::Set(featuresLabel, TCollection_ExtendedString("Features"));
        TDataStd_Name::Set(bodiesLabel, TCollection_ExtendedString("Bodies"));

        for (std::size_t i = 0; i < features.size(); ++i) {
            const auto& f = features[i];
            const TDF_Label fLabel =
                featuresLabel.FindChild(static_cast<int>(i + 1), true);
            TDataStd_Name::Set(fLabel, TCollection_ExtendedString(f.id.c_str()));

            const TDF_Label paramsLabel = fLabel.FindChild(1, true);
            int tag = 1;
            for (const auto& [k, v] : f.parameters) {
                const TDF_Label pLabel = paramsLabel.FindChild(tag++, true);
                TDataStd_Name::Set(pLabel, TCollection_ExtendedString(k.c_str()));
                TDataStd_Real::Set(pLabel, v);
            }
        }

        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const auto& b = bodies[i];
            const TDF_Label bLabel =
                bodiesLabel.FindChild(static_cast<int>(i + 1), true);
            TDataStd_Name::Set(bLabel, TCollection_ExtendedString(b.id.c_str()));

            const TopoDS_Shape& occtShape = OcafShapeOf(b);
            if (!occtShape.IsNull()) {
                TNaming_Builder nb(bLabel);
                nb.Generated(occtShape);

                using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
                ShapeMap faceMap;
                ShapeMap edgeMap;
                TopExp::MapShapes(occtShape, TopAbs_FACE, faceMap);
                TopExp::MapShapes(occtShape, TopAbs_EDGE, edgeMap);

                const TDF_Label facesRoot = bLabel.FindChild(1, true);
                TDataStd_Name::Set(facesRoot, TCollection_ExtendedString("Faces"));
                for (std::size_t fi = 0; fi < b.faces.size(); ++fi) {
                    const auto& fRef = b.faces[fi];
                    const TDF_Label fl = facesRoot.FindChild(static_cast<int>(fi + 1), true);
                    TDataStd_Name::Set(fl, TCollection_ExtendedString(fRef.id.c_str()));
                    if (fRef.currentIndex >= 0 && fRef.currentIndex < faceMap.Extent()) {
                        const TopoDS_Shape& sub = faceMap.FindKey(fRef.currentIndex + 1);
                        TNaming_Builder fnb(fl);
                        if (fRef.role == TopoRole::Generated) {
                            fnb.Generated(sub);
                        } else {
                            fnb.Modify(sub, sub);
                        }
                    }
                }

                const TDF_Label edgesRoot = bLabel.FindChild(2, true);
                TDataStd_Name::Set(edgesRoot, TCollection_ExtendedString("Edges"));
                for (std::size_t ei = 0; ei < b.edges.size(); ++ei) {
                    const auto& eRef = b.edges[ei];
                    const TDF_Label el = edgesRoot.FindChild(static_cast<int>(ei + 1), true);
                    TDataStd_Name::Set(el, TCollection_ExtendedString(eRef.id.c_str()));
                    if (eRef.currentIndex >= 0 && eRef.currentIndex < edgeMap.Extent()) {
                        const TopoDS_Shape& sub = edgeMap.FindKey(eRef.currentIndex + 1);
                        TNaming_Builder enb(el);
                        if (eRef.role == TopoRole::Generated) {
                            enb.Generated(sub);
                        } else {
                            enb.Modify(sub, sub);
                        }
                    }
                }
            }
        }
    }

    std::optional<int> ResolveFace(const BodyRecord& b, std::string_view faceId) const {
        for (const auto& f : b.faces) {
            if (f.id == faceId) {
                return f.currentIndex;
            }
        }
        return std::nullopt;
    }

    std::optional<int> ResolveEdge(const BodyRecord& b, std::string_view edgeId) const {
        for (const auto& e : b.edges) {
            if (e.id == edgeId) {
                return e.currentIndex;
            }
        }
        return std::nullopt;
    }

    /// Faces of boundary groups that `before` still had and this document does not.
    std::vector<std::string> LostReferences(const DocumentSnapshot& before) const {
        std::vector<std::string> lost;
        const auto has = [this](const std::vector<BodyRecord>& all,
                                const BoundaryGroupBinding& group,
                                const std::string& faceId) {
            return std::any_of(all.begin(), all.end(), [&](const BodyRecord& b) {
                return b.id == group.bodyId && ResolveFace(b, faceId).has_value();
            });
        };
        for (const auto& group : boundaryGroups) {
            for (const auto& faceId : group.faceIds) {
                if (has(before.bodies, group, faceId) && !has(bodies, group, faceId)) {
                    lost.push_back(group.groupName + ": " + faceId);
                }
            }
        }
        return lost;
    }

    bool ValidateAllBodies(std::string& errorOut) const {
        for (const auto& b : bodies) {
            const auto report = kernel::KernelAdapter::Validate(b.shape);
            if (!report.isValid) {
                errorOut = "Validation failed for body '" + b.id + "': " + report.message;
                return false;
            }
        }
        return true;
    }

    CommandResult EvaluateFeature(FeatureNode& f, std::vector<BodyRecord>& targetBodies) {
        if (f.suppressed) {
            return CommandResult::Success("SkipSuppressed", {}, {f.id});
        }

        auto findTargetBody = [&](std::string_view id) -> BodyRecord* {
            for (auto& b : targetBodies) {
                if (b.id == id) {
                    return &b;
                }
            }
            return nullptr;
        };

        auto upsertBody = [&](const std::string& id,
                              const std::string& name,
                              const kernel::Shape& shape,
                              const kernel::TopologyHistory* shapeHistory = nullptr) -> BodyRecord& {
            if (BodyRecord* existing = findTargetBody(id)) {
                UpdateTopologyIds(*existing, shape, f.id, shapeHistory);
                return *existing;
            }
            BodyRecord rec;
            rec.id = id;
            rec.name = name.empty() ? id : name;
            UpdateTopologyIds(rec, shape, f.id);
            targetBodies.push_back(std::move(rec));
            return targetBodies.back();
        };

        const std::string outId = f.outputBodyId.empty() ? f.targetBodyId : f.outputBodyId;
        kernel::TopologyHistory history;

        if (IsShapeOperation(f.type)) {
            FeatureContext context;
            context.findBody = [&](std::string_view id) {
                const BodyRecord* b = findTargetBody(id);
                return b ? BodyView{&b->shape, &b->faces, &b->edges} : BodyView{};
            };
            const auto self = std::find_if(
                features.begin(), features.end(), [&](const auto& other) { return other.id == f.id; });
            context.earlierFeatures.assign(features.begin(), self);

            const auto outcome = EvaluateShapeOperation(f, context);
            if (!outcome) {
                return CommandResult::Failure(f.name, outcome.error);
            }
            if (outcome.value.plane) {
                f.plane = *outcome.value.plane; // Later features find the sketch here.
            }
            std::vector<std::string> affected = outcome.value.removedBodyIds;
            std::erase_if(targetBodies, [&](const BodyRecord& b) {
                return std::find(affected.begin(), affected.end(), b.id) != affected.end();
            });
            if (!outcome.value.shape.IsNull()) {
                if (outcome.value.onlyMoved) {
                    MoveBody(*findTargetBody(outId), outcome.value.shape);
                } else {
                    upsertBody(outId, f.name, outcome.value.shape,
                               outcome.value.history ? &*outcome.value.history : nullptr);
                }
                affected.push_back(outId);
            }
            return CommandResult::Success(f.name, std::move(affected), {f.id});
        }

        switch (f.type) {
        case FeatureType::Box: {
            const double dx = ParamOr(f, "dx", 10.0);
            const double dy = ParamOr(f, "dy", 10.0);
            const double dz = ParamOr(f, "dz", 10.0);
            auto res = kernel::KernelAdapter::MakeBox(dx, dy, dz, f.origin);
            if (!res) {
                return CommandResult::Failure("Box", res.error);
            }
            upsertBody(outId, f.name, res.value);
            return CommandResult::Success("Box", {outId}, {f.id});
        }
        case FeatureType::Cylinder: {
            const double r = ParamOr(f, "radius", 5.0);
            const double h = ParamOr(f, "height", 10.0);
            auto res = kernel::KernelAdapter::MakeCylinder(r, h, {f.origin, f.direction});
            if (!res) {
                return CommandResult::Failure("Cylinder", res.error);
            }
            upsertBody(outId, f.name, res.value);
            return CommandResult::Success("Cylinder", {outId}, {f.id});
        }
        case FeatureType::Sphere: {
            const double r = ParamOr(f, "radius", 5.0);
            auto res = kernel::KernelAdapter::MakeSphere(r, f.origin);
            if (!res) {
                return CommandResult::Failure("Sphere", res.error);
            }
            upsertBody(outId, f.name, res.value);
            return CommandResult::Success("Sphere", {outId}, {f.id});
        }
        case FeatureType::Cone: {
            const double r1 = ParamOr(f, "radiusBottom", 5.0);
            const double r2 = ParamOr(f, "radiusTop", 2.0);
            const double h = ParamOr(f, "height", 10.0);
            auto res = kernel::KernelAdapter::MakeCone(r1, r2, h, {f.origin, f.direction});
            if (!res) {
                return CommandResult::Failure("Cone", res.error);
            }
            upsertBody(outId, f.name, res.value);
            return CommandResult::Success("Cone", {outId}, {f.id});
        }
        case FeatureType::Torus: {
            const double major = ParamOr(f, "majorRadius", 10.0);
            const double minor = ParamOr(f, "minorRadius", 2.0);
            auto res = kernel::KernelAdapter::MakeTorus(major, minor, {f.origin, f.direction});
            if (!res) {
                return CommandResult::Failure("Torus", res.error);
            }
            upsertBody(outId, f.name, res.value);
            return CommandResult::Success("Torus", {outId}, {f.id});
        }
        case FeatureType::ExtrudeRect: {
            const double w = ParamOr(f, "width", 10.0);
            const double h = ParamOr(f, "height", 10.0);
            const double d = ParamOr(f, "distance", 10.0);
            auto face = kernel::KernelAdapter::MakeRectangleFace(w, h, f.plane);
            if (!face) {
                return CommandResult::Failure("ExtrudeRect", face.error);
            }
            auto solid = kernel::KernelAdapter::Extrude(face.value, f.direction, d);
            if (!solid) {
                return CommandResult::Failure("ExtrudeRect", solid.error);
            }
            upsertBody(outId, f.name, solid.value);
            return CommandResult::Success("ExtrudeRect", {outId}, {f.id});
        }
        case FeatureType::ExtrudeCircle: {
            const double r = ParamOr(f, "radius", 5.0);
            const double d = ParamOr(f, "distance", 10.0);
            auto face = kernel::KernelAdapter::MakeCircleFace(r, f.plane);
            if (!face) {
                return CommandResult::Failure("ExtrudeCircle", face.error);
            }
            auto solid = kernel::KernelAdapter::Extrude(face.value, f.direction, d);
            if (!solid) {
                return CommandResult::Failure("ExtrudeCircle", solid.error);
            }
            upsertBody(outId, f.name, solid.value);
            return CommandResult::Success("ExtrudeCircle", {outId}, {f.id});
        }
        case FeatureType::ExtrudePolygon: {
            const double d = ParamOr(f, "distance", 10.0);
            auto face = kernel::KernelAdapter::MakePolygonFace(f.polygon, f.plane);
            if (!face) {
                return CommandResult::Failure("ExtrudePolygon", face.error);
            }
            auto solid = kernel::KernelAdapter::Extrude(face.value, f.direction, d);
            if (!solid) {
                return CommandResult::Failure("ExtrudePolygon", solid.error);
            }
            upsertBody(outId, f.name, solid.value);
            return CommandResult::Success("ExtrudePolygon", {outId}, {f.id});
        }
        case FeatureType::RevolveRect: {
            const double w = ParamOr(f, "width", 5.0);
            const double h = ParamOr(f, "height", 10.0);
            const double angle = ParamOr(f, "angleRadians", 2.0 * kPi);
            auto face = kernel::KernelAdapter::MakeRectangleFace(w, h, f.plane);
            if (!face) {
                return CommandResult::Failure("RevolveRect", face.error);
            }
            auto solid = kernel::KernelAdapter::Revolve(face.value, {f.origin, f.direction}, angle);
            if (!solid) {
                return CommandResult::Failure("RevolveRect", solid.error);
            }
            upsertBody(outId, f.name, solid.value);
            return CommandResult::Success("RevolveRect", {outId}, {f.id});
        }
        case FeatureType::LoftCircles: {
            const double r0 = ParamOr(f, "radiusBottom", 5.0);
            const double r1 = ParamOr(f, "radiusTop", 2.5);
            const double h = ParamOr(f, "height", 10.0);
            kernel::Plane3 p0 = f.plane;
            kernel::Plane3 p1 = f.plane;
            p1.origin.x += f.plane.normal.x * h;
            p1.origin.y += f.plane.normal.y * h;
            p1.origin.z += f.plane.normal.z * h;
            auto f0 = kernel::KernelAdapter::MakeCircleFace(r0, p0);
            auto f1 = kernel::KernelAdapter::MakeCircleFace(r1, p1);
            if (!f0 || !f1) {
                return CommandResult::Failure("LoftCircles", !f0 ? f0.error : f1.error);
            }
            auto solid = kernel::KernelAdapter::Loft({f0.value, f1.value}, true, false);
            if (!solid) {
                return CommandResult::Failure("LoftCircles", solid.error);
            }
            upsertBody(outId, f.name, solid.value);
            return CommandResult::Success("LoftCircles", {outId}, {f.id});
        }
        case FeatureType::Boolean: {
            BodyRecord* lhs = findTargetBody(f.targetBodyId);
            BodyRecord* rhs = findTargetBody(f.toolBodyId);
            if (!lhs || !rhs) {
                return CommandResult::Failure(
                    "Boolean",
                    "Target or tool body not found ('" + f.targetBodyId + "', '" +
                        f.toolBodyId + "')");
            }
            auto res = kernel::KernelAdapter::Boolean(lhs->shape, rhs->shape, f.booleanOp, &history);
            if (!res) {
                return CommandResult::Failure("Boolean", res.error);
            }
            upsertBody(outId, f.name, res.value, outId == lhs->id ? &history : nullptr);
            return CommandResult::Success("Boolean", {outId}, {f.id});
        }
        case FeatureType::Fillet: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure(
                    "Fillet", "Target body not found: '" + f.targetBodyId + "'");
            }
            const double radius = ParamOr(f, "radius", 1.0);
            std::vector<int> edgeIndices;
            edgeIndices.reserve(f.targetEdgeIds.size());
            for (const auto& eid : f.targetEdgeIds) {
                const auto idx = ResolveEdge(*target, eid);
                if (!idx) {
                    return CommandResult::Failure(
                        "Fillet", "Edge ID not found: '" + eid + "'");
                }
                edgeIndices.push_back(*idx);
            }
            auto res = kernel::KernelAdapter::FilletEdges(target->shape, edgeIndices, radius, &history);
            if (!res) {
                return CommandResult::Failure("Fillet", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &history);
            return CommandResult::Success("Fillet", {target->id}, {f.id});
        }
        case FeatureType::Chamfer: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure(
                    "Chamfer", "Target body not found: '" + f.targetBodyId + "'");
            }
            const double distance = ParamOr(f, "distance", 1.0);
            std::vector<int> edgeIndices;
            edgeIndices.reserve(f.targetEdgeIds.size());
            for (const auto& eid : f.targetEdgeIds) {
                const auto idx = ResolveEdge(*target, eid);
                if (!idx) {
                    return CommandResult::Failure(
                        "Chamfer", "Edge ID not found: '" + eid + "'");
                }
                edgeIndices.push_back(*idx);
            }
            auto res = kernel::KernelAdapter::ChamferEdges(target->shape, edgeIndices, distance, &history);
            if (!res) {
                return CommandResult::Failure("Chamfer", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &history);
            return CommandResult::Success("Chamfer", {target->id}, {f.id});
        }
        case FeatureType::PushPullFace: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure(
                    "PushPullFace", "Target body not found: '" + f.targetBodyId + "'");
            }
            const auto faceIdx = ResolveFace(*target, f.targetFaceId);
            if (!faceIdx) {
                return CommandResult::Failure(
                    "PushPullFace", "Face ID not found: '" + f.targetFaceId + "'");
            }
            const double offset = ParamOr(f, "offset", 0.0);
            auto res = kernel::KernelAdapter::PushPullFace(target->shape, *faceIdx, offset, &history);
            if (!res) {
                return CommandResult::Failure("PushPullFace", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &history);
            return CommandResult::Success("PushPullFace", {target->id}, {f.id});
        }
        case FeatureType::Shell: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure("Shell", "Target body not found: '" + f.targetBodyId + "'");
            }
            std::vector<int> openIndices;
            for (const auto& fid : f.targetFaceIds) {
                if (const auto idx = ResolveFace(*target, fid)) {
                    openIndices.push_back(*idx);
                } else {
                    return CommandResult::Failure("Shell", "Face ID not found: '" + fid + "'");
                }
            }
            const double thickness = ParamOr(f, "thickness", -1.0);
            auto res = kernel::KernelAdapter::MakeShell(target->shape, openIndices, thickness, &history);
            if (!res) {
                return CommandResult::Failure("Shell", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &history);
            return CommandResult::Success("Shell", {target->id}, {f.id});
        }
        case FeatureType::DeleteFaces: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure("DeleteFaces", "Target body not found: '" + f.targetBodyId + "'");
            }
            std::vector<int> faceIndices;
            for (const auto& fid : f.targetFaceIds) {
                if (const auto idx = ResolveFace(*target, fid)) {
                    faceIndices.push_back(*idx);
                } else {
                    return CommandResult::Failure("DeleteFaces", "Face ID not found: '" + fid + "'");
                }
            }
            auto res = kernel::KernelAdapter::DeleteFaceAndHeal(target->shape, faceIndices, &history);
            if (!res) {
                return CommandResult::Failure("DeleteFaces", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &history);
            return CommandResult::Success("DeleteFaces", {target->id}, {f.id});
        }
        case FeatureType::OffsetFace: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure("OffsetFace", "Target body not found: '" + f.targetBodyId + "'");
            }
            const auto faceIdx = ResolveFace(*target, f.targetFaceId);
            if (!faceIdx) {
                return CommandResult::Failure("OffsetFace", "Face ID not found: '" + f.targetFaceId + "'");
            }
            auto res = kernel::KernelAdapter::OffsetFace(target->shape, *faceIdx, ParamOr(f, "offset", 0.0), &history);
            if (!res) {
                return CommandResult::Failure("OffsetFace", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &history);
            return CommandResult::Success("OffsetFace", {target->id}, {f.id});
        }
        case FeatureType::MoveFace: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure("MoveFace", "Target body not found: '" + f.targetBodyId + "'");
            }
            const auto faceIdx = ResolveFace(*target, f.targetFaceId);
            if (!faceIdx) {
                return CommandResult::Failure("MoveFace", "Face ID not found: '" + f.targetFaceId + "'");
            }
            const kernel::Vec3 tr{ParamOr(f, "dx", 0.0), ParamOr(f, "dy", 0.0), ParamOr(f, "dz", 0.0)};
            auto res = kernel::KernelAdapter::MoveFace(target->shape, *faceIdx, tr, &history);
            if (!res) {
                return CommandResult::Failure("MoveFace", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &history);
            return CommandResult::Success("MoveFace", {target->id}, {f.id});
        }
        case FeatureType::RotateFace: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure("RotateFace", "Target body not found: '" + f.targetBodyId + "'");
            }
            const auto faceIdx = ResolveFace(*target, f.targetFaceId);
            if (!faceIdx) {
                return CommandResult::Failure("RotateFace", "Face ID not found: '" + f.targetFaceId + "'");
            }
            auto res = kernel::KernelAdapter::RotateFace(
                target->shape, *faceIdx, {f.origin, f.direction}, ParamOr(f, "angleDeg", 0.0), &history);
            if (!res) {
                return CommandResult::Failure("RotateFace", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &history);
            return CommandResult::Success("RotateFace", {target->id}, {f.id});
        }
        default:
            break; // Shape operations are evaluated above.
        }
        return CommandResult::Failure("EvaluateFeature", "Unknown feature type");
    }

    CommandResult RebuildAllBodies() {
        std::vector<BodyRecord> rebuiltBodies;
        std::vector<std::string> affectedBodies;
        std::vector<std::string> affectedFeatures;

        for (auto& f : features) {
            const auto res = EvaluateFeature(f, rebuiltBodies);
            if (!res.ok) {
                return CommandResult::Failure(
                    "Rebuild",
                    "Feature '" + f.id + "' failed: " + res.error);
            }
            affectedFeatures.push_back(f.id);
            for (const auto& bid : res.affectedBodyIds) {
                if (std::find(affectedBodies.begin(), affectedBodies.end(), bid) ==
                    affectedBodies.end()) {
                    affectedBodies.push_back(bid);
                }
            }
        }

        bodies = std::move(rebuiltBodies);
        return CommandResult::Success("Rebuild", std::move(affectedBodies), std::move(affectedFeatures));
    }
};

DocumentSession::DocumentSession()
    : impl_(std::make_unique<Impl>()) {}

DocumentSession::~DocumentSession() = default;
DocumentSession::DocumentSession(DocumentSession&&) noexcept = default;
DocumentSession& DocumentSession::operator=(DocumentSession&&) noexcept = default;

CommandResult DocumentSession::ExecuteTransaction(
    std::string_view commandName,
    const std::function<CommandResult()>& action) {
    const std::string name(commandName);
    if (impl_->inTransaction) {
        return CommandResult::Failure(name, "Nested transactions are not allowed", false);
    }

    // Clears the flag however this function exits, so a failure can never lock the document.
    struct TransactionGuard {
        bool& active;
        explicit TransactionGuard(bool& flag) : active(flag) { active = true; }
        ~TransactionGuard() { active = false; }
        TransactionGuard(const TransactionGuard&) = delete;
        TransactionGuard& operator=(const TransactionGuard&) = delete;
    };
    const TransactionGuard guard(impl_->inTransaction);

    // 1. SNAPSHOT (document state + OCAF OpenCommand)
    const DocumentSnapshot before = impl_->Capture();
    impl_->doc->OpenCommand();

    auto rollback = [&](const std::string& reason) -> CommandResult {
        impl_->Restore(before);
        impl_->doc->AbortCommand();
        return CommandResult::Failure(name, reason, true);
    };

    CommandResult res;
    try {
        // 2. EXECUTE
        res = action();
        if (!res.ok) {
            return rollback(res.error.empty() ? "Command returned failure" : res.error);
        }

        // 3. VALIDATE via BRepCheck_Analyzer::IsValid() on all bodies
        std::string validationError;
        if (!impl_->ValidateAllBodies(validationError)) {
            return rollback(validationError);
        }

        // 4. COMMIT to OCAF
        impl_->SyncToOcaf();
        impl_->doc->CommitCommand();
    } catch (const std::exception& ex) {
        return rollback(std::string("Exception during command: ") + ex.what());
    } catch (...) {
        return rollback("Unknown exception during command");
    }

    // 5. Record the undo mirror
    impl_->contentId = ++impl_->lastContentId;
    impl_->undoStack.push_back(before);
    if (static_cast<int>(impl_->undoStack.size()) > kUndoLimit) {
        impl_->undoStack.erase(impl_->undoStack.begin());
    }
    impl_->redoStack.clear();

    res.commandName = name;
    res.rolledBack = false;
    res.lostReferences = impl_->LostReferences(before);
    return res;
}

CommandResult DocumentSession::AddFeature(const FeatureNode& featureInput) {
    FeatureNode feature = featureInput;
    if (feature.id.empty()) {
        feature.id = "feat_" + std::to_string(impl_->nextFeatureNum);
    }
    if (feature.name.empty()) {
        feature.name = feature.id;
    }
    const BodyEffect effect = BodyEffectOf(feature.type);
    const bool createsNewBody = effect == BodyEffect::Creates || effect == BodyEffect::AddsNew;
    if (createsNewBody && feature.outputBodyId.empty() &&
        (feature.targetBodyId.empty() || effect == BodyEffect::AddsNew)) {
        feature.outputBodyId = "body_" + std::to_string(impl_->nextBodyNum);
    }

    return ExecuteTransaction("AddFeature:" + feature.id, [&]() -> CommandResult {
        if (impl_->FindFeature(feature.id) != nullptr) {
            return CommandResult::Failure(
                "AddFeature", "Duplicate feature ID: '" + feature.id + "'");
        }
        for (const auto& [paramName, value] : feature.parameters) {
            if (auto error = UnknownParameterError(feature.type, paramName); !error.empty()) {
                return CommandResult::Failure("AddFeature", std::move(error));
            }
        }
        ++impl_->nextFeatureNum;
        if (createsNewBody && !feature.outputBodyId.empty() &&
            !impl_->FindBody(feature.outputBodyId)) {
            ++impl_->nextBodyNum;
        }
        auto evalRes = impl_->EvaluateFeature(feature, impl_->bodies);
        if (!evalRes.ok) {
            return evalRes;
        }
        impl_->features.push_back(feature);
        return evalRes;
    });
}

CommandResult DocumentSession::SetParameter(
    std::string_view featureId,
    std::string_view paramName,
    double value) {
    return ExecuteTransaction(
        "SetParameter:" + std::string(featureId) + "." + std::string(paramName),
        [&]() -> CommandResult {
            FeatureNode* f = impl_->FindFeature(featureId);
            if (!f) {
                return CommandResult::Failure(
                    "SetParameter", "Feature not found: '" + std::string(featureId) + "'");
            }
            if (auto error = UnknownParameterError(f->type, paramName); !error.empty()) {
                return CommandResult::Failure("SetParameter", std::move(error));
            }
            f->parameters[std::string(paramName)] = value;
            return impl_->RebuildAllBodies();
        });
}

CommandResult DocumentSession::Rebuild() {
    return ExecuteTransaction("Rebuild", [&]() -> CommandResult {
        return impl_->RebuildAllBodies();
    });
}

CommandResult DocumentSession::UpdateFeature(const FeatureNode& feature) {
    return ExecuteTransaction("UpdateFeature:" + feature.id, [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(feature.id);
        if (!f || f->type != feature.type) {
            return CommandResult::Failure("UpdateFeature", "Feature not found: '" + feature.id + "'");
        }
        for (const auto& [name, value] : feature.parameters) {
            if (auto error = UnknownParameterError(feature.type, name); !error.empty()) {
                return CommandResult::Failure("UpdateFeature", std::move(error));
            }
        }
        const std::string outputBodyId = f->outputBodyId;
        *f = feature;
        f->outputBodyId = outputBodyId;
        return impl_->RebuildAllBodies();
    });
}

CommandResult DocumentSession::RemoveFeature(std::string_view featureId) {
    return ExecuteTransaction("RemoveFeature:" + std::string(featureId), [&]() -> CommandResult {
        const auto erased = std::erase_if(impl_->features, [&](const FeatureNode& f) { return f.id == featureId; });
        if (erased == 0) {
            return CommandResult::Failure(
                "RemoveFeature", "Feature not found: '" + std::string(featureId) + "'");
        }
        return impl_->RebuildAllBodies();
    });
}

CommandResult DocumentSession::SetSketch(std::string_view featureId, const SketchData& sketch) {
    return ExecuteTransaction("SetSketch:" + std::string(featureId), [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(featureId);
        if (!f || f->type != FeatureType::Sketch) {
            return CommandResult::Failure("SetSketch", "Sketch not found: '" + std::string(featureId) + "'");
        }
        f->sketch = std::make_shared<const SketchData>(sketch);
        return impl_->RebuildAllBodies();
    });
}

kernel::Result<kernel::Plane3> DocumentSession::PlaneForSketch(const FeatureNode& sketch) const {
    FeatureNode probe = sketch;
    probe.type = FeatureType::Sketch;
    probe.sketch = std::make_shared<const SketchData>();
    const auto result = impl_->EvaluateFeature(probe, impl_->bodies); // A sketch changes no body.
    return result.ok ? kernel::Result<kernel::Plane3>::Success(probe.plane)
                     : kernel::Result<kernel::Plane3>::Failure(result.error);
}

CommandResult DocumentSession::PushPullFace(
    std::string_view bodyId,
    std::string_view faceId,
    double offsetDistance) {
    FeatureNode f;
    f.type = FeatureType::PushPullFace;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceId = std::string(faceId);
    f.parameters["offset"] = offsetDistance;
    return AddFeature(f);
}

CommandResult DocumentSession::FilletEdges(
    std::string_view bodyId,
    const std::vector<std::string>& edgeIds,
    double radius) {
    FeatureNode f;
    f.type = FeatureType::Fillet;
    f.targetBodyId = std::string(bodyId);
    f.targetEdgeIds = edgeIds;
    f.parameters["radius"] = radius;
    return AddFeature(f);
}

CommandResult DocumentSession::ChamferEdges(
    std::string_view bodyId,
    const std::vector<std::string>& edgeIds,
    double distance) {
    FeatureNode f;
    f.type = FeatureType::Chamfer;
    f.targetBodyId = std::string(bodyId);
    f.targetEdgeIds = edgeIds;
    f.parameters["distance"] = distance;
    return AddFeature(f);
}

CommandResult DocumentSession::OffsetFace(
    std::string_view bodyId,
    std::string_view faceId,
    double offsetDistance) {
    FeatureNode f;
    f.type = FeatureType::OffsetFace;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceId = std::string(faceId);
    f.parameters["offset"] = offsetDistance;
    return AddFeature(f);
}

CommandResult DocumentSession::MoveFace(
    std::string_view bodyId,
    std::string_view faceId,
    const kernel::Vec3& translation) {
    FeatureNode f;
    f.type = FeatureType::MoveFace;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceId = std::string(faceId);
    f.parameters["dx"] = translation.x;
    f.parameters["dy"] = translation.y;
    f.parameters["dz"] = translation.z;
    return AddFeature(f);
}

CommandResult DocumentSession::RotateFace(
    std::string_view bodyId,
    std::string_view faceId,
    const kernel::Axis3& axis,
    double angleDegrees) {
    FeatureNode f;
    f.type = FeatureType::RotateFace;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceId = std::string(faceId);
    f.origin = axis.origin;
    f.direction = axis.direction;
    f.parameters["angleDeg"] = angleDegrees;
    return AddFeature(f);
}

CommandResult DocumentSession::DeleteFacesAndHeal(
    std::string_view bodyId,
    const std::vector<std::string>& faceIds) {
    FeatureNode f;
    f.type = FeatureType::DeleteFaces;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceIds = faceIds;
    return AddFeature(f);
}

CommandResult DocumentSession::ShellBody(
    std::string_view bodyId,
    const std::vector<std::string>& openFaceIds,
    double thickness) {
    FeatureNode f;
    f.type = FeatureType::Shell;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceIds = openFaceIds;
    f.parameters["thickness"] = thickness;
    return AddFeature(f);
}

CommandResult DocumentSession::SetGlobalParameter(
    std::string_view name,
    std::string_view expression) {
    return ExecuteTransaction("SetGlobalParameter:" + std::string(name), [&]() -> CommandResult {
        std::string err;
        if (!impl_->globalParams.SetExpression(name, expression, &err)) {
            return CommandResult::Failure("SetGlobalParameter", err);
        }
        bool anyBound = false;
        for (const auto& b : impl_->paramBindings) {
            const auto val = impl_->globalParams.GetValue(b.globalParamName);
            FeatureNode* feat = impl_->FindFeature(b.featureId);
            if (val && feat) {
                feat->parameters[b.paramName] = *val;
                anyBound = true;
            }
        }
        if (anyBound) {
            return impl_->RebuildAllBodies();
        }
        return CommandResult::Success("SetGlobalParameter");
    });
}

CommandResult DocumentSession::BindFeatureParameter(
    std::string_view featureId,
    std::string_view paramName,
    std::string_view globalParamName) {
    return ExecuteTransaction(
        "BindFeatureParameter:" + std::string(featureId) + "." + std::string(paramName),
        [&]() -> CommandResult {
            FeatureNode* feat = impl_->FindFeature(featureId);
            if (!feat) {
                return CommandResult::Failure(
                    "BindFeatureParameter", "Feature not found: '" + std::string(featureId) + "'");
            }
            if (auto error = UnknownParameterError(feat->type, paramName); !error.empty()) {
                return CommandResult::Failure("BindFeatureParameter", std::move(error));
            }
            const auto val = impl_->globalParams.GetValue(globalParamName);
            if (!val) {
                return CommandResult::Failure(
                    "BindFeatureParameter",
                    "Global parameter not found: '" + std::string(globalParamName) + "'");
            }
            bool updated = false;
            for (auto& b : impl_->paramBindings) {
                if (b.featureId == featureId && b.paramName == paramName) {
                    b.globalParamName = std::string(globalParamName);
                    updated = true;
                    break;
                }
            }
            if (!updated) {
                impl_->paramBindings.push_back(
                    {std::string(featureId), std::string(paramName), std::string(globalParamName)});
            }
            feat->parameters[std::string(paramName)] = *val;
            return impl_->RebuildAllBodies();
        });
}

std::optional<double> DocumentSession::GetGlobalParameterValue(std::string_view name) const {
    return impl_->globalParams.GetValue(name);
}

std::vector<GlobalParameter> DocumentSession::ListGlobalParameters() const {
    return impl_->globalParams.List();
}

bool DocumentSession::CanUndo() const {
    return !impl_->undoStack.empty() && impl_->doc->GetAvailableUndos() > 0;
}

bool DocumentSession::CanRedo() const {
    return !impl_->redoStack.empty() && impl_->doc->GetAvailableRedos() > 0;
}

CommandResult DocumentSession::Undo() {
    if (!CanUndo()) {
        return CommandResult::Failure("Undo", "Nothing to undo", false);
    }
    const DocumentSnapshot current = impl_->Capture();
    if (!impl_->doc->Undo()) {
        return CommandResult::Failure("Undo", "OCAF Undo failed", false);
    }
    const DocumentSnapshot prev = std::move(impl_->undoStack.back());
    impl_->undoStack.pop_back();
    impl_->redoStack.push_back(current);
    impl_->Restore(prev);
    return CommandResult::Success("Undo");
}

CommandResult DocumentSession::Redo() {
    if (!CanRedo()) {
        return CommandResult::Failure("Redo", "Nothing to redo", false);
    }
    const DocumentSnapshot current = impl_->Capture();
    if (!impl_->doc->Redo()) {
        return CommandResult::Failure("Redo", "OCAF Redo failed", false);
    }
    const DocumentSnapshot next = std::move(impl_->redoStack.back());
    impl_->redoStack.pop_back();
    impl_->undoStack.push_back(current);
    impl_->Restore(next);
    return CommandResult::Success("Redo");
}

DocumentState DocumentSession::ExportState() const {
    DocumentState state;
    state.features = impl_->features;
    for (const auto& p : impl_->globalParams.List()) {
        state.parameterExpressions[p.name] = p.expression;
    }
    state.parameterBindings = impl_->paramBindings;
    state.boundaryGroups = impl_->boundaryGroups;
    state.nextFeatureNum = impl_->nextFeatureNum;
    state.nextBodyNum = impl_->nextBodyNum;
    for (const auto& b : impl_->bodies) {
        if (const auto volume = kernel::KernelAdapter::ComputeVolume(b.shape)) {
            state.bodyVolumes[b.id] = volume.value;
        }
    }
    return state;
}

CommandResult DocumentSession::LoadState(const DocumentState& state) {
    const std::string name = "Open";
    if (impl_->inTransaction) {
        return CommandResult::Failure(name, "Cannot open a document during a command", false);
    }
    auto loaded = std::make_unique<Impl>();
    CommandResult result;
    try {
        // Expressions may refer to each other, so add them until no more can be added.
        auto waiting = state.parameterExpressions;
        std::string error;
        for (bool progress = true; progress && !waiting.empty();) {
            progress = std::erase_if(waiting, [&](const auto& entry) {
                return loaded->globalParams.SetExpression(entry.first, entry.second, &error);
            }) > 0;
        }
        if (!waiting.empty()) {
            return CommandResult::Failure(name, "Parameter '" + waiting.begin()->first + "': " + error, false);
        }
        loaded->features = state.features;
        std::unordered_set<std::string> ids;
        for (const auto& f : loaded->features) {
            if (!ids.insert(f.id).second) {
                return CommandResult::Failure(name, "Two features have the ID '" + f.id + "'", false);
            }
        }
        loaded->paramBindings = state.parameterBindings;
        loaded->boundaryGroups = state.boundaryGroups;
        loaded->nextFeatureNum = state.nextFeatureNum;
        loaded->nextBodyNum = state.nextBodyNum;
        result = loaded->RebuildAllBodies();
        std::string validationError;
        if (result.ok && !loaded->ValidateAllBodies(validationError)) {
            result = CommandResult::Failure(name, validationError, false);
        }
        if (!result.ok) {
            return CommandResult::Failure(name, result.error, false);
        }
        loaded->doc->OpenCommand();
        loaded->SyncToOcaf();
        loaded->doc->CommitCommand();
        loaded->doc->ClearUndos();
    } catch (const std::exception& ex) {
        return CommandResult::Failure(name, std::string("Cannot rebuild the document: ") + ex.what(), false);
    }
    loaded->lastContentId = impl_->lastContentId + 1;
    loaded->contentId = loaded->lastContentId;
    impl_ = std::move(loaded);
    result.commandName = name;
    return result;
}

void DocumentSession::Reset() {
    const auto next = impl_->lastContentId + 1;
    impl_ = std::make_unique<Impl>();
    impl_->lastContentId = next;
    impl_->contentId = next;
}

std::uint64_t DocumentSession::ContentId() const {
    return impl_->contentId;
}

std::vector<FeatureNode> DocumentSession::ListFeatures() const {
    return impl_->features;
}

std::optional<FeatureNode> DocumentSession::GetFeature(std::string_view featureId) const {
    const FeatureNode* f = impl_->FindFeature(featureId);
    if (!f) {
        return std::nullopt;
    }
    return *f;
}

std::optional<double> DocumentSession::GetParameter(
    std::string_view featureId,
    std::string_view paramName) const {
    const FeatureNode* f = impl_->FindFeature(featureId);
    if (!f) {
        return std::nullopt;
    }
    const auto it = f->parameters.find(std::string(paramName));
    if (it == f->parameters.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<BodySummary> DocumentSession::ListBodies() const {
    std::vector<BodySummary> out;
    out.reserve(impl_->bodies.size());
    for (const auto& b : impl_->bodies) {
        BodySummary s;
        s.id = b.id;
        s.name = b.name;
        s.faceCount = static_cast<int>(b.faces.size());
        s.edgeCount = static_cast<int>(b.edges.size());
        const auto vol = kernel::KernelAdapter::ComputeVolume(b.shape);
        s.volume = vol ? vol.value : 0.0;
        const auto bb = kernel::KernelAdapter::ComputeBoundingBox(b.shape);
        if (bb) {
            s.bounds = bb.value;
        }
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<FaceRef> DocumentSession::ListFaces(std::string_view bodyId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    return b ? b->faces : std::vector<FaceRef>{};
}

std::vector<EdgeRef> DocumentSession::ListEdges(std::string_view bodyId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    return b ? b->edges : std::vector<EdgeRef>{};
}

kernel::Result<kernel::Shape> DocumentSession::GetBodyShape(std::string_view bodyId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        return kernel::Result<kernel::Shape>::Failure(
            "Body not found: '" + std::string(bodyId) + "'");
    }
    return kernel::Result<kernel::Shape>::Success(b->shape);
}

kernel::Result<double> DocumentSession::GetBodyVolume(std::string_view bodyId) const {
    const auto shape = GetBodyShape(bodyId);
    if (!shape) {
        return kernel::Result<double>::Failure(shape.error);
    }
    return kernel::KernelAdapter::ComputeVolume(shape.value);
}

kernel::Result<kernel::BoundingBox> DocumentSession::GetBodyBoundingBox(
    std::string_view bodyId) const {
    const auto shape = GetBodyShape(bodyId);
    if (!shape) {
        return kernel::Result<kernel::BoundingBox>::Failure(shape.error);
    }
    return kernel::KernelAdapter::ComputeBoundingBox(shape.value);
}

std::optional<int> DocumentSession::ResolveFaceIndex(
    std::string_view bodyId,
    std::string_view faceId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        return std::nullopt;
    }
    return impl_->ResolveFace(*b, faceId);
}

std::optional<int> DocumentSession::ResolveEdgeIndex(
    std::string_view bodyId,
    std::string_view edgeId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        return std::nullopt;
    }
    return impl_->ResolveEdge(*b, edgeId);
}

kernel::Result<kernel::Plane3> DocumentSession::GetFacePlane(
    std::string_view bodyId,
    std::string_view faceId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        return kernel::Result<kernel::Plane3>::Failure(
            "GetFacePlane: body not found: '" + std::string(bodyId) + "'");
    }
    for (const auto& f : b->faces) {
        if (f.id == faceId) {
            if (f.info.surfaceType != kernel::FaceSurfaceType::Plane) {
                return kernel::Result<kernel::Plane3>::Failure(
                    "GetFacePlane: face is not planar: '" + std::string(faceId) + "'");
            }
            return kernel::Result<kernel::Plane3>::Success(PlaneOfFace(f.info));
        }
    }
    return kernel::Result<kernel::Plane3>::Failure(
        "GetFacePlane: face ID not found: '" + std::string(faceId) + "'");
}

bool DocumentSession::AssignBoundaryGroup(
    std::string_view groupName,
    std::string_view bodyId,
    const std::vector<std::string>& faceIds) {
    if (groupName.empty() || bodyId.empty()) {
        return false;
    }
    for (auto& g : impl_->boundaryGroups) {
        if (g.groupName == groupName) {
            g.bodyId = std::string(bodyId);
            g.faceIds = faceIds;
            return true;
        }
    }
    impl_->boundaryGroups.push_back({std::string(groupName), std::string(bodyId), faceIds});
    return true;
}

std::vector<BoundaryGroupBinding> DocumentSession::ListBoundaryGroups() const {
    return impl_->boundaryGroups;
}

std::vector<int> DocumentSession::ResolveBoundaryFaceIndices(std::string_view groupName) const {
    std::vector<int> out;
    for (const auto& g : impl_->boundaryGroups) {
        if (g.groupName != groupName) {
            continue;
        }
        const BodyRecord* b = impl_->FindBody(g.bodyId);
        if (!b) {
            return out;
        }
        for (const auto& fid : g.faceIds) {
            if (const auto idx = impl_->ResolveFace(*b, fid)) {
                out.push_back(*idx);
            }
        }
        break;
    }
    return out;
}

kernel::ValidationReport DocumentSession::ValidateBody(std::string_view bodyId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        kernel::ValidationReport r;
        r.message = "Body not found: '" + std::string(bodyId) + "'";
        return r;
    }
    return kernel::KernelAdapter::Validate(b->shape);
}

bool DocumentSession::ValidateAll(std::string* errorOut) const {
    std::string err;
    const bool ok = impl_->ValidateAllBodies(err);
    if (!ok && errorOut) {
        *errorOut = err;
    }
    return ok;
}

int DocumentSession::OcafUndoCount() const {
    return impl_->doc->GetAvailableUndos();
}

int DocumentSession::OcafRedoCount() const {
    return impl_->doc->GetAvailableRedos();
}

} // namespace spark3d::document
