#include "spark3d/recognition/feature_recognition.hpp"

#include "face_graph.hpp"
#include "arms.hpp"
#include "feature_list.hpp"
#include "form_steps.hpp"
#include "profile_sketch.hpp"
#include "repeats.hpp"
#include "shared_sizes.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/sketch/sketch_editor.hpp"
#include "steps.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <TopoDS.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::recognition {

namespace {

using document::FeatureNode;
using document::FeatureType;
using kernel::HoleType;
using kernel::KernelAdapter;
using kernel::Plane3;
using kernel::Shape;
namespace param = document::param;

constexpr double kShareOfTurn = 0.4; // Of the time that is left, for one look for blends, holes or pockets
constexpr double kMostMoved = 6.0; // By round numbers, as a multiple of what one size may change
constexpr int kMostFaces = 3000;
constexpr std::size_t kMostSamples = 3000;

/// Points all over the surface: on every edge and inside every face.
std::vector<gp_Pnt> SurfacePoints(const TopoDS_Shape& shape) {
    std::vector<gp_Pnt> out;
    const ShapeMap edges = SubShapes(shape, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edges.FindKey(i));
        for (const double t : {0.0, 0.29, 0.61}) {
            if (const auto p = Try(std::optional<gp_Pnt>(), [&] { return std::optional(PointOn(edge, t)); })) {
                out.push_back(*p);
            }
        }
    }
    const ShapeMap faces = SubShapes(shape, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
        double u0 = 0.0;
        double u1 = 0.0;
        double v0 = 0.0;
        double v1 = 0.0;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        const BRepTopAdaptor_FClass2d inside(face, 1.0e-7);
        const BRepAdaptor_Surface surface(face);
        for (const double u : {0.17, 0.5, 0.83}) {
            for (const double v : {0.23, 0.5, 0.77}) {
                const gp_Pnt2d uv(u0 + u * (u1 - u0), v0 + v * (v1 - v0));
                if (inside.Perform(uv) == TopAbs_IN) {
                    out.push_back(surface.Value(uv.X(), uv.Y()));
                }
            }
        }
    }
    if (out.size() > kMostSamples) {
        std::vector<gp_Pnt> fewer;
        for (std::size_t i = 0; i < kMostSamples; ++i) {
            fewer.push_back(out[i * out.size() / kMostSamples]);
        }
        return fewer;
    }
    return out;
}

/// Whether it has freely formed roundings, which are never exactly the same again.
bool IsOnlyClose(const Step& step) {
    const auto* blend = std::get_if<BlendStep>(&step.what);
    return blend != nullptr && blend->apart > 0.0;
}

/// Turns the steps into features of a document of its own, and checks every one of them.
class Builder : public FormSteps {
public:
    explicit Builder(const RecognitionOptions& options)
        : FormSteps(options.bodyId, options.firstFeatureNumber, {options.slack, options.roundTo}), options_(options) {}

    [[nodiscard]] bool StartWithShape(const TopoDS_Shape& shape) {
        *this = Builder(options_);
        FeatureNode f = NewFeature(FeatureType::ImportedBody, "Imported Shape");
        const auto brep = KernelAdapter::SerializeBrep(kernel::FromOcctShape(shape));
        if (!brep) {
            return false;
        }
        f.importedBrep = std::make_shared<const std::string>(brep.value);
        f.outputBodyId = options_.bodyId;
        f.targetBodyId.clear();
        return Add({std::move(f)}, VolumeOf(shape));
    }

    [[nodiscard]] bool Apply(const Step& step) {
        if (Try(false, [&] { return ApplyRepeated(step, step.volume + drift_) || ApplyArms(step, step.volume + drift_); })) {
            return true;
        }
        if (!std::visit([&](const auto& what) { return Make(what, step.volume + drift_); }, step.what)) {
            return false;
        }
        if (IsOnlyClose(step)) {
            drift_ = CurrentVolume() - step.volume;
        }
        return true;
    }

    /// For the steps of the base shape, which only fit as a whole.
    [[nodiscard]] bool ApplyBase(const std::vector<Step>& steps, double volume) {
        for (const auto& step : steps) {
            const bool isRepeated = Try(false, [&] { return ApplyRepeated(step, std::nullopt) || ApplyArms(step, std::nullopt); });
            if (!isRepeated && !std::visit([&](const auto& what) { return Make(what, std::nullopt); }, step.what)) {
                return false;
            }
        }
        return HasVolume(Body(), volume, Rule().slack);
    }

    [[nodiscard]] const FeatureCounts& Counts() const { return counts_; }

    /// Gives sizes that belong together one parameter, unless the part then comes out in another way.
    void Share(Recognition& out, const std::vector<std::string>& taken) const {
        auto features = out.features;
        auto parameters = ShareSizes(features, Session(), taken);
        document::DocumentSession trial;
        trial.SetSketchSolver(sketch::SolveConstraints);
        if (parameters.empty() || !trial.SetGlobalParameters(parameters).ok || !trial.AddFeatures(features).ok) {
            return;
        }
        const auto volume = trial.GetBodyVolume(options_.bodyId);
        if (volume && std::abs(volume.value - CurrentVolume()) <= 1.0e-7 * CurrentVolume()) {
            out.features = std::move(features);
            out.parameters = std::move(parameters);
        }
    }

private:
    /// Makes the first of several equal shapes and a pattern of it.
    bool ApplyRepeated(const Step& step, std::optional<double> volume) {
        const auto isAxis = [this](const gp_Ax1& axis) { return IsRoundAround(axis); };
        const FeatureCounts counted = counts_;
        std::optional<Repeat> repeat;
        double start = CurrentVolume(), wanted = 0.0;
        if (const auto* prism = std::get_if<PrismStep>(&step.what)) {
            const ShapeMap found = SubShapes(prism->profile, TopAbs_FACE);
            std::vector<TopoDS_Shape> faces;
            for (int i = 1; i <= found.Extent(); ++i) {
                faces.push_back(found.FindKey(i));
            }
            repeat = RepeatOfFaces(faces, prism->direction, Rule().slack, isAxis);
            if (!repeat || !HasBody()) {
                return false;
            }
            PrismStep single = *prism;
            single.profile = faces.front();
            const double part = VolumeOf(SolidOf(single));
            wanted = start + (prism->op == kernel::BooleanOp::Cut ? -part : part);
            if (!Make(single, wanted)) {
                return false;
            }
        } else if (const auto* hole = std::get_if<HoleStep>(&step.what)) {
            HoleStep single = *hole;
            repeat = RepeatOfPoints(single.places, hole->into, Rule().slack, isAxis);
            if (!repeat) {
                return false;
            }
            single.places.resize(1);
            if (!Make(single, std::nullopt)) {
                return false;
            }
        } else {
            return false;
        }
        if (!Add(PatternOf(*repeat), volume)) {
            TakeBack(2); // The sketch and what it makes
            counts_ = counted;
            return false;
        }
        ++counts_.patterns;
        return true;
    }

    /// Makes the hub of a wheel, then one arm and a pattern of it.
    bool ApplyArms(const Step& step, std::optional<double> volume) {
        const auto* prism = std::get_if<PrismStep>(&step.what);
        const auto split = prism != nullptr ? SplitArms(*prism) : std::nullopt;
        if (!split) {
            return false;
        }
        const FeatureCounts counted = counts_;
        if (!Make(split->hub, std::nullopt)) {
            return false;
        }
        Step arms = step;
        arms.what = split->arms;
        if (ApplyRepeated(arms, volume)) {
            return true;
        }
        TakeBack(2); // The sketch and what it makes
        counts_ = counted;
        return false;
    }

    [[nodiscard]] bool IsRoundAround(const gp_Ax1& axis) const { return !RoundFaceAround(axis).empty(); }

    /// A round face of the body around this axis, or empty.
    [[nodiscard]] std::string RoundFaceAround(const gp_Ax1& axis) const {
        const auto shape = Session().GetBodyShape(options_.bodyId);
        if (!shape) {
            return {};
        }
        const double reach = 1.0e-4 + 2.0 * Rule().slack;
        for (const auto& face : Session().ListFaces(options_.bodyId)) {
            if (face.info.surfaceType != kernel::FaceSurfaceType::Cylinder) {
                continue;
            }
            const auto round = kernel::DescribeCylinderFace(shape.value, face.currentIndex);
            if (round && AreParallel(DirectionOf(round.value.axis.direction), axis.Direction()) &&
                gp_Vec(PointOf(round.value.axis.origin), axis.Location()).Crossed(gp_Vec(axis.Direction())).Magnitude() < reach) {
                return face.id;
            }
        }
        return {};
    }

    /// The pattern of the last feature, with the work feature that it needs.
    [[nodiscard]] std::vector<FeatureNode> PatternOf(const Repeat& repeat) {
        const std::string original = Features().back().id;
        std::vector<FeatureNode> out;
        const auto add = [&](FeatureType type, const char* name) -> FeatureNode& {
            FeatureNode f = NewFeature(type, name);
            SetBody(f);
            f.referenceFeatureIds = {original};
            out.push_back(std::move(f));
            return out.back();
        };
        const auto mainAxis = [](const gp_Dir& direction) {
            return static_cast<double>(std::abs(direction.X()) > 0.9 ? 0 : std::abs(direction.Y()) > 0.9 ? 1 : 2);
        };
        const gp_Dir along = repeat.axis.Direction();
        const auto isMain = [&](const gp_Dir& d) { return AreParallel(d, gp_Dir(1, 0, 0)) || AreParallel(d, gp_Dir(0, 1, 0)) || AreParallel(d, gp_Dir(0, 0, 1)); };
        switch (repeat.kind) {
        case Repeat::Kind::Grid: {
            FeatureNode& f = add(FeatureType::PatternRectangular, "Pattern");
            f.parameters = {{param::kCountX, repeat.countX}, {param::kCountY, repeat.countY}, {param::kAxis, mainAxis(repeat.alongX)}, {param::kAxis2, mainAxis(repeat.alongY)}};
            // One that is not used gets a size all the same, so that a second row can be added.
            f.parameters[param::kSpacingX] = Rule().Round(repeat.countX > 1 ? repeat.stepX : repeat.stepY);
            f.parameters[param::kSpacingY] = Rule().Round(repeat.countY > 1 ? repeat.stepY : repeat.stepX);
            break;
        }
        case Repeat::Kind::Circle: {
            const std::string face = RoundFaceAround(repeat.axis);
            std::string axisId;
            if (face.empty()) {
                FeatureNode axis = NewFeature(FeatureType::WorkAxis, "Work Axis");
                axis.targetBodyId.clear();
                axis.outputBodyId.clear();
                const gp_Pnt at = repeat.axis.Location();
                axis.parameters = {{param::kAxis, mainAxis(along)}, {param::kDx, Rule().Round(at.X(), true)}, {param::kDy, Rule().Round(at.Y(), true)}, {param::kDz, Rule().Round(at.Z(), true)}};
                axisId = axis.id;
                if (!isMain(along)) {
                    return {};
                }
                out.push_back(std::move(axis));
            }
            FeatureNode& f = add(FeatureType::PatternCircular, "Pattern");
            f.parameters = {{param::kCount, repeat.countX}, {param::kAngleDeg, 360.0}};
            if (face.empty()) {
                f.referenceFeatureId = axisId;
            } else {
                f.toolBodyId = options_.bodyId;
                f.toolFaceId = face;
            }
            break;
        }
        case Repeat::Kind::Mirror: {
            FeatureNode plane = NewFeature(FeatureType::WorkPlane, "Work Plane");
            plane.targetBodyId.clear();
            plane.outputBodyId.clear();
            const double at = Rule().Round(Along(along, repeat.axis.Location()), true);
            const auto main = std::abs(along.X()) > 0.9 ? document::StandardPlane::YZ : std::abs(along.Y()) > 0.9 ? document::StandardPlane::XZ : document::StandardPlane::XY;
            plane.parameters = {{param::kPlane, static_cast<double>(main)}, {param::kOffset, at}};
            const std::string planeId = plane.id;
            if (at != 0.0) {
                out.push_back(std::move(plane));
            }
            FeatureNode& f = add(FeatureType::Mirror, "Mirror");
            if (at != 0.0) {
                f.referenceFeatureId = planeId;
            } else {
                f.parameters = {{param::kPlane, static_cast<double>(main)}};
            }
            break;
        }
        }
        return out;
    }

    bool Make(const PrismStep& step, std::optional<double> volume) {
        const Names before = Save();
        const TopoDS_Face first = TopoDS::Face(SubShapes(step.profile, TopAbs_FACE).FindKey(1));
        Plane3 plane;
        FeatureNode sketch = SketchAt(PointIn(first), step.direction, plane);
        ProfileSketch drawing(plane, Rule());
        drawing.AddFaces(step.profile);
        sketch.sketch = std::make_shared<const document::SketchData>(drawing.Finish());

        const bool cut = step.op == kernel::BooleanOp::Cut;
        FeatureNode f = NewFeature(FeatureType::ExtrudeSketch, cut ? "Pocket" : "Extrusion");
        SetBody(f);
        f.referenceFeatureId = sketch.id;
        f.booleanOp = step.op;
        const auto side = DirectionOf(plane.normal).Dot(step.direction) > 0.0 ? document::ExtrudeSide::AlongNormal
                                                                              : document::ExtrudeSide::AgainstNormal;
        f.parameters = {{param::kDistance, Rule().Round(step.length)}, {param::kSide, static_cast<double>(side)}};
        if (step.taper != 0.0) {
            f.parameters[param::kTaperDeg] = Rule().Round(step.taper);
        }
        // A cut to the end stays one when the body grows, but it must not reach anything else.
        if (step.through) {
            FeatureNode through = f;
            through.parameters[param::kExtent] = static_cast<double>(document::ExtrudeExtent::ThroughAll);
            const double wanted = volume ? *volume : CurrentVolume() - VolumeOf(SolidOf(step));
            if (Add({sketch, through}, wanted)) {
                ++counts_.pockets;
                return true;
            }
        }
        if (!Add({sketch, f}, volume)) {
            Restore(before);
            return false;
        }
        ++(cut ? counts_.pockets : counts_.extrusions);
        return true;
    }

    using FormSteps::Make;

    bool Make(const TurnStep& step, std::optional<double> volume) {
        const Names before = Save();
        Plane3 plane;
        FeatureNode sketch = SketchAt(step.axis.Location(), step.normal, plane);
        ProfileSketch drawing(plane, Rule());
        const Extent reach = ExtentAlong(step.profile, step.axis.Direction());
        gp_Ax1 axis = step.axis;
        axis.SetLocation(axis.Location().Translated(gp_Vec(axis.Direction()) *
                                                    (reach.low - Along(axis.Direction(), axis.Location()))));
        drawing.AddFaces(step.profile);
        const int line = drawing.AddAxis(axis, reach.Length());
        sketch.sketch = std::make_shared<const document::SketchData>(drawing.Finish());

        const bool cut = step.op == kernel::BooleanOp::Cut;
        FeatureNode f = NewFeature(FeatureType::RevolveSketch, cut ? "Turned Pocket" : "Revolution");
        SetBody(f);
        f.referenceFeatureId = sketch.id;
        f.booleanOp = step.op;
        f.parameters = {{param::kAngleDeg, 360.0}, {param::kAxisLine, static_cast<double>(line)}};
        if (!Add({sketch, f}, volume)) {
            Restore(before);
            return false;
        }
        ++(cut ? counts_.pockets : counts_.revolutions);
        return true;
    }

    bool Make(const HoleStep& step, std::optional<double> volume) {
        const Names before = Save();
        Plane3 plane;
        FeatureNode sketch = SketchAt(step.places.front(), step.into, plane);
        ProfileSketch drawing(plane, Rule());
        for (const auto& place : step.places) {
            drawing.AddMark(place);
        }
        sketch.sketch = std::make_shared<const document::SketchData>(drawing.Finish());

        FeatureNode f = NewFeature(FeatureType::Hole, "Hole");
        SetBody(f);
        f.referenceFeatureId = sketch.id;
        const auto& spec = step.spec;
        f.parameters = {{param::kKind, static_cast<double>(spec.type)},
                        {param::kDiameter, Rule().Round(spec.diameter)},
                        {param::kDepth, Rule().Round(spec.depth)},
                        {param::kThroughAll, spec.throughAll ? 1.0 : 0.0},
                        {param::kFlipped, DirectionOf(plane.normal).Dot(step.into) > 0.0 ? 1.0 : 0.0}};
        if (spec.type == HoleType::Counterbore) {
            f.parameters[param::kHeadDiameter] = Rule().Round(spec.cboreDiameter);
            f.parameters[param::kHeadDepth] = Rule().Round(spec.cboreDepth);
        } else if (spec.type == HoleType::Countersink) {
            f.parameters[param::kHeadDiameter] = Rule().Round(spec.csinkDiameter);
            f.parameters[param::kHeadAngleDeg] = Rule().Round(spec.csinkAngleDeg);
        }
        if (spec.pointAngleDeg > 0.0) {
            f.parameters[param::kPointAngleDeg] = Rule().Round(spec.pointAngleDeg);
        }
        if (!Add({sketch, f}, volume)) {
            Restore(before);
            return false;
        }
        counts_.holes += static_cast<int>(step.places.size());
        return true;
    }

    bool Make(const BlendStep& step, std::optional<double> volume) {
        const Names before = Save();
        FeatureNode f = NewFeature(step.chamfer ? FeatureType::Chamfer : FeatureType::Fillet,
                                   step.chamfer ? "Chamfer" : "Fillet");
        SetBody(f);
        const TopoDS_Shape body = Body();
        const ShapeMap edges = SubShapes(body, TopAbs_EDGE);
        const double reach = 1.0e-3 + 3.0 * Rule().slack;
        for (const auto& edge : Session().ListEdges(options_.bodyId)) {
            const TopoDS_Edge candidate = TopoDS::Edge(edges.FindKey(edge.currentIndex + 1));
            // The body may have an edge in several pieces.
            const bool wanted = std::any_of(step.edges.begin(), step.edges.end(), [&](const TopoDS_Edge& sharp) {
                return Try(false, [&] {
                    return DistanceToSurface(PointOn(candidate, 0.5), sharp) < reach &&
                           DistanceToSurface(PointOn(candidate, 0.2), sharp) < reach;
                });
            });
            if (wanted) {
                f.targetEdgeIds.push_back(edge.id);
            }
        }
        if (step.chamfer) {
            f.parameters[param::kDistance] = Rule().Round(step.size);
            if (step.secondSize > 0.0) {
                f.parameters[param::kDistance2] = Rule().Round(step.secondSize);
                f.parameters[param::kFlipped] = step.flipped ? 1.0 : 0.0;
            }
        } else {
            f.parameters[param::kRadius] = Rule().Round(step.size);
        }
        if (f.targetEdgeIds.empty() || !Add({f}, step.apart > 0.0 ? std::nullopt : volume)) {
            Restore(before);
            return false;
        }
        if (step.apart > 0.0 && volume && std::abs(CurrentVolume() - *volume) > step.apart + 2.0e-6 * *volume) {
            TakeBack(1);
            Restore(before);
            return false;
        }
        ++(step.chamfer ? counts_.chamfers : counts_.fillets);
        return true;
    }

    [[nodiscard]] static gp_Pnt PointIn(const TopoDS_Face& face) {
        double u0 = 0.0;
        double u1 = 0.0;
        double v0 = 0.0;
        double v1 = 0.0;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        const BRepTopAdaptor_FClass2d inside(face, 1.0e-7);
        const BRepAdaptor_Surface surface(face);
        for (const int steps : {2, 3, 7, 19}) {
            for (int i = 1; i < steps; ++i) {
                for (int j = 1; j < steps; ++j) {
                    const gp_Pnt2d uv(u0 + (u1 - u0) * i / steps, v0 + (v1 - v0) * j / steps);
                    if (inside.Perform(uv) == TopAbs_IN) {
                        return surface.Value(uv.X(), uv.Y());
                    }
                }
            }
        }
        // A thin ring slips through that.
        constexpr int kFine = 997;
        for (int i = 1; i < kFine; ++i) {
            const gp_Pnt2d uv(u0 + (u1 - u0) * i / kFine, 0.5 * (v0 + v1));
            if (inside.Perform(uv) == TopAbs_IN) {
                return surface.Value(uv.X(), uv.Y());
            }
        }
        return surface.Value(0.5 * (u0 + u1), 0.5 * (v0 + v1));
    }

    RecognitionOptions options_;
    double drift_ = 0.0; // How far the volume is off since a rounding with free forms, in mm3
};

} // namespace

bool Comparison::Matches() const {
    const auto near = [](double a, double b, double tolerance) {
        return std::abs(a - b) <= tolerance * std::max(std::abs(a), std::abs(b));
    };
    // The sides of threads are never the same to the last digit. Over the whole surface, that adds up.
    const bool sameVolume = near(originalVolume, rebuiltVolume, 1.0e-5) || std::abs(originalVolume - rebuiltVolume) <= 5.0e-5 * originalArea;
    return sameVolume && near(originalArea, rebuiltArea, 1.0e-4) && largestGap <= gapAllowed;
}

kernel::Result<Comparison> CompareSolids(const Shape& original, const Shape& rebuilt) {
    using Out = kernel::Result<Comparison>;
    const TopoDS_Shape& a = kernel::OcctShape(original);
    const TopoDS_Shape& b = kernel::OcctShape(rebuilt);
    if (SolidsIn(a).empty() || SolidsIn(b).empty()) {
        return Out::Failure("Only solids can be compared");
    }
    return Try(Out::Failure("The solids could not be compared"), [&] {
        Comparison out;
        out.originalVolume = VolumeOf(a);
        out.rebuiltVolume = VolumeOf(b);
        out.originalArea = AreaOf(a);
        out.rebuiltArea = AreaOf(b);
        for (const auto& [from, to] : {std::pair(&a, &b), std::pair(&b, &a)}) {
            const SurfaceDistance distance(*to);
            for (const auto& p : SurfacePoints(*from)) {
                out.largestGap = std::max(out.largestGap, distance.From(p));
            }
        }
        return Out::Success(out);
    });
}

namespace {

/// Builds the part from its steps, in a document of its own.
kernel::Result<Recognition> BuildSteps(const Shape& solid, const TopoDS_Shape& core, const std::vector<Step>& base,
                                       const std::vector<Step>& later, const RecognitionOptions& options, const Deadline& deadline) {
    using Out = kernel::Result<Recognition>;
    // Builds it again in the right order. Where that fails, the shape up to there stays fixed.
    Builder builder(options);
    bool complete = !base.empty() && builder.ApplyBase(base, VolumeOf(core));
    if (!complete && !builder.StartWithShape(core)) {
        return Out::Failure("The base shape could not be kept");
    }
    for (const auto& step : later) {
        if (deadline.Cancelled()) {
            break;
        }
        if (!builder.Apply(step)) {
            complete = false;
            if (!builder.StartWithShape(step.result)) {
                return Out::Failure("The base shape could not be kept");
            }
        }
    }
    if (deadline.Cancelled()) {
        return Out::Failure("Cancelled");
    }
    if (builder.Counts().Total() == 0) {
        return Out::Failure("No holes, extrusions, pockets, fillets or chamfers were found in this part");
    }
    Recognition out;
    out.features = builder.Features();
    out.counts = builder.Counts();
    out.complete = complete;
    const auto comparison = CompareSolids(solid, kernel::FromOcctShape(builder.Body()));
    if (!comparison) {
        return Out::Failure(comparison.error);
    }
    out.comparison = comparison.value;
    if (std::any_of(later.begin(), later.end(), IsOnlyClose)) {
        out.comparison.gapAllowed = 0.002;
    }
    builder.Share(out, options.takenNames);
    return Out::Success(std::move(out));
}

/// Takes off what was added last, until only the base shape is left.
class Undressing {
public:
    Undressing(TopoDS_Shape part, double slack) : core_(std::move(part)), slack_(slack) {}

    /// Each look gets another chance after one of the others found something. Without a share of the time for each,
    /// blends that nothing can take off would leave none to look for holes.
    void Run(const Deadline& deadline) {
        for (std::size_t i = 0, idle = 0; idle < kLooks.size() && !deadline.Passed(); i = (i + 1) % kLooks.size()) {
            idle = Take(i, deadline.Share(kShareOfTurn)) ? 1 : idle + 1;
        }
    }

    /// On a busy computer a share may be too short. Looks that ran out of it get more of the time that is left.
    /// False when that finds nothing either.
    bool TryAgain(const Deadline& deadline) {
        for (std::size_t i = 0; i < kLooks.size(); ++i) {
            if (isCutShort_[i] && !deadline.Passed() && Take(i, deadline.Share(0.6))) {
                Run(deadline.Share(0.6));
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] const TopoDS_Shape& Core() const { return core_; }

    /// What has to be put back on, in this order.
    [[nodiscard]] std::vector<Step> StepsFromTheCore() const {
        std::vector<Step> steps;
        std::transform(peeled_.rbegin(), peeled_.rend(), std::back_inserter(steps), [](const auto& each) { return each.step; });
        return steps;
    }

private:
    using Look = std::vector<Peeled> (*)(const TopoDS_Shape&, const Deadline&, double);
    static constexpr std::array<Look, 9> kLooks{PeelCoils, PeelShells, PeelFurnishedShells, PeelBlends, PeelBores, PeelHoles, PeelPockets, PeelGrooveBlends, PeelBlendsAtFreeForms};

    bool Take(std::size_t i, const Deadline& turn) {
        const StopBooleans stop([&turn] { return turn.Passed(); });
        auto found = kLooks[i](core_, turn, slack_);
        isCutShort_[i] = found.empty() && turn.Passed();
        if (found.empty()) {
            return false;
        }
        isCutShort_.fill(false);
        core_ = found.back().rest;
        std::move(found.begin(), found.end(), std::back_inserter(peeled_));
        return true;
    }

    TopoDS_Shape core_;
    double slack_;
    std::vector<Peeled> peeled_;
    std::array<bool, kLooks.size()> isCutShort_{};
};

} // namespace

kernel::Result<Recognition> RecognizeFeatures(const Shape& solid, const RecognitionOptions& options) {
    using Out = kernel::Result<Recognition>;
    const TopoDS_Shape& original = kernel::OcctShape(solid);
    if (SolidsIn(original).size() != 1) {
        return Out::Failure("Only a single solid can be turned into features");
    }
    if (SubShapes(original, TopAbs_FACE).Extent() > kMostFaces) {
        return Out::Failure("This part has more than " + std::to_string(kMostFaces) + " faces, which is too many");
    }
    return Try(Out::Failure("The shape of this part could not be read"), [&]() -> Out {
        const Deadline deadline(options.secondsAtMost, options.cancelled);
        const TopoDS_Shape part = Tidy(original);
        if (part.IsNull()) {
            return Out::Failure("The solid has errors, so its features can't be found");
        }
        Undressing undressing(part, options.slack);
        undressing.Run(deadline.Share(0.6)); // The base shape needs time as well.
        const auto explain = [&] {
            const StopBooleans stop([&deadline] { return deadline.Passed(); });
            return ExplainBase(undressing.Core(), deadline);
        };
        auto base = explain();
        while (base.empty() && undressing.TryAgain(deadline)) {
            base = explain();
        }
        const TopoDS_Shape core = undressing.Core();
        auto later = undressing.StepsFromTheCore();
        base = JoinEqual(base, options.slack);
        later = JoinEqual(later, options.slack);
        // Now and then round numbers do not fit together. Then finer ones may.
        for (const double share : {1.0, 0.25}) {
            RecognitionOptions rounded = options;
            rounded.slack = share * options.slack;
            if (rounded.slack > 0.0) {
                auto made = BuildSteps(solid, core, base, later, rounded, deadline);
                if (!made || made.value.comparison.largestGap <= kMostMoved * rounded.slack + 0.001) {
                    return made;
                }
            }
        }
        RecognitionOptions asMeasured = options;
        asMeasured.slack = 0.0;
        return BuildSteps(solid, core, base, later, asMeasured, deadline);
    });
}

std::string ImportOf(const document::ICommandSession& session, std::string_view bodyId) {
    for (const auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::ImportedBody && f.outputBodyId == bodyId && document::IsActive(f)) {
            return f.id;
        }
    }
    return {};
}

document::CommandResult UseFeatures(document::ICommandSession& session, const std::string& importFeatureId, const Recognition& recognition) {
    if (recognition.parameters.empty()) {
        return session.ReplaceFeature(importFeatureId, recognition.features);
    }
    const auto changed = session.Copy();
    if (auto added = changed->SetGlobalParameters(recognition.parameters); !added.ok) {
        return added;
    }
    if (auto replaced = changed->ReplaceFeature(importFeatureId, recognition.features); !replaced.ok) {
        return replaced;
    }
    return session.Adopt("Find Features", *changed);
}

kernel::Result<Recognition> RecognizeImport(const document::ICommandSession& session, std::string_view importFeatureId,
                                            const std::atomic<bool>* cancelled) {
    using Out = kernel::Result<Recognition>;
    const auto feature = session.GetFeature(importFeatureId);
    if (!feature || feature->type != FeatureType::ImportedBody || !feature->importedBrep) {
        return Out::Failure("Select a part that was imported from a file");
    }
    const auto shape = KernelAdapter::DeserializeBrep(*feature->importedBrep);
    if (!shape) {
        return Out::Failure(shape.error);
    }
    RecognitionOptions options;
    options.bodyId = feature->outputBodyId;
    options.firstFeatureNumber = session.NextFeatureNumber();
    options.cancelled = cancelled;
    for (const auto& each : session.ListGlobalParameters()) {
        options.takenNames.push_back(each.name);
    }
    return RecognizeFeatures(shape.value, options);
}

} // namespace spark3d::recognition
