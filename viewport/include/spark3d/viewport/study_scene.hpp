#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <memory>
#include <string>
#include <vector>

class vtkRenderer;

namespace spark3d::viewport {

/// The result of a simulation on the surface of a body, which it is drawn in place of.
struct ResultSurface {
    struct Marker {
        kernel::Vec3 at;
        std::string text;
        int point = -1; // The marker follows this point
    };

    /// A path through the space, such as the way of a fluid.
    struct Line {
        std::vector<kernel::Vec3> points;
        std::vector<double> values; // One for each point
    };

    /// The colors from the low to the high end.
    enum class Colors {
        Rainbow,
        CoolToWarm, // Blue over gray to red
        Viridis,    // Gets brighter all the way, and can be read without seeing red and green
    };

    std::string bodyId;
    std::vector<kernel::Vec3> points;
    std::vector<std::array<int, 3>> triangles;
    std::vector<std::array<int, 3>> flatTriangles;  // In the same colors, but without light, as a cut
    std::vector<std::array<int, 3>> plainTriangles; // In gray, for a shape around the result
    bool seeThrough = false;                        // Of `plainTriangles`
    std::vector<double> values; // One for each point
    double low = 0.0;           // The ends of the color scale
    double high = 1.0;
    std::string title;          // Of the color scale, in UTF-8
    bool lowIsBad = false;      // Red for the low end. The other way round for all colors
    Colors colors = Colors::Rainbow;
    bool showMesh = false;
    bool isCut = false;         // Lies beside or inside the body, and light would only blur its colors
    bool isPlain = false;       // One gray without a color scale, for a shape instead of a result
    bool keepBody = false;      // The body is drawn as well
    std::vector<Line> lines;    // With the same colors. There may be lines without triangles
    std::vector<std::vector<kernel::Vec3>> plainLines; // In gray, for example a grid on the ground
    std::vector<Marker> markers;
};

/// A load or support that is drawn on the model.
struct StudySymbol {
    enum class Shape {
        Arrow, // Its tip touches `at`, or it starts there when `away` is set
        Turn,  // A bent arrow around `at`
        Hold,  // A cone that stands with its tip on `at`
        Roll,  // A ball that touches `at`
        Dot,   // A ball around `at`
    };
    Shape shape = Shape::Arrow;
    kernel::Vec3 at;
    kernel::Vec3 along; // Direction, or the axis of a turn, or away from the face
    bool away = false;
    std::array<unsigned char, 3> color{};
    double size = 1.0; // Compared with the other symbols
};

/// Simulation results, loads and supports inside a renderer that also shows the model. Has no Qt
/// dependency, and must only be used on the thread that owns the renderer.
class StudyScene {
public:
    explicit StudyScene(vtkRenderer* renderer);
    ~StudyScene();

    StudyScene(const StudyScene&) = delete;
    StudyScene& operator=(const StudyScene&) = delete;

    /// False when the sizes in `surface` do not fit together, and nothing is shown then.
    bool ShowResult(const ResultSurface& surface);
    /// Moves the points of the result, for example in an animation. Ignored unless there are as
    /// many as before.
    void MoveResult(const std::vector<kernel::Vec3>& points);
    void ClearResult();
    [[nodiscard]] bool HasResult() const noexcept;

    /// Replaces all symbols. `size` is the length of an arrow in mm.
    void ShowSymbols(const std::vector<StudySymbol>& symbols, double size);

    /// The color of the scale and the markers, from 0 to 1.
    void SetTextColor(double r, double g, double b);

    /// Where the color scale begins, and how wide it is with its numbers. As shares of the width of the renderer.
    void SetScalePlace(double left, double width);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
