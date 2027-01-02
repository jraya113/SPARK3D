#include "point_inside.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepClass3d_SolidClassifier.hxx>

#include <vector>

namespace spark3d::kernel {

std::optional<gp_Pnt> PointInside(const Shape& solid) {
    constexpr int kRows = 3;
    std::vector<gp_Pnt> places;
    for (int face = 0; face < SubShapes(UnwrapShape(solid), TopAbs_FACE).Extent() && places.size() < 60; ++face) {
        for (const SurfacePlace& place : KernelAdapter::SampleFace(solid, face, kRows)) {
            places.push_back(ToPoint(place.at));
        }
    }
    BRepClass3d_SolidClassifier classifier(UnwrapShape(solid));
    for (std::size_t i = 0; i < places.size(); ++i) {
        for (std::size_t j = places.size(); --j > i;) {
            const gp_Pnt middle((places[i].XYZ() + places[j].XYZ()) * 0.5);
            classifier.Perform(middle, 1.0e-4);
            if (classifier.State() == TopAbs_IN) {
                return middle;
            }
        }
    }
    return std::nullopt;
}

} // namespace spark3d::kernel
