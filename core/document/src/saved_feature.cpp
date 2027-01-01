#include "spark3d/document/saved_feature.hpp"

#include "parameter_sheet_text.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/datums.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

using json = nlohmann::json;
using kernel::Plane3;
using kernel::Vec2;
using kernel::Vec3;

constexpr const char* kPlaceCommand = "InsertFeature";

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Minus(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double Distance(const Vec3& a, const Vec3& b) { return std::sqrt(Dot(Minus(a, b), Minus(a, b))); }
Vec3 CrossOf(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

/// Seen from the origin of the plane along its axes.
Vec2 On(const Plane3& plane, const Vec3& point) {
    const Vec3 way = Minus(point, plane.origin);
    return {Dot(way, plane.xDir), Dot(way, CrossOf(plane.normal, plane.xDir))};
}

const std::string& NameOf(const FeatureNode& f) { return f.name.empty() ? f.id : f.name; }

const FeatureNode* Find(const std::vector<FeatureNode>& features, std::string_view id) {
    const auto it = std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.id == id; });
    return it == features.end() ? nullptr : &*it;
}

/// Bodies that the feature works on.
std::vector<std::string> BodiesOf(const FeatureNode& f) {
    std::vector<std::string> out{f.targetBodyId, f.toolBodyId};
    out.insert(out.end(), f.toolBodyIds.begin(), f.toolBodyIds.end());
    std::erase(out, std::string());
    return out;
}

std::vector<std::string> ReferencesOf(const FeatureNode& f) {
    std::vector<std::string> out = f.referenceFeatureIds;
    out.push_back(f.referenceFeatureId);
    std::erase(out, std::string());
    return out;
}

/// The feature that made the body, unless `f` is a body that other features only change.
const FeatureNode* MakerOf(const std::vector<FeatureNode>& features, const std::string& body) {
    const auto it = std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.outputBodyId == body && f.targetBodyId != body; });
    return it == features.end() ? nullptr : &*it;
}

/// The middle of what the sketch shows.
Vec2 MiddleOf(const SketchData& sketch) {
    std::optional<Vec2> low;
    Vec2 high{};
    const auto take = [&](double u, double v) {
        if (!low) {
            low = Vec2{u, v};
            high = {u, v};
        }
        low = Vec2{std::min(low->u, u), std::min(low->v, v)};
        high = {std::max(high.u, u), std::max(high.v, v)};
    };
    for (const auto& curve : sketch.curves) {
        if (curve.construction || curve.centerline) {
            continue;
        }
        for (const int id : curve.points) {
            const auto point = std::find_if(sketch.points.begin(), sketch.points.end(), [&](const auto& p) { return p.id == id; });
            if (point == sketch.points.end()) {
                continue;
            }
            const double r = curve.kind == kernel::SketchCurveKind::Circle ? curve.radius : 0.0;
            take(point->at.u - r, point->at.v - r);
            take(point->at.u + r, point->at.v + r);
        }
    }
    if (!low) {
        for (const auto& point : sketch.points) {
            take(point.at.u, point.at.v);
        }
    }
    return low ? Vec2{(low->u + high.u) / 2.0, (low->v + high.v) / 2.0} : Vec2{};
}

/// Why this feature cannot be moved to another part, or nothing.
std::string ProblemOf(const FeatureNode& f) {
    if (!f.componentFile.empty() || f.space || f.cage || f.importedBrep || f.harness || f.type == FeatureType::Sketch3D) {
        return NameOf(f) + " cannot be kept as a saved feature";
    }
    const bool hangsOnNothing = f.referenceFeatureId.empty() && f.toolFaceId.empty() && f.targetFaceId.empty() && f.targetEdgeIds.empty() &&
                                f.toolEdgeIds.empty() && f.targetFaceIds.empty();
    if (f.type != FeatureType::Sketch && hangsOnNothing && (f.parameters.contains(param::kPlane) || f.parameters.contains(param::kAxis))) {
        return NameOf(f) + " uses a plane or axis of the origin, which is somewhere else in another part";
    }
    return {};
}

/// Copies the features one after the other into another part, and finds there what each one hangs on.
class Placer {
public:
    Placer(ICommandSession& to, ICommandSession& from, const FeatureTarget& target)
        : to_(to),
          from_(from),
          target_(target),
          features_(from.ListFeatures()) {}

    std::string Run(const SavedFeature& saved, const std::vector<ParameterInput>& values) {
        if (auto problem = Aim(saved); !problem.empty()) {
            return problem;
        }
        if (auto problem = TakeParameters(saved); !problem.empty()) {
            return problem;
        }
        for (const auto& id : saved.featureIds) {
            const auto* f = Find(features_, id);
            if (f->suppressed) {
                continue;
            }
            // The part as it was before this feature shows what it hung on.
            if (const auto shown = from_.BeginFeatureEdit(id); !shown.ok) {
                return shown.error;
            }
            const std::string problem = Copy(*f);
            from_.EndFeatureEdit();
            if (!problem.empty()) {
                return NameOf(*f) + ": " + problem;
            }
        }
        // Only now, because the places above are those of the saved sizes.
        std::vector<ParameterInput> wanted;
        for (const auto& value : values) {
            const auto name = names_.find(value.name);
            if (name == names_.end()) {
                return "The saved feature has no size '" + value.name + "'";
            }
            wanted.push_back({name->second, value.expression});
        }
        if (!wanted.empty()) {
            if (const auto set = to_.SetGlobalParameters(wanted); !set.ok) {
                return set.error;
            }
        }
        auto notes = ReadBrowserNotes(to_);
        AddFolder(notes, saved.name, made_);
        const auto noted = StoreBrowserNotes(to_, notes);
        return noted.ok ? std::string() : noted.error;
    }

private:
    /// Finds the motion from the saved place to the new one.
    std::string Aim(const SavedFeature& saved) {
        if (saved.featureIds.empty()) {
            return "The file has no saved feature";
        }
        for (const auto& id : saved.featureIds) {
            const auto* f = Find(features_, id);
            if (!f) {
                return "The saved feature is damaged";
            }
            if (auto problem = ProblemOf(*f); !problem.empty()) {
                return problem;
            }
        }
        const auto* first = Find(features_, saved.featureIds.front());
        if (first->type != FeatureType::Sketch || !first->sketch) {
            return "The saved feature does not begin with a sketch";
        }
        firstPlane_ = first->plane;
        FeatureNode probe;
        PutOnTarget(probe);
        const auto base = to_.PlaneForSketch(probe);
        if (!base) {
            return base.error;
        }
        const double angle = target_.angleDegrees * std::numbers::pi / 180.0;
        const auto& p = base.value;
        const Vec3 y = CrossOf(p.normal, p.xDir);
        const auto along = [&](double u, double v) {
            return Vec3{u * p.xDir.x + v * y.x, u * p.xDir.y + v * y.y, u * p.xDir.z + v * y.z};
        };
        Plane3 goal = p;
        goal.xDir = along(std::cos(angle), std::sin(angle));
        const Vec2 at = On(p, target_.at);
        const Vec2 middle = MiddleOf(*first->sketch);
        const Vec3 way = along(at.u - (std::cos(angle) * middle.u - std::sin(angle) * middle.v),
                               at.v - (std::sin(angle) * middle.u + std::cos(angle) * middle.v));
        goal.origin = {p.origin.x + way.x, p.origin.y + way.y, p.origin.z + way.z};
        motion_ = MotionBetween(first->plane, goal);
        return {};
    }

    void PutOnTarget(FeatureNode& sketch) const {
        if (!target_.faceId.empty()) {
            sketch.targetBodyId = target_.bodyId;
            sketch.targetFaceId = target_.faceId;
        } else {
            PlaceOnDatum(sketch, to_, target_.planeId);
        }
    }

    [[nodiscard]] Vec3 Moved(const Vec3& point) const { return PointIn(motion_, point); }
    [[nodiscard]] Vec3 Turned(const Vec3& way) const { return Minus(PointIn(motion_, way), PointIn(motion_, {})); }

    /// Takes over the parameters that the features use, and those that these are made of.
    std::string TakeParameters(const SavedFeature& saved) {
        const auto all = from_.ListGlobalParameters();
        const auto names = ParametersOf(from_, saved.featureIds);
        const std::set<std::string> used(names.begin(), names.end());
        std::set<std::string> taken;
        for (const auto& p : to_.ListGlobalParameters()) {
            taken.insert(ToLower(p.name));
        }
        for (const auto& p : all) {
            taken.insert(ToLower(p.name)); // So that a new name is never one that is still to come.
        }
        const auto here = to_.ListGlobalParameters();
        for (const auto& p : all) {
            if (!used.contains(p.name)) {
                continue;
            }
            std::string name = p.name;
            const bool isTaken = std::any_of(here.begin(), here.end(), [&](const auto& other) { return ToLower(other.name) == ToLower(p.name); });
            for (int number = 2; isTaken && taken.contains(ToLower(name)); ++number) {
                name = p.name + "_" + std::to_string(number);
            }
            taken.insert(ToLower(name));
            names_[p.name] = name;
        }
        std::vector<ParameterInput> added;
        for (const auto& p : all) {
            if (used.contains(p.name)) {
                added.push_back({names_.at(p.name), Renamed(p.expression)});
            }
        }
        if (added.empty()) {
            return {};
        }
        const auto set = to_.SetGlobalParameters(added);
        return set.ok ? std::string() : set.error;
    }

    [[nodiscard]] std::string Renamed(std::string formula) const {
        for (const auto& [from, to] : names_) {
            if (from != to) {
                formula = RenameInFormula(formula, from, to);
            }
        }
        return formula;
    }

    /// The body in the new part. Empty when there is none.
    [[nodiscard]] std::string BodyFor(const std::string& body) const {
        const auto own = bodies_.find(body);
        return own == bodies_.end() ? target_.bodyId : own->second;
    }

    /// "body_1/face/feat_3/2" with the IDs of the new part.
    [[nodiscard]] std::string Translated(const std::string& id, const std::string& body, const std::string& newBody) const {
        std::string out = newBody + id.substr(std::min(body.size(), id.size()));
        for (const auto& [from, to] : ids_) {
            if (const auto at = out.find("/" + from + "/"); at != std::string::npos) {
                return out.replace(at + 1, from.size(), to);
            }
        }
        return out;
    }

    std::string TakeFace(std::string& id, const std::string& body) {
        if (id.empty()) {
            return {};
        }
        const auto faces = from_.ListFaces(body);
        const auto old = std::find_if(faces.begin(), faces.end(), [&](const auto& face) { return face.id == id; });
        if (old == faces.end()) {
            return "it needs a face that is gone in the file";
        }
        const std::string newBody = BodyFor(body);
        const Vec3 middle = Moved(old->info.centroid);
        const Vec3 normal = Turned(old->info.normal);
        const bool isFlat = old->info.surfaceType == kernel::FaceSurfaceType::Plane;
        const std::string likely = Translated(id, body, newBody);
        const FaceRef* best = nullptr;
        double bestDistance = 0.0;
        const auto candidates = to_.ListFaces(newBody);
        for (const auto& face : candidates) {
            const double distance = Distance(face.info.centroid, middle);
            const bool isSame = face.info.surfaceType == old->info.surfaceType && distance < kNear;
            const bool isLevel = isFlat && face.info.surfaceType == kernel::FaceSurfaceType::Plane && Dot(face.info.normal, normal) > 1.0 - 1.0e-6 &&
                                 std::abs(Dot(Minus(face.info.centroid, middle), normal)) < kNear;
            if (!isSame && !isLevel) {
                continue;
            }
            // The face that the user chose comes first, then the one with the same history, then the nearest.
            const double score = face.id == target_.faceId ? -2.0 : face.id == likely ? -1.0 : distance;
            if (!best || score < bestDistance) {
                best = &face;
                bestDistance = score;
            }
        }
        if (!best) {
            return "it needs a face that this part does not have";
        }
        id = best->id;
        return {};
    }

    std::string TakeEdge(std::string& id, const std::string& body) {
        const auto edges = from_.ListEdges(body);
        const auto old = std::find_if(edges.begin(), edges.end(), [&](const auto& edge) { return edge.id == id; });
        if (old == edges.end()) {
            return "it needs an edge that is gone in the file";
        }
        const std::string newBody = BodyFor(body);
        const Vec3 middle = Moved(old->info.midpoint);
        const std::string likely = Translated(id, body, newBody);
        const auto candidates = to_.ListEdges(newBody);
        const auto fits = [&](const EdgeRef& edge) {
            return edge.info.curveType == old->info.curveType && std::abs(edge.info.length - old->info.length) < kNear &&
                   // A closed edge can begin anywhere.
                   (edge.info.closed && old->info.closed && edge.info.curveType == kernel::EdgeCurveType::Circle
                        ? Distance(edge.info.center, Moved(old->info.center)) < kNear
                        : Distance(edge.info.midpoint, middle) < kNear);
        };
        auto best = std::find_if(candidates.begin(), candidates.end(), [&](const auto& edge) { return edge.id == likely && fits(edge); });
        if (best == candidates.end()) {
            best = std::find_if(candidates.begin(), candidates.end(), fits);
        }
        if (best == candidates.end()) {
            return "it needs an edge that this part does not have";
        }
        id = best->id;
        return {};
    }

    std::string PlaceSketch(const FeatureNode& old, FeatureNode& f) {
        for (const char* name : {param::kPlaceU, param::kPlaceV, param::kPlaceDeg}) {
            f.parameters.erase(name);
            f.formulas.erase(name);
        }
        const bool isLevel = Dot(old.plane.normal, firstPlane_.normal) > 1.0 - 1.0e-9 &&
                             std::abs(Dot(Minus(old.plane.origin, firstPlane_.origin), firstPlane_.normal)) < kNear;
        const bool hangsOnOwn = (!f.referenceFeatureId.empty()) || bodies_.contains(old.targetBodyId);
        if (isLevel) {
            f.targetBodyId.clear();
            f.targetFaceId.clear();
            f.referenceFeatureId.clear();
            f.parameters.clear();
            f.formulas.clear();
            PutOnTarget(f);
        } else if (!hangsOnOwn) {
            // It lay on a plane of the old part. The new one keeps the same distance to the first sketch.
            f.targetBodyId.clear();
            f.targetFaceId.clear();
            f.parameters = {{param::kPlane, static_cast<double>(StandardPlane::Free)}};
            f.formulas.clear();
        }
        const Plane3 wanted{Moved(old.plane.origin), Turned(old.plane.normal), Turned(old.plane.xDir)};
        f.plane = wanted;
        const auto base = to_.PlaneForSketch(f);
        if (!base) {
            return base.error;
        }
        const Vec2 at = On(base.value, wanted.origin);
        const Vec2 turn = On({{}, base.value.normal, base.value.xDir}, wanted.xDir);
        const double angle = std::atan2(turn.v, turn.u) * 180.0 / std::numbers::pi;
        const auto set = [&](const char* name, double value) {
            if (std::abs(value) > 1.0e-9) {
                f.parameters[name] = value;
            }
        };
        set(param::kPlaceU, at.u);
        set(param::kPlaceV, at.v);
        set(param::kPlaceDeg, angle);

        auto sketch = std::make_shared<SketchData>(*f.sketch);
        for (auto& c : sketch->constraints) {
            c.formula = Renamed(c.formula);
        }
        for (auto& p : sketch->points) {
            p.source.clear();
        }
        for (auto& c : sketch->curves) {
            c.sourceBodyId.clear(); // An edge that was projected is a line of its own now.
            c.sourceEdgeId.clear();
            for (auto* text : {&c.equation.first, &c.equation.second, &c.equation.from, &c.equation.to}) {
                *text = Renamed(*text);
            }
        }
        f.sketch = std::move(sketch);
        return {};
    }

    /// The name with the next free number.
    [[nodiscard]] std::string FreeName(const std::string& name) const {
        const auto features = to_.ListFeatures();
        const auto isFree = [&](const std::string& wanted) {
            return std::none_of(features.begin(), features.end(), [&](const auto& f) { return f.name == wanted; });
        };
        if (isFree(name)) {
            return name;
        }
        const std::string stem = name.substr(0, name.find_last_not_of("0123456789") + 1);
        for (int number = 1;; ++number) {
            if (auto wanted = stem + std::to_string(number); isFree(wanted)) {
                return wanted;
            }
        }
    }

    std::string Copy(const FeatureNode& old) {
        FeatureNode f = old;
        f.id.clear();
        f.outputBodyId.clear();
        f.suppressedWith.clear();
        f.error.clear();
        f.name = FreeName(old.name);
        const auto isOwn = [&](const std::string& body) { return bodies_.contains(body); };
        for (const auto& body : BodiesOf(old)) {
            if (isOwn(body)) {
                continue;
            }
            if (!oldTarget_.empty() && oldTarget_ != body) {
                return "it works on two bodies of the old part";
            }
            oldTarget_ = body;
            if (target_.bodyId.empty() && old.type != FeatureType::Sketch) {
                return "it changes a body, so choose a face of one";
            }
        }
        for (auto* id : {&f.referenceFeatureId}) {
            if (const auto now = ids_.find(*id); now != ids_.end()) {
                *id = now->second;
            }
        }
        for (auto& id : f.referenceFeatureIds) {
            if (const auto now = ids_.find(id); now != ids_.end()) {
                id = now->second;
            }
        }
        const bool isSketch = old.type == FeatureType::Sketch;
        if (!isSketch || isOwn(old.targetBodyId)) {
            if (auto problem = TakeFace(f.targetFaceId, old.targetBodyId); !problem.empty()) {
                return problem;
            }
        }
        for (auto& id : f.targetFaceIds) {
            // Most are of the target, but some commands name faces of other bodies.
            if (auto problem = TakeFace(id, id.substr(0, id.find('/'))); !problem.empty()) {
                return problem;
            }
        }
        if (auto problem = TakeFace(f.toolFaceId, old.toolBodyId); !problem.empty()) {
            return problem;
        }
        for (auto* edges : {&f.targetEdgeIds, &f.toolEdgeIds}) {
            for (auto& id : *edges) {
                if (auto problem = TakeEdge(id, id.substr(0, id.find('/'))); !problem.empty()) {
                    return problem;
                }
            }
        }
        for (auto* body : {&f.targetBodyId, &f.toolBodyId}) {
            if (!body->empty()) {
                *body = BodyFor(*body);
            }
        }
        for (auto& body : f.toolBodyIds) {
            body = BodyFor(body);
        }
        for (auto& [parameter, formula] : f.formulas) {
            formula = Renamed(formula);
        }
        f.origin = Moved(old.origin);
        f.direction = Turned(old.direction);
        if (isSketch) {
            if (auto problem = PlaceSketch(old, f); !problem.empty()) {
                return problem;
            }
        } else {
            f.plane = {Moved(old.plane.origin), Turned(old.plane.normal), Turned(old.plane.xDir)};
        }
        const auto added = to_.AddFeature(f);
        if (!added.ok) {
            return added.error;
        }
        const auto made = to_.ListFeatures().back();
        ids_[old.id] = made.id;
        made_.push_back(made.id);
        if (!old.outputBodyId.empty() && old.outputBodyId != old.targetBodyId) {
            bodies_[old.outputBodyId] = made.outputBodyId;
        }
        return {};
    }

    static constexpr double kNear = 1.0e-4;

    ICommandSession& to_;
    ICommandSession& from_;
    const FeatureTarget& target_;
    std::vector<FeatureNode> features_;
    Plane3 firstPlane_{};
    Plane3 motion_{};
    std::string oldTarget_;
    std::map<std::string, std::string> names_;  // Of parameters
    std::map<std::string, std::string> ids_;    // Of features
    std::map<std::string, std::string> bodies_; // That the features make themselves
    std::vector<std::string> made_;
};

} // namespace

SavedFeature ReadSavedFeature(const DocumentState& state) {
    const auto record = state.records.find(std::string(kSavedFeatureRecord));
    if (record == state.records.end()) {
        return {};
    }
    try {
        const json j = json::parse(record->second);
        return {j.at("name").get<std::string>(), j.at("features").get<std::vector<std::string>>(),
                j.value("asked", std::vector<std::string>())};
    } catch (const json::exception&) {
        return {};
    }
}

std::vector<std::string> ParametersOf(const ICommandSession& session, const std::vector<std::string>& featureIds) {
    const auto all = session.ListGlobalParameters();
    std::vector<std::string> formulas;
    for (const auto& id : featureIds) {
        const auto f = session.GetFeature(id);
        if (!f) {
            continue;
        }
        for (const auto& [parameter, formula] : f->formulas) {
            formulas.push_back(formula);
        }
        if (f->sketch) {
            for (const auto& c : f->sketch->constraints) {
                formulas.push_back(c.formula);
            }
            for (const auto& c : f->sketch->curves) {
                formulas.insert(formulas.end(), {c.equation.first, c.equation.second, c.equation.from, c.equation.to});
            }
        }
    }
    std::set<std::string> used;
    for (std::size_t i = 0; i < formulas.size(); ++i) {
        for (const auto& p : all) {
            if (!used.contains(p.name) && RenameInFormula(formulas[i], p.name, "?") != formulas[i]) {
                used.insert(p.name);
                formulas.push_back(p.expression);
            }
        }
    }
    std::vector<std::string> out;
    for (const auto& p : all) {
        if (used.contains(p.name)) {
            out.push_back(p.name);
        }
    }
    return out;
}

kernel::Result<std::vector<std::string>> FeaturesToSave(const ICommandSession& session, const std::vector<std::string>& chosen) {
    using Out = kernel::Result<std::vector<std::string>>;
    const auto features = session.ListFeatures();
    std::set<std::string> ids(chosen.begin(), chosen.end());
    for (bool grows = true; grows;) {
        grows = false;
        for (const auto& f : features) {
            if (!ids.contains(f.id)) {
                continue;
            }
            for (const auto& id : ReferencesOf(f)) {
                grows = ids.insert(id).second || grows;
            }
        }
    }
    std::vector<std::string> out;
    std::string base;
    std::set<std::string> own;
    for (const auto& f : features) {
        if (!ids.contains(f.id)) {
            continue;
        }
        if (auto problem = ProblemOf(f); !problem.empty()) {
            return Out::Failure(problem);
        }
        for (const auto& body : BodiesOf(f)) {
            const auto* maker = MakerOf(features, body);
            if (own.contains(body) || (maker && ids.contains(maker->id))) {
                continue;
            }
            if (!base.empty() && base != body) {
                return Out::Failure("These features work on two bodies. Choose features of one body");
            }
            base = body;
        }
        own.insert(f.outputBodyId != f.targetBodyId ? f.outputBodyId : std::string());
        out.push_back(f.id);
    }
    if (out.empty()) {
        return Out::Failure("Choose the features first");
    }
    const auto* first = Find(features, out.front());
    if (first->type != FeatureType::Sketch) {
        return Out::Failure(NameOf(*first) + " has no sketch that says where it is. Choose features that begin with a sketch");
    }
    return Out::Success(std::move(out));
}

kernel::Result<DocumentState> SaveFeature(const ICommandSession& session, const SavedFeature& saved, const std::vector<NamedSize>& sizes) {
    using Out = kernel::Result<DocumentState>;
    if (Trimmed(saved.name).empty()) {
        return Out::Failure("The saved feature needs a name");
    }
    const auto complete = FeaturesToSave(session, saved.featureIds);
    if (!complete) {
        return Out::Failure(complete.error);
    }
    auto copy = session.Copy();
    SavedFeature kept{saved.name, complete.value, saved.asked};
    for (const auto& [size, name] : sizes) {
        if (const auto named = NameModelValue(*copy, size, name); !named.ok) {
            return Out::Failure(named.error);
        }
        kept.asked.push_back(name);
    }
    auto state = copy->ExportState();
    const auto notes = state.records.find(std::string(kParameterNotesRecord));
    std::map<std::string, std::string> records;
    if (notes != state.records.end()) {
        records.insert(*notes);
    }
    records[std::string(kSavedFeatureRecord)] = json{{"name", kept.name}, {"features", kept.featureIds}, {"asked", kept.asked}}.dump(
        -1, ' ', false, json::error_handler_t::replace);
    state.records = std::move(records);
    state.configurations = {};
    state.rules.clear();
    state.animation = {};
    state.properties.clear();
    return Out::Success(std::move(state));
}

kernel::Result<OpenedFeature> OpenSavedFeature(const DocumentState& file) {
    using Out = kernel::Result<OpenedFeature>;
    OpenedFeature out{ReadSavedFeature(file), std::make_shared<DocumentSession>()};
    if (out.saved.featureIds.empty()) {
        return Out::Failure("This file is no saved feature. Save Feature makes one");
    }
    if (const auto loaded = out.part->LoadState(file); !loaded.ok) {
        return Out::Failure(loaded.error);
    }
    std::set<std::string> own;
    const auto features = out.part->ListFeatures();
    for (const auto& id : out.saved.featureIds) {
        const auto* f = Find(features, id);
        if (!f) {
            return Out::Failure("The saved feature is damaged");
        }
        for (const auto& body : BodiesOf(*f)) {
            out.changesABody = out.changesABody || (f->type != FeatureType::Sketch && !own.contains(body));
        }
        if (f->outputBodyId != f->targetBodyId) {
            own.insert(f->outputBodyId);
        }
    }
    return Out::Success(std::move(out));
}

namespace {

/// The part with the feature in it.
kernel::Result<std::unique_ptr<ICommandSession>> With(const ICommandSession& session, const OpenedFeature& feature, const FeatureTarget& target,
                                                      const std::vector<ParameterInput>& values) {
    using Out = kernel::Result<std::unique_ptr<ICommandSession>>;
    if (target.faceId.empty() && target.planeId.empty()) {
        return Out::Failure("Choose the flat face or the plane that it goes on");
    }
    if (feature.changesABody && target.bodyId.empty()) {
        return Out::Failure("Choose the body that it changes");
    }
    auto trial = session.Copy();
    if (auto problem = Placer(*trial, *feature.part, target).Run(feature.saved, values); !problem.empty()) {
        return Out::Failure(problem);
    }
    return Out::Success(std::move(trial));
}

} // namespace

CommandResult PlaceSavedFeature(ICommandSession& session, const OpenedFeature& feature, const FeatureTarget& target,
                                const std::vector<ParameterInput>& values) {
    const auto placed = With(session, feature, target, values);
    return placed ? session.Adopt(kPlaceCommand, *placed.value) : CommandResult::Failure(kPlaceCommand, placed.error);
}

kernel::Result<FeaturePreview> PreviewSavedFeature(const ICommandSession& session, const OpenedFeature& feature, const FeatureTarget& target,
                                                   const std::vector<ParameterInput>& values) {
    using Out = kernel::Result<FeaturePreview>;
    const auto placed = With(session, feature, target, values);
    if (!placed) {
        return Out::Failure(placed.error);
    }
    FeaturePreview preview;
    preview.type = FeatureType::ExtrudeSketch;
    const auto before = session.ListBodies();
    for (const auto& body : placed.value->ListBodies()) {
        const bool isNew = std::none_of(before.begin(), before.end(), [&](const auto& b) { return b.id == body.id; });
        if (!isNew && body.id != target.bodyId) {
            continue;
        }
        if (const auto shape = placed.value->GetBodyShape(body.id)) {
            preview.bodies.push_back({body.id, shape.value});
        }
    }
    return Out::Success(std::move(preview));
}

} // namespace spark3d::document
