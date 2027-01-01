#include "spark3d/kernel/kernel_adapter.hpp"

#include "kernel_helpers.hpp"
#include "slivers.hpp"
#include "topology_tracker.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Shape.hxx>

#include <string>
#include <utility>

namespace spark3d::kernel {

using namespace detail;

namespace {

Result<Shape> RunOnce(const Shape& lhs, const Shape& rhs, BooleanOp op, TopologyHistory* history, double nearly) {
    TopologyTracker tracker(UnwrapShape(lhs), history);
    const auto run = [&]<typename Algo>(const char* name) {
        const TopoDS_Shape result = RunBoolean<Algo>(UnwrapShape(lhs), UnwrapShape(rhs), &tracker, nearly);
        return result.IsNull() ? Result<Shape>::Failure(std::string(name) + ": OCCT algorithm failed")
                               : tracker.Finish(CheckResult(name, result));
    };
    switch (op) {
    case BooleanOp::Fuse:
        return run.template operator()<BRepAlgoAPI_Fuse>("Boolean(Fuse)");
    case BooleanOp::Cut:
        return run.template operator()<BRepAlgoAPI_Cut>("Boolean(Cut)");
    case BooleanOp::Common:
        return run.template operator()<BRepAlgoAPI_Common>("Boolean(Common)");
    }
    return Result<Shape>::Failure("Boolean: unknown operation");
}

} // namespace

Result<Shape> KernelAdapter::Boolean(
    const Shape& lhs,
    const Shape& rhs,
    BooleanOp op,
    TopologyHistory* history) {
    if (lhs.IsNull() || rhs.IsNull()) {
        return Result<Shape>::Failure("Boolean: operands must not be null");
    }
    try {
        auto made = RunOnce(lhs, rhs, op, history, 0.0);
        if (!made || !HasSlivers(UnwrapShape(made.value)) || HasSlivers(UnwrapShape(lhs)) || HasSlivers(UnwrapShape(rhs))) {
            return made;
        }
        TopologyHistory cleaner;
        auto clean = RunOnce(lhs, rhs, op, history != nullptr ? &cleaner : nullptr, kNearly);
        if (!clean || !IsCleaner(UnwrapShape(clean.value), UnwrapShape(made.value))) {
            return made;
        }
        if (history != nullptr) {
            *history = std::move(cleaner);
        }
        return clean;
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Boolean", ex));
    }
}

} // namespace spark3d::kernel
