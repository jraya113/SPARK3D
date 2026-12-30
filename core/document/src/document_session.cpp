#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/document/document_session.hpp"

#include "assembly_model.hpp"
#include "body_record.hpp"
#include "edge_rounds.hpp"
#include "face_edit_operations.hpp"
#include "molded_features.hpp"
#include "feature_operations.hpp"
#include "parameter_sheet_text.hpp"
#include "rebuild_checkpoints.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/curve_equation.hpp"
#include "spark3d/document/datums.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/input_form.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/document/sheet_metal_style.hpp"
#include "spark3d/document/sketch_sizes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/space_curves.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"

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
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <tuple>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spark3d::document {

namespace {

constexpr int kUndoLimit = 100;
constexpr double kPi = 3.14159265358979323846;

double ParamOr(const FeatureNode& f, const char* key, double fallback) {
    const auto it = f.parameters.find(key);
    return it == f.parameters.end() ? fallback : it->second;
}

bool MovesItsBody(FeatureType type) {
    return type == FeatureType::Mate || type == FeatureType::Joint || type == FeatureType::MoveBody ||
           type == FeatureType::ScaleBody;
}

double VecDot(const kernel::Vec3& a, const kernel::Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// Different for all contents of all documents in this program.
std::uint64_t NextContentId() {
    static std::atomic<std::uint64_t> last{0};
    return ++last;
}

/// Everything that undo and rollback restore. Copies are cheap: shapes are immutable and
/// shared, so a copy holds references to geometry instead of duplicating it.
struct DocumentSnapshot {
    std::vector<FeatureNode> features;
    std::vector<BodyRecord> bodies;
    std::vector<BoundaryGroupBinding> boundaryGroups;
    ParameterTable globalParams;
    ConfigurationTable configurations;
    std::vector<DesignRule> rules;
    std::map<std::string, std::shared_ptr<const std::string>, std::less<>> records;
    Animation animation;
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

std::string UnknownParameterError(const FeatureNode& f) {
    for (const auto& [name, value] : f.parameters) {
        if (auto error = UnknownParameterError(f.type, name); !error.empty()) {
            return error;
        }
    }
    for (const auto& [name, formula] : f.formulas) {
        if (auto error = UnknownParameterError(f.type, name); !error.empty()) {
            return error;
        }
    }
    return {};
}

/// Whether the formula is a number and nothing else.
bool IsNumber(std::string_view formula) {
    if (!formula.empty() && (formula.front() == '-' || formula.front() == '+')) {
        formula.remove_prefix(1);
    }
    const auto digits = std::count_if(formula.begin(), formula.end(), [](char c) { return c >= '0' && c <= '9'; });
    const auto points = std::count(formula.begin(), formula.end(), '.');
    return digits > 0 && points <= 1 && digits + points == static_cast<std::ptrdiff_t>(formula.size());
}

std::string NameOf(const FeatureNode& f) {
    return f.name.empty() || f.name == f.id ? "'" + f.id + "'" : "'" + f.name + "' (" + f.id + ")";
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
    // Counts on for each prefix. Starting over would take minutes for a body with many faces.
    std::map<std::string, int> nextNumbers;
    const auto nextFreeId = [&usedIds, &nextNumbers](const std::string& prefix) {
        int& number = nextNumbers[prefix];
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

/// Gives the faces or edges of a new body the IDs that they have in the part they come from.
template <typename Ref>
void TakeIds(std::vector<Ref>& refs, const std::vector<std::string>& ids, const std::string& prefix,
             std::set<std::string>& usedIds) {
    if (ids.size() != refs.size()) {
        return;
    }
    for (auto& ref : refs) {
        usedIds.erase(ref.id);
        ref.id = prefix + ids[static_cast<std::size_t>(ref.currentIndex)];
    }
    for (const auto& ref : refs) {
        usedIds.insert(ref.id);
    }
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
    body.openBends = nullptr; // They know their old place only.
}

/// Another body with the same faces and edges. Their IDs only differ in the ID of the body.
BodyRecord CopyOf(const BodyRecord& original, std::string id, std::string name, const kernel::Shape& shape,
                  bool rigid) {
    BodyRecord copy = original;
    const auto own = [&](const std::string& itemId) {
        return itemId.starts_with(original.id + "/") ? id + itemId.substr(original.id.size()) : itemId;
    };
    for (auto& f : copy.faces) {
        f.id = own(f.id);
    }
    for (auto& e : copy.edges) {
        e.id = own(e.id);
    }
    copy.usedIds.clear();
    for (const auto& used : original.usedIds) {
        copy.usedIds.insert(own(used));
    }
    copy.id = std::move(id);
    copy.name = std::move(name);
    MoveBody(copy, shape);
    if (rigid && original.valid == original.shape.Impl()) {
        copy.valid = shape.Impl();
    }
    return copy;
}

} // namespace

namespace {

constexpr const char* kModelIsElsewhere = "The model is in a file of its own. Open that file to change it";

} // namespace

struct DocumentSession::Impl : DocumentSnapshot {
    Handle(TDocStd_Application) app;
    Handle(TDocStd_Document) doc;

    // 1-to-1 mirror stacks aligned with OCAF's Undo / Redo delta list.
    std::vector<DocumentSnapshot> undoStack;
    std::vector<DocumentSnapshot> redoStack;

    bool inTransaction = false;
    std::string editedFeatureId;              // Empty unless a feature is being edited
    std::optional<DocumentSnapshot> unedited; // The whole document while a feature is being edited
    SketchSolveFunction solveSketch;
    PartLoader loadPart; // Without one, the files are read each time.
    SpaceSolveFunction solveSpace;
    int ocafRevision = 0;

    /// What features did to their bodies, for the patterns that repeat them. Filled when asked for
    /// and emptied whenever the model is built again.
    mutable std::map<std::string, std::vector<ToolStep>> steps;

    std::string onlyRecord; // See AllowOnlyRecord

    std::map<std::string, std::string> constraintErrors; // By feature ID, from the last rebuild

    /// The bodies of the components as they were placed last, so that a rebuild does not look at
    /// every face of every part again.
    struct PlacedBody {
        FeatureNode feature;
        BodyRecord body;
    };
    std::map<std::string, PlacedBody> placedBodies; // By feature ID
    std::map<std::string, kernel::Shape> madeAhead; // The same, only during a rebuild
    RebuildCheckpoints checkpoints;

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
        steps.clear();
    }

    void SyncToOcaf() {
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

            const TopoDS_Shape& occtShape = kernel::OcctShape(b.shape);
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
            if (b.valid && b.valid == b.shape.Impl()) {
                continue;
            }
            const auto report = kernel::KernelAdapter::Validate(b.shape);
            if (!report.isValid) {
                errorOut = "Validation failed for body '" + b.id + "': " + report.message;
                return false;
            }
        }
        return true;
    }

    /// Evaluates a feature like EvaluateFeature and also finds out what it joined and cut.
    CommandResult EvaluateSteps(FeatureNode& f, std::vector<BodyRecord>& targetBodies) const {
        const std::vector<BodyRecord> before = targetBodies;
        std::vector<ToolStep> found;
        const auto result = EvaluateFeature(f, targetBodies, &found);
        if (result.ok && found.empty() && !MovesItsBody(f.type)) {
            const auto add = [&](kernel::BooleanOp op, const kernel::Shape& from, const kernel::Shape& minus) {
                const auto rest = kernel::KernelAdapter::Boolean(from, minus, kernel::BooleanOp::Cut);
                const auto volume = rest ? kernel::KernelAdapter::ComputeVolume(rest.value)
                                         : kernel::Result<double>::Failure({});
                if (volume && volume.value > 1.0e-6) {
                    found.push_back({op, rest.value});
                }
            };
            for (const auto& body : targetBodies) {
                const auto old = std::find_if(before.begin(), before.end(),
                                              [&](const BodyRecord& b) { return b.id == body.id; });
                if (old == before.end()) {
                    found.push_back({kernel::BooleanOp::Fuse, body.shape});
                } else if (old->shape.Impl() != body.shape.Impl()) {
                    add(kernel::BooleanOp::Cut, old->shape, body.shape);
                    add(kernel::BooleanOp::Fuse, body.shape, old->shape);
                }
            }
        }
        if (result.ok) {
            steps[f.id] = std::move(found);
        }
        return result;
    }

    kernel::Result<std::vector<ToolStep>> StepsOf(const std::string& featureId) const {
        using Out = kernel::Result<std::vector<ToolStep>>;
        if (!steps.contains(featureId)) {
            std::vector<BodyRecord> scratch;
            for (FeatureNode f : features) {
                if (!IsActive(f)) {
                    continue;
                }
                if (f.id == featureId) {
                    EvaluateSteps(f, scratch);
                    break;
                }
                EvaluateFeature(f, scratch);
            }
        }
        const auto it = steps.find(featureId);
        if (it == steps.end() || it->second.empty()) {
            const FeatureNode* f = FindFeature(featureId);
            return Out::Failure((f ? NameOf(*f) : "'" + featureId + "'") + " cannot be repeated");
        }
        return Out::Success(it->second);
    }

    /// The edges in f.targetEdgeIds and those around f.targetFaceIds. Empty with an error.
    kernel::Result<std::vector<int>> EdgesToChange(const FeatureNode& f, const BodyRecord& body) const {
        using Out = kernel::Result<std::vector<int>>;
        std::vector<int> found;
        for (const auto& id : f.targetEdgeIds) {
            const auto index = ResolveEdge(body, id);
            if (!index) {
                return Out::Failure("Edge ID not found: '" + id + "'");
            }
            found.push_back(*index);
        }
        for (const auto& id : f.targetFaceIds) {
            const auto index = ResolveFace(body, id);
            if (!index) {
                return Out::Failure("Face ID not found: '" + id + "'");
            }
            for (const int edge : kernel::EdgesOfFace(body.shape, *index)) {
                if (std::find(found.begin(), found.end(), edge) == found.end()) {
                    found.push_back(edge);
                }
            }
        }
        return Out::Success(std::move(found));
    }

    CommandResult EvaluateFeature(FeatureNode& f, std::vector<BodyRecord>& targetBodies,
                                  std::vector<ToolStep>* stepsOut = nullptr) const {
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

        // A mesh can be placed, scaled and changed as a mesh. Everything else needs faces and edges.
        if (f.type != FeatureType::MoveBody && f.type != FeatureType::ScaleBody && f.type != FeatureType::MeshEdit &&
            f.type != FeatureType::Lattice) {
            std::vector<std::string> used = f.toolBodyIds;
            used.push_back(f.targetBodyId);
            if (f.type != FeatureType::ScanSolid && f.type != FeatureType::FreeSurface) {
                used.push_back(f.toolBodyId);
            }
            for (const auto& id : used) {
                const BodyRecord* body = findTargetBody(id);
                if (body && kernel::IsMesh(body->shape)) {
                    return CommandResult::Failure(
                        f.name, "'" + (body->name.empty() ? id : body->name) + "' is a mesh. Convert it to a solid first");
                }
            }
        }

        const std::string outId = f.outputBodyId.empty() ? f.targetBodyId : f.outputBodyId;
        kernel::TopologyHistory shapeHistory;

        if (f.type == FeatureType::Constraint) {
            // The parts are where it wants them already. A link has joints in place of bodies.
            const std::vector<std::string> held = IsLinkOfJoints(f) ? std::vector<std::string>()
                                                  : IsSetOfParts(f) ? f.toolBodyIds
                                                                    : std::vector{f.toolBodyId, f.targetBodyId};
            for (const auto& id : held) {
                if (!id.empty() && !findTargetBody(id)) { // A plane of the assembly has no body.
                    return CommandResult::Failure(f.name, "Body not found: '" + id + "'");
                }
            }
            const auto error = constraintErrors.find(f.id);
            return error == constraintErrors.end() ? CommandResult::Success(f.name, {}, {f.id})
                                                   : CommandResult::Failure(f.name, error->second);
        }
        const auto placed = ComponentOfBody(features, f.targetBodyId);
        if (MovesItsBody(f.type) && placed.component) {
            return CommandResult::Failure(
                f.name, placed.pattern ? "This is a copy in a pattern. Move the original part, or change the pattern"
                                       : "This is a placed part. Change its place, or hold it with a constraint or a joint");
        }

        if (IsShapeOperation(f.type)) {
            FeatureContext context;
            context.solveSpace = solveSpace;
            context.targetIsComponent = placed.component != nullptr;
            context.findBody = [&](std::string_view id) {
                const BodyRecord* b = findTargetBody(id);
                return b ? BodyView{&b->shape, &b->faces, &b->edges, b->openBends, b->molded} : BodyView{};
            };
            const auto self = std::find_if(
                features.begin(), features.end(), [&](const auto& other) { return other.id == f.id; });
            // A new feature is not in the list yet. It goes in after every active one.
            context.earlierFeatures = std::span(features.begin(), self);
            if (const auto made = madeAhead.find(f.id); made != madeAhead.end()) {
                context.placed = made->second;
            }
            context.stepsOf = [&](const std::string& id) {
                const bool usable =
                    std::any_of(context.earlierFeatures.begin(), context.earlierFeatures.end(),
                                [&](const auto& e) { return e.id == id && IsActive(e); });
                return usable ? StepsOf(id)
                              : kernel::Result<std::vector<ToolStep>>::Failure("Feature not found: '" + id + "'");
            };

            const auto outcome = EvaluateShapeOperation(f, context);
            if (!outcome) {
                return CommandResult::Failure(f.name, outcome.error);
            }
            if (outcome.value.plane) {
                f.plane = *outcome.value.plane; // Later features find the sketch here.
            }
            if (f.type == FeatureType::Sketch3D) {
                f.curves = outcome.value.curves;
                f.space = outcome.value.space ? outcome.value.space : f.space;
            }
            if (!outcome.value.frames.empty()) {
                f.frames = outcome.value.frames;
            }
            std::vector<std::string> affected = outcome.value.removedBodyIds;
            std::erase_if(targetBodies, [&](const BodyRecord& b) {
                return std::find(affected.begin(), affected.end(), b.id) != affected.end();
            });
            const auto* history = outcome.value.history ? &*outcome.value.history : nullptr;
            if (stepsOut) {
                *stepsOut = outcome.value.steps;
            }
            for (std::size_t i = 0; i < outcome.value.copies.size(); ++i) {
                if (outcome.value.copies[i].IsNull()) {
                    continue; // Left out of the pattern. The others keep their IDs.
                }
                targetBodies.push_back(
                    CopyOf(*findTargetBody(f.targetBodyId), CopyBodyId(f, i), f.name, outcome.value.copies[i],
                           f.type != FeatureType::Mirror));
                affected.push_back(targetBodies.back().id);
            }
            if (!outcome.value.changedTarget.IsNull()) {
                upsertBody(f.targetBodyId, f.name, outcome.value.changedTarget, history);
                affected.push_back(f.targetBodyId);
                history = nullptr;
            }
            if (!outcome.value.shape.IsNull()) {
                if (outcome.value.onlyMoved) {
                    MoveBody(*findTargetBody(outId), outcome.value.shape);
                } else {
                    BodyRecord& body = upsertBody(outId, outcome.value.bodyName.empty() ? f.name : outcome.value.bodyName,
                                                  outcome.value.shape, history);
                    if (outcome.value.openBends) {
                        body.openBends = *outcome.value.openBends;
                    }
                    if (outcome.value.molded) {
                        body.molded = outcome.value.molded;
                    }
                    if (!outcome.value.newFaceIds.empty()) {
                        TakeIds(body.faces, outcome.value.newFaceIds, body.id + "/face/", body.usedIds);
                        TakeIds(body.edges, outcome.value.newEdgeIds, body.id + "/edge/", body.usedIds);
                    }
                    if (outcome.value.faceIds && outcome.value.edgeIds) {
                        TakeIds(body.faces, *outcome.value.faceIds, body.id + "/face/", body.usedIds);
                        TakeIds(body.edges, *outcome.value.edgeIds, body.id + "/edge/", body.usedIds);
                        body.valid = body.shape.Impl(); // Checked when the part file was read
                    }
                }
                affected.push_back(outId);
            }
            for (const auto& other : outcome.value.others) {
                upsertBody(other.id, other.name, other.shape, other.history ? &*other.history : nullptr);
                affected.push_back(other.id);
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
            auto res = kernel::KernelAdapter::Boolean(lhs->shape, rhs->shape, f.booleanOp, &shapeHistory);
            if (!res) {
                return CommandResult::Failure("Boolean", res.error);
            }
            upsertBody(outId, f.name, res.value, outId == lhs->id ? &shapeHistory : nullptr);
            return CommandResult::Success("Boolean", {outId}, {f.id});
        }
        case FeatureType::Fillet: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure(
                    "Fillet", "Target body not found: '" + f.targetBodyId + "'");
            }
            kernel::Result<kernel::Shape> res;
            if (IsFullRound(f)) {
                std::vector<int> faces;
                for (const auto& id : f.targetFaceIds) {
                    const auto index = ResolveFace(*target, id);
                    if (!index) {
                        return CommandResult::Failure("Fillet", "Face ID not found: '" + id + "'");
                    }
                    faces.push_back(*index);
                }
                res = RoundFully(f, target->shape, faces, shapeHistory);
            } else {
                const auto edges = EdgesToChange(f, *target);
                if (!edges) {
                    return CommandResult::Failure("Fillet", edges.error);
                }
                res = RoundEdges(f, target->shape, edges.value, shapeHistory);
            }
            if (!res) {
                return CommandResult::Failure("Fillet", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
            return CommandResult::Success("Fillet", {target->id}, {f.id});
        }
        case FeatureType::Chamfer: {
            BodyRecord* target = findTargetBody(f.targetBodyId);
            if (!target) {
                return CommandResult::Failure(
                    "Chamfer", "Target body not found: '" + f.targetBodyId + "'");
            }
            const auto edges = EdgesToChange(f, *target);
            if (!edges) {
                return CommandResult::Failure("Chamfer", edges.error);
            }
            const kernel::ChamferSpec spec{edges.value,
                                           ParamOr(f, param::kDistance, 1.0),
                                           ParamOr(f, param::kDistance2, 0.0),
                                           ParamOr(f, param::kAngleDeg, 0.0),
                                           ParamOr(f, param::kFlipped, 0.0) != 0.0,
                                           ParamOr(f, param::kPartLength, 0.0),
                                           ParamOr(f, param::kPartStart, 0.0),
                                           ParamOr(f, param::kPartFromEnd, 0.0) != 0.0};
            auto res = kernel::KernelAdapter::ChamferEdges(target->shape, spec, &shapeHistory);
            if (!res) {
                return CommandResult::Failure("Chamfer", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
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
            auto res = kernel::KernelAdapter::PushPullFace(target->shape, *faceIdx, offset, &shapeHistory);
            if (!res) {
                return CommandResult::Failure("PushPullFace", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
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
            const double thickness = ParamOr(f, param::kThickness, -1.0);
            kernel::HollowSpec walls;
            (thickness < 0.0 ? walls.inside : walls.outside) = std::abs(thickness);
            if (const double other = ParamOr(f, param::kThickness2, 0.0); other > 0.0) {
                walls.outside = other;
            }
            const auto others = std::min(openIndices.size(), static_cast<std::size_t>(std::max(0.0, ParamOr(f, param::kOtherWalls, 0.0))));
            walls.otherFaces.assign(openIndices.end() - static_cast<std::ptrdiff_t>(others), openIndices.end());
            openIndices.resize(openIndices.size() - others);
            walls.openFaces = openIndices;
            walls.otherThickness = ParamOr(f, param::kOtherThickness, 0.0);
            auto res = kernel::KernelAdapter::HollowSolid(target->shape, walls, &shapeHistory);
            if (!res) {
                return CommandResult::Failure("Shell", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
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
            auto res = kernel::KernelAdapter::DeleteFaceAndHeal(target->shape, faceIndices, &shapeHistory);
            if (!res) {
                return CommandResult::Failure("DeleteFaces", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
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
            auto res = kernel::KernelAdapter::OffsetFace(target->shape, *faceIdx, ParamOr(f, "offset", 0.0), &shapeHistory);
            if (!res) {
                return CommandResult::Failure("OffsetFace", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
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
            auto res = kernel::KernelAdapter::MoveFace(target->shape, *faceIdx, tr, &shapeHistory);
            if (!res) {
                return CommandResult::Failure("MoveFace", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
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
                target->shape, *faceIdx, {f.origin, f.direction}, ParamOr(f, "angleDeg", 0.0), &shapeHistory);
            if (!res) {
                return CommandResult::Failure("RotateFace", res.error);
            }
            UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
            return CommandResult::Success("RotateFace", {target->id}, {f.id});
        }
        default:
            break; // Shape operations are evaluated above.
        }
        return CommandResult::Failure("EvaluateFeature", "Unknown feature type");
    }

    /// The component that this body is.
    const FeatureNode* ComponentWith(std::string_view bodyId) const {
        const auto found = std::find_if(features.begin(), features.end(), [&](const auto& f) {
            return f.type == FeatureType::Component && f.outputBodyId == bodyId;
        });
        return found == features.end() ? nullptr : &*found;
    }

    [[nodiscard]] static AssemblyModel ModelOf(const std::vector<FeatureNode>& features,
                                               const std::vector<BodyRecord>& bodies) {
        return AssemblyModel(features, [&](std::string_view id) {
            const auto found = std::find_if(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == id; });
            return found == bodies.end() ? BodyView{} : BodyView{&found->shape, &found->faces, &found->edges};
        });
    }

    /// Moves the components to where all constraints hold. True when one of them moved.
    bool SolveConstraints(const std::vector<BodyRecord>& modeled) {
        constraintErrors.clear();
        if (std::none_of(features.begin(), features.end(),
                         [](const auto& f) { return f.type == FeatureType::Constraint; })) {
            return false;
        }
        AssemblyModel model = ModelOf(features, modeled);
        model.Solve();
        constraintErrors = model.Errors();
        for (auto& f : features) {
            // A new link keeps the joints as they stand to each other now.
            if (IsLinkOfJoints(f) && IsActive(f) && !f.parameters.contains(param::kAngleDeg) && !constraintErrors.contains(f.id)) {
                f.parameters[param::kAngleDeg] = model.PhaseOf(f.id).value_or(0.0);
            }
            if (const auto frames = model.NewFrames().find(f.id); frames != model.NewFrames().end() && !constraintErrors.contains(f.id)) {
                f.frames = frames->second;
            }
        }
        const auto moved = model.Moved();
        for (const auto& part : moved) {
            FindFeature(part.featureId)->plane = part.place;
        }
        return !moved.empty();
    }

    /// Puts a component where it was in the last rebuild, if it has not changed since.
    std::optional<CommandResult> PlaceAgain(const FeatureNode& f, std::vector<BodyRecord>& targetBodies) const {
        const BodyRecord* last = LastPlaced(f);
        if (!last) {
            return std::nullopt;
        }
        targetBodies.push_back(*last);
        return CommandResult::Success(f.name, {f.outputBodyId}, {f.id});
    }

    /// The body of a component in the last rebuild, or null when it has changed since.
    const BodyRecord* LastPlaced(const FeatureNode& f) const {
        const auto last = placedBodies.find(f.id);
        if (last == placedBodies.end()) {
            return nullptr;
        }
        const auto same = [](const kernel::Vec3& a, const kernel::Vec3& b) {
            return a.x == b.x && a.y == b.y && a.z == b.z;
        };
        const FeatureNode& old = last->second.feature;
        if (old.component != f.component || old.name != f.name || old.outputBodyId != f.outputBodyId ||
            !same(old.plane.origin, f.plane.origin) || !same(old.plane.normal, f.plane.normal) ||
            !same(old.plane.xDir, f.plane.xDir)) {
            return nullptr;
        }
        return &last->second.body;
    }

    /// Places the components from feature `first` on that are new or have moved, all at once.
    void PlaceAhead(std::size_t first) {
        std::vector<std::string> ids;
        std::vector<kernel::CopyToPlace> wanted;
        for (std::size_t i = first; i < features.size(); ++i) {
            const FeatureNode& f = features[i];
            if (f.type == FeatureType::Component && !f.suppressed && !f.rolledBack && f.component && !f.component->shape.IsNull() && !LastPlaced(f)) {
                ids.push_back(f.id);
                wanted.push_back({f.component->shape, f.plane});
            }
        }
        auto made = kernel::PlaceCopies(wanted);
        for (std::size_t i = 0; i < made.size(); ++i) {
            if (made[i]) {
                madeAhead.emplace(std::move(ids[i]), std::move(made[i].value));
            }
        }
    }

    /// Builds the bodies anew, from the first feature that changed on. A feature that fails leaves the bodies as they are and
    /// keeps its error. `failedFeatureIds` lists the ones that did not fail before.
    CommandResult RebuildAllBodies(LaterFailures failures = LaterFailures::Refuse) {
        std::set<std::string> failedBefore;
        for (auto& f : features) {
            if (f.type == FeatureType::Component && !f.suppressed) {
                f.notLoaded = false;
                if (f.component && f.component->read) {
                    f.component = f.component->read();
                }
            }
            if (!f.error.empty()) {
                failedBefore.insert(f.id);
            }
        }
        const bool bodiesFirst = AssemblyModel::NeedsBodies(features);
        if (!bodiesFirst) {
            SolveConstraints({});
        } else {
            constraintErrors.clear();
        }
        std::vector<BodyRecord> rebuiltBodies;
        auto result = EvaluateAll(rebuiltBodies);
        if (bodiesFirst && (SolveConstraints(rebuiltBodies) || !constraintErrors.empty())) {
            rebuiltBodies.clear();
            result = EvaluateAll(rebuiltBodies);
        }
        std::erase_if(result.failedFeatureIds, [&](const auto& id) { return failedBefore.contains(id); });
        if (failures == LaterFailures::Refuse && !result.failedFeatureIds.empty()) {
            return Failed(result.failedFeatureIds);
        }
        bodies = std::move(rebuiltBodies);
        std::erase_if(placedBodies, [&](const auto& entry) { return !FindFeature(entry.first); });
        return result;
    }

    CommandResult EvaluateAll(std::vector<BodyRecord>& rebuiltBodies) {
        CommandResult result = CommandResult::Success("Rebuild");
        steps.clear();
        std::set<std::string> repeated;
        for (const auto& f : features) {
            repeated.insert(f.referenceFeatureIds.begin(), f.referenceFeatureIds.end());
        }
        const auto start = checkpoints.Begin(features, repeated, constraintErrors);
        for (std::size_t i = 0; i < start.index; ++i) {
            const auto& same = checkpoints.At(i);
            if (same.tools) {
                steps[same.feature.id] = *same.tools;
            }
            Report(same, result);
        }
        if (start.bodies) {
            rebuiltBodies = *start.bodies;
        }
        PlaceAhead(start.index);
        for (std::size_t i = start.index; i < features.size(); ++i) {
            checkpoints.Before(i, rebuiltBodies);
            auto rebuilt = EvaluateNext(features[i], repeated.contains(features[i].id), rebuiltBodies);
            Report(rebuilt, result);
            checkpoints.Add(std::move(rebuilt));
        }
        checkpoints.Before(features.size(), rebuiltBodies);
        madeAhead.clear();
        return result;
    }

    /// Evaluates one feature of a rebuild, unless it is left out.
    RebuiltFeature EvaluateNext(FeatureNode& f, bool isRepeated, std::vector<BodyRecord>& rebuiltBodies) {
        RebuiltFeature rebuilt;
        f.error.clear();
        if (const auto held = constraintErrors.find(f.id); held != constraintErrors.end()) {
            rebuilt.constraintError = held->second;
        }
        if (isRepeated) {
            rebuilt.tools.emplace();
        }
        if (!f.suppressed && !f.rolledBack) {
            const bool isPart = f.type == FeatureType::Component && !isRepeated;
            auto again = isPart ? PlaceAgain(f, rebuiltBodies) : std::nullopt;
            auto evaluated = again        ? std::move(*again)
                             : isRepeated ? EvaluateSteps(f, rebuiltBodies)
                                          : EvaluateFeature(f, rebuiltBodies);
            if (isPart && !again && evaluated.ok && !evaluated.affectedBodyIds.empty()) {
                placedBodies[f.id] = {f, rebuiltBodies.back()};
            }
            if (!evaluated.ok) {
                f.error = evaluated.error.empty() ? "This feature cannot be built" : evaluated.error;
            } else {
                rebuilt.bodyIds = std::move(evaluated.affectedBodyIds);
            }
            if (const auto found = steps.find(f.id); isRepeated && found != steps.end()) {
                rebuilt.tools = found->second;
            }
        }
        rebuilt.feature = f;
        return rebuilt;
    }

    /// Adds what a feature did to the result of a rebuild.
    static void Report(const RebuiltFeature& rebuilt, CommandResult& result) {
        const FeatureNode& f = rebuilt.feature;
        if (f.suppressed || f.rolledBack) {
            return;
        }
        if (!f.error.empty()) {
            result.failedFeatureIds.push_back(f.id);
            return;
        }
        result.affectedFeatureIds.push_back(f.id);
        for (const auto& id : rebuilt.bodyIds) {
            if (std::find(result.affectedBodyIds.begin(), result.affectedBodyIds.end(), id) == result.affectedBodyIds.end()) {
                result.affectedBodyIds.push_back(id);
            }
        }
    }

    /// A failure that names the features which cannot be rebuilt, with the reason for the first.
    CommandResult Failed(const std::vector<std::string>& ids) const {
        const FeatureNode& first = *FindFeature(ids.front());
        std::string message = "Feature " + NameOf(first) + " failed: " + first.error;
        if (ids.size() > 1) {
            message += ". Features that fail as well: ";
            for (std::size_t i = 1; i < ids.size(); ++i) {
                message += (i == 1 ? "" : ", ") + NameOf(*FindFeature(ids[i]));
            }
        }
        auto result = CommandResult::Failure("Rebuild", std::move(message));
        result.failedFeatureIds = ids;
        return result;
    }

    std::vector<FeatureNode>::iterator Locate(std::string_view id) {
        return std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.id == id; });
    }

    /// Where the End of Part marker is: before this feature.
    std::vector<FeatureNode>::iterator EndOfPart() {
        return std::find_if(features.begin(), features.end(), [](const auto& f) { return f.rolledBack; });
    }

    /// Fills in the ID of a new feature and of the body that it makes.
    [[nodiscard]] FeatureNode Prepared(FeatureNode f) const {
        if (f.id.empty()) {
            f.id = "feat_" + std::to_string(nextFeatureNum);
        }
        if (f.name.empty()) {
            f.name = f.id;
        }
        const BodyEffect effect = BodyEffectOf(f.type);
        if (f.outputBodyId.empty() &&
            ((effect == BodyEffect::Creates && f.targetBodyId.empty()) || effect == BodyEffect::AddsNew)) {
            f.outputBodyId = "body_" + std::to_string(nextBodyNum);
        }
        f.rolledBack = false;
        f.error.clear();
        return f;
    }

    /// Computes a prepared feature and puts it at the end of the part. Call it in a transaction.
    CommandResult Append(FeatureNode feature) {
        if (FindFeature(feature.id) != nullptr) {
            return CommandResult::Failure("AddFeature", "Duplicate feature ID: '" + feature.id + "'");
        }
        if (auto error = UnknownParameterError(feature); !error.empty()) {
            return CommandResult::Failure("AddFeature", std::move(error));
        }
        if (auto error = ApplyFormulas(feature); !error.empty()) {
            return CommandResult::Failure("AddFeature", std::move(error));
        }
        if (auto error = TakeSource(feature); !error.empty()) {
            return CommandResult::Failure("AddFeature", std::move(error));
        }
        nextFeatureNum = std::max(nextFeatureNum, NumberOfFeature(feature.id)) + 1; // Never gives a number twice.
        const BodyEffect effect = BodyEffectOf(feature.type);
        if ((effect == BodyEffect::Creates || effect == BodyEffect::AddsNew) &&
            !feature.outputBodyId.empty() && !FindBody(feature.outputBodyId)) {
            ++nextBodyNum;
        }
        if (feature.type == FeatureType::Constraint) {
            const std::string id = feature.id;
            features.insert(EndOfPart(), std::move(feature));
            auto result = RebuildAllBodies();
            const FeatureNode& added = *FindFeature(id);
            return result.ok && !added.error.empty() ? CommandResult::Failure("AddFeature", added.error) : result;
        }
        if (feature.type == FeatureType::MoldedElement) {
            const auto place = PlaceOfElement(features, feature);
            if (!place.error.empty()) {
                return CommandResult::Failure("AddFeature", place.error);
            }
            if (place.index < static_cast<std::size_t>(EndOfPart() - features.begin())) {
                return InsertElement(std::move(feature), place);
            }
        }
        auto evaluated = EvaluateFeature(feature, bodies);
        if (evaluated.ok) {
            if (auto error = WhyFacesStay(feature, bodies); !error.empty()) {
                return CommandResult::Failure("AddFeature", std::move(error));
            }
            features.insert(EndOfPart(), feature);
        }
        return evaluated;
    }

    /// Puts an element of a molded part in front of the features that finish the part.
    CommandResult InsertElement(FeatureNode element, const MoldedPlace& place) {
        const std::string id = element.id;
        const auto at = [&](std::size_t i) { return features.begin() + static_cast<std::ptrdiff_t>(i); };
        std::vector<FeatureNode> moved;
        for (auto i = place.sketches.rbegin(); i != place.sketches.rend(); ++i) {
            moved.insert(moved.begin(), *at(*i));
            features.erase(at(*i));
        }
        moved.push_back(std::move(element));
        features.insert(at(place.index), moved.begin(), moved.end());
        auto result = RebuildAllBodies();
        const FeatureNode& added = *FindFeature(id);
        if (result.ok && !added.error.empty()) {
            return CommandResult::Failure("AddFeature", added.error);
        }
        std::erase(result.affectedFeatureIds, id);
        result.affectedFeatureIds.insert(result.affectedFeatureIds.begin(), id); // As for every other new feature
        return result;
    }

    /// `f` as the new state of a feature that is in the history already.
    [[nodiscard]] FeatureNode Prepared(FeatureNode f, const FeatureNode& current) const {
        f.outputBodyId = current.outputBodyId;
        if (BodyEffectOf(f.type) == BodyEffect::Creates &&
            f.targetBodyId.empty() != current.targetBodyId.empty()) {
            f.outputBodyId.clear(); // It changes a body now instead of making one, or the reverse.
        }
        f = Prepared(std::move(f));
        f.rolledBack = current.rolledBack;
        f.error = current.error;
        const auto joins = [](const FeatureNode& node) {
            const auto asBuilt = node.parameters.find(param::kAsBuilt);
            return std::make_tuple(node.toolBodyId, node.toolFaceId, node.targetBodyId, node.toolBodyIds,
                                   asBuilt != node.parameters.end() && asBuilt->second != 0.0);
        };
        if (joins(f) != joins(current)) {
            f.frames.clear(); // It takes the parts as they are now.
        }
        return f;
    }

    /// The features that take part in the model now.
    [[nodiscard]] std::vector<FeatureNode> WithoutFailed() const {
        std::vector<FeatureNode> active;
        std::copy_if(features.begin(), features.end(), std::back_inserter(active),
                     [](const auto& f) { return IsActive(f); });
        return active;
    }

    [[nodiscard]] kernel::Result<FeaturePreview> PreviewConstraint(const FeatureNode& constraint) const {
        using Out = kernel::Result<FeaturePreview>;
        auto active = WithoutFailed();
        active.push_back(constraint);
        active.back().rolledBack = false;
        AssemblyModel model = ModelOf(active, bodies);
        model.Solve();
        if (const auto errors = model.Errors(); errors.contains(constraint.id)) {
            return Out::Failure(errors.at(constraint.id));
        }
        FeaturePreview preview;
        for (const auto& part : model.Moved()) {
            const auto placed = kernel::PlaceCopy(FindFeature(part.featureId)->component->shape, part.place);
            if (!placed) {
                return Out::Failure(placed.error);
            }
            preview.bodies.push_back({part.bodyId, placed.value});
        }
        return Out::Success(std::move(preview));
    }

    /// The feature that takes this parameter from another file, or null.
    [[nodiscard]] const FeatureNode* SourceOf(std::string_view parameter) const {
        const auto found = std::find_if(features.begin(), features.end(), [&](const auto& f) {
            return f.type == FeatureType::DerivedParameters && !f.suppressed && f.derivedParameters.contains(std::string(parameter));
        });
        return found == features.end() ? nullptr : &*found;
    }

    /// Why this parameter cannot be changed here, or nothing.
    [[nodiscard]] std::string Locked(std::string_view parameter) const {
        const auto* source = SourceOf(parameter);
        return source ? "'" + std::string(parameter) + "' comes from " + (source->component ? source->component->name : source->componentFile) +
                            ". Change it there, or delete " + NameOf(*source) + " first"
                      : std::string();
    }

    /// Takes what a derived feature shows from its file. Something that is gone there stays as it was,
    /// and the feature gets an error when it is evaluated. Returns why it cannot be used, or nothing.
    [[nodiscard]] std::string TakeSource(FeatureNode& f, bool* parametersChanged = nullptr) {
        if (!f.component || !IsDerived(f)) {
            return {};
        }
        if (f.type == FeatureType::Sketch) {
            const auto& all = f.component->sketches;
            const auto found = std::find_if(all.begin(), all.end(), [&](const auto& s) { return s.id == f.sourceId; });
            if (found != all.end()) {
                f.sketch = found->sketch;
                f.plane = found->plane;
                f.parameters[param::kPlane] = static_cast<double>(StandardPlane::Free);
            }
            return {};
        }
        std::vector<ParameterInput> values;
        for (const auto& [name, source] : f.derivedParameters) {
            const auto* other = SourceOf(name);
            const bool isHere = globalParams.GetExpression(name).has_value();
            if (isHere && (!other || other->id != f.id)) {
                return "There is already a parameter '" + name + "'";
            }
            const auto value = f.component->parameters.find(source);
            if (value == f.component->parameters.end() || (isHere && globalParams.GetValue(name) == value->second)) {
                continue;
            }
            std::array<char, 40> text{};
            const auto end = std::to_chars(text.data(), text.data() + text.size(), value->second).ptr;
            values.push_back({name, std::string(text.data(), end)});
        }
        std::string error;
        if (!values.empty() && !globalParams.SetExpressions(values, &error)) {
            return error;
        }
        if (parametersChanged && !values.empty()) {
            *parametersChanged = true;
        }
        return {};
    }

    /// Counts a body ID as used, so that no later feature gets it.
    void Claim(const std::string& bodyId) {
        if (bodyId == "body_" + std::to_string(nextBodyNum)) {
            ++nextBodyNum;
        }
    }

    /// The same as ApplyFormulas, for the dimensions of a 3D sketch.
    [[nodiscard]] std::string ApplySizes(FeatureNode& f, bool* changed) const {
        SpaceSketch sketch = *f.space;
        bool moved = false;
        for (auto& c : sketch.constraints) {
            if (c.formula.empty()) {
                continue;
            }
            const auto value = globalParams.Evaluate(c.formula);
            if (!value) {
                return value.error;
            }
            moved = moved || c.value != value.value;
            c.value = value.value;
        }
        if (!moved) {
            return {};
        }
        std::string error = CheckSpaceSketch(sketch);
        if (error.empty()) {
            error = solveSpace ? solveSpace(sketch) : "This build cannot change the dimensions of a sketch";
        }
        if (!error.empty()) {
            return "The dimensions of " + NameOf(f) + " do not fit together: " + error;
        }
        f.space = std::make_shared<const SpaceSketch>(std::move(sketch));
        if (changed) {
            *changed = true;
        }
        return {};
    }

    [[nodiscard]] FormulaValue FormulaValues() const {
        return [this](const std::string& formula) -> std::optional<double> {
            const auto result = globalParams.Evaluate(formula);
            return result ? std::optional(result.value) : std::nullopt;
        };
    }

    static void Take(FeatureNode& f, const SheetFollower& follower) {
        f.parameters[follower.parameter] = follower.value.value;
        if (follower.value.formula.empty()) {
            f.formulas.erase(follower.parameter);
        } else {
            f.formulas[follower.parameter] = follower.value.formula;
        }
    }

    /// Gives the folds of a sheet the values that go with its new thickness and radius.
    void FoldsFollow(const FeatureNode& before, const FeatureNode& after, const SheetRule& rule) {
        for (const auto& fold : FoldsThatFollow(features, before, after, rule, rule, FormulaValues())) {
            Take(*FindFeature(fold.featureId), fold);
        }
    }

    /// Computes the parameters that have a formula. Returns what is wrong, or nothing.
    [[nodiscard]] std::string ApplyFormulas(FeatureNode& f, bool* changed = nullptr) const {
        for (const auto& [name, formula] : f.formulas) {
            const auto value = globalParams.Evaluate(formula);
            if (!value) {
                return value.error;
            }
            const auto [it, added] = f.parameters.try_emplace(name, value.value);
            if (changed && (added || it->second != value.value)) {
                *changed = true;
            }
            it->second = value.value;
        }
        if (f.space) {
            if (auto error = ApplySizes(f, changed); !error.empty()) {
                return error;
            }
        }
        if (!f.sketch) {
            return {};
        }
        SketchData sketch = *f.sketch;
        bool moved = false;
        if (auto error = UpdateSizes(sketch, globalParams, moved); !error.empty()) {
            return error;
        }
        for (const auto& curve : f.sketch->curves) {
            if (curve.equation.Empty()) {
                continue;
            }
            const auto places = PlacesOf(curve.equation, globalParams);
            if (!places) {
                return places.error;
            }
            const auto before = GeometryOf(sketch, curve).points;
            const bool isSame = before.size() == places.value.size() &&
                                std::equal(before.begin(), before.end(), places.value.begin(),
                                           [](const auto& a, const auto& b) { return a.u == b.u && a.v == b.v; });
            if (!isSame) {
                SetCurvePlaces(sketch, curve.id, places.value);
                moved = true;
            }
        }
        if (moved) {
            if (!solveSketch) {
                return "This build cannot change the dimensions of a sketch";
            }
            for (int round = 0; moved && round < 20; ++round) { // A formula can use a size that is only measured.
                if (auto error = solveSketch(sketch); !error.empty()) {
                    return "The dimensions of " + NameOf(f) + " do not fit together: " + error;
                }
                moved = false;
                if (auto error = UpdateSizes(sketch, globalParams, moved); !error.empty()) {
                    return error;
                }
            }
            if (moved) {
                return "The dimensions of " + NameOf(f) + " keep changing each other";
            }
            f.sketch = std::make_shared<const SketchData>(std::move(sketch));
            if (changed) {
                *changed = true;
            }
        }
        return {};
    }

    /// Computes every formula again after the parameters changed, and rebuilds if that matters.
    /// Writes what the model is now into the row of the active configuration, and drops the columns
    /// whose parameter or feature is gone.
    void KeepConfiguration() {
        std::erase_if(configurations.parameters, [&](const std::string& name) {
            const bool gone = !globalParams.GetExpression(name);
            for (auto& row : configurations.rows) {
                if (gone) {
                    row.parameters.erase(name);
                }
            }
            return gone;
        });
        std::erase_if(configurations.features, [&](const std::string& id) {
            const bool gone = !FindFeature(id);
            for (auto& row : configurations.rows) {
                if (gone) {
                    row.suppressed.erase(id);
                }
            }
            return gone;
        });
        std::erase_if(configurations.components, [&](const std::string& id) {
            const auto* f = FindFeature(id);
            const bool gone = !f || f->componentFile.empty();
            for (auto& row : configurations.rows) {
                if (gone) {
                    row.versions.erase(id);
                }
            }
            return gone;
        });
        if (auto* row = configurations.Find(configurations.active)) {
            for (const auto& id : configurations.components) {
                row->versions[id] = FindFeature(id)->componentConfiguration;
            }
            for (const auto& name : configurations.parameters) {
                row->parameters[name] = *globalParams.GetExpression(name);
            }
            for (const auto& id : configurations.features) {
                if (const FeatureNode& f = *FindFeature(id); !IsLeftOut(f) || !row->suppressed.contains(id)) {
                    row->suppressed[id] = f.suppressed && !IsLeftOut(f);
                }
            }
        }
    }

    void RenameInConfigurations(std::string_view name, std::string_view newName) {
        std::replace(configurations.parameters.begin(), configurations.parameters.end(), std::string(name),
                     std::string(newName));
        for (auto& row : configurations.rows) {
            if (auto cell = row.parameters.extract(std::string(name))) {
                cell.key() = std::string(newName);
                row.parameters.insert(std::move(cell));
            }
            for (auto& [parameter, formula] : row.parameters) {
                formula = RenameInFormula(formula, name, newName);
            }
        }
    }

    /// Fills in the cells that are missing. Returns why the table cannot be used, or nothing.
    [[nodiscard]] std::string Complete(ConfigurationTable& table) const {
        if (table.rows.empty()) {
            table = {};
            return {};
        }
        if (auto error = CheckConfigurationNames(table); !error.empty()) {
            return error;
        }
        std::set<std::string> columns;
        for (const auto& name : table.parameters) {
            if (!globalParams.GetExpression(name)) {
                return "There is no parameter '" + name + "'";
            }
            if (auto locked = Locked(name); !locked.empty()) {
                return locked;
            }
            if (!columns.insert(name).second) {
                return "The table has two columns for " + name;
            }
        }
        for (const auto& id : table.features) {
            const auto* feature = FindFeature(id);
            if (!feature) {
                return "Feature not found: '" + id + "'";
            }
            if (!columns.insert("/" + id).second) {
                return "The table has two columns for " + NameOf(*feature);
            }
        }
        for (const auto& name : table.properties) {
            if (Trimmed(name).empty() || !columns.insert("=" + ToLower(name)).second) {
                return "The table cannot have the column '" + name + "'";
            }
        }
        for (const auto& id : table.components) {
            const auto* feature = FindFeature(id);
            if (!feature || feature->componentFile.empty()) {
                return "'" + id + "' is no part from a file";
            }
            if (!columns.insert("@" + id).second) {
                return "The table has two columns for " + NameOf(*feature);
            }
        }
        if (!table.Find(table.active)) {
            table.active = table.rows.front().name;
        }
        for (auto& row : table.rows) {
            Configuration full;
            full.name = row.name;
            std::vector<ParameterInput> values;
            for (const auto& name : table.parameters) {
                const auto cell = row.parameters.find(name);
                const bool given = cell != row.parameters.end() && !cell->second.empty();
                full.parameters[name] = given ? cell->second : *globalParams.GetExpression(name);
                values.push_back({name, full.parameters[name]});
            }
            for (const auto& id : table.features) {
                const auto cell = row.suppressed.find(id);
                full.suppressed[id] = cell == row.suppressed.end() ? FindFeature(id)->suppressed : cell->second;
            }
            for (const auto& name : table.properties) {
                const auto cell = row.properties.find(name);
                full.properties[name] = cell == row.properties.end() ? std::string() : cell->second;
            }
            for (const auto& id : table.components) {
                const auto cell = row.versions.find(id);
                full.versions[id] = cell == row.versions.end() ? FindFeature(id)->componentConfiguration : cell->second;
            }
            // Finds a formula that cannot work now, and not only when the configuration is used.
            ParameterTable trial = globalParams;
            std::string error;
            if (!values.empty() && !trial.SetExpressions(values, &error)) {
                return row.name + ": " + error;
            }
            row = std::move(full);
        }
        return {};
    }

    /// True when `f` is made with, or attached to, something that `maker` made.
    static bool Uses(const FeatureNode& f, const FeatureNode& maker) {
        const std::string part = "/" + maker.id + "/";
        const auto isHis = [&](const std::string& id) { return id == maker.id || id.find(part) != std::string::npos; };
        const auto anyIsHis = [&](const auto& ids) { return std::any_of(ids.begin(), ids.end(), isHis); };
        // The body is gone only without the feature that made it.
        const auto isHisBody = [&](const std::string& id) {
            return !id.empty() && ((id == maker.outputBodyId && id != maker.targetBodyId) || id.starts_with(maker.id + "_copy"));
        };
        const auto isOnHisBody = [&](const std::string& id) { return isHisBody(id.substr(0, id.find('/'))); };
        return std::any_of(f.targetFaceIds.begin(), f.targetFaceIds.end(), isOnHisBody) ||
               isHis(f.referenceFeatureId) || isHis(f.toolFaceId) || isHis(f.targetFaceId) ||
               anyIsHis(f.referenceFeatureIds) || anyIsHis(f.targetEdgeIds) || anyIsHis(f.targetFaceIds) ||
               anyIsHis(f.toolEdgeIds) ||
               isHisBody(f.targetBodyId) || isHisBody(f.toolBodyId) ||
               std::any_of(f.toolBodyIds.begin(), f.toolBodyIds.end(), isHisBody);
    }

    /// Changes the model to the active configuration.
    CommandResult ApplyConfiguration() {
        const auto* row = configurations.Find(configurations.active);
        if (!row) {
            return CommandResult::Success("Configuration");
        }
        const auto failed = [&](const std::string& error) {
            return CommandResult::Failure("Configuration", "The configuration " + row->name + " does not work: " + error);
        };
        std::vector<ParameterInput> values;
        for (const auto& name : configurations.parameters) {
            values.push_back({name, row->parameters.at(name)});
        }
        std::string error;
        if (!values.empty() && !globalParams.SetExpressions(values, &error)) {
            return failed(error);
        }
        bool changed = false;
        ComponentLibrary own;
        for (const auto& id : configurations.components) {
            FeatureNode& f = *FindFeature(id);
            const auto& version = row->versions.at(id);
            if (f.componentConfiguration == version) {
                continue;
            }
            auto part = loadPart ? loadPart(f.componentFile, version) : own.Load(f.componentFile, version);
            if (!part || !IsUsable(*part)) {
                return failed(part ? part->error : f.componentFile);
            }
            f.componentConfiguration = version;
            f.component = std::move(part);
            f.componentCopy.clear();
            changed = true;
        }
        if (changed) {
            if (error = TakeAllSources(); !error.empty()) {
                return failed(error);
            }
        }
        for (auto& f : features) {
            if (error = ApplyFormulas(f, &changed); !error.empty()) {
                return failed(error);
            }
        }
        for (const auto& id : configurations.features) {
            const bool suppress = row->suppressed.at(id);
            FeatureNode& f = *FindFeature(id);
            if (f.suppressed == suppress || IsLeftOut(f)) {
                continue;
            }
            changed = true;
            Suppress(f, suppress, row->suppressed);
        }
        if (auto ruled = RunRules(changed); !ruled.ok) {
            return failed(ruled.error);
        }
        auto result = changed ? RebuildWithSuppressed() : CommandResult::Success("Configuration");
        if (!result.ok) {
            result.error = failed(result.error).error;
        }
        return result;
    }

    /// Rebuilds after features were suppressed. Whatever needs one of them goes along with it.
    CommandResult RebuildWithSuppressed() {
        auto result = RebuildAllBodies(LaterFailures::Keep);
        if (const auto real = SuppressDependents(result); !real.empty()) {
            return Failed(real);
        }
        return result;
    }

    /// Of the features that failed, suppresses those that need a suppressed one. Returns the others.
    std::vector<std::string> SuppressDependents(CommandResult& result) {
        std::vector<std::string> real;
        for (const auto& id : result.failedFeatureIds) {
            FeatureNode& f = *FindFeature(id);
            const auto maker = std::find_if(features.begin(), features.end(),
                                            [&](const FeatureNode& other) { return other.suppressed && Uses(f, other); });
            if (maker == features.end()) {
                real.push_back(id);
                continue;
            }
            f.error.clear();
            f.suppressed = true;
            f.suppressedWith = maker->suppressedWith.empty() ? maker->id : maker->suppressedWith;
        }
        result.failedFeatureIds = real;
        return real;
    }

    /// True for a component that is not loaded, and for what went along with one.
    bool IsLeftOut(const FeatureNode& f) const {
        const FeatureNode* maker = f.suppressedWith.empty() ? nullptr : FindFeature(f.suppressedWith);
        return f.notLoaded || (maker && maker->notLoaded);
    }

    /// Suppresses a feature, or brings it back with those that went along with it. Those in
    /// `decided` stay as they are.
    void Suppress(FeatureNode& f, bool suppress, const std::map<std::string, bool>& decided) {
        f.suppressed = suppress;
        f.suppressedWith.clear();
        for (auto& other : features) {
            if (!suppress && other.suppressedWith == f.id && !decided.contains(other.id)) {
                other.suppressed = false;
                other.suppressedWith.clear();
            }
        }
    }

    /// Lets the rules change parameters and features until they agree. Does not rebuild, but sets
    /// `changed` when that is needed.
    CommandResult RunRules(bool& changed) {
        constexpr int kMostPasses = 20;
        auto result = CommandResult::Success("Rules");
        for (int pass = 0; pass < kMostPasses; ++pass) {
            bool settled = true;
            result.notes.clear();
            for (const auto& rule : rules) {
                if (!rule.enabled) {
                    continue;
                }
                auto outcome = RunRule(rule, globalParams, features);
                if (!outcome) {
                    return CommandResult::Failure("Rules", outcome.error);
                }
                result.notes.insert(result.notes.end(), outcome.value.notes.begin(), outcome.value.notes.end());
                std::string error;
                for (const auto& p : outcome.value.parameters) {
                    if (error = Locked(p.name); !error.empty()) {
                        return CommandResult::Failure("Rules", "Rule " + rule.name + ": " + error);
                    }
                }
                if (!outcome.value.parameters.empty()) {
                    settled = false;
                    if (!globalParams.SetExpressions(outcome.value.parameters, &error)) {
                        return CommandResult::Failure("Rules", "Rule " + rule.name + ": " + error);
                    }
                }
                for (const auto& [id, include] : outcome.value.included) {
                    if (FeatureNode& f = *FindFeature(id); f.suppressed == include && !IsLeftOut(f)) {
                        // One that lacks what it is made from cannot come back.
                        if (include && !f.suppressedWith.empty() && FindFeature(f.suppressedWith)) {
                            continue;
                        }
                        settled = false;
                        changed = true;
                        Suppress(f, !include, outcome.value.included);
                    }
                }
            }
            if (settled) {
                for (auto& f : features) {
                    if (auto error = ApplyFormulas(f, &changed); !error.empty()) {
                        return CommandResult::Failure("Rules", std::move(error));
                    }
                }
                return result;
            }
        }
        return CommandResult::Failure("Rules", "The rules never agree with each other");
    }

    /// Makes sure that the model follows the rules, whatever the command did.
    CommandResult EnforceRules() {
        if (std::none_of(rules.begin(), rules.end(), [](const auto& rule) { return rule.enabled; })) {
            return CommandResult::Success("Rules");
        }
        bool changed = false;
        auto ruled = RunRules(changed);
        if (!ruled.ok || !changed) {
            return ruled;
        }
        auto result = RebuildWithSuppressed();
        result.notes = std::move(ruled.notes);
        return result;
    }

    [[nodiscard]] std::string ApplyAllFormulas() {
        for (auto& f : features) {
            if (auto error = ApplyFormulas(f); !error.empty()) {
                return error;
            }
        }
        return {};
    }

    /// Takes everything that is derived from other files as it is there now, and all that depends on it.
    [[nodiscard]] std::string TakeAllSources() {
        bool parametersChanged = false;
        for (auto& f : features) {
            if (auto error = f.suppressed ? std::string() : TakeSource(f, &parametersChanged); !error.empty()) {
                return NameOf(f) + ": " + error;
            }
        }
        return parametersChanged ? ApplyAllFormulas() : std::string();
    }

    CommandResult ParametersChanged() {
        bool changed = false;
        for (auto& f : features) {
            if (auto error = ApplyFormulas(f, &changed); !error.empty()) {
                return CommandResult::Failure("Parameters", std::move(error));
            }
        }
        if (auto ruled = RunRules(changed); !ruled.ok) {
            return ruled;
        }
        return changed ? RebuildWithSuppressed() : CommandResult::Success("Parameters");
    }

    /// Calls `visit` with the equation of every sketch curve that has one.
    template <typename Visit>
    void ForEachEquation(const Visit& visit) {
        for (auto& f : features) {
            if (!f.sketch || std::all_of(f.sketch->curves.begin(), f.sketch->curves.end(),
                                         [](const auto& c) { return c.equation.Empty(); })) {
                continue;
            }
            SketchData sketch = *f.sketch;
            for (auto& c : sketch.curves) {
                if (!c.equation.Empty()) {
                    visit(f, c.equation);
                }
            }
            f.sketch = std::make_shared<const SketchData>(std::move(sketch));
        }
    }

    /// Where the formula of a parameter or a sketch dimension is kept, see FormulaLink. Null when there is no such value.
    static std::string* FormulaOf(FeatureNode& f, const std::string& parameter) {
        if (!parameter.starts_with(kDimensionPrefix)) {
            return UnknownParameterError(f.type, parameter).empty() ? &f.formulas[parameter] : nullptr;
        }
        if (!f.sketch || IsDerived(f)) {
            return nullptr;
        }
        auto sketch = std::make_shared<SketchData>(*f.sketch);
        const std::string id = parameter.substr(std::string_view(kDimensionPrefix).size());
        const auto c = std::find_if(sketch->constraints.begin(), sketch->constraints.end(), [&](const auto& each) {
            return std::to_string(each.id) == id && IsDimension(each.kind) && !each.driven;
        });
        if (c == sketch->constraints.end()) {
            return nullptr;
        }
        f.sketch = sketch;
        return &c->formula;
    }

    /// Calls `visit` with every formula of a feature or a sketch dimension.
    template <typename Visit>
    void ForEachFormula(const Visit& visit) {
        for (auto& f : features) {
            for (auto& entry : f.formulas) {
                visit(f, entry.second);
            }
            if (f.space) {
                SpaceSketch sketch = *f.space;
                for (auto& c : sketch.constraints) {
                    if (!c.formula.empty()) {
                        visit(f, c.formula);
                    }
                }
                f.space = std::make_shared<const SpaceSketch>(std::move(sketch));
            }
            if (!f.sketch || std::none_of(f.sketch->constraints.begin(), f.sketch->constraints.end(),
                                          [](const auto& c) { return !c.formula.empty(); })) {
                continue;
            }
            SketchData sketch = *f.sketch;
            for (auto& c : sketch.constraints) {
                if (!c.formula.empty()) {
                    visit(f, c.formula);
                }
            }
            f.sketch = std::make_shared<const SketchData>(std::move(sketch));
        }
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
    if (impl_->unedited) {
        return CommandResult::Failure(name, "Finish editing the feature first", false);
    }
    if (!impl_->onlyRecord.empty() && name != "SetRecord:" + impl_->onlyRecord) {
        return CommandResult::Failure(name, kModelIsElsewhere, false);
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
    DocumentSnapshot before = impl_->Capture();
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
            auto failure = rollback(res.error.empty() ? "Command returned failure" : res.error);
            failure.failedFeatureIds = std::move(res.failedFeatureIds);
            return failure;
        }

        if (auto ruled = impl_->EnforceRules(); !ruled.ok) {
            return rollback(ruled.error);
        } else {
            res.notes = std::move(ruled.notes);
            res.affectedBodyIds.insert(res.affectedBodyIds.end(), ruled.affectedBodyIds.begin(), ruled.affectedBodyIds.end());
        }
        impl_->KeepConfiguration();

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
    impl_->contentId = NextContentId();
    res.lostReferences = impl_->LostReferences(before);
    impl_->undoStack.push_back(std::move(before));
    if (static_cast<int>(impl_->undoStack.size()) > kUndoLimit) {
        impl_->undoStack.erase(impl_->undoStack.begin());
    }
    impl_->redoStack.clear();

    res.commandName = name;
    res.rolledBack = false;
    return res;
}

CommandResult DocumentSession::AddFeature(const FeatureNode& featureInput) {
    const FeatureNode feature = impl_->Prepared(featureInput);
    return ExecuteTransaction("AddFeature:" + feature.id, [&]() { return impl_->Append(feature); });
}

CommandResult DocumentSession::AddFeatures(const std::vector<FeatureNode>& features) {
    return ExecuteTransaction("AddFeatures", [&]() -> CommandResult {
        auto all = CommandResult::Success("AddFeatures");
        for (const auto& feature : features) {
            auto added = impl_->Append(impl_->Prepared(feature));
            if (!added.ok) {
                return added;
            }
            const auto collect = [](auto& to, const auto& from) { to.insert(to.end(), from.begin(), from.end()); };
            collect(all.affectedBodyIds, added.affectedBodyIds);
            collect(all.affectedFeatureIds, added.affectedFeatureIds);
            collect(all.lostReferences, added.lostReferences);
        }
        return all;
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
            const FeatureNode before = *f;
            f->parameters[std::string(paramName)] = value;
            f->formulas.erase(std::string(paramName));
            if (paramName == param::kThickness && MakesSheet(*f)) {
                for (const auto& own : SheetValuesThatFollow(before, *f, SheetRuleFor(*this), impl_->FormulaValues())) {
                    Impl::Take(*f, own);
                }
                impl_->FoldsFollow(before, *f, SheetRuleFor(*this));
            }
            return impl_->RebuildAllBodies();
        });
}

CommandResult DocumentSession::Rebuild() {
    return ExecuteTransaction("Rebuild", [&]() -> CommandResult {
        impl_->checkpoints.Clear(); // Whoever asks for this wants everything made anew.
        return impl_->RebuildAllBodies();
    });
}

CommandResult DocumentSession::UpdateFeature(const FeatureNode& feature, LaterFailures later) {
    return ExecuteTransaction("UpdateFeature:" + feature.id, [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(feature.id);
        if (!f || f->type != feature.type) {
            return CommandResult::Failure("UpdateFeature", "Feature not found: '" + feature.id + "'");
        }
        FeatureNode updated = impl_->Prepared(feature, *f);
        if (auto error = UnknownParameterError(updated); !error.empty()) {
            return CommandResult::Failure("UpdateFeature", std::move(error));
        }
        if (auto error = impl_->ApplyFormulas(updated); !error.empty()) {
            return CommandResult::Failure("UpdateFeature", std::move(error));
        }
        bool parametersChanged = false;
        if (auto error = impl_->TakeSource(updated, &parametersChanged); !error.empty()) {
            return CommandResult::Failure("UpdateFeature", std::move(error));
        }
        const bool otherFaces = updated.targetFaceIds != f->targetFaceIds;
        impl_->Claim(updated.outputBodyId);
        if (updated.name != f->name && !f->name.empty()) {
            for (auto& rule : impl_->rules) {
                rule.text = RenameInQuotes(rule.text, f->name, updated.name);
            }
        }
        if (MakesSheet(updated) && MakesSheet(*f)) {
            impl_->FoldsFollow(*f, updated, SheetRuleFor(*this));
        }
        *f = std::move(updated);
        if (parametersChanged) {
            if (auto error = impl_->ApplyAllFormulas(); !error.empty()) {
                return CommandResult::Failure("UpdateFeature", std::move(error));
            }
        }
        auto result = impl_->RebuildAllBodies(later);
        if (result.ok && !f->error.empty()) {
            return impl_->Failed({f->id});
        }
        if (auto error = WhyFacesStay(*f, impl_->bodies); result.ok && otherFaces && !error.empty()) {
            return CommandResult::Failure("UpdateFeature", std::move(error));
        }
        return result;
    });
}

CommandResult DocumentSession::ReloadComponents(ComponentLibrary& library) {
    std::map<std::string, std::shared_ptr<const ComponentPart>> changed;
    for (const auto& f : impl_->features) {
        if (!f.componentFile.empty() && !f.notLoaded) {
            auto part = library.Load(f.componentFile, f.componentConfiguration);
            if (!f.componentCopy.empty() && !IsUsable(*part)) {
                continue; // The copy is all there is.
            }
            const bool stillMissing = f.component && !IsUsable(*part) && !IsUsable(*f.component) && part->error == f.component->error;
            if (part != f.component && !stillMissing) {
                changed[f.id] = std::move(part);
            }
        }
    }
    if (changed.empty()) {
        return CommandResult::Success("ReloadComponents");
    }
    return ExecuteTransaction("ReloadComponents", [&]() -> CommandResult {
        for (auto& f : impl_->features) {
            if (const auto part = changed.find(f.id); part != changed.end()) {
                f.component = part->second;
                f.componentCopy.clear();
            }
        }
        if (auto error = impl_->TakeAllSources(); !error.empty()) {
            return CommandResult::Failure("ReloadComponents", std::move(error));
        }
        return impl_->RebuildAllBodies(LaterFailures::Keep);
    });
}

CommandResult DocumentSession::SetPartsLoaded(const std::vector<std::string>& featureIds, bool loaded, ComponentLibrary& library) {
    return ExecuteTransaction("SetPartsLoaded", [&]() -> CommandResult {
        const auto* version = impl_->configurations.Find(impl_->configurations.active);
        bool changed = false;
        for (const auto& id : featureIds) {
            FeatureNode* f = impl_->FindFeature(id);
            if (!f || f->type != FeatureType::Component) {
                return CommandResult::Failure("SetPartsLoaded", "Component not found: '" + id + "'");
            }
            if (loaded ? !f->notLoaded : f->suppressed) {
                continue;
            }
            changed = true;
            if (loaded) {
                f->notLoaded = false;
                f->component = library.Load(*f);
                impl_->Suppress(*f, version && version->suppressed.contains(id) && version->suppressed.at(id), {});
            } else {
                f->suppressed = f->notLoaded = true;
                f->component = library.StandIn(*f);
            }
        }
        if (!changed) {
            return CommandResult::Failure("SetPartsLoaded", loaded ? "These parts are loaded already" : "These parts are not loaded");
        }
        auto result = impl_->RebuildAllBodies(LaterFailures::Keep);
        static_cast<void>(impl_->SuppressDependents(result));
        return result;
    });
}

CommandResult DocumentSession::ReplaceComponents(const std::vector<std::string>& featureIds,
                                                 const std::shared_ptr<const ComponentPart>& part) {
    return ExecuteTransaction("ReplaceComponents", [&]() -> CommandResult {
        if (!part || part->shape.IsNull()) {
            return CommandResult::Failure("ReplaceComponents", part ? part->error : "There is no part to use instead");
        }
        for (const auto& id : featureIds) {
            FeatureNode* f = impl_->FindFeature(id);
            if (!f || f->type != FeatureType::Component) {
                return CommandResult::Failure("ReplaceComponents", "Component not found: '" + id + "'");
            }
            // A name that the user gave stays.
            if (f->component && f->name.starts_with(f->component->name + ":")) {
                f->name = part->name + f->name.substr(f->component->name.size());
            }
            f->componentFile = part->file;
            f->componentCopy = part->copy;
            f->componentConfiguration = part->configuration;
            f->component = part;
            if (f->notLoaded) {
                impl_->Suppress(*f, false, {});
            }
        }
        return impl_->RebuildAllBodies(LaterFailures::Keep);
    });
}

CommandResult DocumentSession::PutComponentForBody(std::string_view bodyId, const std::vector<std::string>& movedFeatureIds,
                                                   const FeatureNode& component) {
    return ExecuteTransaction("PutComponentForBody:" + std::string(bodyId), [&]() -> CommandResult {
        if (!impl_->FindBody(bodyId)) {
            return CommandResult::Failure("PutComponentForBody", "Body not found: '" + std::string(bodyId) + "'");
        }
        FeatureNode placed = component;
        if (movedFeatureIds.empty()) {
            placed.toolBodyIds = {std::string(bodyId)};
        } else {
            std::erase_if(impl_->features, [&](const FeatureNode& f) {
                return std::find(movedFeatureIds.begin(), movedFeatureIds.end(), f.id) != movedFeatureIds.end();
            });
            if (auto rebuilt = impl_->RebuildAllBodies(); !rebuilt.ok) {
                return rebuilt;
            }
        }
        return impl_->Append(impl_->Prepared(placed));
    });
}

CommandResult DocumentSession::SetComponentPlaces(const std::vector<ComponentPlace>& places) {
    return ExecuteTransaction("SetComponentPlaces", [&]() -> CommandResult {
        for (const auto& part : places) {
            FeatureNode* f = impl_->FindFeature(part.featureId);
            if (!f || f->type != FeatureType::Component) {
                return CommandResult::Failure("SetComponentPlaces", "Component not found: '" + part.featureId + "'");
            }
            f->plane = part.place;
        }
        return impl_->RebuildAllBodies();
    });
}

kernel::Result<std::shared_ptr<ComponentDrag>> DocumentSession::DragComponent(
    std::string_view bodyId, const kernel::Vec3& grabbed) const {
    using Out = kernel::Result<std::shared_ptr<ComponentDrag>>;
    const FeatureNode* f = impl_->ComponentWith(bodyId);
    if (!f || !IsActive(*f)) {
        return Out::Failure("Only placed parts can be dragged");
    }
    auto model = std::make_shared<AssemblyModel>(Impl::ModelOf(impl_->WithoutFailed(), impl_->bodies));
    model->Solve();
    auto drag = AssemblyModel::Drag(std::move(model), bodyId, grabbed);
    return drag ? Out::Success(std::move(drag)) : Out::Failure(NameOf(*f) + " is grounded");
}

kernel::Result<std::shared_ptr<ConstraintDrive>> DocumentSession::DriveConstraint(
    std::string_view featureId, assembly::DrivenValue what, bool stopAtContact) const {
    using Out = kernel::Result<std::shared_ptr<ConstraintDrive>>;
    const FeatureNode* f = impl_->FindFeature(featureId);
    if (!f || !IsActive(*f)) {
        return Out::Failure("The constraint is not there, or suppressed");
    }
    const auto values = DrivenValuesOf(*f);
    if (std::find(values.begin(), values.end(), what) == values.end()) {
        return Out::Failure(NameOf(*f) + " has no value that can be driven");
    }
    if (!f->error.empty()) {
        return Out::Failure(NameOf(*f) + " is broken: " + f->error);
    }
    auto model = std::make_shared<AssemblyModel>(Impl::ModelOf(impl_->WithoutFailed(), impl_->bodies));
    model->Solve();
    auto drive = AssemblyModel::Drive(std::move(model), *f, what, stopAtContact);
    return drive ? Out::Success(std::move(drive)) : Out::Failure(NameOf(*f) + " cannot move, because its parts are grounded");
}

CommandResult DocumentSession::KeepDriven(const ConstraintDrive& drive) {
    return ExecuteTransaction("KeepDriven", [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(drive.FeatureId());
        if (!f) {
            return CommandResult::Failure("KeepDriven", "Constraint not found: '" + drive.FeatureId() + "'");
        }
        for (const auto& [name, value] : drive.Parameters()) {
            f->parameters[name] = value;
            f->formulas.erase(name);
        }
        for (const auto& part : drive.Places()) {
            if (FeatureNode* component = impl_->FindFeature(part.featureId)) {
                component->plane = part.place;
            }
        }
        return impl_->RebuildAllBodies();
    });
}

CommandResult DocumentSession::SetAssemblyValues(const AssemblyValues& values, std::string_view record, std::string text) {
    return ExecuteTransaction("SetAssemblyValues", [&]() -> CommandResult {
        // The values can come from a file, so they reach nothing but constraints and placed parts.
        const auto find = [&](const std::string& id, FeatureType type) {
            FeatureNode* f = impl_->FindFeature(id);
            return f && f->type == type ? f : nullptr;
        };
        for (const auto& [id, own] : values.values) {
            FeatureNode* f = find(id, FeatureType::Constraint);
            if (!f) {
                continue; // It was deleted.
            }
            for (const auto& [name, value] : own) {
                f->parameters[name] = value.number;
                f->formulas.erase(name);
                if (!value.formula.empty()) {
                    f->formulas[name] = value.formula;
                }
            }
            if (auto error = impl_->ApplyFormulas(*f, nullptr); !error.empty()) {
                return CommandResult::Failure("SetAssemblyValues", std::move(error));
            }
        }
        for (const auto& [id, isSuppressed] : values.suppressed) {
            if (FeatureNode* f = find(id, FeatureType::Constraint); f && f->suppressedWith.empty()) {
                f->suppressed = isSuppressed;
            }
        }
        for (const auto& [id, place] : values.places) {
            if (FeatureNode* f = find(id, FeatureType::Component)) {
                f->plane = place;
            }
        }
        impl_->records.insert_or_assign(std::string(record), std::make_shared<const std::string>(std::move(text)));
        return impl_->RebuildAllBodies();
    });
}

AssemblyState DocumentSession::GetAssemblyState() const {
    AssemblyModel model = Impl::ModelOf(impl_->WithoutFailed(), impl_->bodies);
    model.Solve();
    return model.State();
}

CommandResult DocumentSession::RemoveFeature(std::string_view featureId, bool withDependents) {
    return ExecuteTransaction("RemoveFeature:" + std::string(featureId), [&]() -> CommandResult {
        const auto found = impl_->Locate(featureId);
        if (found == impl_->features.end()) {
            return CommandResult::Failure(
                "RemoveFeature", "Feature not found: '" + std::string(featureId) + "'");
        }
        const std::string name = NameOf(*found);
        impl_->features.erase(found);
        auto result = impl_->RebuildAllBodies(LaterFailures::Keep);
        // Those that were suppressed together with this one need it as well.
        std::vector<std::string> dependents = std::exchange(result.failedFeatureIds, {});
        for (const auto& f : impl_->features) {
            if (f.suppressedWith == featureId) {
                dependents.push_back(f.id);
            }
        }
        if (dependents.empty()) {
            return result;
        }
        if (!withDependents) {
            std::string message = "Other features need " + name + ": ";
            for (std::size_t i = 0; i < dependents.size(); ++i) {
                message += (i == 0 ? "" : ", ") + NameOf(*impl_->FindFeature(dependents[i]));
            }
            auto failure = CommandResult::Failure("RemoveFeature", std::move(message));
            failure.failedFeatureIds = std::move(dependents);
            return failure;
        }
        // They are not part of the rebuilt bodies, so nothing else changes without them.
        std::erase_if(impl_->features, [&](const FeatureNode& f) {
            return std::find(dependents.begin(), dependents.end(), f.id) != dependents.end();
        });
        return result;
    });
}

int DocumentSession::NextFeatureNumber() const {
    return impl_->nextFeatureNum;
}

CommandResult DocumentSession::ReplaceFeature(
    std::string_view featureId, const std::vector<FeatureNode>& replacement) {
    return ExecuteTransaction("ReplaceFeature:" + std::string(featureId), [&]() -> CommandResult {
        const auto fail = [](std::string why) { return CommandResult::Failure("ReplaceFeature", std::move(why)); };
        const auto found = impl_->Locate(featureId);
        if (found == impl_->features.end()) {
            return fail("Feature not found: '" + std::string(featureId) + "'");
        }
        if (!IsActive(*found)) {
            return fail(NameOf(*found) + " is not part of the model right now");
        }
        const std::string bodyId = found->outputBodyId;
        if (bodyId.empty() || replacement.empty()) {
            return fail(NameOf(*found) + " cannot be replaced");
        }
        // The body right after the place where the features change, before and after the change.
        const auto bodyAt = [&](std::size_t count) {
            std::vector<BodyRecord> bodies;
            for (std::size_t i = 0; i < count; ++i) {
                FeatureNode f = impl_->features[i];
                if (IsActive(f)) {
                    impl_->EvaluateFeature(f, bodies);
                }
            }
            const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == bodyId; });
            return body == bodies.end() ? BodyRecord() : std::move(*body);
        };
        const auto place = static_cast<std::size_t>(found - impl_->features.begin());
        const BodyRecord before = bodyAt(place + 1);

        impl_->features.erase(found);
        std::vector<FeatureNode> added;
        for (const auto& feature : replacement) {
            FeatureNode f = impl_->Prepared(feature);
            const auto same = [&](const FeatureNode& other) { return other.id == f.id; };
            if (impl_->FindFeature(f.id) != nullptr || std::any_of(added.begin(), added.end(), same)) {
                return fail("Duplicate feature ID: '" + f.id + "'");
            }
            if (auto error = UnknownParameterError(f); !error.empty()) {
                return fail(std::move(error));
            }
            if (auto error = impl_->ApplyFormulas(f); !error.empty()) {
                return fail(std::move(error));
            }
            ++impl_->nextFeatureNum;
            added.push_back(std::move(f));
        }
        impl_->features.insert(impl_->features.begin() + static_cast<std::ptrdiff_t>(place), added.begin(), added.end());
        const BodyRecord after = bodyAt(place + added.size());
        if (after.id.empty()) {
            return fail("The new features do not make the body '" + bodyId + "'");
        }

        // The faces and edges have new IDs now. Later features go on with the ones at the same places.
        std::map<std::string, std::string> newIds;
        const auto match = [&](const auto& oldRefs, const auto& newRefs) {
            using Ref = typename std::decay_t<decltype(newRefs)>::value_type;
            std::vector<decltype(Ref::info)> infos;
            for (const Ref& ref : newRefs) {
                infos.push_back(ref.info);
            }
            const auto links = MatchByPosition(oldRefs, infos);
            for (std::size_t i = 0; i < links.size(); ++i) {
                if (!links[i].empty()) {
                    newIds[oldRefs[i].id] = newRefs[static_cast<std::size_t>(links[i].front())].id;
                }
            }
        };
        match(before.faces, after.faces);
        match(before.edges, after.edges);
        const auto rename = [&](std::string& id) {
            // A piece of a split face is called like the face, with ".s" and a number.
            const auto base = id.substr(0, id.find(".s"));
            if (const auto it = newIds.find(base); it != newIds.end()) {
                id = it->second + id.substr(base.size());
            }
        };
        for (std::size_t i = place + added.size(); i < impl_->features.size(); ++i) {
            FeatureNode& f = impl_->features[i];
            rename(f.targetFaceId);
            rename(f.toolFaceId);
            std::for_each(f.targetFaceIds.begin(), f.targetFaceIds.end(), rename);
            std::for_each(f.targetEdgeIds.begin(), f.targetEdgeIds.end(), rename);
            std::for_each(f.toolEdgeIds.begin(), f.toolEdgeIds.end(), rename);
            if (f.sketch) {
                SketchData sketch = *f.sketch;
                for (auto& curve : sketch.curves) {
                    rename(curve.sourceEdgeId);
                }
                f.sketch = std::make_shared<const SketchData>(std::move(sketch));
            }
            if (f.space) {
                SpaceSketch sketch = *f.space;
                for (auto& point : sketch.points) {
                    if (point.anchor) {
                        rename(point.anchor->edgeId);
                    }
                }
                f.space = std::make_shared<const SpaceSketch>(std::move(sketch));
            }
        }
        for (auto& group : impl_->boundaryGroups) {
            std::for_each(group.faceIds.begin(), group.faceIds.end(), rename);
        }
        return impl_->RebuildAllBodies();
    });
}

CommandResult DocumentSession::SetSuppressed(std::string_view featureId, bool suppressed) {
    return ExecuteTransaction("SetSuppressed:" + std::string(featureId), [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(featureId);
        if (!f) {
            return CommandResult::Failure(
                "SetSuppressed", "Feature not found: '" + std::string(featureId) + "'");
        }
        if (f->suppressed == suppressed) {
            return CommandResult::Failure(
                "SetSuppressed", NameOf(*f) + (suppressed ? " is already suppressed" : " is not suppressed"));
        }
        f->suppressed = suppressed;
        f->suppressedWith.clear();
        if (!suppressed) {
            for (auto& other : impl_->features) {
                if (other.suppressedWith == featureId) {
                    other.suppressed = false;
                    other.suppressedWith.clear();
                }
            }
            if (auto error = impl_->TakeAllSources(); !error.empty()) {
                return CommandResult::Failure("SetSuppressed", std::move(error));
            }
            return impl_->RebuildAllBodies();
        }
        auto result = impl_->RebuildAllBodies(LaterFailures::Keep);
        for (const auto& id : result.failedFeatureIds) {
            FeatureNode& dependent = *impl_->FindFeature(id);
            dependent.error.clear();
            dependent.suppressed = true;
            dependent.suppressedWith = std::string(featureId);
        }
        result.affectedFeatureIds = std::exchange(result.failedFeatureIds, {});
        result.affectedFeatureIds.insert(result.affectedFeatureIds.begin(), std::string(featureId));
        return result;
    });
}

CommandResult DocumentSession::MoveFeature(
    std::string_view featureId, std::string_view beforeFeatureId) {
    return ExecuteTransaction("MoveFeature:" + std::string(featureId), [&]() -> CommandResult {
        auto& features = impl_->features;
        const auto from = impl_->Locate(featureId);
        if (from == features.end() || (!beforeFeatureId.empty() &&
                                       impl_->Locate(beforeFeatureId) == features.end())) {
            return CommandResult::Failure(
                "MoveFeature", "Feature not found: '" +
                                   std::string(from == features.end() ? featureId : beforeFeatureId) + "'");
        }
        if (featureId == beforeFeatureId) {
            return CommandResult::Failure("MoveFeature", "The feature is already at this place");
        }
        FeatureNode moved = std::move(*from);
        const auto oldPlace = from - features.begin();
        features.erase(from);
        const auto to = beforeFeatureId.empty() ? features.end() : impl_->Locate(beforeFeatureId);
        if (to - features.begin() == oldPlace) {
            return CommandResult::Failure("MoveFeature", "The feature is already at this place");
        }
        // Rolled back features stay together at the end.
        moved.rolledBack = to != features.begin() && std::prev(to)->rolledBack;
        features.insert(to, std::move(moved));
        auto result = impl_->RebuildAllBodies();
        if (!result.ok) {
            result.error = "The feature cannot move there. " + result.error;
        }
        return result;
    });
}

CommandResult DocumentSession::MoveEndOfPart(std::string_view beforeFeatureId) {
    return ExecuteTransaction("MoveEndOfPart", [&]() -> CommandResult {
        const auto end = impl_->Locate(beforeFeatureId);
        if (end == impl_->features.end() && !beforeFeatureId.empty()) {
            return CommandResult::Failure(
                "MoveEndOfPart", "Feature not found: '" + std::string(beforeFeatureId) + "'");
        }
        if (end == impl_->EndOfPart()) {
            return CommandResult::Failure("MoveEndOfPart", "The end of the part is already there");
        }
        for (auto it = impl_->features.begin(); it != impl_->features.end(); ++it) {
            it->rolledBack = it >= end;
        }
        // Rolling forward must always work. What no longer fits is marked instead.
        return impl_->RebuildAllBodies(LaterFailures::Keep);
    });
}

CommandResult DocumentSession::BeginFeatureEdit(std::string_view featureId) {
    const std::string name = "BeginFeatureEdit";
    if (impl_->inTransaction || impl_->unedited) {
        return CommandResult::Failure(name, "Finish the current command first", false);
    }
    if (!impl_->onlyRecord.empty()) {
        return CommandResult::Failure(name, kModelIsElsewhere, false);
    }
    const auto edited = impl_->Locate(featureId);
    if (edited == impl_->features.end()) {
        return CommandResult::Failure(name, "Feature not found: '" + std::string(featureId) + "'", false);
    }
    if (edited->suppressed || edited->rolledBack) {
        return CommandResult::Failure(
            name, NameOf(*edited) + (edited->suppressed ? " is suppressed. Unsuppress it first"
                                                        : " lies after the end of the part. Move the end first"),
            false);
    }
    DocumentSnapshot whole = impl_->Capture();
    // The faces of a form are what its edits start from, so the form itself stays.
    for (auto it = edited->type == FeatureType::Freeform ? std::next(edited) : edited; it != impl_->features.end(); ++it) {
        it->rolledBack = true;
    }
    try {
        auto result = impl_->RebuildAllBodies(LaterFailures::Keep);
        result.commandName = name;
        impl_->unedited = std::move(whole);
        impl_->editedFeatureId = std::string(featureId);
        return result;
    } catch (const std::exception& ex) {
        impl_->Restore(whole);
        return CommandResult::Failure(name, ex.what());
    }
}

void DocumentSession::EndFeatureEdit() {
    if (impl_->unedited) {
        impl_->Restore(*impl_->unedited);
        impl_->unedited.reset();
        impl_->editedFeatureId.clear();
    }
}

std::string DocumentSession::EditedFeatureId() const {
    return impl_->editedFeatureId;
}

kernel::Result<FeaturePreview> DocumentSession::PreviewFeature(const FeatureNode& feature) const {
    using Out = kernel::Result<FeaturePreview>;
    const FeatureNode* current = feature.id.empty() ? nullptr : impl_->FindFeature(feature.id);
    if (current && feature.id != impl_->editedFeatureId) {
        return Out::Failure("Only a new feature or the one being edited has a preview");
    }
    try {
        FeatureNode probe = current ? impl_->Prepared(feature, *current) : impl_->Prepared(feature);
        probe.suppressed = false;
        if (auto error = UnknownParameterError(probe); !error.empty()) {
            return Out::Failure(std::move(error));
        }
        if (auto error = impl_->ApplyFormulas(probe); !error.empty()) {
            return Out::Failure(std::move(error));
        }
        if (probe.type == FeatureType::Constraint) {
            return impl_->PreviewConstraint(probe);
        }
        std::vector<BodyRecord> bodies = impl_->bodies;
        if (current && !current->rolledBack) { // See BeginFeatureEdit
            std::erase_if(bodies, [&](const auto& body) { return body.id == current->outputBodyId; });
        }
        for (auto& body : bodies) {
            if (probe.type == FeatureType::MoldedElement && body.id == probe.targetBodyId && body.molded) {
                body.shape = body.molded->made; // It goes in front of the features that finish the part.
            }
        }
        std::vector<ToolStep> steps;
        const auto result = impl_->EvaluateFeature(probe, bodies, &steps);
        if (!result.ok) {
            return Out::Failure(result.error);
        }
        if (auto error = WhyFacesStay(probe, bodies); !error.empty()) {
            return Out::Failure(std::move(error));
        }
        FeaturePreview preview;
        for (auto& step : steps) {
            preview.changes.push_back({step.op, std::move(step.tool)});
        }
        if (probe.type == FeatureType::JointOrigin) {
            preview.jointOrigin = probe.plane;
        }
        preview.type = probe.type;
        if (IsWorkFeature(probe.type)) {
            preview.place = probe.plane;
        }
        if (probe.type == FeatureType::Sketch3D) {
            preview.lines = kernel::SampleEdges(probe.curves);
        }
        for (const auto& body : bodies) {
            const BodyRecord* before = impl_->FindBody(body.id);
            if (!before || before->shape.Impl() != body.shape.Impl()) {
                preview.bodies.push_back({body.id, body.shape});
            }
        }
        for (const auto& body : impl_->bodies) {
            if (std::none_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == body.id; })) {
                preview.removedBodyIds.push_back(body.id);
            }
        }
        return Out::Success(std::move(preview));
    } catch (const std::exception& ex) {
        return Out::Failure(ex.what());
    }
}

CommandResult DocumentSession::SetSketch(std::string_view featureId, const SketchData& sketch) {
    return ExecuteTransaction("SetSketch:" + std::string(featureId), [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(featureId);
        if (!f || f->type != FeatureType::Sketch) {
            return CommandResult::Failure("SetSketch", "Sketch not found: '" + std::string(featureId) + "'");
        }
        if (IsDerived(*f)) {
            return CommandResult::Failure("SetSketch", NameOf(*f) + " comes from another file. Change it there");
        }
        f->sketch = std::make_shared<const SketchData>(sketch);
        if (auto error = impl_->ApplyFormulas(*f); !error.empty()) {
            return CommandResult::Failure("SetSketch", std::move(error));
        }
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
        if (auto locked = impl_->Locked(name); !locked.empty()) {
            return CommandResult::Failure("SetGlobalParameter", std::move(locked));
        }
        if (!impl_->globalParams.SetExpression(name, expression, &err)) {
            return CommandResult::Failure("SetGlobalParameter", err);
        }
        return impl_->ParametersChanged();
    });
}

CommandResult DocumentSession::SetGlobalParameters(const std::vector<ParameterInput>& parameters) {
    return ChangeParameters({parameters, {}, {}});
}

CommandResult DocumentSession::ChangeParameters(const ParameterChange& change) {
    const auto& parameters = change.parameters;
    return ExecuteTransaction("SetGlobalParameters", [&]() -> CommandResult {
        std::string error;
        for (const auto& p : parameters) {
            if (impl_->globalParams.GetExpression(p.name) == p.expression) {
                continue;
            }
            if (auto locked = impl_->Locked(p.name); !locked.empty()) {
                return CommandResult::Failure("SetGlobalParameters", std::move(locked));
            }
        }
        if (!impl_->globalParams.SetExpressions(parameters, &error)) {
            return CommandResult::Failure("SetGlobalParameters", error);
        }
        for (const auto& [name, text] : change.records) {
            impl_->records.insert_or_assign(name, std::make_shared<const std::string>(text));
        }
        for (const auto& link : change.links) {
            auto* f = impl_->FindFeature(link.featureId);
            if (!f) {
                return CommandResult::Failure("SetGlobalParameters", "Feature not found: '" + link.featureId + "'");
            }
            std::string* formula = impl_->FormulaOf(*f, link.parameter);
            if (!formula) {
                return CommandResult::Failure("SetGlobalParameters", NameOf(*f) + " has no value '" + link.parameter + "'");
            }
            *formula = link.formula;
        }
        auto result = impl_->ParametersChanged();
        for (const auto& link : change.links) {
            auto* f = impl_->FindFeature(link.featureId);
            if (!f || !IsNumber(link.formula)) {
                continue;
            }
            if (link.parameter.starts_with(kDimensionPrefix)) {
                impl_->FormulaOf(*f, link.parameter)->clear();
            } else {
                f->formulas.erase(link.parameter);
            }
        }
        return result;
    });
}

CommandResult DocumentSession::RemoveGlobalParameter(std::string_view name) {
    return ExecuteTransaction("RemoveGlobalParameter:" + std::string(name), [&]() -> CommandResult {
        std::string error;
        if (auto locked = impl_->Locked(name); !locked.empty()) {
            return CommandResult::Failure("RemoveGlobalParameter", std::move(locked));
        }
        if (!impl_->globalParams.Remove(name)) {
            error = "there is no such parameter";
        } else if (impl_->globalParams.EvaluateAll(&error)) {
            error.clear();
            impl_->ForEachFormula([&](const FeatureNode& f, const std::string& formula) {
                if (error.empty() && !(f.sketch ? EvaluateInSketch(*f.sketch, impl_->globalParams, formula) : impl_->globalParams.Evaluate(formula))) {
                    error = NameOf(f) + " uses it";
                }
            });
            impl_->ForEachEquation([&](const FeatureNode& f, const CurveEquation& equation) {
                if (error.empty() && !PlacesOf(equation, impl_->globalParams)) {
                    error = NameOf(f) + " uses it";
                }
            });
        }
        return error.empty() ? CommandResult::Success("RemoveGlobalParameter")
                             : CommandResult::Failure("RemoveGlobalParameter", "'" + std::string(name) +
                                                                                   "' cannot be deleted: " + error);
    });
}

CommandResult DocumentSession::RenameGlobalParameter(std::string_view name, std::string_view newName) {
    return ExecuteTransaction("RenameGlobalParameter:" + std::string(name), [&]() -> CommandResult {
        ParameterTable renamed;
        auto waiting = impl_->globalParams.List();
        if (!impl_->globalParams.GetExpression(name) || impl_->globalParams.GetExpression(newName)) {
            return CommandResult::Failure(
                "RenameGlobalParameter", impl_->globalParams.GetExpression(newName)
                                             ? "There is already a parameter '" + std::string(newName) + "'"
                                             : "Parameter not found: '" + std::string(name) + "'");
        }
        std::string error;
        for (bool progress = true; progress && !waiting.empty();) {
            progress = std::erase_if(waiting, [&](const GlobalParameter& p) {
                return renamed.SetExpression(p.name == name ? newName : std::string_view(p.name),
                                             RenameInFormula(p.expression, name, newName), &error);
            }) > 0;
        }
        if (!waiting.empty()) {
            return CommandResult::Failure("RenameGlobalParameter", error);
        }
        impl_->globalParams = std::move(renamed);
        impl_->RenameInConfigurations(name, newName);
        for (auto& f : impl_->features) {
            if (auto entry = f.derivedParameters.extract(std::string(name))) {
                entry.key() = std::string(newName);
                f.derivedParameters.insert(std::move(entry));
            }
        }
        if (const auto record = impl_->records.find(std::string(kParameterNotesRecord)); record != impl_->records.end()) {
            auto notes = ParseParameterNotes(*record->second);
            if (auto entry = notes.extract(std::string(name))) {
                entry.key() = std::string(newName);
                notes.insert(std::move(entry));
                record->second = std::make_shared<const std::string>(ParameterNotesText(notes));
            }
        }
        if (const auto record = impl_->records.find(std::string(kFormsRecord)); record != impl_->records.end()) {
            auto forms = ParseForms(*record->second);
            for (auto& form : forms) {
                for (auto& item : form.items) {
                    if (item.target == name && item.kind != FormItem::Kind::Property && item.kind != FormItem::Kind::Include) {
                        item.target = newName;
                    }
                    for (auto& setting : item.set) {
                        setting.name = setting.name == name ? std::string(newName) : setting.name;
                        setting.expression = RenameInFormula(setting.expression, name, newName);
                    }
                }
            }
            record->second = std::make_shared<const std::string>(FormsText(forms));
        }
        for (auto& rule : impl_->rules) {
            rule.text = RenameInFormula(rule.text, name, newName);
        }
        for (auto& action : impl_->animation.actions) {
            if (action.kind == AnimationAction::Kind::Parameter && action.target == name) {
                action.target = newName;
            }
        }
        impl_->ForEachFormula([&](const FeatureNode&, std::string& formula) {
            formula = RenameInFormula(formula, name, newName);
        });
        impl_->ForEachEquation([&](const FeatureNode&, CurveEquation& equation) {
            equation.from = RenameInFormula(equation.from, name, newName);
            equation.to = RenameInFormula(equation.to, name, newName);
            if (name != VariableOf(equation)) { // There, the running value hides the parameter.
                equation.first = RenameInFormula(equation.first, name, newName);
                equation.second = RenameInFormula(equation.second, name, newName);
            }
        });
        return impl_->ParametersChanged();
    });
}

ConfigurationTable DocumentSession::Configurations() const {
    return impl_->configurations;
}

CommandResult DocumentSession::SetConfigurations(ConfigurationTable table) {
    return ExecuteTransaction("SetConfigurations", [&]() -> CommandResult {
        if (auto error = impl_->Complete(table); !error.empty()) {
            return CommandResult::Failure("SetConfigurations", std::move(error));
        }
        impl_->configurations = std::move(table);
        return impl_->ApplyConfiguration();
    });
}

CommandResult DocumentSession::ActivateConfiguration(std::string_view name) {
    return ExecuteTransaction("ActivateConfiguration:" + std::string(name), [&]() -> CommandResult {
        const auto* row = impl_->configurations.Find(name);
        if (!row) {
            return CommandResult::Failure("ActivateConfiguration", "There is no configuration '" + std::string(name) + "'");
        }
        impl_->configurations.active = row->name;
        return impl_->ApplyConfiguration();
    });
}

std::vector<DesignRule> DocumentSession::Rules() const {
    return impl_->rules;
}

CommandResult DocumentSession::SetRules(std::vector<DesignRule> rules) {
    return ExecuteTransaction("SetRules", [&]() -> CommandResult {
        std::set<std::string> names;
        for (const auto& rule : rules) {
            if (rule.name.empty() || !names.insert(ToLower(rule.name)).second) {
                return CommandResult::Failure(
                    "SetRules", rule.name.empty() ? "Every rule needs a name" : "Two rules are called '" + rule.name + "'");
            }
        }
        impl_->rules = std::move(rules);
        return CommandResult::Success("SetRules"); // They run at the end of every command.
    });
}

std::string DocumentSession::Record(std::string_view name) const {
    const auto it = impl_->records.find(name);
    return it == impl_->records.end() ? std::string() : *it->second;
}

CommandResult DocumentSession::SetRecord(std::string_view name, std::string text) {
    return ExecuteTransaction("SetRecord:" + std::string(name), [&]() -> CommandResult {
        if (text.empty()) {
            impl_->records.erase(std::string(name));
        } else {
            impl_->records.insert_or_assign(std::string(name), std::make_shared<const std::string>(std::move(text)));
        }
        return CommandResult::Success("SetRecord");
    });
}

void DocumentSession::AllowOnlyRecord(std::string_view name) {
    impl_->onlyRecord = std::string(name);
}

Animation DocumentSession::GetAnimation() const {
    return impl_->animation;
}

CommandResult DocumentSession::SetAnimation(Animation animation) {
    return ExecuteTransaction("SetAnimation", [&]() -> CommandResult {
        for (const auto& action : animation.actions) {
            if (auto error = CheckAction(action); !error.empty()) {
                return CommandResult::Failure("SetAnimation", std::move(error));
            }
        }
        impl_->animation = std::move(animation);
        return CommandResult::Success("SetAnimation");
    });
}

kernel::Result<double> DocumentSession::EvaluateFormula(std::string_view formula) const {
    return impl_->globalParams.Evaluate(formula);
}

kernel::Result<std::vector<kernel::Vec2>> DocumentSession::EvaluateCurve(const CurveEquation& equation) const {
    return PlacesOf(equation, impl_->globalParams);
}

void DocumentSession::SetPartLoader(PartLoader loader) {
    impl_->loadPart = std::move(loader);
}

void DocumentSession::SetSketchSolver(SketchSolveFunction solver, SpaceSolveFunction spaceSolver) {
    impl_->solveSketch = std::move(solver);
    impl_->solveSpace = std::move(spaceSolver);
    impl_->checkpoints.Clear();
}

CommandResult DocumentSession::BindFeatureParameter(
    std::string_view featureId,
    std::string_view paramName,
    std::string_view formula) {
    auto feature = GetFeature(featureId);
    if (!feature) {
        return CommandResult::Failure(
            "BindFeatureParameter", "Feature not found: '" + std::string(featureId) + "'", false);
    }
    feature->formulas[std::string(paramName)] = std::string(formula);
    return UpdateFeature(*feature);
}

std::optional<double> DocumentSession::GetGlobalParameterValue(std::string_view name) const {
    return impl_->globalParams.GetValue(name);
}

std::vector<GlobalParameter> DocumentSession::ListGlobalParameters() const {
    return impl_->globalParams.List();
}

bool DocumentSession::CanUndo() const {
    return !impl_->unedited && !impl_->undoStack.empty() && impl_->doc->GetAvailableUndos() > 0;
}

bool DocumentSession::CanRedo() const {
    return !impl_->unedited && !impl_->redoStack.empty() && impl_->doc->GetAvailableRedos() > 0;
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
    const DocumentSnapshot& whole = impl_->unedited ? *impl_->unedited : *impl_;
    DocumentState state;
    state.features = whole.features;
    for (const auto& p : whole.globalParams.List()) {
        state.parameterExpressions[p.name] = p.expression;
    }
    state.boundaryGroups = whole.boundaryGroups;
    state.configurations = whole.configurations;
    state.rules = whole.rules;
    for (const auto& [name, text] : whole.records) {
        state.records.emplace(name, *text);
    }
    state.animation = whole.animation;
    state.nextFeatureNum = whole.nextFeatureNum;
    state.nextBodyNum = whole.nextBodyNum;
    // The size of a component is up to its own file, which may change.
    for (const auto& b : whole.bodies) {
        if (ComponentOfBody(whole.features, b.id).component) {
            continue;
        }
        if (b.stored && b.stored->of == b.shape.Impl()) {
            state.bodyVolumes[b.id] = b.stored->volume;
        } else if (const auto volume = kernel::KernelAdapter::ComputeVolume(b.shape)) {
            state.bodyVolumes[b.id] = volume.value;
        }
    }
    if (FinishedBodies finished{whole.features, whole.bodies}; CanKeepBodies(finished)) {
        state.finished = std::make_shared<const FinishedBodies>(std::move(finished));
    }
    return state;
}

CommandResult DocumentSession::LoadState(const DocumentState& state) {
    const std::string name = "Open";
    if (impl_->inTransaction) {
        return CommandResult::Failure(name, "Cannot open a document during a command", false);
    }
    auto loaded = std::make_unique<Impl>();
    loaded->solveSketch = impl_->solveSketch;
    loaded->loadPart = impl_->loadPart;
    loaded->solveSpace = impl_->solveSpace;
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
        loaded->boundaryGroups = state.boundaryGroups;
        loaded->rules = state.rules;
        for (const auto& [key, content] : state.records) {
            loaded->records.emplace(key, std::make_shared<const std::string>(content));
        }
        for (const auto& action : state.animation.actions) {
            if (CheckAction(action).empty()) { // The model is worth more than a wrong animation.
                loaded->animation.actions.push_back(action);
            }
        }
        loaded->configurations = state.configurations;
        if (auto problem = CheckConfigurationNames(loaded->configurations); !problem.empty()) {
            return CommandResult::Failure(name, std::move(problem), false);
        }
        loaded->nextFeatureNum = state.nextFeatureNum;
        loaded->nextBodyNum = state.nextBodyNum;
        // A part file may be missing, or no longer have the face that a constraint needs. The assembly
        // opens all the same and marks what does not work.
        const bool isAssembly = std::any_of(loaded->features.begin(), loaded->features.end(),
                                            [](const auto& f) { return !f.componentFile.empty(); });
        if (isAssembly) {
            // A dimension that no longer fits to a changed file is no reason to keep the document closed.
            static_cast<void>(loaded->TakeAllSources());
        }
        if (state.finished && SameFeatures(state.finished->features, state.features)) {
            loaded->bodies = state.finished->bodies;
            result = CommandResult::Success(name);
            for (const auto& f : loaded->features) {
                if (IsActive(f)) {
                    result.affectedFeatureIds.push_back(f.id);
                }
            }
            for (const auto& b : loaded->bodies) {
                result.affectedBodyIds.push_back(b.id);
            }
        } else {
            result = loaded->RebuildAllBodies(isAssembly ? LaterFailures::Keep : LaterFailures::Refuse);
            if (std::any_of(loaded->features.begin(), loaded->features.end(), [](const auto& f) { return f.notLoaded; })) {
                static_cast<void>(loaded->SuppressDependents(result));
            }
        }
        std::string validationError;
        if (result.ok && !loaded->ValidateAllBodies(validationError)) {
            result = CommandResult::Failure(name, validationError, false);
        }
        if (!result.ok) {
            return CommandResult::Failure(name, result.error, false);
        }
        loaded->KeepConfiguration();
        loaded->doc->OpenCommand();
        loaded->SyncToOcaf();
        loaded->doc->CommitCommand();
        loaded->doc->ClearUndos();
    } catch (const std::exception& ex) {
        return CommandResult::Failure(name, std::string("Cannot rebuild the document: ") + ex.what(), false);
    }
    loaded->contentId = NextContentId();
    impl_ = std::move(loaded);
    result.commandName = name;
    return result;
}

std::unique_ptr<ICommandSession> DocumentSession::Copy() const {
    auto copy = std::make_unique<DocumentSession>();
    copy->impl_->Restore(impl_->unedited ? *impl_->unedited : impl_->Capture());
    copy->impl_->solveSketch = impl_->solveSketch;
    copy->impl_->loadPart = impl_->loadPart;
    copy->impl_->solveSpace = impl_->solveSpace;
    copy->impl_->checkpoints = impl_->checkpoints;
    return copy;
}

CommandResult DocumentSession::Adopt(std::string_view commandName, const ICommandSession& changed) {
    const auto* other = dynamic_cast<const DocumentSession*>(&changed);
    if (!other || other == this || other->impl_->unedited) {
        return CommandResult::Failure(std::string(commandName), "These changes cannot be taken over", false);
    }
    return ExecuteTransaction(commandName, [&]() {
        impl_->Restore(other->impl_->Capture());
        std::vector<std::string> ids;
        for (const auto& body : impl_->bodies) {
            ids.push_back(body.id);
        }
        return CommandResult::Success(std::string(commandName), std::move(ids));
    });
}

void DocumentSession::Reset() {
    auto solver = std::move(impl_->solveSketch);
    auto spaceSolver = std::move(impl_->solveSpace);
    auto loader = std::move(impl_->loadPart);
    impl_ = std::make_unique<Impl>();
    impl_->loadPart = std::move(loader);
    impl_->solveSketch = std::move(solver);
    impl_->solveSpace = std::move(spaceSolver);
    impl_->contentId = NextContentId();
}

struct DocumentSession::SetAside final : SetAsideDocument {
    std::unique_ptr<Impl> impl;
};

std::unique_ptr<SetAsideDocument> DocumentSession::Exchange(std::unique_ptr<SetAsideDocument> next) {
    auto aside = std::make_unique<SetAside>();
    auto* wanted = dynamic_cast<SetAside*>(next.get());
    aside->impl = std::move(impl_);
    if (wanted && wanted->impl) {
        impl_ = std::move(wanted->impl);
    } else {
        impl_ = std::make_unique<Impl>();
        impl_->contentId = NextContentId();
    }
    impl_->loadPart = aside->impl->loadPart;
    impl_->solveSketch = aside->impl->solveSketch;
    impl_->solveSpace = aside->impl->solveSpace;
    return aside;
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
        if (!b.measured.of || b.measured.of != b.shape.Impl()) {
            const auto vol = kernel::KernelAdapter::ComputeVolume(b.shape);
            const auto bb = kernel::KernelAdapter::ComputeBoundingBox(b.shape);
            b.measured = {b.shape.Impl(), vol ? vol.value : 0.0, bb ? bb.value : kernel::BoundingBox{}};
        }
        s.volume = b.measured.volume;
        s.bounds = b.measured.bounds;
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
            return kernel::Result<kernel::Plane3>::Success(PlacePlaneOf(f.info));
        }
    }
    return kernel::Result<kernel::Plane3>::Failure(
        "GetFacePlane: face ID not found: '" + std::string(faceId) + "'");
}

bool DocumentSession::AssignBoundaryGroup(
    std::string_view groupName,
    std::string_view bodyId,
    const std::vector<std::string>& faceIds) {
    if (groupName.empty() || bodyId.empty() || impl_->unedited) {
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
