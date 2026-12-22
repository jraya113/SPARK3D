#include "spark3d/aircraft/fuselage.hpp"

#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <cmath>
#include <utility>

namespace spark3d::aircraft {

kernel::Result<kernel::Shape> MakeFuselage(const std::vector<FuselageSection>& sections) {
    using Out = kernel::Result<kernel::Shape>;
    if (sections.size() < 2) {
        return Out::Failure("A fuselage needs at least a nose and a tail");
    }
    std::vector<kernel::Shape> outlines;
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const FuselageSection& s = sections[i];
        if (!(s.widthMm > 0.0) || !(s.heightMm > 0.0) || !std::isfinite(s.widthMm + s.heightMm + s.zMm)) {
            return Out::Failure("Every section of a fuselage needs a width and a height");
        }
        if (!std::isfinite(s.xMm) || (i > 0 && !(s.xMm > sections[i - 1].xMm))) {
            return Out::Failure("The sections of a fuselage must go from the nose to the tail");
        }
        const kernel::ProfileCurve oval{
            kernel::SketchCurveKind::Ellipse, {{0.0, 0.0}, {0.5 * s.widthMm, 0.0}}, 0.5 * s.heightMm};
        auto outline = kernel::MakeProfileFaces({oval}, {{s.xMm, 0.0, s.zMm}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}});
        if (!outline) {
            return outline;
        }
        outlines.push_back(std::move(outline.value));
    }
    return kernel::LoftSections(outlines, false);
}

} // namespace spark3d::aircraft
