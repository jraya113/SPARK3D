#pragma once

#include "spark3d/document/space_sketch.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::sketch {

/// Draws and changes a 3D sketch. Every change is solved at once, and one that has no solution is
/// refused with the reason, which leaves the sketch as it was. An empty text means that it worked.
class SpaceEditor {
public:
    using Error = std::string;

    SpaceEditor() = default;
    explicit SpaceEditor(document::SpaceSketch sketch) : sketch_(std::move(sketch)) {}

    [[nodiscard]] const document::SpaceSketch& Sketch() const noexcept { return sketch_; }

    // --- Drawing. Each point goes on from the one before. ---
    Error DrawTo(document::SpaceCurveKind kind, const kernel::Vec3& at, const std::optional<document::EdgeAnchor>& anchor = {});
    /// The same with a point that is there already. Back at its first point, a spline is closed and ends.
    Error DrawToPoint(document::SpaceCurveKind kind, int point);
    /// The next point starts a new line.
    void EndLine() noexcept;
    /// The point that the next line starts at, or 0.
    [[nodiscard]] int LastPoint() const noexcept { return last_; }

    // --- Changes ---
    Error MovePoint(int point, const kernel::Vec3& to);
    Error SetFixed(int point, bool fixed);
    Error SetBend(int point, double radius);
    Error SetConstruction(const std::vector<int>& curves, bool construction);
    /// `curves` are the lines that it is about. A size of 0 takes the one that they have now.
    Error AddConstraint(document::SpaceRule rule, const std::vector<int>& curves, double size = 0.0, const std::string& formula = {});
    Error SetSize(int constraint, double size, const std::string& formula = {});
    Error Delete(const std::vector<int>& ids);

    [[nodiscard]] bool CanUndo() const noexcept { return !before_.empty(); }
    void Undo();
    /// Makes one step to undo out of the last two.
    void JoinSteps();

    /// Two straight lines meet there, so the corner can be rounded.
    [[nodiscard]] bool IsCorner(int point) const;

private:
    struct State {
        document::SpaceSketch sketch;
        int last = 0;
        int spline = 0;
    };
    Error Change(const std::function<Error(State&)>& change, const std::vector<int>& dragged = {});
    static Error Extend(State& state, document::SpaceCurveKind kind, int point);

    document::SpaceSketch sketch_;
    int last_ = 0;
    int spline_ = 0; // The one that is being drawn
    std::vector<State> before_;
};

} // namespace spark3d::sketch
