#pragma once

#include "solid_helpers.hpp"
#include "spark3d/kernel/smooth_fillets.hpp"

#include <Geom_BSplineSurface.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>

#include <algorithm>
#include <functional>
#include <vector>

// Private to core/kernel: what the special kinds of rounded edges share.
namespace spark3d::kernel::rounding {

using Out = Result<Shape>;
using ShapeList = NCollection_List<TopoDS_Shape>;
using FacesOfEdges = NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher>;

inline constexpr double kFit = 5.0e-8;   // How far a fitted surface may lie from its cross-sections

struct Pole {
    gp_XYZ at;
    double weight = 1.0;
};

using Section = std::vector<Pole>;

/// The poles of the cross-section at a place along a surface. False where there is none.
using SectionAt = std::function<bool(double, Section&)>;

double VolumeOf(const TopoDS_Shape& shape);

/// Where the faces and edges of a shape are in a later one. `now` says what each of them became.
template <typename Now> TopologyHistory Followed(const TopoDS_Shape& before, const TopoDS_Shape& after, const Now& now) {
    TopologyHistory steps;
    for (const TopAbs_ShapeEnum type : {TopAbs_FACE, TopAbs_EDGE}) {
        const ShapeMap from = SubShapes(before, type);
        const ShapeMap to = SubShapes(after, type);
        for (int i = 1; i <= from.Extent(); ++i) {
            std::vector<int>& images = (type == TopAbs_FACE ? steps.faces : steps.edges).emplace_back();
            for (const TopoDS_Shape& image : now(from.FindKey(i))) {
                if (const int index = to.FindIndex(image); index > 0) {
                    images.push_back(index - 1);
                }
            }
            std::sort(images.begin(), images.end());
            images.erase(std::unique(images.begin(), images.end()), images.end());
        }
    }
    return steps;
}

/// A curve that poles of a cross-section make, one after the other.
struct Across {
    int count = 0;
    int degree = 0;
    std::vector<double> knots;
};

/// The surfaces that follow cross-sections between two places along v. Each cross-section is the poles of
/// the curves of `curves`. A closed surface comes back to its start at `to`. The surfaces go through the
/// cross-sections at as many places as it takes to follow all others to within `fit`. At `breaks` the
/// cross-sections change their course less evenly than elsewhere.
std::vector<Handle(Geom_BSplineSurface)> Swept(const SectionAt& section, double from, double to, bool closed,
                                               const std::vector<Across>& curves, double fit = kFit,
                                               std::vector<double> breaks = {});

} // namespace spark3d::kernel::rounding
