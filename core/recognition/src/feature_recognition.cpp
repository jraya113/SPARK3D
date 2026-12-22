#include "spark3d/recognition/feature_recognition.hpp"

#include "face_graph.hpp"
#include "profile_sketch.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "steps.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <TopoDS.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <memory>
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

constexpr int kMostFaces = 3000;
constexpr std::size_t kMostSamples = 3000;

gp_Dir DirectionOf(const kernel::Vec3& v) {
    return {v.x, v.y, v.z};
}
gp_Pnt PointOf(const kernel::Vec3& v) {
    return {v.x, v.y, v.z};
}

/// Whether a body has the volume that it should. Rounded dimensions move its faces by a little.
bool HasVolume(const TopoDS_Shape& body, double wanted) {
    return !body.IsNull() && std::abs(VolumeOf(body) - wanted) <= std::max(2.0e-6 * wanted, 3.0e-5 * AreaOf(body));
}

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

/// Turns the steps into features of a document of its own, and checks every one of them.
class Builder {
public:
    explicit Builder(const RecognitionOptions& options)
        : options_(options), nextNumber_(options.firstFeatureNumber) {}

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
        return std::visit([&](const auto& what) { return Make(what, step.volume); }, step.what);
    }

    /// For the steps of the base shape, which only fit as a whole.
    [[nodiscard]] bool ApplyBase(const std::vector<Step>& steps, double volume) {
        for (const auto& step : steps) {
            if (!std::visit([&](const auto& what) { return Make(what, std::nullopt); }, step.what)) {
                return false;
            }
        }
        return HasVolume(Body(), volume);
    }

    [[nodiscard]] const std::vector<FeatureNode>& Features() const { return features_; }
    [[nodiscard]] const FeatureCounts& Counts() const { return counts_; }
    [[nodiscard]] TopoDS_Shape Body() const {
        const auto shape = session_->GetBodyShape(options_.bodyId);
        return shape ? kernel::OcctShape(shape.value) : TopoDS_Shape();
    }

private:
    FeatureNode NewFeature(FeatureType type, const std::string& name) {
        FeatureNode f;
        f.id = "feat_" + std::to_string(nextNumber_++);
        f.type = type;
        f.name = name + " " + std::to_string(++names_[name]);
        if (features_.empty()) {
            f.outputBodyId = type == FeatureType::Sketch ? "" : options_.bodyId;
        } else {
            f.targetBodyId = type == FeatureType::Sketch ? "" : options_.bodyId;
        }
        return f;
    }
    [[nodiscard]] bool HasBody() const { return !session_->ListBodies().empty(); }

    void SetBody(FeatureNode& f) const {
        f.outputBodyId = HasBody() ? "" : options_.bodyId;
        f.targetBodyId = HasBody() ? options_.bodyId : "";
    }

    /// Adds features that belong together. Takes them back when the body gets another volume.
    bool Add(const std::vector<FeatureNode>& nodes, std::optional<double> volume) {
        if (!session_->AddFeatures(nodes).ok) {
            return false;
        }
        if (volume && !HasVolume(Body(), *volume)) {
            session_->Undo();
            return false;
        }
        for (const auto& node : nodes) {
            features_.push_back(*session_->GetFeature(node.id));
        }
        return true;
    }

    /// Puts a sketch on the face of the body that lies there, so that it moves along with the face.
    /// Without one, it goes on a plane of its own.
    [[nodiscard]] FeatureNode SketchAt(const gp_Pnt& at, const gp_Dir& normal, Plane3& plane) {
        FeatureNode f = NewFeature(FeatureType::Sketch, "Sketch");
        SetBody(f);
        f.outputBodyId.clear();
        f.targetBodyId.clear();
        const TopoDS_Shape body = HasBody() ? Body() : TopoDS_Shape();
        const ShapeMap faces = SubShapes(body, TopAbs_FACE);
        if (HasBody()) {
            double closest = 1.0e-4;
            for (const auto& face : session_->ListFaces(options_.bodyId)) {
                if (face.info.surfaceType != kernel::FaceSurfaceType::Plane ||
                    !AreParallel(DirectionOf(face.info.normal), normal) ||
                    std::abs(Along(normal, PointOf(face.info.centroid)) - Along(normal, at)) > 1.0e-4) {
                    continue;
                }
                const double distance = DistanceToSurface(at, faces.FindKey(face.currentIndex + 1));
                if (distance < closest) {
                    closest = distance;
                    f.targetBodyId = options_.bodyId;
                    f.targetFaceId = face.id;
                }
            }
        }
        if (f.targetFaceId.empty()) {
            const std::pair<document::StandardPlane, gp_Dir> mains[] = {
                {document::StandardPlane::XY, gp_Dir(0, 0, 1)},
                {document::StandardPlane::XZ, gp_Dir(0, 1, 0)},
                {document::StandardPlane::YZ, gp_Dir(1, 0, 0)}};
            f.parameters[param::kPlane] = static_cast<double>(document::StandardPlane::Free);
            f.plane = {ToVec(at), ToVec(normal), ToVec(gp_Dir(gp_Ax2(at, normal).XDirection()))};
            for (const auto& [main, direction] : mains) {
                if (AreParallel(direction, normal)) {
                    f.parameters[param::kPlane] = static_cast<double>(main);
                    f.parameters[param::kOffset] = Clean(Along(direction, at));
                }
            }
        }
        f.sketch = std::make_shared<const document::SketchData>();
        const auto found = session_->PlaneForSketch(f);
        plane = found ? found.value : f.plane;
        return f;
    }

    bool Make(const PrismStep& step, std::optional<double> volume) {
        const Names before = Save();
        const TopoDS_Face first = TopoDS::Face(SubShapes(step.profile, TopAbs_FACE).FindKey(1));
        Plane3 plane;
        FeatureNode sketch = SketchAt(PointIn(first), step.direction, plane);
        ProfileSketch drawing(plane);
        drawing.AddFaces(step.profile);
        sketch.sketch = std::make_shared<const document::SketchData>(drawing.Finish());

        const bool cut = step.op == kernel::BooleanOp::Cut;
        FeatureNode f = NewFeature(FeatureType::ExtrudeSketch, cut ? "Pocket" : "Extrusion");
        SetBody(f);
        f.referenceFeatureId = sketch.id;
        f.booleanOp = step.op;
        const auto side = DirectionOf(plane.normal).Dot(step.direction) > 0.0 ? document::ExtrudeSide::AlongNormal
                                                                              : document::ExtrudeSide::AgainstNormal;
        f.parameters = {{param::kDistance, Clean(step.length)}, {param::kSide, static_cast<double>(side)}};
        // A cut to the end stays one when the body grows, but it must not reach anything else.
        if (step.through) {
            FeatureNode through = f;
            through.parameters[param::kExtent] = static_cast<double>(document::ExtrudeExtent::ThroughAll);
            const double wanted = volume ? *volume : CurrentVolume() - AreaOf(step.profile) * step.length;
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

    bool Make(const TurnStep& step, std::optional<double> volume) {
        const Names before = Save();
        Plane3 plane;
        FeatureNode sketch = SketchAt(step.axis.Location(), step.normal, plane);
        ProfileSketch drawing(plane);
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
        ProfileSketch drawing(plane);
        for (const auto& place : step.places) {
            drawing.AddMark(place);
        }
        sketch.sketch = std::make_shared<const document::SketchData>(drawing.Finish());

        FeatureNode f = NewFeature(FeatureType::Hole, "Hole");
        SetBody(f);
        f.referenceFeatureId = sketch.id;
        const auto& spec = step.spec;
        f.parameters = {{param::kKind, static_cast<double>(spec.type)},
                        {param::kDiameter, Clean(spec.diameter)},
                        {param::kDepth, Clean(spec.depth)},
                        {param::kThroughAll, spec.throughAll ? 1.0 : 0.0},
                        {param::kFlipped, DirectionOf(plane.normal).Dot(step.into) > 0.0 ? 1.0 : 0.0}};
        if (spec.type == HoleType::Counterbore) {
            f.parameters[param::kHeadDiameter] = Clean(spec.cboreDiameter);
            f.parameters[param::kHeadDepth] = Clean(spec.cboreDepth);
        } else if (spec.type == HoleType::Countersink) {
            f.parameters[param::kHeadDiameter] = Clean(spec.csinkDiameter);
            f.parameters[param::kHeadAngleDeg] = Clean(spec.csinkAngleDeg);
        }
        if (spec.pointAngleDeg > 0.0) {
            f.parameters[param::kPointAngleDeg] = Clean(spec.pointAngleDeg);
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
        for (const auto& edge : session_->ListEdges(options_.bodyId)) {
            const TopoDS_Edge candidate = TopoDS::Edge(edges.FindKey(edge.currentIndex + 1));
            // The body may have an edge in several pieces.
            const bool wanted = std::any_of(step.edges.begin(), step.edges.end(), [&](const TopoDS_Edge& sharp) {
                return Try(false, [&] {
                    return DistanceToSurface(PointOn(candidate, 0.5), sharp) < 1.0e-4 &&
                           DistanceToSurface(PointOn(candidate, 0.2), sharp) < 1.0e-4;
                });
            });
            if (wanted) {
                f.targetEdgeIds.push_back(edge.id);
            }
        }
        if (step.chamfer) {
            f.parameters[param::kDistance] = Clean(step.size);
            if (step.secondSize > 0.0) {
                f.parameters[param::kDistance2] = Clean(step.secondSize);
                f.parameters[param::kFlipped] = step.flipped ? 1.0 : 0.0;
            }
        } else {
            f.parameters[param::kRadius] = Clean(step.size);
        }
        if (f.targetEdgeIds.empty() || !Add({f}, volume)) {
            Restore(before);
            return false;
        }
        ++(step.chamfer ? counts_.chamfers : counts_.fillets);
        return true;
    }

    [[nodiscard]] double CurrentVolume() const {
        const TopoDS_Shape body = Body();
        return body.IsNull() ? 0.0 : VolumeOf(body);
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
        return surface.Value(0.5 * (u0 + u1), 0.5 * (v0 + v1));
    }

    using Names = std::pair<int, std::map<std::string, int>>;
    [[nodiscard]] Names Save() const { return {nextNumber_, names_}; }
    void Restore(const Names& names) { std::tie(nextNumber_, names_) = names; }

    RecognitionOptions options_;
    std::unique_ptr<document::DocumentSession> session_ = std::make_unique<document::DocumentSession>();
    std::vector<FeatureNode> features_;
    FeatureCounts counts_;
    std::map<std::string, int> names_; // How often each was used
    int nextNumber_ = 1;
};

} // namespace

bool Comparison::Matches() const {
    const auto near = [](double a, double b, double tolerance) {
        return std::abs(a - b) <= tolerance * std::max(std::abs(a), std::abs(b));
    };
    return near(originalVolume, rebuiltVolume, 1.0e-5) && near(originalArea, rebuiltArea, 1.0e-4) && largestGap <= 0.001;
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
            for (const auto& p : SurfacePoints(*from)) {
                out.largestGap = std::max(out.largestGap, DistanceToSurface(p, *to));
            }
        }
        return Out::Success(out);
    });
}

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
        // Takes off what was added last, until only the base shape is left.
        std::vector<Peeled> peeled;
        TopoDS_Shape core = part;
        const Deadline peeling(0.6 * options.secondsAtMost, options.cancelled); // The base shape needs time as well.
        using Peel = std::vector<Peeled> (*)(const TopoDS_Shape&, const Deadline&);
        constexpr Peel kPeels[] = {PeelBlends, PeelHoles, PeelPockets};
        // Each one gets another chance after one of the others found something.
        for (std::size_t i = 0, idle = 0; idle < std::size(kPeels) && !peeling.Passed(); i = (i + 1) % std::size(kPeels)) {
            auto found = kPeels[i](core, peeling);
            idle = found.empty() ? idle + 1 : 1;
            if (!found.empty()) {
                core = found.back().rest;
                std::move(found.begin(), found.end(), std::back_inserter(peeled));
            }
        }
        std::reverse(peeled.begin(), peeled.end());

        // Builds it again in the right order. Where that fails, the shape up to there stays fixed.
        const auto base = ExplainBase(core, deadline);
        Builder builder(options);
        bool complete = !base.empty() && builder.ApplyBase(base, VolumeOf(core));
        if (!complete && !builder.StartWithShape(core)) {
            return Out::Failure("The base shape could not be kept");
        }
        for (const auto& item : peeled) {
            if (deadline.Cancelled()) {
                break;
            }
            if (!builder.Apply(item.step)) {
                complete = false;
                if (!builder.StartWithShape(item.step.result)) {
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
        return Out::Success(std::move(out));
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
    return RecognizeFeatures(shape.value, options);
}

} // namespace spark3d::recognition
