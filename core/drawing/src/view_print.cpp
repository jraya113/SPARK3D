#include "view_print.hpp"

#include "spark3d/package/sha256.hpp"

#include <BinTools.hxx>
#include <Standard_Version.hxx>
#include <TopLoc_Location.hxx>
#include <gp_Trsf.hxx>

#include <array>
#include <bit>
#include <cstdint>
#include <sstream>

namespace spark3d::drawing::detail {

namespace {

/// Raise it when views of the same model get other lines than before, or when their files change.
constexpr int kMethod = 1;

} // namespace

ViewPrint::ViewPrint() {
    Add(static_cast<double>(kMethod));
    Add(std::string(OCC_VERSION_COMPLETE));
}

void ViewPrint::Add(double value) {
    const auto bytes = std::bit_cast<std::array<char, sizeof(double)>>(value == 0.0 ? 0.0 : value); // Not -0
    all_.append(bytes.data(), bytes.size());
}

void ViewPrint::Add(const std::string& text) {
    Add(static_cast<double>(text.size()));
    all_ += text;
}

void ViewPrint::Add(const Vec2& v) {
    Add(v.u);
    Add(v.v);
}

void ViewPrint::Add(const Vec3& v) {
    Add(v.x);
    Add(v.y);
    Add(v.z);
}

void ViewPrint::Add(const Frame& frame) {
    Add(frame.right);
    Add(frame.up);
}

void ViewPrint::AddPlace(const TopoDS_Shape& shape) {
    const gp_Trsf place = shape.Location().Transformation();
    for (int row = 1; row <= 3; ++row) {
        for (int column = 1; column <= 4; ++column) {
            Add(place.Value(row, column));
        }
    }
    Add(static_cast<double>(shape.Orientation()));
}

std::string ViewPrint::Name() const {
    return package::Sha256(all_);
}

std::string ContentOf(const TopoDS_Shape& shape) {
    std::ostringstream out(std::ios::binary);
    BinTools::Write(shape.Located(TopLoc_Location()), out, false, false, BinTools_FormatVersion_CURRENT);
    return package::Sha256(out.view());
}

} // namespace spark3d::drawing::detail
