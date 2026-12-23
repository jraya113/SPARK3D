#pragma once

#include "actor_cut.hpp"
#include "face_actor.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "view_styles.hpp"

#include <vtkSmartPointer.h>

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

class vtkMatrix4x4;
class vtkPolyData;
class vtkRenderer;

namespace spark3d::viewport {

/// The lines of one body that a visual style draws: its edges, and the outlines of its round faces,
/// which depend on where the eye is.
class BodyLines {
public:
    /// `edges` has the edges as lines and `faces` the triangles. A mesh gets edges where it has a crease.
    BodyLines(vtkPolyData* edges, vtkPolyData* faces, bool isMesh);

    /// Where a body turns away from an eye at `eye`, or from one far away in this direction.
    [[nodiscard]] std::vector<std::vector<kernel::Vec3>> Outlines(const kernel::Vec3& eye, bool isDirection) const;
    [[nodiscard]] const std::vector<std::vector<kernel::Vec3>>& Edges() const noexcept { return edges_; }

private:
    /// Two triangles that go over into each other smoothly.
    struct Fold {
        std::array<std::size_t, 2> ends{};
        std::array<kernel::Vec3, 2> normals{};
    };
    std::vector<kernel::Vec3> points_;
    std::vector<Fold> folds_;
    std::vector<std::vector<kernel::Vec3>> edges_;
};

/// Splits lines into dashes that are `length` long, with gaps of two thirds of that.
[[nodiscard]] std::vector<std::vector<kernel::Vec3>> Dashed(const std::vector<std::vector<kernel::Vec3>>& lines, double length);

/// Draws the lines of the bodies after everything else, so that it can tell what lies behind a face.
class LineLayer {
public:
    explicit LineLayer(vtkRenderer* renderer);
    ~LineLayer();
    LineLayer(const LineLayer&) = delete;
    LineLayer& operator=(const LineLayer&) = delete;

    struct Body {
        std::shared_ptr<const BodyLines> lines;
        vtkSmartPointer<FaceActor> faces;
        double opacity = 1.0;
        std::array<double, 3> color{-1.0, 0.0, 0.0}; // Negative: that of the style
        bool covers = true;                          // Hides what is behind it
    };
    void Set(std::vector<Body> bodies, const StyleParts& style);
    void SetCut(const Cut& cut);
    /// Fits the outlines and the dashes to the camera. Called before each picture.
    void BeforeRender();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
