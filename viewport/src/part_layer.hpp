#pragma once

#include "actor_cut.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <memory>
#include <string>

class vtkRenderer;

namespace spark3d::viewport {

/// Parts with a color of their own that are not bodies, such as the walls of a building.
class PartLayer {
public:
    explicit PartLayer(vtkRenderer* renderer);
    ~PartLayer();
    PartLayer(const PartLayer&) = delete;
    PartLayer& operator=(const PartLayer&) = delete;

    void Set(const ColoredParts& parts);
    void SetCut(const Cut& cut);
    /// The ID of the nearest part at a point given in pixels of the picture from the bottom left. Empty for none.
    [[nodiscard]] std::string PartAt(double x, double y) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
