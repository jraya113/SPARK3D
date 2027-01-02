#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"

#include "kernel_helpers.hpp"
#include "spark3d/kernel/mass_properties.hpp"
#include "topology_tracker.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <GeomLib.hxx>
#include <Geom_BoundedSurface.hxx>
#include <Geom_Surface.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>

#include <cmath>
#include <string>
#include <vector>

namespace spark3d::kernel {

using namespace detail;

Result<Shape> KernelAdapter::BoundaryPatch(const std::vector<Shape>& boundaryEdges) {
    if (boundaryEdges.empty()) {
        return Result<Shape>::Failure("BoundaryPatch: no boundary edges provided");
    }
    try {
        BRepBuilderAPI_MakeWire wireMaker;
        BRepOffsetAPI_MakeFilling filler;
        int edgeCount = 0;
        for (const auto& s : boundaryEdges) {
            if (s.IsNull()) continue;
            for (TopExp_Explorer exp(UnwrapShape(s), TopAbs_EDGE); exp.More(); exp.Next()) {
                const TopoDS_Edge edge = TopoDS::Edge(exp.Current());
                wireMaker.Add(edge);
                filler.Add(edge, GeomAbs_C0);
                ++edgeCount;
            }
        }
        if (edgeCount == 0) {
            return Result<Shape>::Failure("BoundaryPatch: no edges found in inputs");
        }
        if (wireMaker.IsDone()) {
            BRepBuilderAPI_MakeFace faceMaker(wireMaker.Wire(), true);
            if (faceMaker.IsDone()) {
                return CheckResult("BoundaryPatch", faceMaker.Face());
            }
        }
        filler.Build();
        if (!filler.IsDone()) {
            return Result<Shape>::Failure("BoundaryPatch: surface filling failed");
        }
        return CheckResult("BoundaryPatch", filler.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("BoundaryPatch", ex));
    }
}

Result<Shape> KernelAdapter::LoftedSurface(const std::vector<Shape>& sections) {
    if (sections.size() < 2) {
        return Result<Shape>::Failure("LoftedSurface: at least two section wires are required");
    }
    try {
        BRepOffsetAPI_ThruSections thru(false, false);
        for (const auto& sec : sections) {
            if (sec.IsNull()) continue;
            const TopoDS_Shape& s = UnwrapShape(sec);
            if (s.ShapeType() == TopAbs_WIRE) {
                thru.AddWire(TopoDS::Wire(s));
            } else {
                TopExp_Explorer wExp(s, TopAbs_WIRE);
                if (wExp.More()) {
                    thru.AddWire(TopoDS::Wire(wExp.Current()));
                } else {
                    BRepBuilderAPI_MakeWire mw;
                    for (TopExp_Explorer eExp(s, TopAbs_EDGE); eExp.More(); eExp.Next()) {
                        mw.Add(TopoDS::Edge(eExp.Current()));
                    }
                    if (mw.IsDone()) {
                        thru.AddWire(mw.Wire());
                    }
                }
            }
        }
        thru.Build();
        if (!thru.IsDone()) {
            return Result<Shape>::Failure("LoftedSurface: thru-sections loft failed");
        }
        return CheckResult("LoftedSurface", thru.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("LoftedSurface", ex));
    }
}

Result<Shape> KernelAdapter::TrimSurface(const Shape& surface, const Shape& cuttingTool) {
    if (surface.IsNull() || cuttingTool.IsNull()) {
        return Result<Shape>::Failure("TrimSurface: null input shape");
    }
    try {
        const TopoDS_Shape trimmed =
            RunBoolean<BRepAlgoAPI_Cut>(UnwrapShape(surface), UnwrapShape(cuttingTool));
        if (trimmed.IsNull()) {
            return Result<Shape>::Failure("TrimSurface: surface cut failed");
        }
        return CheckResult("TrimSurface", trimmed);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("TrimSurface", ex));
    }
}

Result<Shape> KernelAdapter::ExtendSurface(const Shape& surfaceFace, double extensionMm) {
    if (surfaceFace.IsNull() || extensionMm <= kEps) {
        return Result<Shape>::Failure("ExtendSurface: invalid surface or extension length");
    }
    try {
        TopExp_Explorer exp(UnwrapShape(surfaceFace), TopAbs_FACE);
        if (!exp.More()) {
            return Result<Shape>::Failure("ExtendSurface: input contains no face");
        }
        const TopoDS_Face face = TopoDS::Face(exp.Current());
        opencascade::handle<Geom_Surface> surf = BRep_Tool::Surface(face);
        opencascade::handle<Geom_BoundedSurface> bsurf =
            opencascade::handle<Geom_BoundedSurface>::DownCast(surf);
        if (!bsurf.IsNull()) {
            GeomLib::ExtendSurfByLength(bsurf, extensionMm, 1, true, true);
            GeomLib::ExtendSurfByLength(bsurf, extensionMm, 1, false, true);
            BRepBuilderAPI_MakeFace mf(bsurf, 1.0e-6);
            if (mf.IsDone()) {
                return CheckResult("ExtendSurface", mf.Face());
            }
        }
        // Planar fallback: rebuild face with expanded UV bounds.
        double uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
        BRepTools::UVBounds(face, uMin, uMax, vMin, vMax);
        BRepBuilderAPI_MakeFace mf(surf,
                                   uMin - extensionMm, uMax + extensionMm,
                                   vMin - extensionMm, vMax + extensionMm, 1.0e-6);
        if (!mf.IsDone()) {
            return Result<Shape>::Failure("ExtendSurface: failed to rebuild extended face");
        }
        return CheckResult("ExtendSurface", mf.Face());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ExtendSurface", ex));
    }
}

Result<Shape> KernelAdapter::StitchSurfaces(
    const std::vector<Shape>& faces,
    double tolerance,
    bool makeSolid) {
    if (faces.empty()) {
        return Result<Shape>::Failure("StitchSurfaces: no faces provided");
    }
    try {
        BRepBuilderAPI_Sewing sewer(tolerance);
        for (const auto& s : faces) {
            if (!s.IsNull()) {
                sewer.Add(UnwrapShape(s));
            }
        }
        sewer.Perform();
        const TopoDS_Shape sewn = sewer.SewedShape();
        if (sewn.IsNull()) {
            return Result<Shape>::Failure("StitchSurfaces: sewing produced null shape");
        }
        if (makeSolid) {
            TopoDS_Shell closedShell;
            if (sewn.ShapeType() == TopAbs_SHELL) {
                closedShell = TopoDS::Shell(sewn);
            } else {
                TopExp_Explorer sExp(sewn, TopAbs_SHELL);
                if (sExp.More()) {
                    closedShell = TopoDS::Shell(sExp.Current());
                }
            }
            if (!closedShell.IsNull() && BRep_Tool::IsClosed(closedShell)) {
                BRepBuilderAPI_MakeSolid solidMaker(closedShell);
                if (solidMaker.IsDone()) {
                    return CheckResult("StitchSurfaces", solidMaker.Solid());
                }
            }
        }
        return CheckResult("StitchSurfaces", sewn);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("StitchSurfaces", ex));
    }
}

Result<Shape> KernelAdapter::ThickenSurface(const Shape& surface, double thickness) {
    if (surface.IsNull() || std::abs(thickness) <= kEps) {
        return Result<Shape>::Failure("ThickenSurface: invalid surface or thickness");
    }
    try {
        BRepOffsetAPI_MakeThickSolid maker;
        GuardLibrary([&] { maker.MakeThickSolidBySimple(UnwrapShape(surface), thickness); });
        if (!maker.IsDone() || maker.Shape().IsNull()) {
            return Result<Shape>::Failure("ThickenSurface: offset thicken failed");
        }
        TopoDS_Shape thick = maker.Shape();
        const int solidCount = CountSolids(thick);
        if (solidCount != 1) {
            return Result<Shape>::Failure(
                "ThickenSurface: expected one solid, got " + std::to_string(solidCount));
        }
        GProp_GProps props;
        BRepGProp::VolumeProperties(thick, props);
        if (props.Mass() < 0.0) {
            thick.Reverse(); // Thickening against the normal builds the solid inside out.
        }
        return CheckResult("ThickenSurface", thick);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ThickenSurface", ex));
    }
}

} // namespace spark3d::kernel
