#include "spark3d/kernel/sculpt.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BOPAlgo_MakerVolume.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepTools.hxx>
#include <NCollection_List.hxx>

#include <algorithm>
#include <set>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;

constexpr const char* kFailure = "The surfaces could not be joined to a solid";

double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? volume.value : 0.0;
}

/// Every closed space between the faces of the shapes, each as a solid.
std::vector<Shape> SpacesBetween(const std::vector<Shape>& shapes) {
    NCollection_List<TopoDS_Shape> arguments;
    for (const auto& shape : shapes) {
        arguments.Append(CopyOf(UnwrapShape(shape)));
    }
    BOPAlgo_MakerVolume maker;
    maker.SetArguments(arguments);
    maker.SetIntersect(true);
    maker.SetAvoidInternalShapes(true);
    maker.SetRunParallel(false);
    maker.Perform();
    std::vector<Shape> spaces;
    if (maker.HasErrors()) {
        return spaces;
    }
    const ShapeMap solids = SubShapes(maker.Shape(), TopAbs_SOLID);
    for (int i = 1; i <= solids.Extent(); ++i) {
        spaces.push_back(WrapShape(solids.FindKey(i)));
    }
    return spaces;
}

/// How much of a space lies in the body, from 0 to 1.
double ShareInside(const Shape& space, const Shape& body) {
    const double all = VolumeOf(space);
    const auto common = KernelAdapter::Boolean(space, body, BooleanOp::Common);
    return common && all > 0.0 ? VolumeOf(common.value) / all : 0.0;
}

Out United(const std::vector<Shape>& spaces, const char* none) {
    if (spaces.empty()) {
        return Out::Failure(none);
    }
    const auto all = UniteSolids(spaces);
    return all ? Checked(UnwrapShape(all.value), kFailure) : all;
}

std::vector<Shape> With(std::vector<Shape> surfaces, const Shape& body) {
    surfaces.push_back(body);
    return surfaces;
}

/// Points a little in front of a face, spread over it.
std::vector<gp_Pnt> PointsInFront(const TopoDS_Face& face, double distance) {
    constexpr int kRows = 7;
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    const BRepAdaptor_Surface surface(face);
    std::vector<gp_Pnt> points;
    for (int i = 0; i < kRows * kRows; ++i) {
        const double u = u0 + (u1 - u0) * (i % kRows + 0.5) / kRows;
        const double v = v0 + (v1 - v0) * (static_cast<double>(i / kRows) + 0.5) / kRows;
        if (BRepClass_FaceClassifier(face, gp_Pnt2d(u, v), kNear).State() != TopAbs_IN) {
            continue;
        }
        gp_Pnt at;
        gp_Vec alongU;
        gp_Vec alongV;
        surface.D1(u, v, at, alongU, alongV);
        gp_Vec normal = alongU.Crossed(alongV);
        if (normal.Magnitude() < 1.0e-12) {
            continue;
        }
        normal.Normalize();
        points.push_back(at.Translated(normal * (face.Orientation() == TopAbs_REVERSED ? -distance : distance)));
    }
    return points;
}

} // namespace

Result<Shape> SpaceBetween(const std::vector<Shape>& surfaces) {
    return Guarded(kFailure, [&]() -> Out {
        return United(SpacesBetween(surfaces), "The surfaces leave a gap, so they do not enclose a space");
    });
}

Result<Shape> SpaceBeside(const Shape& body, const std::vector<Shape>& surfaces) {
    return Guarded(kFailure, [&]() -> Out {
        std::vector<Shape> outside;
        for (const auto& space : SpacesBetween(With(surfaces, body))) {
            if (ShareInside(space, body) < 0.5) {
                outside.push_back(space);
            }
        }
        return United(outside, "The surfaces and the body do not enclose a space");
    });
}

Result<Shape> PiecesBehind(const Shape& body, const std::vector<Shape>& surfaces, bool otherSide) {
    return Guarded(kFailure, [&]() -> Out {
        std::vector<Shape> pieces;
        for (const auto& space : SpacesBetween(With(surfaces, body))) {
            if (ShareInside(space, body) > 0.5) {
                pieces.push_back(space);
            }
        }
        constexpr const char* kUncut = "The surfaces do not cut through the body";
        if (pieces.size() < 2) {
            return Out::Failure(kUncut);
        }
        std::vector<gp_Pnt> inFront;
        for (const auto& surface : surfaces) {
            const ShapeMap faces = SubShapes(UnwrapShape(surface), TopAbs_FACE);
            for (int i = 1; i <= faces.Extent(); ++i) {
                const auto more = PointsInFront(TopoDS::Face(faces.FindKey(i)), 1.0e-3);
                inFront.insert(inFront.end(), more.begin(), more.end());
            }
        }
        std::vector<Shape> chosen;
        for (const auto& piece : pieces) {
            const bool isInFront = std::any_of(inFront.begin(), inFront.end(), [&](const gp_Pnt& at) {
                return BRepClass3d_SolidClassifier(UnwrapShape(piece), at, 1.0e-6).State() == TopAbs_IN;
            });
            if (isInFront != otherSide) {
                chosen.push_back(piece);
            }
        }
        return United(chosen, kUncut);
    });
}

} // namespace spark3d::kernel
