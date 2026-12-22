#include "sheet_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace spark3d::sheetmetal {

namespace {

/// A flat face and one of its straight edges.
struct Border {
    int face = -1;
    gp_Vec normal;
    gp_Vec inwards; // Along the face, away from the edge
};

/// A straight edge between two flat faces that are not in one plane.
struct Crease {
    int edge = -1;
    gp_Pnt from;
    gp_Pnt to;
    gp_Vec along;
    double length = 0.0;
    Border sides[2];
    double turn = 0.0; // Radians a sheet bends here
    bool isConvex = true;
    bool isOnOutline = true; // Of both faces, so not at a hole

    [[nodiscard]] bool Touches(int face) const { return sides[0].face == face || sides[1].face == face; }
    [[nodiscard]] const Border& Of(int face) const { return sides[sides[0].face == face ? 0 : 1]; }
    [[nodiscard]] bool HasEnd(const gp_Pnt& p) const {
        return p.Distance(from) < kLengthTolerance || p.Distance(to) < kLengthTolerance;
    }
};

std::vector<Crease> FindCreases(const TopoDS_Shape& solid) {
    std::vector<Crease> creases;
    const ShapeMap faces = SubShapes(solid, TopAbs_FACE);
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    for (int i = 1; i <= owners.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(owners.FindKey(i));
        const auto& around = owners(i);
        const BRepAdaptor_Curve curve(edge);
        if (curve.GetType() != GeomAbs_Line || around.Extent() != 2) {
            continue;
        }
        Crease crease;
        crease.edge = i - 1;
        crease.from = curve.Value(curve.FirstParameter());
        crease.to = curve.Value(curve.LastParameter());
        crease.along = gp_Vec(crease.from, crease.to).Normalized();
        crease.length = crease.from.Distance(crease.to);
        bool isFlat = true;
        int n = 0;
        for (const auto& shape : around) {
            const TopoDS_Face face = TopoDS::Face(shape);
            const auto inside = PointInside(face);
            isFlat = isFlat && inside && BRepAdaptor_Surface(face, false).GetType() == GeomAbs_Plane;
            if (!isFlat) {
                break;
            }
            Border& border = crease.sides[n++];
            border.face = faces.FindIndex(face) - 1;
            border.normal = gp_Vec(inside->normal);
            // An edge runs so that the face lies to its left, seen from outside.
            const ShapeMap own = SubShapes(face, TopAbs_EDGE);
            TopoDS_Edge oriented = TopoDS::Edge(own(own.FindIndex(edge)));
            const gp_Vec run = oriented.Orientation() == TopAbs_REVERSED ? -crease.along : crease.along;
            border.inwards = border.normal.Crossed(run);
            const TopoDS_Wire outline = BRepTools::OuterWire(face);
            crease.isOnOutline = crease.isOnOutline && SubShapes(outline, TopAbs_EDGE).Contains(edge);
        }
        if (!isFlat || crease.sides[0].face == crease.sides[1].face) {
            continue;
        }
        crease.turn = crease.sides[0].normal.Angle(crease.sides[1].normal);
        crease.isConvex = crease.sides[0].inwards.Dot(crease.sides[1].normal) < 0.0;
        if (crease.turn > kAngleTolerance) {
            creases.push_back(crease);
        }
    }
    return creases;
}

/// The faces of the sheet and the creases that hold them together.
struct Layout {
    std::set<int> faces;
    std::vector<Crease> bends;
    std::vector<Crease> cuts; // Between two faces of the sheet
};

kernel::Result<Layout> Arrange(const std::vector<Crease>& creases, const ConvertSpec& spec) {
    using Out = kernel::Result<Layout>;
    Layout layout;
    layout.faces.insert(spec.baseFace);
    const auto isPicked = [&](const Crease& crease) {
        return std::find(spec.bendEdges.begin(), spec.bendEdges.end(), crease.edge) != spec.bendEdges.end();
    };
    for (const int edge : spec.bendEdges) {
        if (std::none_of(creases.begin(), creases.end(), [&](const Crease& c) { return c.edge == edge; })) {
            return Out::Failure("A bend needs a straight edge between two flat faces");
        }
    }
    std::set<int> bent;
    while (true) {
        const Crease* next = nullptr;
        for (const auto& crease : creases) {
            const bool first = layout.faces.contains(crease.sides[0].face);
            const bool second = layout.faces.contains(crease.sides[1].face);
            const bool isWanted = spec.bendEdges.empty() ? crease.isOnOutline : isPicked(crease);
            if (first != second && isWanted && (!next || crease.length > next->length + kLengthTolerance)) {
                next = &crease;
            }
        }
        if (!next) {
            break;
        }
        layout.faces.insert(next->sides[0].face);
        layout.faces.insert(next->sides[1].face);
        layout.bends.push_back(*next);
        bent.insert(next->edge);
    }
    if (layout.bends.empty()) {
        return Out::Failure("No edge beside the base face can be bent");
    }
    for (const auto& crease : creases) {
        if (bent.contains(crease.edge)) {
            continue;
        }
        if (isPicked(crease)) {
            return Out::Failure("The picked edges do not lead back to the base face, or close a ring that has to "
                                "stay open somewhere");
        }
        if (layout.faces.contains(crease.sides[0].face) && layout.faces.contains(crease.sides[1].face)) {
            layout.cuts.push_back(crease);
        }
    }
    return Out::Success(std::move(layout));
}

class Converter {
public:
    Converter(TopoDS_Shape solid, const ConvertSpec& spec, Layout layout)
        : solid_(std::move(solid)), spec_(spec), layout_(std::move(layout)), radius_(std::max(spec.radiusMm, 0.01)) {}

    [[nodiscard]] kernel::Result<TopoDS_Shape> Run() const {
        using Out = kernel::Result<TopoDS_Shape>;
        std::vector<TopoDS_Shape> parts;
        const ShapeMap faces = SubShapes(solid_, TopAbs_FACE);
        for (const int index : layout_.faces) {
            const TopoDS_Shape plate = Plate(TopoDS::Face(faces(index + 1)), index);
            if (plate.IsNull() || VolumeOf(plate) < kLengthTolerance) {
                return Out::Failure("A face is too small for the bends beside it");
            }
            parts.push_back(plate);
        }
        for (const auto& bend : layout_.bends) {
            parts.push_back(Bend(bend));
            if (parts.back().IsNull()) {
                return Out::Failure("A bend could not be made");
            }
        }
        double volume = 0.0;
        for (const auto& part : parts) {
            volume += VolumeOf(part);
        }
        const TopoDS_Shape sheet = JoinAll(parts);
        if (sheet.IsNull() || OnlySolid(sheet).IsNull()) {
            return Out::Failure("The sheet would fall apart. Use a smaller bend radius or thickness");
        }
        if (VolumeOf(sheet) < volume * (1.0 - 1.0e-5)) {
            return Out::Failure("The walls would run into each other. Use a smaller bend radius or thickness");
        }
        return Out::Success(sheet);
    }

private:
    /// The radius of the bend on the side of the solid's own faces.
    [[nodiscard]] double SkinRadius(const Crease& bend) const {
        return bend.isConvex != spec_.outwards ? radius_ + spec_.thicknessMm : radius_;
    }
    [[nodiscard]] double Setback(const Crease& bend) const {
        return SkinRadius(bend) * std::tan(0.5 * bend.turn);
    }

    /// Cuts away what lies beyond the plane halfway between the two walls of an open edge.
    [[nodiscard]] TopoDS_Shape TrimAt(const TopoDS_Shape& part, const Crease& cut, int face) const {
        const Border& own = cut.Of(face);
        const Border& other = cut.sides[&own == &cut.sides[0] ? 1 : 0];
        const gp_Vec towards = (own.inwards - other.inwards).Normalized();
        const gp_Vec up = cut.along.Crossed(towards);
        const double size = 4.0 * (spec_.thicknessMm + radius_ + spec_.gapMm) / std::max(std::cos(0.5 * cut.turn), 0.1);
        const gp_Pnt base = cut.from.Translated(cut.along * -size + towards * (0.5 * spec_.gapMm));
        BRepBuilderAPI_MakePolygon ring(base.Translated(up * size), base.Translated(up * -size),
                                        base.Translated(up * -size - towards * size),
                                        base.Translated(up * size - towards * size), true);
        const TopoDS_Shape tool = BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(ring.Wire(), true).Face(),
                                                        cut.along * (cut.length + 2.0 * size))
                                      .Shape();
        return CutAway(part, tool);
    }

    [[nodiscard]] TopoDS_Shape Plate(const TopoDS_Face& face, int index) const {
        const auto inside = PointInside(face);
        const gp_Vec through = gp_Vec(inside->normal) * (spec_.outwards ? spec_.thicknessMm : -spec_.thicknessMm);
        TopoDS_Shape plate = BRepPrimAPI_MakePrism(BRepBuilderAPI_Copy(face).Shape(), through).Shape();
        if (!spec_.outwards) {
            plate = Overlap(plate, solid_);
        }
        for (const auto& bend : layout_.bends) {
            if (bend.Touches(index)) {
                const gp_Vec back = bend.Of(index).inwards * Setback(bend);
                BRepBuilderAPI_MakePolygon ring(bend.from, bend.to, bend.to.Translated(back),
                                                bend.from.Translated(back), true);
                plate = CutAway(plate, BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(ring.Wire(), true).Face(), through)
                                           .Shape());
            }
        }
        for (const auto& cut : layout_.cuts) {
            if (cut.Touches(index)) {
                plate = TrimAt(plate, cut, index);
            }
        }
        return plate;
    }

    [[nodiscard]] TopoDS_Shape Bend(const Crease& bend) const {
        const Border& first = bend.sides[0];
        const double skin = SkinRadius(bend);
        const double other = skin > radius_ + 0.5 * spec_.thicknessMm ? radius_ : radius_ + spec_.thicknessMm;
        const gp_Vec toCenter = bend.isConvex ? -first.normal : first.normal;
        const gp_Pnt start = bend.from.Translated(first.inwards * Setback(bend));
        const gp_Pnt center = start.Translated(toCenter * skin);
        const gp_Pnt end = bend.from.Translated(bend.sides[1].inwards * Setback(bend));
        const gp_Vec armA = gp_Vec(center, start).Normalized();
        const gp_Vec armB = gp_Vec(center, end).Normalized();
        const gp_Vec armM = (armA + armB).Normalized();
        const auto arc = [&](double r) {
            return BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(center.Translated(armA * r), center.Translated(armM * r),
                                                              center.Translated(armB * r))
                                               .Value())
                .Edge();
        };
        const auto side = [&](const gp_Vec& arm) {
            return BRepBuilderAPI_MakeEdge(center.Translated(arm * skin), center.Translated(arm * other)).Edge();
        };
        BRepBuilderAPI_MakeWire ring;
        ring.Add(arc(skin));
        ring.Add(side(armB));
        ring.Add(arc(other));
        ring.Add(side(armA));
        TopoDS_Shape strip =
            BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(ring.Wire(), true).Face(), bend.along * bend.length).Shape();
        for (const auto& cut : layout_.cuts) {
            if (!cut.HasEnd(bend.from) && !cut.HasEnd(bend.to)) {
                continue;
            }
            for (const auto& border : bend.sides) {
                if (cut.Touches(border.face)) {
                    strip = TrimAt(strip, cut, border.face);
                }
            }
        }
        return strip;
    }

    TopoDS_Shape solid_;
    ConvertSpec spec_;
    Layout layout_;
    double radius_;
};

} // namespace

kernel::Result<SheetEdit> SheetMetalEngine::ConvertSolid(const kernel::Shape& solid, const ConvertSpec& spec) {
    using Out = kernel::Result<SheetEdit>;
    const TopoDS_Solid original = OnlySolid(kernel::OcctShape(solid));
    if (original.IsNull()) {
        return Out::Failure("Only a body that is one solid piece can become a sheet");
    }
    if (spec.thicknessMm <= 0.0 || spec.radiusMm < 0.0 || spec.gapMm <= 0.0) {
        return Out::Failure("The thickness and the gap must be positive, and the bend radius not negative");
    }
    const ShapeMap faces = SubShapes(original, TopAbs_FACE);
    if (spec.baseFace < 0 || spec.baseFace >= faces.Extent() ||
        BRepAdaptor_Surface(TopoDS::Face(faces(spec.baseFace + 1)), false).GetType() != GeomAbs_Plane) {
        return Out::Failure("Select a flat face that stays in place");
    }
    return Guarded("The solid could not be turned into a sheet", [&] {
        const TopoDS_Shape copy = BRepBuilderAPI_Copy(original).Shape();
        auto layout = Arrange(FindCreases(copy), spec);
        if (!layout) {
            return Out::Failure(layout.error);
        }
        const auto sheet = Converter(copy, spec, std::move(layout.value)).Run();
        if (!sheet) {
            return Out::Failure(sheet.error);
        }
        kernel::Shape made = kernel::ShapeFromOcct(sheet.value);
        if (!kernel::KernelAdapter::Validate(made).isValid) {
            return Out::Failure("The sheet has faults. Use a smaller bend radius or thickness");
        }
        return Out::Success({made, TraceMoved(original, sheet.value, {gp_Trsf()})});
    });
}

} // namespace spark3d::sheetmetal
