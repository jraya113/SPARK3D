#include "spark3d/recognition/design_history.hpp"

#include "cadir.hpp"
#include "feature_list.hpp"
#include "profile_sketch.hpp"
#include "sheet_bends.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/threads.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "steps.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <iterator>
#include <locale>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>

namespace spark3d::recognition {

namespace {

using cadir::At;
using cadir::Design;
using cadir::Json;
using cadir::Kind;
using cadir::Text;
using document::FeatureNode;
using document::FeatureType;
using kernel::Plane3;
namespace param = document::param;

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kSamePlace = 1.0e-3;
constexpr double kNoMatch = 1.0e99;
constexpr std::size_t kMostOpenings = 24; // How many faces a shell is tried with
constexpr double kLongestStrip = 15.0; // That a sheet gets on the way to a bend, times its thickness

/// Why a step cannot be rebuilt.
struct Problem {
    std::string why;
};

/// A step that does nothing to the part, such as a hole beside it.
struct NoEffect {};

/// A sketch that is in the document.
struct PlacedSketch {
    std::string feature;
    Plane3 plane;
    gp_Dir normal; // In the file. The plane may point the other way
    std::map<std::string, int> curves; // The IDs in the sketch, by those in the file
    [[nodiscard]] bool IsTurned() const { return DirectionOf(plane.normal).Dot(normal) < 0.0; }
};

template <typename Enum>
double AsNumber(Enum value) {
    return static_cast<double>(value);
}

/// The outward normal of a face at a point on it.
std::optional<gp_Dir> NormalAt(const TopoDS_Face& face, const gp_Pnt& p) {
    GeomAPI_ProjectPointOnSurf nearest(p, BRep_Tool::Surface(face));
    if (nearest.NbPoints() < 1) {
        return std::nullopt;
    }
    double u = 0.0;
    double v = 0.0;
    nearest.LowerDistanceParameters(u, v);
    gp_Pnt at;
    gp_Vec normal;
    BRepGProp_Face(face).Normal(u, v, at, normal);
    return normal.Magnitude() > 1.0e-12 ? std::optional(gp_Dir(normal)) : std::nullopt;
}

/// How far a rounding or a bevel stays away from the edge that it took off.
struct Blend {
    double first = 0.0;
    double second = 0.0;
    bool chamfer = false;

    [[nodiscard]] double Gap(double turn) const { // `turn` is the angle between the normals of the faces
        if (!chamfer) {
            return first * (1.0 / std::cos(0.5 * turn) - 1.0);
        }
        const double corner = std::numbers::pi - turn;
        const double across = std::sqrt(first * first + second * second - 2.0 * first * second * std::cos(corner));
        return first * second * std::sin(corner) / across;
    }
};

class Replay : public FeatureList {
public:
    /// `sheet` says which of the possible first sheets is taken.
    Replay(const Design& design, TopoDS_Shape original, const RecognitionOptions& options, std::size_t sheet)
        : FeatureList(options.bodyId, options.firstFeatureNumber), design_(design), original_(std::move(original)),
          bodyId_(options.bodyId), deadline_(options.secondsAtMost, options.cancelled), sheet_(sheet) {}

    RebuiltHistory Run() {
        RebuiltHistory out;
        const auto& steps = design_.Steps();
        for (std::size_t i = 0; i < steps.size(); ++i) {
            const Json* step = steps[i];
            const Json& operation = At(*step, {"definition", "operation"});
            const std::string kind = Kind(operation);
            if (kind == "sketch") {
                lastSketch_ = Text(At(operation, "value"));
                continue;
            }
            if (kind == "datum" || IsNote(operation)) {
                continue;
            }
            nextSketches_.clear();
            for (std::size_t j = i + 1; j < steps.size(); ++j) {
                const Json& next = At(*steps[j], {"definition", "operation"});
                if (Kind(next) == "sketch") {
                    nextSketches_.push_back(Text(At(next, "value")));
                } else if (Text(At(next, {"value", "kind", "value"})) != "sldprt:flatten_bend") {
                    break;
                }
            }
            if (design_.IsTrue(At(*step, "suppressed"))) {
                ++out.suppressed;
                continue;
            }
            ++out.steps;
            if (!out.problem.empty()) {
                continue; // Only counts the rest
            }
            name_ = Text(At(*step, "name"));
            isPartlyRead_ = !At(*step, "unstated").is_null();
            try {
                if (deadline_.Passed()) {
                    throw Problem{"it took too long"};
                }
                Make(kind, At(operation, "value"), Text(At(*step, "id")));
                ++out.rebuilt;
            } catch (const NoEffect&) {
                --out.steps;
                ++out.suppressed;
            } catch (const Problem& problem) {
                out.problem = problem.why;
            } catch (const Standard_Failure&) {
                out.problem = "its shape could not be made";
            }
            if (!out.problem.empty()) {
                out.problemStep = name_;
            }
        }
        out.features = Features();
        return out;
    }

    [[nodiscard]] bool HasOtherSheets() const { return otherSheets_; }

private:
    using Candidate = std::vector<FeatureNode>;

    /// A thread that is only written down and changes no face, or a part of a sheet metal step that
    /// is listed on its own.
    [[nodiscard]] bool IsNote(const Json& operation) const {
        if (Kind(operation) == "sheet_metal") {
            static const std::set<std::string, std::less<>> kNotes{"sldprt:sheet_metal", "sldprt:bend", "sldprt:sketched_bend",
                                                                  "sldprt:flatten_bend"};
            const Json& what = At(operation, {"value", "kind"});
            return Kind(what) == "flat_pattern" || kNotes.contains(Text(At(what, "value")));
        }
        return Kind(operation) == "thread" && !design_.IsTrue(At(operation, {"value", "spec", "modeled"}));
    }

    void Make(const std::string& kind, const Json& what, const std::string& id) {
        if (kind == "extrude") {
            Extrude(what);
        } else if (kind == "revolve") {
            Revolve(what);
        } else if (kind == "hole") {
            Hole(what);
        } else if (kind == "fillet" || kind == "chamfer") {
            RoundOrBevel(what, kind == "chamfer");
        } else if (kind == "shell") {
            Shell(what);
        } else if (kind == "pattern") {
            Pattern(what);
        } else if (kind == "sheet_metal") {
            SheetMetal(what);
        } else {
            throw Problem{"steps of this kind are not supported yet"};
        }
        if (!Features().empty()) {
            made_[id] = Features().back().id;
        }
    }

    // ---- Trying things out ------------------------------------------------------------------

    /// The volume that is in one of the two solids only.
    [[nodiscard]] double DifferenceFromOriginal() const {
        const TopoDS_Shape body = Body();
        const TopoDS_Shape more = Cut(body, original_);
        const TopoDS_Shape less = Cut(original_, body);
        if (more.IsNull() || less.IsNull()) {
            return kNoMatch;
        }
        // Two shapes that lie on each other almost everywhere can confuse Open CASCADE. Then the two
        // rests do not fit to the volumes, and those say more.
        const double apart = VolumeOf(body) - VolumeOf(original_);
        const double extra = VolumeOf(more);
        const double missing = VolumeOf(less);
        const bool fits = std::abs(extra - missing - apart) < 1.0e-4 * VolumeOf(original_);
        return fits ? extra + missing : std::abs(apart);
    }

    /// Adds the first candidate that works. With `compare`, the file does not say which one is
    /// right, and the one that gets closest to the finished part is taken.
    void AddOneOf(const std::vector<Candidate>& candidates, bool compare, const std::string& otherwise) {
        const Candidate* best = nullptr;
        double least = kNoMatch;
        std::string why;
        for (const auto& candidate : candidates) {
            if (deadline_.Passed()) {
                throw Problem{"it took too long"};
            }
            if (!Add(candidate, std::nullopt)) {
                why = why.empty() ? AddError() : why;
                continue;
            }
            if (!compare || candidates.size() == 1) {
                return;
            }
            const double difference = DifferenceFromOriginal();
            TakeBack(candidate.size());
            if (!best || difference < least - 1.0e-6) {
                best = &candidate;
                least = difference;
            }
        }
        if (!best || !Add(*best, std::nullopt)) {
            throw Problem{why.empty() ? otherwise : otherwise + ": " + why};
        }
    }

    FeatureNode Step(FeatureType type, const char* usual) {
        FeatureNode f = NewFeature(type, usual);
        SetBody(f);
        if (!name_.empty()) {
            f.name = name_;
        }
        return f;
    }

    // ---- Sketches ---------------------------------------------------------------------------

    /// The sketch that all picks are in.
    static std::string SketchOf(const std::vector<cadir::Pick>& picks) {
        std::string found;
        for (const auto& pick : picks) {
            const std::string id = pick.kind == "sketch" ? Text(*pick.target) : Text(At(*pick.target, "sketch"));
            if ((pick.kind != "sketch" && pick.kind != "sketch_region") || id.empty()) {
                throw Problem{"its outline is not a sketch"};
            }
            if (!found.empty() && found != id) {
                throw Problem{"its outline is in several sketches"};
            }
            found = id;
        }
        if (found.empty()) {
            throw Problem{"the file does not say which sketch it uses"};
        }
        return found;
    }

    /// Puts a sketch into the document, unless an earlier step did.
    PlacedSketch Sketch(const std::string& id) {
        if (const auto it = sketches_.find(id); it != sketches_.end()) {
            return it->second;
        }
        const auto drawn = design_.SketchOf(id);
        if (!drawn || !drawn->whole || drawn->curves.empty()) {
            throw Problem{"its sketch could not be read"};
        }
        PlacedSketch out;
        out.normal = drawn->normal;
        const auto outline = std::find_if(drawn->curves.begin(), drawn->curves.end(), [](const auto& c) { return !c.construction; });
        const gp_Pnt at = outline == drawn->curves.end() ? drawn->origin : PointOn(outline->edge, 0.5);
        FeatureNode node = SketchAt(at, drawn->normal, out.plane);
        ProfileSketch drawing(out.plane);
        for (const bool round : {true, false}) { // Arcs first, because they decide where their ends are.
            for (const auto& curve : drawn->curves) {
                if ((BRepAdaptor_Curve(curve.edge).GetType() == GeomAbs_Circle) == round) {
                    out.curves[curve.id] = drawing.Draw(curve.edge, curve.construction);
                }
            }
        }
        return Keep(id, std::move(node), drawing, std::move(out));
    }

    PlacedSketch Keep(const std::string& id, FeatureNode node, const ProfileSketch& drawing, PlacedSketch out) {
        node.sketch = std::make_shared<const document::SketchData>(drawing.Finish());
        if (!name_.empty()) {
            node.name = "Sketch of " + name_;
        }
        if (!Add({node}, std::nullopt)) {
            throw Problem{"its sketch could not be placed"};
        }
        out.feature = node.id;
        if (!id.empty()) {
            sketches_[id] = out;
        }
        return out;
    }

    /// A sketch of points that lie in one plane.
    PlacedSketch Marks(const std::string& id, const std::vector<gp_Pnt>& points, const gp_Dir& normal) {
        PlacedSketch out;
        out.normal = normal;
        FeatureNode node = SketchAt(points.front(), normal, out.plane);
        ProfileSketch drawing(out.plane);
        for (const auto& p : points) {
            drawing.AddMark(p);
        }
        return Keep(id, std::move(node), drawing, std::move(out));
    }

    /// The areas that a step picked. Empty when it takes the whole sketch.
    std::vector<document::AreaRef> AreasOf(const std::vector<cadir::Pick>& picks, const PlacedSketch& sketch) const {
        std::vector<document::AreaRef> out;
        if (std::any_of(picks.begin(), picks.end(), [](const auto& pick) { return pick.kind == "sketch"; })) {
            return out;
        }
        const auto feature = Session().GetFeature(sketch.feature);
        const auto areas = document::AreasOf(*feature->sketch, sketch.plane);
        if (!areas) {
            throw Problem{"its outline is not closed"};
        }
        for (const auto& pick : picks) {
            const Json& region = At(*pick.target, "region");
            // Only the curves around the region, which may cross others that are in the sketch.
            document::SketchData around = *feature->sketch;
            std::vector<int> wanted;
            const auto use = [&](const Json& loop) {
                for (const auto& piece : loop.is_array() ? loop : Json::array()) {
                    const auto curve = sketch.curves.find(Text(At(piece, "entity")));
                    if (curve == sketch.curves.end()) {
                        throw Problem{"its outline could not be read"};
                    }
                    wanted.push_back(curve->second);
                }
            };
            use(At(region, "outer"));
            for (const auto& hole : At(region, "holes").is_array() ? At(region, "holes") : Json::array()) {
                use(hole);
            }
            for (auto& curve : around.curves) {
                curve.construction = std::find(wanted.begin(), wanted.end(), curve.id) == wanted.end();
            }
            around.constraints.clear();
            const auto faces = document::ProfileFaces(around, sketch.plane, {});
            if (!faces) {
                throw Problem{"its outline is not closed"};
            }
            const TopoDS_Shape& whole = kernel::OcctShape(faces.value);
            const std::size_t before = out.size();
            for (const auto& area : areas.value) {
                const auto& in = area.ref.inside;
                const auto& p = sketch.plane;
                const gp_Dir x = DirectionOf(p.xDir);
                const gp_Dir y = DirectionOf(p.normal).Crossed(x);
                const gp_Pnt at = PointOf(p.origin).Translated(gp_Vec(x) * in.u + gp_Vec(y) * in.v);
                if (DistanceToSurface(at, whole) < 1.0e-6) {
                    out.push_back(area.ref);
                }
            }
            if (out.size() == before) {
                throw Problem{"its outline could not be found again"};
            }
        }
        return out;
    }

    kernel::BooleanOp OperationOf(const Json& output) const {
        const Json& boolean = At(output, "boolean");
        const std::string kind = Kind(boolean);
        if (!At(output, "body").is_null() && Kind(At(output, "body")) != "solid") {
            throw Problem{"it makes a surface"};
        }
        if (kind == "new_body") {
            if (HasBody()) {
                throw Problem{"it makes a second body"};
            }
            return kernel::BooleanOp::Fuse;
        }
        const std::string op = Kind(At(boolean, {"value", "op"})).empty() ? Kind(At(boolean, "op"))
                                                                          : Kind(At(boolean, {"value", "op"}));
        if (op == "cut") {
            return kernel::BooleanOp::Cut;
        }
        if (op == "join") {
            return kernel::BooleanOp::Fuse;
        }
        if (op == "intersect") {
            return kernel::BooleanOp::Common;
        }
        throw Problem{"the file does not say whether it adds or removes material"};
    }

    static void Refuse(const Json& what, std::initializer_list<std::pair<const char*, const char*>> options) {
        for (const auto& [key, name] : options) {
            if (!At(what, key).is_null()) {
                throw Problem{std::string("it has ") + name + ", which is not supported yet"};
            }
        }
    }

    // ---- Steps ------------------------------------------------------------------------------

    void Extrude(const Json& what) {
        Refuse(what, {{"draft", "a draft angle"}, {"fit", "a thin wall"}, {"outside", "a cut around its outline"},
                      {"sheet_cut", "a sheet metal cut"}});
        const auto picks = Design::PicksOf(At(what, "profile"));
        const std::string sketchId = SketchOf(picks);
        const auto op = OperationOf(At(what, "output"));
        const auto sketch = Sketch(sketchId);
        FeatureNode base = Step(FeatureType::ExtrudeSketch, op == kernel::BooleanOp::Cut ? "Pocket" : "Extrusion");
        base.referenceFeatureId = sketch.feature;
        base.booleanOp = op;
        base.areas = AreasOf(picks, sketch);

        using document::ExtrudeExtent;
        using document::ExtrudeSide;
        const Json& direction = At(what, "direction");
        const bool knowsSide = !direction.is_null();
        bool forward = !sketch.IsTurned();
        if (Kind(direction) == "along") {
            const auto along = Design::DirectionIn(At(direction, {"direction", "resolved"}));
            if (!along || !AreParallel(*along, sketch.normal)) {
                throw Problem{"it goes at an angle to its sketch, which is not supported yet"};
            }
            forward = along->Dot(DirectionOf(sketch.plane.normal)) > 0.0;
        } else if (design_.IsTrue(At(direction, "reversed"))) {
            forward = !forward;
        }
        const auto side = [&](bool ahead) { return AsNumber(ahead ? ExtrudeSide::AlongNormal : ExtrudeSide::AgainstNormal); };

        bool offset = false;
        const Json& origin = At(what, "origin");
        if (Kind(origin) == "offset") {
            const auto distance = design_.Number(At(origin, "value"));
            if (!distance) {
                throw Problem{"the file does not say where it starts"};
            }
            offset = true;
            base.parameters[param::kStart] = AsNumber(document::ExtrudeStart::Offset);
            base.parameters[param::kOffset] = Clean(sketch.IsTurned() ? -*distance : *distance);
        } else if (!origin.is_null() && Kind(origin) != "profile_plane") {
            throw Problem{"it does not start at its sketch, which is not supported yet"};
        }

        std::vector<Candidate> candidates;
        bool compare = false;
        const auto offer = [&](double which, ExtrudeExtent extent, double distance, double second = 0.0) {
            FeatureNode f = base;
            f.parameters[param::kSide] = which;
            f.parameters[param::kExtent] = AsNumber(extent);
            if (distance > 0.0) {
                f.parameters[param::kDistance] = Clean(distance);
            }
            if (second > 0.0) {
                f.parameters[param::kDistance2] = Clean(second);
            }
            candidates.push_back({f});
            if (offset) {
                f.parameters[param::kOffset] = -f.parameters[param::kOffset];
                candidates.push_back({f});
                compare = true;
            }
        };

        const auto offerAll = [&] {
            for (const bool ahead : {forward, !forward}) {
                if (ahead == forward || !knowsSide) {
                    offer(side(ahead), ExtrudeExtent::ThroughAll, 0.0);
                    offer(side(ahead), ExtrudeExtent::ToNext, 0.0);
                    for (const double length : LengthsIn(sketch, ahead)) {
                        offer(side(ahead), ExtrudeExtent::Distance, length);
                    }
                }
            }
            if (!knowsSide) {
                offer(AsNumber(ExtrudeSide::BothSides), ExtrudeExtent::ThroughAll, 0.0);
            }
        };

        const Json& span = At(what, "span");
        const Json& start = At(span, "start");
        const Json& end = At(span, "end");
        const auto amount = design_.Number(At(end, "value"));
        const auto back = design_.Number(At(start, "value"));
        const std::string from = Kind(start);
        const std::string to = Kind(end);
        if (Kind(span) == "symmetric" && design_.Number(At(span, "amount"))) {
            const double length = *design_.Number(At(span, "amount")) * (Text(At(span, "measure")) == "half" ? 2.0 : 1.0);
            offer(AsNumber(ExtrudeSide::BothSides), ExtrudeExtent::Distance, length);
        } else if (Kind(span) == "symmetric" && Kind(At(span, "limit")) == "through_all") {
            offer(AsNumber(ExtrudeSide::BothSides), ExtrudeExtent::ThroughAll, 0.0);
        } else if (to == "amount" && amount && from == "amount" && back && *amount > 0.0 && *back != 0.0) {
            const bool ahead = forward;
            offer(AsNumber(ExtrudeSide::TwoDistances), ExtrudeExtent::Distance, ahead ? *amount : std::abs(*back),
                  ahead ? std::abs(*back) : *amount);
        } else if (to == "amount" && amount && *amount != 0.0 && from == "at_origin") {
            offer(side(forward == (*amount > 0.0)), ExtrudeExtent::Distance, std::abs(*amount));
            if (!knowsSide) {
                compare = true;
                offer(side(!forward), ExtrudeExtent::Distance, std::abs(*amount));
            }
        } else if (from == "through_all" && to == "through_all") {
            offer(AsNumber(ExtrudeSide::BothSides), ExtrudeExtent::ThroughAll, 0.0);
        } else if (to == "through_all" && from == "at_origin" && knowsSide) {
            offer(side(forward), ExtrudeExtent::ThroughAll, 0.0);
        } else if (to == "next" && from == "at_origin" && knowsSide) {
            offer(side(forward), ExtrudeExtent::ToNext, 0.0);
        }
        if (candidates.empty()) {
            // The file has no length that can be used, but the finished part shows where it ends.
            compare = true;
            offerAll();
        }
        if (isPartlyRead_) {
            // It may be a draft angle, which slanted faces of the finished part show.
            const auto straight = candidates;
            for (const double angle : SlantsIn(sketch)) {
                for (const auto& candidate : straight) {
                    for (const double turn : {angle, -angle}) {
                        candidates.push_back(candidate);
                        candidates.back().back().parameters[param::kTaperDeg] = Clean(turn);
                    }
                }
            }
            compare = compare || candidates.size() > 1;
        }
        try {
            AddOneOf(candidates, compare, "the extrusion failed");
        } catch (const Problem&) {
            // Other programs go on where SPARK3D wants an exact end, so another way to say it is found.
            candidates.clear();
            offerAll();
            AddOneOf(candidates, true, "the extrusion failed");
        }
    }

    /// The angles in degrees at which flat faces of the finished part lean against the way of a sketch.
    [[nodiscard]] std::vector<double> SlantsIn(const PlacedSketch& sketch) const {
        constexpr double kSteepest = 45.0;
        std::vector<double> out;
        const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
            if (surface.GetType() != GeomAbs_Plane) {
                continue;
            }
            const double sine = std::abs(surface.Plane().Axis().Direction().Dot(DirectionOf(sketch.plane.normal)));
            const double lean = std::asin(std::min(1.0, sine)) * kDegrees;
            if (lean > 0.01 && lean < kSteepest &&
                std::none_of(out.begin(), out.end(), [&](double other) { return std::abs(other - lean) < 1.0e-3; })) {
                out.push_back(lean);
            }
        }
        return out;
    }

    /// The distances of the flat faces of the finished part from a sketch, on one side of it.
    [[nodiscard]] std::vector<double> LengthsIn(const PlacedSketch& sketch, bool ahead) const {
        const gp_Dir way = ahead ? DirectionOf(sketch.plane.normal) : DirectionOf(sketch.plane.normal).Reversed();
        std::vector<double> out;
        const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
            if (surface.GetType() != GeomAbs_Plane || !AreParallel(surface.Plane().Axis().Direction(), way)) {
                continue;
            }
            const double length = Along(way, surface.Plane().Location()) - Along(way, PointOf(sketch.plane.origin));
            if (length > kSamePlace &&
                std::none_of(out.begin(), out.end(), [&](double other) { return std::abs(other - length) < kSamePlace; })) {
                out.push_back(length);
            }
        }
        return out;
    }

    void Revolve(const Json& what) {
        Refuse(what, {{"fit", "a thin wall"}});
        const auto picks = Design::PicksOf(At(what, "profile"));
        const std::string sketchId = SketchOf(picks);
        const auto op = OperationOf(At(what, "output"));
        const auto axis = design_.AxisOf(At(what, "axis"));
        if (!axis) {
            throw Problem{"the file does not say which axis it turns around"};
        }
        const Json& span = At(what, "span");
        const auto angle = design_.Number(At(span, {"end", "value"}));
        if (Kind(span) != "between" || Kind(At(span, "start")) != "at_origin" || !angle) {
            throw Problem{"its angle is not supported yet"};
        }
        const double degrees = std::abs(*angle) * kDegrees;
        const bool full = degrees > 360.0 - 1.0e-6;
        const auto sketch = Sketch(sketchId);

        // The axis is a line of the sketch.
        const auto drawn = design_.SketchOf(sketchId);
        const gp_Lin line(*axis);
        std::vector<int> lines;
        for (const auto& curve : drawn->curves) {
            if (BRepAdaptor_Curve(curve.edge).GetType() == GeomAbs_Line && line.Distance(PointOn(curve.edge, 0.0)) < kSamePlace &&
                line.Distance(PointOn(curve.edge, 1.0)) < kSamePlace) {
                lines.push_back(sketch.curves.at(curve.id));
            }
        }
        if (lines.empty()) {
            throw Problem{"its axis is not in its sketch, which is not supported yet"};
        }
        FeatureNode base = Step(FeatureType::RevolveSketch, op == kernel::BooleanOp::Cut ? "Turned Pocket" : "Revolution");
        base.referenceFeatureId = sketch.feature;
        base.booleanOp = op;
        base.areas = AreasOf(picks, sketch);
        std::vector<Candidate> candidates;
        for (const int id : lines) {
            FeatureNode f = base;
            f.parameters = {{param::kAngleDeg, full ? 360.0 : Clean(degrees)}, {param::kAxisLine, static_cast<double>(id)}};
            candidates.push_back({f});
        }
        if (full) {
            candidates.resize(1);
        }
        AddOneOf(candidates, !full, "the revolution failed");
    }

    /// The screw size of a tapped hole, such as "M4x0.7", when it fits the drill.
    static std::optional<std::pair<double, double>> ThreadIn(const std::string& size, double drill) {
        const std::size_t cross = size.find_first_of("xX×");
        double major = 0.0;
        double pitch = 0.0;
        if (size.size() < 4 || size[0] != 'M' || cross == std::string::npos) {
            return std::nullopt;
        }
        const std::size_t second = size.find_first_of("0123456789.", cross);
        if (second == std::string::npos) {
            return std::nullopt;
        }
        const auto read = [&](std::size_t at, double& value) {
            // std::from_chars for double is missing on Android and iPad.
            std::istringstream number(size.substr(at, size.find_first_not_of("0123456789.", at) - at));
            number.imbue(std::locale::classic());
            return static_cast<bool>(number >> value);
        };
        if (!read(1, major) || !read(second, pitch) || pitch <= 0.0 ||
            std::abs(generators::TapDrill(major, pitch) - drill) > 1.0e-6) {
            return std::nullopt;
        }
        return std::pair(major, pitch);
    }

    /// How deep a round hole goes in the finished part, seen from `at`.
    [[nodiscard]] std::vector<double> DepthsIn(const gp_Pnt& at, const gp_Dir& into, double diameter) const {
        double deepest = 0.0;
        const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
            const BRepAdaptor_Surface surface(face);
            if (surface.GetType() != GeomAbs_Cylinder || std::abs(2.0 * surface.Cylinder().Radius() - diameter) > kSamePlace ||
                !AreParallel(surface.Cylinder().Axis().Direction(), into) ||
                gp_Lin(surface.Cylinder().Axis()).Distance(at) > kSamePlace) {
                continue;
            }
            deepest = std::max(deepest, ExtentAlong(face, into).high - Along(into, at));
        }
        return deepest > kSamePlace ? std::vector{deepest} : std::vector<double>{};
    }

    /// A sketch of hole centers can have other points too. Where the finished part has some of the
    /// holes, the points without one are left out. Empty when it has none of them.
    [[nodiscard]] std::vector<gp_Pnt> WithoutLoosePoints(const std::vector<gp_Pnt>& places, const gp_Dir& into, double diameter) const {
        std::vector<gp_Pnt> out;
        const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
        for (const auto& place : places) {
            for (int i = 1; i <= faces.Extent(); ++i) {
                const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
                if (surface.GetType() == GeomAbs_Cylinder && AreParallel(surface.Cylinder().Axis().Direction(), into) &&
                    surface.Cylinder().Radius() > 0.4 * diameter && gp_Lin(surface.Cylinder().Axis()).Distance(place) < kSamePlace) {
                    out.push_back(place);
                    break;
                }
            }
        }
        return out;
    }

    /// How much of a shape an endless drill of this size would take away.
    [[nodiscard]] static double VolumeInDrill(const TopoDS_Shape& shape, const gp_Pnt& at, const gp_Dir& way, double diameter) {
        const Extent extent = ExtentAlong(shape, way);
        const gp_Pnt start = at.Translated(gp_Vec(way) * (extent.low - 1.0 - Along(way, at)));
        const TopoDS_Shape drill = BRepPrimAPI_MakeCylinder(gp_Ax2(start, way), 0.5 * diameter, extent.Length() + 2.0).Shape();
        const TopoDS_Shape shared = Common(shape, drill);
        return shared.IsNull() ? 0.0 : VolumeOf(shared);
    }

    void Hole(const Json& what) {
        const Json& shape = At(what, "shape");
        const auto diameter = design_.Number(At(shape, "diameter"));
        if (Kind(shape) != "bore" || !diameter || !HasBody()) {
            throw Problem{"holes of this shape are not supported yet"};
        }
        Refuse(shape, {{"taper", "a taper"}, {"near_chamfer", "a bevelled end"}, {"neck_chamfer", "a bevelled end"},
                       {"far_chamfer", "a bevelled end"}});

        // Where the holes are.
        std::vector<gp_Pnt> places;
        std::string sketchId;
        std::optional<gp_Dir> into;
        bool knowsWay = false;
        const Json& positions = At(what, "positions");
        if (Kind(positions) == "points") {
            const auto picks = Design::PicksOf(At(positions, {"value", "points"}));
            for (const auto& pick : picks) {
                if (pick.kind == "sketch_entity") {
                    if (const auto p = design_.SketchPointOf(Text(*pick.target))) {
                        places.push_back(*p);
                    }
                }
            }
            if (places.empty()) {
                sketchId = SketchOf(picks);
                const auto drawn = design_.SketchOf(sketchId);
                if (!drawn || drawn->marks.empty()) {
                    throw Problem{"the places of its holes could not be read"};
                }
                places = drawn->marks;
                into = drawn->normal.Reversed();
            } else if (const auto drawn = design_.SketchOf(design_.SketchWith(Text(*picks.front().target)))) {
                into = drawn->normal.Reversed();
            }
        } else if (Kind(positions) == "placed" && At(positions, "value").is_array()) {
            for (const auto& place : At(positions, "value")) {
                const auto p = Design::PointIn(At(place, "resolved"));
                if (!p) {
                    throw Problem{"the places of its holes could not be read"};
                }
                places.push_back(*p);
            }
        }
        if (const auto way = Design::DirectionIn(At(what, {"direction", "resolved"}))) {
            into = way;
            knowsWay = true;
        }
        if (places.empty() || !into) {
            throw Problem{"the places of its holes could not be read"};
        }
        const auto all = places;
        places = WithoutLoosePoints(places, *into, *diameter);
        if (places.empty()) {
            places = all; // The finished part shows none of the holes.
        }
        std::erase_if(places, [&](const gp_Pnt& at) {
            return VolumeInDrill(original_, at, *into, *diameter) > VolumeInDrill(Body(), at, *into, *diameter) - 1.0e-6;
        });
        if (places.empty()) {
            throw NoEffect{};
        }
        const auto sketch = Marks(sketchId, places, *into);

        FeatureNode base = Step(FeatureType::Hole, "Hole");
        base.referenceFeatureId = sketch.feature;
        const Json& head = At(shape, "head");
        const auto wide = design_.Number(At(head, {"value", "diameter"}));
        const auto deep = design_.Number(At(head, {"value", "depth"}));
        const auto cone = design_.Number(At(head, {"value", "angle"}));
        auto type = kernel::HoleType::Simple;
        if (Kind(head) == "countersink" && wide && cone) {
            type = kernel::HoleType::Countersink;
            base.parameters[param::kHeadAngleDeg] = Clean(*cone * kDegrees);
        } else if ((Kind(head) == "counterbore" || Kind(head) == "spotface") && wide && deep) {
            type = kernel::HoleType::Counterbore;
            base.parameters[param::kHeadDepth] = Clean(*deep);
        } else if (!head.is_null() && Kind(head) != "plain") {
            throw Problem{"holes with this kind of head are not supported yet"};
        }
        if (type != kernel::HoleType::Simple) {
            base.parameters[param::kHeadDiameter] = Clean(*wide);
        }
        base.parameters[param::kKind] = AsNumber(type);
        base.parameters[param::kDiameter] = Clean(*diameter);
        if (const auto thread = ThreadIn(design_.Words(At(what, {"thread", "standard", "size"})), Clean(*diameter))) {
            base.parameters[param::kDiameter] = thread->first;
            base.parameters[param::kPitch] = thread->second;
            base.parameters[param::kTapped] = 1.0;
        }

        const Json& extent = At(what, "extent");
        const auto depth = design_.Number(At(extent, "value"));
        const Json& bottom = At(shape, "bottom");
        const double tip = Kind(bottom) == "drill_point" ? design_.Number(At(bottom, {"value", "angle"})).value_or(0.0) : 0.0;
        std::vector<Candidate> candidates;
        bool compare = false;
        const bool isAhead = DirectionOf(sketch.plane.normal).Dot(*into) > 0.0;
        for (const bool ahead : {isAhead, !isAhead}) {
            if (ahead != isAhead && knowsWay) {
                break;
            }
            FeatureNode f = base;
            f.parameters[param::kFlipped] = ahead ? 1.0 : 0.0;
            const auto offer = [&](double length, bool pointed) {
                f.parameters[param::kDepth] = Clean(length);
                f.parameters[param::kPointAngleDeg] = pointed ? Clean(tip * kDegrees) : 0.0;
                candidates.push_back({f});
            };
            if (Kind(extent) == "amount" && depth && *depth > 0.0) {
                const bool toTip = Text(At(bottom, {"value", "depth_to"})) == "tip";
                offer(toTip && tip > 0.0 ? *depth - 0.5 * *diameter / std::tan(0.5 * tip) : *depth, tip > 0.0);
                continue;
            }
            f.parameters[param::kThroughAll] = 1.0;
            candidates.push_back({f});
            if (Kind(extent) != "through_all") {
                compare = true;
                f.parameters[param::kThroughAll] = 0.0;
                for (const double length : DepthsIn(places.front(), ahead == isAhead ? *into : into->Reversed(), *diameter)) {
                    offer(length, false);
                    if (tip > 0.0) {
                        offer(length, true);
                    }
                }
            }
        }
        AddOneOf(candidates, compare || !knowsWay, "the holes could not be drilled");
    }

    /// The edges of the body that lie where the file says.
    [[nodiscard]] std::vector<std::string> EdgesAt(const Json& witness) const {
        const auto point = Design::PointIn(At(witness, "point"));
        const Json& ends = At(witness, "endpoints");
        const Json& curves = At(witness, "curves");
        const auto first = ends.is_array() && ends.size() == 2 ? Design::PointIn(ends[0]) : std::nullopt;
        const auto last = first ? Design::PointIn(ends[1]) : std::nullopt;
        const Json* round = nullptr;
        if (curves.is_array() && curves.size() == 1 && Kind(curves[0]) == "circle") {
            round = &curves[0];
        }
        const auto liesOn = [&](const gp_Pnt& p) {
            if (round) {
                const auto center = Design::PointIn(At(*round, "center"));
                const auto axis = Design::DirectionIn(At(*round, "axis"));
                const Json& radius = At(*round, "radius");
                if (!center || !axis || !radius.is_number() || !first || !last || first->Distance(*last) > kSamePlace) {
                    return false; // A part of a circle has only its middle to go by.
                }
                return std::abs(Along(*axis, p) - Along(*axis, *center)) < kSamePlace &&
                       std::abs(p.Distance(*center) - radius.get<double>()) < kSamePlace;
            }
            return first && last && first->Distance(*last) > kSamePlace &&
                   std::abs(first->Distance(p) + p.Distance(*last) - first->Distance(*last)) < kSamePlace &&
                   gp_Lin(*first, gp_Dir(gp_Vec(*first, *last))).Distance(p) < kSamePlace;
        };
        std::vector<std::string> out;
        const TopoDS_Shape body = Body();
        const ShapeMap edges = SubShapes(body, TopAbs_EDGE);
        for (const auto& edge : Session().ListEdges(bodyId_)) {
            const TopoDS_Edge candidate = TopoDS::Edge(edges.FindKey(edge.currentIndex + 1));
            const bool found = Try(false, [&] {
                return (point && DistanceToSurface(*point, candidate) < kSamePlace) ||
                       (liesOn(PointOn(candidate, 0.5)) && liesOn(PointOn(candidate, 0.2)));
            });
            if (found) {
                out.push_back(edge.id);
            }
        }
        return out;
    }

    /// The edges that the finished part no longer has, and that are as far away from it as this
    /// rounding or bevel would leave them.
    [[nodiscard]] std::vector<std::string> EdgesTakenOff(const Blend& blend) const {
        std::vector<std::string> out;
        const TopoDS_Shape body = Body();
        const ShapeMap edges = SubShapes(body, TopAbs_EDGE);
        NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> beside;
        TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, beside);
        for (const auto& edge : Session().ListEdges(bodyId_)) {
            const TopoDS_Edge candidate = TopoDS::Edge(edges.FindKey(edge.currentIndex + 1));
            const auto& faces = beside.FindFromKey(candidate);
            if (faces.Extent() != 2) {
                continue;
            }
            const bool found = Try(false, [&] {
                for (const double t : {0.5, 0.23, 0.77}) {
                    const gp_Pnt p = PointOn(candidate, t);
                    const auto a = NormalAt(TopoDS::Face(faces.First()), p);
                    const auto b = NormalAt(TopoDS::Face(faces.Last()), p);
                    const double turn = a && b ? a->Angle(*b) : 0.0;
                    if (turn < 0.02 || turn > std::numbers::pi - 0.02) {
                        continue;
                    }
                    const double gap = blend.Gap(turn);
                    if (std::abs(DistanceToSurface(p, original_) - gap) < std::max(1.0e-4, 0.01 * gap)) {
                        return true;
                    }
                }
                return false;
            });
            if (found) {
                out.push_back(edge.id);
            }
        }
        return out;
    }

    using EdgeIds = std::vector<std::string>;

    /// The edges of one set of a rounding or a bevel. When the file does not say where all of them are,
    /// there are several answers, and the likely one comes first.
    [[nodiscard]] std::vector<EdgeIds> EdgesOf(const Json& selection, const Blend& blend) const {
        const auto add = [](EdgeIds& to, const EdgeIds& more) {
            for (const auto& id : more) {
                if (std::find(to.begin(), to.end(), id) == to.end()) {
                    to.push_back(id);
                }
            }
        };
        EdgeIds named;
        const auto picks = Design::PicksOf(selection);
        bool all = !picks.empty();
        for (const auto& pick : picks) {
            const auto found = pick.witness ? EdgesAt(*pick.witness) : EdgeIds();
            all = all && !found.empty();
            add(named, found);
        }
        std::vector<EdgeIds> out{named};
        if (!all) {
            const auto gone = EdgesTakenOff(blend);
            EdgeIds both = named;
            add(both, gone);
            out.push_back(both);
            out.push_back(gone);
        }
        std::erase_if(out, [](const auto& ids) { return ids.empty(); });
        return out;
    }

    /// The same edges, with those that touch each other in groups of their own.
    [[nodiscard]] std::vector<EdgeIds> Chains(const EdgeIds& ids) const {
        const auto all = Session().ListEdges(bodyId_);
        const auto infoOf = [&](const std::string& id) {
            return std::find_if(all.begin(), all.end(), [&](const auto& e) { return e.id == id; })->info;
        };
        const auto touch = [&](const std::string& a, const std::string& b) {
            const auto p = infoOf(a);
            const auto q = infoOf(b);
            for (const auto& x : {p.start, p.end}) {
                for (const auto& y : {q.start, q.end}) {
                    if (PointOf(x).Distance(PointOf(y)) < kSamePlace) {
                        return true;
                    }
                }
            }
            return false;
        };
        std::vector<EdgeIds> out;
        for (const auto& id : ids) {
            EdgeIds group{id};
            for (auto it = out.begin(); it != out.end();) {
                if (std::any_of(it->begin(), it->end(), [&](const auto& other) { return touch(id, other); })) {
                    group.insert(group.end(), it->begin(), it->end());
                    it = out.erase(it);
                } else {
                    ++it;
                }
            }
            out.push_back(std::move(group));
        }
        return out;
    }

    void RoundOrBevel(const Json& what, bool chamfer) {
        const Json& sets = At(what, "sets");
        if (!sets.is_array() || sets.empty()) {
            throw Problem{"the file does not say which edges it changes"};
        }
        for (const auto& set : sets) {
            Blend blend;
            blend.chamfer = chamfer;
            if (chamfer) {
                const Json& size = At(set, "size");
                const Json& value = At(size, "value");
                const auto one = design_.Number(Kind(size) == "distance" ? size : Json());
                const auto plain = design_.Number(value);
                const auto distance = design_.Number(At(value, "distance"));
                const auto angle = design_.Number(At(value, "angle"));
                const auto first = design_.Number(At(value, "first"));
                const auto second = design_.Number(At(value, "second"));
                if (Kind(size) == "distance" && (plain || one)) {
                    blend.first = blend.second = plain ? *plain : *one;
                } else if (Kind(size) == "distance_angle" && distance && angle) {
                    blend.first = *distance;
                    blend.second = *distance * std::tan(*angle);
                } else if (Kind(size) == "distances" && first && second) {
                    blend.first = *first;
                    blend.second = *second;
                } else {
                    throw Problem{"bevels of this kind are not supported yet"};
                }
            } else {
                const auto radius = design_.Number(At(set, {"section", "size", "value"}));
                const std::string profile = Kind(At(set, {"section", "profile"}));
                if (Kind(set) != "edges" || Kind(At(set, {"section", "size"})) != "radius" || !radius ||
                    (!profile.empty() && profile != "circular")) {
                    throw Problem{"roundings of this kind are not supported yet"};
                }
                blend.first = *radius;
            }
            const auto edges = EdgesOf(At(set, "edges"), blend);
            if (edges.empty()) {
                throw Problem{"its edges could not be found"};
            }
            const FeatureNode f = Step(chamfer ? FeatureType::Chamfer : FeatureType::Fillet, chamfer ? "Chamfer" : "Fillet");
            try {
                AddBlend(f, blend, edges);
            } catch (const Problem&) {
                // Edges that Open CASCADE cannot change in one go often work one after the other.
                const auto chains = Chains(edges.front());
                if (chains.size() < 2) {
                    throw;
                }
                for (std::size_t i = 0; i < chains.size(); ++i) {
                    FeatureNode part = i == 0 ? f : Step(f.type, chamfer ? "Chamfer" : "Fillet");
                    part.name = i == 0 ? f.name : f.name + " (" + std::to_string(i + 1) + ")";
                    AddBlend(part, blend, {chains[i]});
                }
            }
        }
    }

    void AddBlend(FeatureNode f, const Blend& blend, const std::vector<EdgeIds>& edges) {
        std::vector<Candidate> candidates;
        for (const auto& ids : edges) {
            f.targetEdgeIds = ids;
            f.parameters[blend.chamfer ? param::kDistance : param::kRadius] = Clean(blend.first);
            if (blend.chamfer && std::abs(blend.first - blend.second) > 1.0e-6) {
                f.parameters[param::kDistance2] = Clean(blend.second);
                f.parameters[param::kFlipped] = 1.0;
                candidates.push_back({f});
                f.parameters[param::kFlipped] = 0.0;
            }
            candidates.push_back({f});
        }
        AddOneOf(candidates, true, blend.chamfer ? "the edges could not be bevelled" : "the edges could not be rounded");
    }

    // ---- Sheet metal ------------------------------------------------------------------------

    void SheetMetal(const Json& what) {
        const Json& kind = At(what, "kind");
        if (Kind(kind) == "apply_rule") {
            rule_ = design_.SheetRuleOf(Text(At(kind, {"value", "rule"})));
            if (!rule_) {
                throw Problem{"the file does not say how thick the sheet is"};
            }
            return;
        }
        if (Kind(kind) == "wall" && rule_ && Kind(At(kind, {"value", "profile", "picks"})) == "named") {
            lastSketch_ = SketchOf(Design::PicksOf(At(kind, {"value", "profile"})));
            BaseFlange(std::nullopt);
            return;
        }
        const std::string native = Text(At(kind, "value"));
        const auto size = [&](const char* name) { return design_.Number(At(what, {"native_options", name, "value"})); };
        if (native == "sldprt:base_flange" && rule_) {
            BaseFlange(size("sldprt:D2"));
        } else if (native == "sldprt:edge_flange" && rule_) {
            EdgeFlange(size("sldprt:D7"), size("sldprt:D4"));
        } else {
            throw Problem{"sheet metal steps of this kind are not supported yet"};
        }
    }

    void SetRule(FeatureNode& f) const {
        f.parameters[param::kThickness] = Clean(rule_->thickness);
        f.parameters[param::kBendRadius] = Clean(rule_->radius);
        if (rule_->kFactor) {
            f.parameters[param::kKFactor] = *rule_->kFactor;
        }
    }

    /// The first sheet: a flat one with the outline of a sketch, or one that follows its lines.
    void BaseFlange(std::optional<double> width) {
        if (HasBody()) {
            throw Problem{"flat pieces that are added later are not supported yet"};
        }
        if (lastSketch_.empty()) {
            throw Problem{"the file does not say which sketch it uses"};
        }
        const auto sketch = Sketch(lastSketch_);
        const auto drawn = Session().GetFeature(sketch.feature);
        std::vector<Candidate> candidates;
        if (document::ProfileFaces(*drawn->sketch, sketch.plane, {})) {
            FeatureNode f = Step(FeatureType::SheetMetalFace, "Face");
            f.referenceFeatureId = sketch.feature;
            SetRule(f);
            for (const double flipped : {0.0, 1.0}) {
                f.parameters[param::kFlipped] = flipped;
                candidates.push_back({f});
            }
            AddOneOf(candidates, true, "the sheet could not be made");
            return;
        }
        FeatureNode f = Step(FeatureType::SheetMetalContour, "Contour Flange");
        f.referenceFeatureId = sketch.feature;
        SetRule(f);
        f.parameters[param::kSymmetric] = 1.0;

        // The widest sheet that is possible shows how far the finished part really goes.
        const auto ahead = SheetEnds(sketch, true);
        const auto behind = SheetEnds(sketch, false);
        double farthest = width.value_or(0.0);
        for (const auto* ends : {&ahead, &behind}) {
            farthest = ends->empty() ? farthest : std::max(farthest, *std::max_element(ends->begin(), ends->end()));
        }
        if (farthest <= 0.0) {
            throw Problem{"its width could not be found"};
        }
        f.parameters[param::kWidth] = Clean(2.0 * farthest);
        double most = 0.0;
        double side = 0.0;
        Extent reach;
        const gp_Dir normal = DirectionOf(sketch.plane.normal);
        for (const auto which : {sheetmetal::SheetSide::Left, sheetmetal::SheetSide::Right}) {
            f.parameters[param::kSide] = AsNumber(which);
            if (!Add({f}, std::nullopt)) {
                continue;
            }
            const TopoDS_Shape shared = Common(Body(), original_);
            TakeBack(1);
            const double volume = shared.IsNull() ? 0.0 : VolumeOf(shared);
            if (volume > most) {
                most = volume;
                side = AsNumber(which);
                const double zero = Along(normal, PointOf(sketch.plane.origin));
                const Extent extent = ExtentAlong(shared, normal);
                reach = {extent.low - zero, extent.high - zero};
            }
        }
        if (most <= 0.0) {
            throw Problem{"the sheet could not be made"};
        }
        f.parameters[param::kSide] = side;
        f.parameters[param::kWidth] = Clean(2.0 * farthest);
        std::vector<double> flat;
        if (!width && Add({f}, std::nullopt)) {
            flat = FlatEnds(sketch);
            TakeBack(1);
        }
        for (const double high : EndsNear(ahead, reach.high, flat)) {
            for (const double low : EndsNear(behind, -reach.low, flat)) {
                const bool symmetric = std::abs(high - low) < kSamePlace;
                if (!symmetric && high > 0.0 && low > 0.0) {
                    continue;
                }
                f.parameters[param::kSymmetric] = symmetric ? 1.0 : 0.0;
                f.parameters[param::kFlipped] = high > 0.0 ? 0.0 : 1.0;
                f.parameters[param::kWidth] = Clean(width.value_or(high + low));
                if (high + low > 0.0) {
                    candidates.push_back({f});
                }
            }
        }
        if (candidates.empty()) {
            throw Problem{"its width could not be found"};
        }
        otherSheets_ = candidates.size() - 1 > sheet_;
        AddOneOf({candidates[std::min(sheet_, candidates.size() - 1)]}, false, "the sheet could not be made");
    }

    /// The ends that a sheet may have when the finished part reaches this far. A wall at its end can
    /// begin at the sheet or take a piece of it away, so several are possible. The likeliest is first.
    /// Ends that the finished part still has as a flat face in the sheet come before all others.
    [[nodiscard]] std::vector<double> EndsNear(std::vector<double> ends, double reach, const std::vector<double>& flat) const {
        if (reach < kSamePlace) {
            return {0.0};
        }
        const double around = rule_->radius + rule_->thickness + kSamePlace;
        const auto isFlat = [&](double end) {
            return end < reach - kSamePlace && end > reach - kLongestStrip * rule_->thickness &&
                   std::any_of(flat.begin(), flat.end(), [&](double other) { return std::abs(end - other) < kSamePlace; });
        };
        std::erase_if(ends, [&](double end) { return std::abs(end - reach) > around && !isFlat(end); });
        std::sort(ends.begin(), ends.end(), [&](double a, double b) {
            if (isFlat(a) != isFlat(b)) {
                return isFlat(a);
            }
            const bool aBefore = a < reach - kSamePlace;
            const bool bBefore = b < reach - kSamePlace;
            return aBefore != bBefore ? bBefore : std::abs(a - reach) < std::abs(b - reach);
        });
        return ends;
    }

    /// How far flat faces of the finished part that cross the body, a very wide sheet, are away from
    /// its sketch. They look away from the sketch, because the sheet ends there.
    [[nodiscard]] std::vector<double> FlatEnds(const PlacedSketch& sketch) const {
        std::vector<double> out;
        const gp_Dir normal = DirectionOf(sketch.plane.normal);
        const TopoDS_Shape body = Body();
        const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
            const BRepAdaptor_Surface surface(face);
            if (surface.GetType() != GeomAbs_Plane || !AreParallel(surface.Plane().Axis().Direction(), normal)) {
                continue;
            }
            const double length = Along(normal, surface.Plane().Location()) - Along(normal, PointOf(sketch.plane.origin));
            const auto outwards = NormalAt(face, surface.Plane().Location());
            if (!outwards || length * outwards->Dot(normal) <= 0.0) {
                continue;
            }
            const TopoDS_Shape shared = SectionWith(body, face);
            if (!shared.IsNull() && AreaOf(shared) > 0.99 * AreaOf(face)) {
                out.push_back(std::abs(length));
            }
        }
        return out;
    }

    /// How far a sheet may go from a sketch: to a flat face of the finished part, or to a bend.
    [[nodiscard]] std::vector<double> SheetEnds(const PlacedSketch& sketch, bool ahead) const {
        std::vector<double> out = LengthsIn(sketch, ahead);
        const gp_Dir way = ahead ? DirectionOf(sketch.plane.normal) : DirectionOf(sketch.plane.normal).Reversed();
        for (const auto& bend : BendsIn(original_, rule_->radius)) {
            const double length = Along(way, bend.axis.Location()) - Along(way, PointOf(sketch.plane.origin));
            if (ArePerpendicular(bend.axis.Direction(), way) && length > kSamePlace &&
                std::none_of(out.begin(), out.end(), [&](double other) { return std::abs(other - length) < kSamePlace; })) {
                out.push_back(length);
            }
        }
        return out;
    }

    struct Wall {
        double width = 0.0;
        double height = 0.0;
    };

    /// The size of the wall that a sketch of a flange shows.
    Wall WallOf(const std::string& id) const {
        const auto drawn = design_.SketchOf(id);
        std::vector<TopoDS_Shape> lines;
        const cadir::Curve* foot = nullptr;
        if (drawn && drawn->whole) {
            for (const auto& curve : drawn->curves) {
                if (!curve.construction) {
                    lines.push_back(curve.edge);
                    if (BRepAdaptor_Curve(curve.edge).GetType() != GeomAbs_Line) {
                        throw Problem{"walls with round outlines are not supported yet"};
                    }
                }
            }
            for (const auto& curve : drawn->curves) { // The foot of the wall lies on the axis of the sketch.
                const gp_Pnt a = PointOn(curve.edge, 0.0);
                const gp_Pnt b = PointOn(curve.edge, 1.0);
                const gp_Lin axis(drawn->origin, drawn->x);
                if (!curve.construction && axis.Distance(a) < kSamePlace && axis.Distance(b) < kSamePlace) {
                    foot = &curve;
                }
            }
        }
        if (lines.size() != 4 || foot == nullptr) {
            throw Problem{"walls that are not rectangular are not supported yet"};
        }
        const TopoDS_Shape outline = MakeGroup(lines);
        const gp_Dir up = drawn->normal.Crossed(drawn->x);
        const Wall wall{ExtentAlong(outline, drawn->x).Length(), ExtentAlong(outline, up).Length()};
        if (std::abs(PointOn(foot->edge, 0.0).Distance(PointOn(foot->edge, 1.0)) - wall.width) > kSamePlace) {
            throw Problem{"walls that are not rectangular are not supported yet"};
        }
        return wall;
    }

    /// Walls along edges of the sheet. The file has a sketch of each wall, but not its edge. The
    /// bends of the finished part show where they are.
    void EdgeFlange(std::optional<double> height, std::optional<double> angle) {
        if (!HasBody()) {
            throw Problem{"there is no sheet to add it to"};
        }
        if (nextSketches_.empty()) {
            throw Problem{"the file does not show its walls"};
        }
        const double turn = angle.value_or(0.5 * std::numbers::pi);
        std::vector<Wall> walls;
        for (const auto& id : nextSketches_) {
            walls.push_back(WallOf(id));
        }
        // The widest ones have the fewest edges that they fit on.
        std::sort(walls.begin(), walls.end(), [](const Wall& a, const Wall& b) { return a.width > b.width; });
        FeatureNode f = Step(FeatureType::SheetMetalFlange, "Flange");
        f.parameters[param::kBendRadius] = Clean(rule_->radius);
        f.parameters[param::kAngleDeg] = Clean(turn * kDegrees);
        const auto bends = BendsIn(original_, rule_->radius);
        const std::string name = f.name;
        const auto places = [&](const Wall& wall) {
            auto found = FlangePlacesOn(Body(), Session().ListEdges(bodyId_), bends, rule_->thickness, rule_->radius, turn);
            std::erase_if(found, [&](const FlangePlace& p) {
                return p.extension > 0.0 || wall.width > p.edgeLength + kSamePlace || p.end - p.start > wall.width + 0.01;
            });
            std::stable_sort(found.begin(), found.end(), [&](const auto& a, const auto& b) {
                return wall.width - a.end + a.start < wall.width - b.end + b.start - kSamePlace;
            });
            return found;
        };
        const auto lengthOf = [&](const Wall& wall) { return Clean(height ? *height : wall.height + rule_->thickness); };

        // Walls along whole edges are made in one go, because they share the corners between them.
        std::vector<std::string> whole;
        std::vector<std::size_t> which;
        sheetmetal::BendPosition position{};
        for (std::size_t i = 0; i < walls.size(); ++i) {
            for (const auto& p : places(walls[i])) {
                if (std::abs(p.edgeLength - walls[i].width) < kSamePlace && (whole.empty() || p.position == position) &&
                    std::abs(lengthOf(walls[i]) - lengthOf(walls[which.empty() ? i : which.front()])) < kSamePlace &&
                    std::find(whole.begin(), whole.end(), p.edgeId) == whole.end()) {
                    position = p.position;
                    whole.push_back(p.edgeId);
                    which.push_back(i);
                    break;
                }
            }
        }
        bool isFirst = true;
        if (whole.size() > 1) {
            f.targetEdgeIds = whole;
            f.parameters[param::kLength] = lengthOf(walls[which.front()]);
            f.parameters[param::kPosition] = AsNumber(position);
            f.parameters[param::kExtent] = AsNumber(sheetmetal::FlangeWidth::Full);
            if (Add({f}, std::nullopt)) {
                for (auto i = which.rbegin(); i != which.rend(); ++i) {
                    walls.erase(walls.begin() + static_cast<std::ptrdiff_t>(*i));
                }
                isFirst = false;
            }
            f.targetEdgeIds.clear();
        }
        int number = 1;
        for (const Wall& wall : walls) {
            if (!isFirst) {
                f = Again(f, name + " (" + std::to_string(++number) + ")");
            }
            isFirst = false;
            f.parameters[param::kLength] = lengthOf(wall);
            auto found = places(wall);
            if (found.empty() && Extend(wall, bends, turn, name)) {
                found = places(wall);
            }
            if (found.empty()) {
                throw Problem{"the edge of a wall could not be found"};
            }
            std::vector<Candidate> candidates;
            for (const auto& place : found) {
                if (found.front().end - found.front().start > place.end - place.start + kSamePlace) {
                    break;
                }
                OfferWall(f, place, wall, candidates);
            }
            AddOneOf(candidates, true, "a wall could not be made");
        }
    }

    /// Lets the sheet grow up to a bend that is away from its edge, where the finished part shows it.
    bool Extend(const Wall& wall, const std::vector<SheetBend>& bends, double turn, const std::string& name) {
        const auto places = FlangePlacesOn(Body(), Session().ListEdges(bodyId_), bends, rule_->thickness, rule_->radius, turn);
        const FlangePlace* best = nullptr;
        for (const auto& p : places) {
            const bool fits = p.extension > 0.0 && wall.width < p.edgeLength + kSamePlace && p.end - p.start < wall.width + 0.01;
            if (fits && (!best || p.end - p.start > best->end - best->start + kSamePlace)) {
                best = &p;
            }
        }
        if (!best) {
            return false;
        }
        const gp_Vec along(best->way);
        const gp_Vec outwards(best->out);
        const gp_Vec down = gp_Vec(best->up).Reversed();
        const auto strip = [&](double from, double until) {
            const gp_Pnt first = best->corner.Translated(along * from);
            const std::array corners{first, first.Translated(along * (until - from)),
                                     first.Translated(along * (until - from) + outwards * best->extension),
                                     first.Translated(outwards * best->extension)};
            std::vector<TopoDS_Edge> out;
            for (std::size_t i = 0; i < corners.size(); ++i) {
                out.push_back(BRepBuilderAPI_MakeEdge(corners[i], corners[(i + 1) % corners.size()]).Edge());
            }
            return out;
        };
        // What the finished part has between the edge and the bend.
        double from = best->start;
        double until = best->end;
        BRepBuilderAPI_MakeWire wire;
        for (const auto& edge : strip(0.0, best->edgeLength)) {
            wire.Add(edge);
        }
        const TopoDS_Shape block = Extruded(BRepBuilderAPI_MakeFace(wire.Wire(), true).Face(), gp_Dir(down), rule_->thickness);
        const TopoDS_Shape left = Common(original_, block);
        const double zero = Along(best->way, best->corner);
        for (const auto& piece : left.IsNull() ? std::vector<TopoDS_Shape>() : SolidsIn(left)) {
            const Extent extent = ExtentAlong(piece, best->way);
            if (extent.high - zero > best->start && extent.low - zero < best->end) {
                from = std::min(from, extent.low - zero);
                until = std::max(until, extent.high - zero);
            }
        }
        if (until - from < wall.width - kSamePlace) {
            return false;
        }
        const auto edges = strip(from, until);
        Plane3 plane;
        FeatureNode node = SketchAt(best->corner, best->up, plane);
        ProfileSketch drawing(plane);
        for (const auto& edge : edges) {
            drawing.Draw(edge);
        }
        PlacedSketch placed;
        placed.plane = plane;
        placed.normal = best->up;
        const auto sketch = Keep({}, std::move(node), drawing, std::move(placed));
        FeatureNode f = Step(FeatureType::ExtrudeSketch, "Extrusion");
        f.name = "Sheet for " + name;
        f.referenceFeatureId = sketch.feature;
        f.booleanOp = kernel::BooleanOp::Fuse;
        f.parameters[param::kSide] =
            AsNumber(sketch.IsTurned() ? document::ExtrudeSide::AlongNormal : document::ExtrudeSide::AgainstNormal);
        f.parameters[param::kExtent] = AsNumber(document::ExtrudeExtent::Distance);
        f.parameters[param::kDistance] = Clean(rule_->thickness);
        return Add({f}, std::nullopt);
    }

    FeatureNode Again(const FeatureNode& f, std::string name) {
        FeatureNode next = Step(f.type, "Flange");
        next.parameters = f.parameters;
        next.name = std::move(name);
        return next;
    }

    void OfferWall(FeatureNode f, const FlangePlace& place, const Wall& wall, std::vector<Candidate>& out) const {
        f.targetEdgeIds = {place.edgeId};
        f.parameters[param::kPosition] = AsNumber(place.position);
        if (std::abs(place.edgeLength - wall.width) < kSamePlace) {
            f.parameters[param::kExtent] = AsNumber(sheetmetal::FlangeWidth::Full);
            out.push_back({f});
            return;
        }
        // A cut may have taken away one end of the wall, or both.
        f.parameters[param::kExtent] = AsNumber(sheetmetal::FlangeWidth::Offsets);
        std::vector<double> starts{place.start};
        if (std::abs(place.end - place.start - wall.width) > kSamePlace) {
            starts = {place.start, place.end - wall.width, 0.0, place.edgeLength - wall.width, 0.5 * (place.edgeLength - wall.width)};
        }
        for (const double start : starts) {
            const double rest = place.edgeLength - wall.width - start;
            if (start < -kSamePlace || rest < -kSamePlace) {
                continue;
            }
            f.parameters[param::kStartOffset] = Clean(std::max(0.0, start));
            f.parameters[param::kEndOffset] = Clean(std::max(0.0, rest));
            f.parameters[param::kReliefWidth] = Clean(0.5 * rule_->thickness);
            f.parameters[param::kReliefDepth] = Clean(0.5 * rule_->thickness);
            for (const auto relief : {sheetmetal::BendReliefType::None, sheetmetal::BendReliefType::Rectangular, sheetmetal::BendReliefType::Round}) {
                f.parameters[param::kRelief] = AsNumber(relief);
                out.push_back({f});
            }
        }
    }

    void Shell(const Json& what) {
        const Json& thickness = At(what, "thickness");
        const auto wall = design_.Number(At(thickness, {"value", "value"}));
        const std::string side = Kind(At(thickness, {"value", "side"}));
        const Json& others = At(what, "faces");
        if (Kind(thickness) != "one_side" || !wall || (!side.empty() && side != "inside") ||
            (others.is_array() && !others.empty())) {
            throw Problem{"walls of this kind are not supported yet"};
        }
        FeatureNode base = Step(FeatureType::Shell, "Shell");
        base.parameters[param::kThickness] = -Clean(*wall); // Below zero the walls grow inwards.
        // The file names the open faces in a way that only its own program can follow. The finished
        // part has nothing left where they were.
        std::vector<std::string> open;
        const ShapeMap faces = SubShapes(Body(), TopAbs_FACE);
        for (const auto& face : Session().ListFaces(bodyId_)) {
            const auto inside = PointWellInside(TopoDS::Face(faces.FindKey(face.currentIndex + 1)), *wall);
            if (inside && DistanceToSurface(*inside, original_) > kSamePlace) {
                open.push_back(face.id);
            }
        }
        if (open.empty() || open.size() > kMostOpenings) {
            throw Problem{"its open faces could not be found"};
        }
        std::vector<Candidate> candidates;
        FeatureNode all = base;
        all.targetFaceIds = open;
        candidates.push_back({all});
        if (open.size() > 1) {
            for (const auto& id : open) {
                FeatureNode one = base;
                one.targetFaceIds = {id};
                candidates.push_back({one});
            }
        }
        if (isPartlyRead_) {
            // One of the walls may have a thickness of its own.
            for (const auto& [id, other] : OtherWalls(open, *wall)) {
                FeatureNode f = base;
                f.targetFaceIds = open;
                f.targetFaceIds.push_back(id);
                f.parameters[param::kOtherWalls] = 1.0;
                f.parameters[param::kOtherThickness] = Clean(other);
                candidates.push_back({f});
            }
        }
        AddOneOf(candidates, true, "the walls could not be made");
    }

    /// Flat faces of the body with the distances of the finished part's faces behind them.
    [[nodiscard]] std::vector<std::pair<std::string, double>> OtherWalls(const EdgeIds& open, double usual) const {
        constexpr double kThickest = 4.0; // Times the usual thickness
        std::vector<std::pair<std::string, double>> out;
        const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
        for (const auto& face : Session().ListFaces(bodyId_)) {
            if (face.info.surfaceType != kernel::FaceSurfaceType::Plane || std::find(open.begin(), open.end(), face.id) != open.end()) {
                continue;
            }
            const gp_Dir outwards = DirectionOf(face.info.normal);
            for (int i = 1; i <= faces.Extent() && out.size() < kMostOpenings; ++i) {
                const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
                if (surface.GetType() != GeomAbs_Plane || !AreParallel(surface.Plane().Axis().Direction(), outwards)) {
                    continue;
                }
                const double behind = Along(outwards, PointOf(face.info.centroid)) - Along(outwards, surface.Plane().Location());
                const bool known = std::any_of(out.begin(), out.end(), [&](const auto& other) {
                    return other.first == face.id && std::abs(other.second - behind) < kSamePlace;
                });
                if (behind > kSamePlace && behind < kThickest * usual && std::abs(behind - usual) > kSamePlace && !known) {
                    out.emplace_back(face.id, behind);
                }
            }
        }
        return out;
    }

    /// A point of a flat face that is further than `margin` away from its border.
    static std::optional<gp_Pnt> PointWellInside(const TopoDS_Face& face, double margin) {
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Plane) {
            return std::nullopt;
        }
        const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
        std::vector<TopoDS_Shape> border;
        for (int i = 1; i <= edges.Extent(); ++i) {
            border.push_back(edges.FindKey(i));
        }
        const TopoDS_Shape rim = MakeGroup(border);
        std::optional<gp_Pnt> best;
        double furthest = margin;
        constexpr int kSteps = 8;
        for (int i = 1; i < kSteps; ++i) {
            for (int j = 1; j < kSteps; ++j) {
                const double u = surface.FirstUParameter() + (surface.LastUParameter() - surface.FirstUParameter()) * i / kSteps;
                const double v = surface.FirstVParameter() + (surface.LastVParameter() - surface.FirstVParameter()) * j / kSteps;
                const gp_Pnt p = surface.Value(u, v);
                if (DistanceToSurface(p, face) > 1.0e-6) {
                    continue;
                }
                if (const double distance = DistanceToSurface(p, rim); distance > furthest) {
                    furthest = distance;
                    best = p;
                }
            }
        }
        return best;
    }

    /// The features that a pattern repeats. Empty repeats the whole body.
    [[nodiscard]] std::vector<std::string> SeedsOf(const Json& seeds) const {
        std::vector<std::string> out;
        if (Kind(seeds) == "bodies") {
            return out;
        }
        for (const auto& pick : Design::PicksOf(At(seeds, "features"))) {
            const auto it = made_.find(Text(*pick.target));
            if (it == made_.end()) {
                throw Problem{"it repeats a step that is not in the part"};
            }
            out.push_back(it->second);
        }
        if (Kind(seeds) != "features" || out.empty()) {
            throw Problem{"the file does not say what it repeats"};
        }
        return out;
    }

    /// Sets the direction of a row, and returns -1 when the row goes the other way.
    double SetRow(FeatureNode& f, const gp_Dir& way, std::size_t which) const {
        const std::array mains{gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)};
        for (std::size_t i = 0; i < mains.size(); ++i) {
            if (AreParallel(mains[i], way)) {
                f.parameters[which == 0 ? param::kAxis : param::kAxis2] = static_cast<double>(i);
                return mains[i].Dot(way);
            }
        }
        for (const auto& edge : Session().ListEdges(bodyId_)) {
            const gp_Pnt start = PointOf(edge.info.start);
            const gp_Pnt end = PointOf(edge.info.end);
            if (edge.info.curveType == kernel::EdgeCurveType::Line && start.Distance(end) > kSamePlace &&
                AreParallel(gp_Dir(gp_Vec(start, end)), way)) {
                f.targetEdgeIds.resize(std::max(f.targetEdgeIds.size(), which + 1));
                f.targetEdgeIds[which] = edge.id;
                return gp_Dir(gp_Vec(start, end)).Dot(way);
            }
        }
        throw Problem{"its direction follows no edge of the part"};
    }

    void Pattern(const Json& what) {
        const Json& layout = At(what, "layout");
        const Json& value = At(layout, "value");
        const Json& left = At(what, {"instances", "value"});
        if (left.is_array() && !left.empty()) {
            throw Problem{"it leaves out some copies, which is not supported yet"};
        }
        const auto seeds = SeedsOf(At(what, "seeds"));
        const std::string kind = Kind(layout);
        if (kind == "mirror") {
            const auto plane = design_.PlaneOf(At(value, "plane"));
            if (!plane) {
                throw Problem{"the file does not say which plane it uses"};
            }
            FeatureNode f = Step(FeatureType::Mirror, "Mirror");
            f.referenceFeatureIds = seeds;
            SetPlane(f, *plane);
            AddOneOf({{f}}, false, "the copies could not be made");
            return;
        }
        if (kind == "circular") {
            Refuse(value, {{"radial", "rows of copies"}});
            const auto axis = design_.AxisOf(At(value, "axis"));
            const Json& run = At(value, "angular");
            const auto [count, step] = Spacing(At(run, "spacing"), "pitch", "span");
            if (!axis || !IsOneSided(run)) {
                throw Problem{"copies around this axis are not supported yet"};
            }
            FeatureNode f = Step(FeatureType::PatternCircular, "Circular Pattern");
            f.referenceFeatureIds = seeds;
            const double way = SetAxis(f, *axis);
            f.parameters[param::kCount] = count;
            const double total = step * kDegrees * count;
            f.parameters[param::kAngleDeg] =
                std::abs(total - 360.0) < 1.0e-6 ? 360.0 : Clean(way * step * kDegrees * (count - 1.0));
            AddOneOf({{f}}, false, "the copies could not be made");
            return;
        }
        if (kind != "linear") {
            throw Problem{"patterns of this kind are not supported yet"};
        }
        FeatureNode f = Step(FeatureType::PatternRectangular, "Rectangular Pattern");
        f.referenceFeatureIds = seeds;
        const Json* rows[] = {&At(value, "first"), &At(value, "second")};
        for (std::size_t i = 0; i < 2; ++i) {
            if (rows[i]->is_null()) {
                f.parameters[param::kCountY] = 1.0;
                continue;
            }
            const Json& run = At(*rows[i], "run");
            const auto way = Design::DirectionIn(At(*rows[i], {"direction", "resolved"}));
            if (!way || !IsOneSided(run)) {
                throw Problem{"rows of this kind are not supported yet"};
            }
            const auto [count, step] = Spacing(At(run, "spacing"), "pitch", "span");
            const double sign = SetRow(f, *way, i) > 0.0 ? 1.0 : -1.0;
            f.parameters[i == 0 ? param::kCountX : param::kCountY] = count;
            f.parameters[i == 0 ? param::kSpacingX : param::kSpacingY] = Clean(sign * step);
        }
        if (design_.IsTrue(At(value, "seed_only"))) {
            throw Problem{"rows of this kind are not supported yet"};
        }
        AddOneOf({{f}}, false, "the copies could not be made");
    }

    [[nodiscard]] static bool IsOneSided(const Json& run) {
        const std::string sides = Kind(At(run, "sides"));
        const Json& increments = At(run, "increments");
        return (sides.empty() || sides == "one") && (!increments.is_array() || increments.empty()) && At(run, "seed").is_null();
    }

    /// How many places there are, and how far it is from one to the next.
    [[nodiscard]] std::pair<double, double> Spacing(const Json& spacing, const char* pitch, const char* span) const {
        const Json& value = At(spacing, "value");
        const auto count = design_.Number(At(value, "count"));
        const auto step = design_.Number(At(value, pitch));
        const auto all = design_.Number(At(value, span));
        if (count && *count >= 2.0 && step) {
            return {*count, *step};
        }
        if (count && *count >= 2.0 && all && Kind(spacing) == "span") {
            return {*count, *all / (*count - 1.0)};
        }
        throw Problem{"rows of this kind are not supported yet"};
    }

    void SetPlane(FeatureNode& f, const cadir::PlaneAt& plane) {
        const std::pair<document::StandardPlane, gp_Dir> mains[] = {{document::StandardPlane::XY, gp_Dir(0, 0, 1)},
                                                                   {document::StandardPlane::XZ, gp_Dir(0, 1, 0)},
                                                                   {document::StandardPlane::YZ, gp_Dir(1, 0, 0)}};
        for (const auto& [main, normal] : mains) {
            if (!AreParallel(normal, plane.normal)) {
                continue;
            }
            const double offset = Along(normal, plane.origin);
            if (std::abs(offset) < 1.0e-6) {
                f.parameters[param::kPlane] = AsNumber(main);
                return;
            }
            FeatureNode work = NewFeature(FeatureType::WorkPlane, "Work Plane");
            work.outputBodyId.clear();
            work.targetBodyId.clear();
            work.parameters = {{param::kPlane, AsNumber(main)}, {param::kOffset, Clean(offset)}};
            if (Add({work}, std::nullopt)) {
                f.referenceFeatureId = work.id;
                return;
            }
        }
        for (const auto& face : Session().ListFaces(bodyId_)) {
            if (face.info.surfaceType == kernel::FaceSurfaceType::Plane && AreParallel(DirectionOf(face.info.normal), plane.normal) &&
                std::abs(Along(plane.normal, PointOf(face.info.centroid)) - Along(plane.normal, plane.origin)) < kSamePlace) {
                f.toolBodyId = bodyId_;
                f.toolFaceId = face.id;
                return;
            }
        }
        throw Problem{"its plane follows no face of the part"};
    }

    /// Returns -1 when the axis that was found points the other way.
    double SetAxis(FeatureNode& f, const gp_Ax1& axis) const {
        const gp_Lin line(axis);
        const std::array mains{gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)};
        for (std::size_t i = 0; i < mains.size(); ++i) {
            if (AreParallel(mains[i], axis.Direction()) && line.Distance(gp_Pnt()) < 1.0e-6) {
                f.parameters[param::kAxis] = static_cast<double>(i);
                return mains[i].Dot(axis.Direction()) > 0.0 ? 1.0 : -1.0;
            }
        }
        const ShapeMap faces = SubShapes(Body(), TopAbs_FACE);
        for (const auto& face : Session().ListFaces(bodyId_)) {
            const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(face.currentIndex + 1)));
            if (surface.GetType() == GeomAbs_Cylinder && AreParallel(surface.Cylinder().Axis().Direction(), axis.Direction()) &&
                line.Distance(surface.Cylinder().Location()) < 1.0e-5) {
                f.toolBodyId = bodyId_;
                f.toolFaceId = face.id;
                return surface.Cylinder().Axis().Direction().Dot(axis.Direction()) > 0.0 ? 1.0 : -1.0;
            }
        }
        throw Problem{"copies around this axis are not supported yet"};
    }

    const Design& design_;
    TopoDS_Shape original_;
    std::string bodyId_;
    Deadline deadline_;
    std::string name_; // Of the step that is being made
    bool isPartlyRead_ = false; // Whether the file says more about it than could be read
    std::string lastSketch_; // The one before the step
    std::vector<std::string> nextSketches_; // Those between the step and the next one
    std::optional<cadir::SheetRule> rule_;
    std::size_t sheet_ = 0;
    bool otherSheets_ = false;
    std::map<std::string, PlacedSketch> sketches_;
    std::map<std::string, std::string> made_; // Features by the IDs of their steps
};

} // namespace

kernel::Result<RebuiltHistory> RebuildHistory(std::string_view cadir, const kernel::Shape& original,
                                              const RecognitionOptions& options) {
    using Out = kernel::Result<RebuiltHistory>;
    const TopoDS_Shape& part = kernel::OcctShape(original);
    if (SolidsIn(part).size() != 1) {
        return Out::Failure("Only the history of a single solid can be rebuilt");
    }
    try {
        const Design design(cadir);
        if (design.Steps().empty()) {
            return Out::Failure("The file has no design history");
        }
        const auto begin = std::chrono::steady_clock::now();
        RebuiltHistory best;
        for (std::size_t sheet = 0;; ++sheet) {
            RecognitionOptions left = options;
            left.secondsAtMost -= std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
            if (sheet > 0 && left.secondsAtMost <= 0.0) {
                break;
            }
            Replay replay(design, part, left, sheet);
            auto out = replay.Run();
            if (options.cancelled != nullptr && *options.cancelled) {
                return Out::Failure("Cancelled");
            }
            if (out.steps == 0) {
                return Out::Failure("The file has no design history");
            }
            if (out.problem.empty()) {
                const auto comparison = CompareSolids(original, kernel::FromOcctShape(replay.Body()));
                if (comparison) {
                    out.comparison = comparison.value;
                    out.complete = out.comparison.Matches();
                }
                if (!out.complete) {
                    out.problem = "The rebuilt shape is not the same as the one in the file";
                }
            }
            const bool goOn = !out.complete && replay.HasOtherSheets();
            if (sheet == 0 || out.complete || out.rebuilt > best.rebuilt) {
                best = std::move(out);
            }
            if (!goOn) {
                break;
            }
        }
        return Out::Success(std::move(best));
    } catch (const Json::exception&) {
        return Out::Failure("The design history could not be read");
    } catch (const Standard_Failure&) {
        return Out::Failure("The design history could not be rebuilt");
    }
}

} // namespace spark3d::recognition
