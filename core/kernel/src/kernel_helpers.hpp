#pragma once

#include "occt_helpers.hpp"

#include <NCollection_List.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>

#include <string>

// Private to core/kernel: what the files behind KernelAdapter share.
namespace spark3d::kernel::detail {

using ShapeList = NCollection_List<TopoDS_Shape>;

inline constexpr double kEps = 1.0e-9;

/// These four return false for a direction without length.
bool NormalizeVec(const Vec3& v, Vec3& out);
bool MakeAx2(const Plane3& plane, gp_Ax2& out);
bool MakeAx2FromAxis(const Axis3& axis, gp_Ax2& out);
bool MakeAx1(const Axis3& axis, gp_Ax1& out);

std::string FormatFailure(const char* op, const Standard_Failure& ex);

/// Several processors only pay off for large shapes. For small ones, starting them takes longer than the work.
bool HasFaces(const TopoDS_Shape& shape, int least);

/// Open CASCADE calls every face without a surface invalid, but a mesh has nothing else.
/// GuardLibrary only catches faults on its own thread, so a shape that may be damaged must stay on that one.
bool IsValidTopology(const TopoDS_Shape& shape, bool parallel = true);

/// The shape, or a failure that starts with `op` when the shape is null or invalid.
Result<Shape> CheckResult(const char* op, const TopoDS_Shape& shape, bool parallel = true);

int SubShapeCount(const TopoDS_Shape& shape, TopAbs_ShapeEnum type);
int CountSolids(const TopoDS_Shape& shape);
double VolumeOf(const TopoDS_Shape& shape);

} // namespace spark3d::kernel::detail
