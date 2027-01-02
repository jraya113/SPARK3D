#include "spark3d/kernel/body_inertia.hpp"

#include "spark3d/kernel/mass_properties.hpp"
#include "occt_helpers.hpp"

#include <gp_Mat.hxx>

namespace spark3d::kernel {

Result<BodyInertia> InertiaOf(const Shape& shape) {
    using Out = Result<BodyInertia>;
    if (shape.IsNull()) {
        return Out::Failure("There is no body to weigh");
    }
    return Guarded("The mass of the body cannot be found", [&]() {
        const GProp_GProps props = VolumeProperties(UnwrapShape(shape));
        if (!(props.Mass() > 1.0e-9)) {
            return Out::Failure("The body is not closed, so it has no mass");
        }
        const gp_Pnt center = props.CentreOfMass();
        const gp_Mat m = props.MatrixOfInertia(); // Around the center
        return Out::Success({props.Mass(), {center.X(), center.Y(), center.Z()}, m(1, 1), m(2, 2), m(3, 3), m(1, 2), m(1, 3), m(2, 3)});
    });
}

} // namespace spark3d::kernel
