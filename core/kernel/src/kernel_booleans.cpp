#include "spark3d/kernel/kernel_adapter.hpp"

#include "kernel_helpers.hpp"
#include "topology_tracker.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Shape.hxx>

namespace spark3d::kernel {

using namespace detail;

Result<Shape> KernelAdapter::Boolean(
    const Shape& lhs,
    const Shape& rhs,
    BooleanOp op,
    TopologyHistory* history) {
    if (lhs.IsNull() || rhs.IsNull()) {
        return Result<Shape>::Failure("Boolean: operands must not be null");
    }
    try {
        TopologyTracker tracker(UnwrapShape(lhs), history);
        TopoDS_Shape result;
        const char* opName = "Boolean";
        switch (op) {
        case BooleanOp::Fuse: {
            opName = "Boolean(Fuse)";
            result = RunBoolean<BRepAlgoAPI_Fuse>(UnwrapShape(lhs), UnwrapShape(rhs), &tracker);
            if (result.IsNull()) {
                return Result<Shape>::Failure("Boolean(Fuse): OCCT algorithm failed");
            }
            break;
        }
        case BooleanOp::Cut: {
            opName = "Boolean(Cut)";
            result = RunBoolean<BRepAlgoAPI_Cut>(UnwrapShape(lhs), UnwrapShape(rhs), &tracker);
            if (result.IsNull()) {
                return Result<Shape>::Failure("Boolean(Cut): OCCT algorithm failed");
            }
            break;
        }
        case BooleanOp::Common: {
            opName = "Boolean(Common)";
            result = RunBoolean<BRepAlgoAPI_Common>(UnwrapShape(lhs), UnwrapShape(rhs), &tracker);
            if (result.IsNull()) {
                return Result<Shape>::Failure("Boolean(Common): OCCT algorithm failed");
            }
            break;
        }
        }
        return tracker.Finish(CheckResult(opName, result));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Boolean", ex));
    }
}

} // namespace spark3d::kernel
