#include "face_graph.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/solid_options.hpp"
#include "size_rule.hpp"
#include "steps.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_HSequence.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Solid.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::recognition {

namespace {

constexpr double kSameLevel = 1.0e-4;
constexpr std::size_t kMostLayers = 8;

/// What lies between two levels of a part.
struct Layer {
    double from = 0.0, to = 0.0;
    std::vector<int> faces;
};

/// Cuts the part where its flat faces and the borders of the others lie. Empty when a face reaches over more than one.
std::vector<Layer> LayersAlong(const FaceGraph& graph, const gp_Dir& direction) {
    std::vector<double> levels;
    const auto isCap = [&](const GraphFace& face) { return face.type == GeomAbs_Plane && AreParallel(face.normal, direction); };
    for (const auto& face : graph.faces) {
        if (isCap(face)) {
            levels.push_back(Along(direction, face.middle));
        }
    }
    for (const auto& edge : graph.edges) {
        const Extent reach = ExtentAlong(edge.edge, direction);
        if (reach.Length() < kSameLevel) {
            levels.push_back(0.5 * (reach.low + reach.high));
        }
    }
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end(), [](double a, double b) { return b - a < 2.0 * kSameLevel; }), levels.end());
    if (levels.size() < 2 || levels.size() > kMostLayers + 1) {
        return {};
    }
    std::vector<Layer> out(levels.size() - 1);
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i].from = levels[i];
        out[i].to = levels[i + 1];
    }
    for (int f = 0; f < graph.Count(); ++f) {
        if (isCap(graph.Face(f))) {
            continue;
        }
        // The box of a free form is too large, so its edges tell where it lies.
        Extent reach{1.0e100, -1.0e100};
        for (const int e : graph.Face(f).edges) {
            const Extent edge = ExtentAlong(graph.Edge(e).edge, direction);
            reach = {std::min(reach.low, edge.low), std::max(reach.high, edge.high)};
        }
        const auto layer = std::find_if(out.begin(), out.end(), [&](const Layer& each) {
            return std::abs(each.from - reach.low) < 3.0 * kSameLevel && std::abs(each.to - reach.high) < 3.0 * kSameLevel;
        });
        if (layer == out.end()) {
            return {};
        }
        layer->faces.push_back(f);
    }
    return std::any_of(out.begin(), out.end(), [](const Layer& each) { return each.faces.empty(); }) ? std::vector<Layer>() : out;
}

/// The flat face that the faces of a layer leave open at one of its ends. Null when it has holes.
TopoDS_Shape SectionAt(const FaceGraph& graph, const Layer& layer, double level, const gp_Dir& direction) {
    occ::handle<NCollection_HSequence<TopoDS_Shape>> edges = new NCollection_HSequence<TopoDS_Shape>();
    for (const int f : layer.faces) {
        for (const int e : graph.Face(f).edges) {
            const Extent reach = ExtentAlong(graph.Edge(e).edge, direction);
            if (std::abs(reach.low - level) < 3.0 * kSameLevel && std::abs(reach.high - level) < 3.0 * kSameLevel) {
                edges->Append(graph.Edge(e).edge);
            }
        }
    }
    const auto wires = ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1.0e-4, false);
    if (wires.IsNull() || wires->Length() != 1) {
        return {};
    }
    const BRepBuilderAPI_MakeFace face(gp_Pln(PointOn(TopoDS::Edge(edges->Value(1)), 0.0), direction), TopoDS::Wire(wires->Value(1)), true);
    return face.IsDone() ? TopoDS_Shape(face.Face()) : TopoDS_Shape();
}

TopoDS_Shape SolidOf(const FaceGraph& graph, const Layer& layer, const TopoDS_Shape& bottom, const TopoDS_Shape& top) {
    BRepBuilderAPI_Sewing sewing(1.0e-4);
    for (const int f : layer.faces) {
        sewing.Add(graph.Face(f).face);
    }
    sewing.Add(bottom);
    sewing.Add(top);
    sewing.Perform();
    const ShapeMap shells = SubShapes(sewing.SewedShape(), TopAbs_SHELL);
    if (shells.Extent() != 1 || sewing.NbFreeEdges() != 0) {
        return {};
    }
    TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(shells.FindKey(1))).Solid();
    BRepLib::OrientClosedSolid(solid);
    return solid;
}

/// The volume of a loft, and where its center lies along it.
struct Balance {
    double volume = 0.0, center = 0.0;
};

Balance BalanceOf(const TopoDS_Shape& solid, const gp_Dir& direction) {
    GProp_GProps mass;
    BRepGProp::VolumeProperties(solid, mass, 1.0e-7);
    return {std::abs(mass.Mass()), Along(direction, mass.CentreOfMass())};
}

/// How strongly the sides of a loft leave its ends, so that it gets the shape of `wanted`.
std::optional<LoftStep> WithWeights(LoftStep step, const TopoDS_Shape& wanted, const Deadline& deadline) {
    const Balance goal = BalanceOf(wanted, step.direction);
    const auto missed = [&](double start, double end) -> std::optional<std::array<double, 2>> {
        step.startWeight = start;
        step.endWeight = end;
        const TopoDS_Shape made = SolidOf(step);
        if (made.IsNull()) {
            return std::nullopt;
        }
        const Balance is = BalanceOf(made, step.direction);
        return std::array{(is.volume - goal.volume) / goal.volume, (is.center - goal.center) / step.length};
    };
    double start = 1.0, end = 1.0;
    for (int i = 0; i < 8 && !deadline.Passed(); ++i) {
        const auto here = missed(start, end);
        if (!here) {
            return std::nullopt;
        }
        if (std::abs((*here)[0]) < 2.0e-7 && std::abs((*here)[1]) < 2.0e-7) {
            break;
        }
        constexpr double kNudge = 1.0e-2;
        const auto more = missed(start + kNudge, end), later = missed(start, end + kNudge);
        if (!more || !later) {
            return std::nullopt;
        }
        const double a = ((*more)[0] - (*here)[0]) / kNudge, b = ((*later)[0] - (*here)[0]) / kNudge;
        const double c = ((*more)[1] - (*here)[1]) / kNudge, d = ((*later)[1] - (*here)[1]) / kNudge;
        const double determinant = a * d - b * c;
        if (std::abs(determinant) < 1.0e-12) {
            return std::nullopt;
        }
        start = std::clamp(start - (d * (*here)[0] - b * (*here)[1]) / determinant, 0.05, 5.0);
        end = std::clamp(end - (a * (*here)[1] - c * (*here)[0]) / determinant, 0.05, 5.0);
    }
    step.startWeight = Clean(start);
    step.endWeight = Clean(end);
    return step;
}

std::optional<LoftStep> AsLoft(const FaceGraph& graph, const Layer& layer, const gp_Dir& direction, const Deadline& deadline) {
    LoftStep step;
    step.direction = direction;
    step.length = layer.to - layer.from;
    step.bottom = SectionAt(graph, layer, layer.from, direction);
    step.top = SectionAt(graph, layer, layer.to, direction);
    if (step.bottom.IsNull() || step.top.IsNull()) {
        return std::nullopt;
    }
    const TopoDS_Shape wanted = SolidOf(graph, layer, step.bottom, step.top);
    if (wanted.IsNull()) {
        return std::nullopt;
    }
    const auto fits = [&](const LoftStep& each) { return AreSame(SolidOf(each), wanted, 1.0e-4 * AreaOf(wanted)); };
    if (fits(step)) {
        return step;
    }
    const auto weighted = WithWeights(step, wanted, deadline);
    return weighted && fits(*weighted) ? weighted : std::nullopt;
}

/// How much a side leans inwards along the direction, in degrees. None when it does not lean the same everywhere.
std::optional<double> LeanOf(const GraphFace& face, const gp_Dir& direction) {
    if (face.type == GeomAbs_Cylinder && !AreParallel(face.axis, direction)) {
        return std::nullopt;
    }
    if (face.type == GeomAbs_Cone ? !AreParallel(face.axis, direction) : face.type != GeomAbs_Plane && face.type != GeomAbs_Cylinder) {
        return std::nullopt;
    }
    return std::asin(std::clamp(face.normal.Dot(direction), -1.0, 1.0)) * 180.0 / std::numbers::pi;
}

/// A layer whose sides all lean at the same angle.
std::optional<PrismStep> AsTapered(const FaceGraph& graph, const Layer& layer, const gp_Dir& direction) {
    constexpr double kSameLean = 1.0e-3;
    constexpr double kMostLean = 60.0;
    std::optional<double> lean;
    for (const int f : layer.faces) {
        const auto here = LeanOf(graph.Face(f), direction);
        if (!here || std::abs(*here) > kMostLean || (lean && std::abs(*here - *lean) > kSameLean)) {
            return std::nullopt;
        }
        lean = lean ? lean : here;
    }
    if (!lean || std::abs(*lean) < kSameLean) {
        return std::nullopt;
    }
    PrismStep step;
    step.profile = SectionAt(graph, layer, layer.from, direction);
    step.end = SectionAt(graph, layer, layer.to, direction);
    step.direction = direction;
    step.length = layer.to - layer.from;
    step.taper = Clean(*lean);
    if (step.profile.IsNull() || step.end.IsNull()) {
        return std::nullopt;
    }
    const TopoDS_Shape wanted = SolidOf(graph, layer, step.profile, step.end);
    return !wanted.IsNull() && AreSame(SolidOf(step), wanted, 1.0e-4 * AreaOf(wanted)) ? std::optional(step) : std::nullopt;
}

std::vector<Step> ExplainAlong(const FaceGraph& graph, const gp_Dir& direction, const Deadline& deadline) {
    std::vector<Step> out;
    bool hasSlant = false;
    for (const auto& layer : LayersAlong(graph, direction)) {
        const bool isStraight = std::all_of(layer.faces.begin(), layer.faces.end(), [&](int f) {
            const GraphFace& face = graph.Face(f);
            return (face.type == GeomAbs_Plane && ArePerpendicular(face.normal, direction)) || (face.type == GeomAbs_Cylinder && AreParallel(face.axis, direction));
        });
        if (isStraight) {
            PrismStep step;
            step.profile = SectionAt(graph, layer, layer.from, direction);
            step.direction = direction;
            step.length = layer.to - layer.from;
            if (step.profile.IsNull()) {
                return {};
            }
            out.emplace_back().what = std::move(step); // GCC takes a moved Step for one without values.
        } else if (auto tapered = AsTapered(graph, layer, direction)) {
            hasSlant = true;
            out.emplace_back().what = std::move(*tapered);
        } else if (auto loft = AsLoft(graph, layer, direction, deadline)) {
            hasSlant = true;
            out.emplace_back().what = std::move(*loft);
        } else {
            return {};
        }
    }
    return hasSlant ? out : std::vector<Step>();
}

} // namespace

TopoDS_Shape SolidOf(const PrismStep& step) {
    if (step.taper == 0.0) {
        return Extruded(step.profile, step.direction, step.length);
    }
    const auto way = ToVec(step.direction);
    const auto made = kernel::ExtrudeTapered(kernel::FromOcctShape(step.profile),
                                             {way.x * step.length, way.y * step.length, way.z * step.length}, step.taper);
    return made ? kernel::OcctShape(made.value) : TopoDS_Shape();
}

std::optional<PrismStep> AsTapered(const FaceGraph& graph) {
    std::vector<gp_Dir> known;
    for (const auto& face : graph.faces) {
        if (face.type != GeomAbs_Plane || std::any_of(known.begin(), known.end(), [&](const auto& d) { return AreParallel(d, face.normal); })) {
            continue;
        }
        known.push_back(face.normal);
        const auto layers = LayersAlong(graph, face.normal);
        if (layers.size() != 1) {
            continue;
        }
        if (auto found = Try(std::optional<PrismStep>(), [&] { return AsTapered(graph, layers.front(), face.normal); })) {
            return found;
        }
    }
    return std::nullopt;
}

TopoDS_Shape SolidOf(const LoftStep& step) {
    const std::vector sections{kernel::FromOcctShape(step.bottom), kernel::FromOcctShape(step.top)};
    kernel::LoftSpec spec;
    spec.startWeight = step.startWeight;
    spec.endWeight = step.endWeight;
    spec.startNormal = spec.endNormal = ToVec(step.direction);
    const bool isPlain = spec.startWeight == 0.0 && spec.endWeight == 0.0;
    const auto made = isPlain ? kernel::LoftSections(sections, false) : kernel::LoftSectionsWith(sections, spec);
    return made ? kernel::OcctShape(made.value) : TopoDS_Shape();
}

std::vector<Step> ExplainLayers(const FaceGraph& graph, const Deadline& deadline) {
    std::vector<gp_Dir> known;
    for (const auto& face : graph.faces) {
        if (face.type != GeomAbs_Plane || std::any_of(known.begin(), known.end(), [&](const auto& d) { return AreParallel(d, face.normal); })) {
            continue;
        }
        known.push_back(face.normal);
        // Upward where that can be said
        const bool isDown = face.normal.X() + face.normal.Y() + face.normal.Z() < 0.0;
        auto found = Try(std::vector<Step>(), [&] { return ExplainAlong(graph, isDown ? face.normal.Reversed() : face.normal, deadline); });
        if (!found.empty() || deadline.Passed()) {
            return found;
        }
    }
    return {};
}

} // namespace spark3d::recognition
