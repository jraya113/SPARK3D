#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include "brep_words.hpp"
#include "checked_brep.hpp"
#include "kernel_helpers.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepTools.hxx>
#include <Standard_Failure.hxx>

#include <ios>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace spark3d::kernel {

using namespace detail;

Result<Shape> KernelAdapter::DeepCopy(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("DeepCopy: input shape is null");
    }
    try {
        BRepBuilderAPI_Copy copier(UnwrapShape(shape), true);
        return Result<Shape>::Success(WrapShape(copier.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("DeepCopy", ex));
    }
}

Result<std::string> KernelAdapter::SerializeBrep(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<std::string>::Failure("SerializeBrep: input shape is null");
    }
    try {
        std::ostringstream oss;
        BRepTools::Write(UnwrapShape(shape), oss);
        if (!oss) {
            return Result<std::string>::Failure("SerializeBrep: stream write failed");
        }
        return Result<std::string>::Success(oss.str());
    } catch (const Standard_Failure& ex) {
        return Result<std::string>::Failure(FormatFailure("SerializeBrep", ex));
    }
}

Result<Shape> KernelAdapter::DeserializeBrep(std::string_view brepText) {
    if (brepText.empty()) {
        return Result<Shape>::Failure("DeserializeBrep: empty BREP payload");
    }
    if (HasOverlongWord(brepText)) {
        return Result<Shape>::Failure("DeserializeBrep: the shape is damaged");
    }
    try {
        Result<Shape> result;
        GuardLibrary([&] { // Even the check of a damaged shape can use a curve that is not there.
            result = CheckResult("DeserializeBrep", ReadCheckedBrep(brepText), false);
        });
        return result;
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("DeserializeBrep", ex));
    } catch (const std::ios_base::failure&) {
        return Result<Shape>::Failure("DeserializeBrep: the shape is damaged");
    }
}

Result<std::string> KernelAdapter::SerializeBrepWithoutDisplay(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<std::string>::Failure("SerializeBrepWithoutDisplay: input shape is null");
    }
    try {
        std::ostringstream out;
        BRepTools::Write(UnwrapShape(shape), out, IsMesh(shape), false, TopTools_FormatVersion_CURRENT);
        if (!out) {
            return Result<std::string>::Failure("SerializeBrepWithoutDisplay: stream write failed");
        }
        return Result<std::string>::Success(std::move(out).str());
    } catch (const Standard_Failure& ex) {
        return Result<std::string>::Failure(FormatFailure("SerializeBrepWithoutDisplay", ex));
    }
}

} // namespace spark3d::kernel
