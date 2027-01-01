#pragma once

// Keeps welds from hanging over the edges of their parts. Private to core/kernel.

#include "weld_seam.hpp"

#include <TopoDS_Shape.hxx>

#include <array>
#include <vector>

namespace spark3d::kernel::weld {

/// What lies under a weld on each side: the faces of its seams, with those that go on in the same surface.
class Ground {
public:
    Ground(const Chain& chain, const std::vector<TopoDS_Shape>& parts);

    /// How far the part goes on from `from` along its face, up to `wanted`.
    [[nodiscard]] double WidthAt(std::size_t side, const gp_Pnt& from, const gp_Vec& way, double wanted) const;

    /// A fillet without what lies beside its faces. `size` is larger than the weld is across. The same solid when
    /// nothing hangs over, or when a face is not flat.
    [[nodiscard]] TopoDS_Shape Trimmed(const TopoDS_Shape& solid, double size) const;
    /// The same for a weld that lies over both faces and the gap between them.
    [[nodiscard]] TopoDS_Shape TrimmedOverBoth(const TopoDS_Shape& solid, double size) const;

private:
    struct Side {
        std::vector<TopoDS_Face> faces;
        bool isFlat = false; // All of them in one plane
    };
    /// What is over a side of this fillet, or null where that cannot be said.
    [[nodiscard]] TopoDS_Shape Over(std::size_t side, const TopoDS_Shape& solid, double size) const;
    /// The faces of a side that are near the solid, each thick in both directions along `way`.
    [[nodiscard]] std::vector<TopoDS_Shape> ThickNear(std::size_t side, const TopoDS_Shape& solid, const gp_Vec& way, double size) const;

    const Chain& chain_;
    std::array<Side, 2> sides_;
};

} // namespace spark3d::kernel::weld
