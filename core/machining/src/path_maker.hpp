#pragma once

#include "holder_room.hpp"
#include "polyline.hpp"
#include "spark3d/machining/mill_check.hpp"
#include "spark3d/machining/mill_paths.hpp"

#include <span>
#include <vector>

namespace spark3d::machining {

/// Strings the ways of a tool together: goes to them above the material, and slants down into it.
class PathMaker {
public:
    PathMaker(const MillTask& task, const std::atomic<bool>* cancel);

    void Begin(const Operation& operation, const Tool& tool);
    /// Ends above the block
    [[nodiscard]] std::vector<Motion> End();

    /// Goes to the first point, down to it and along the others. The way must be free of the part, also when the tool
    /// is higher. False when it is too short to slant down into solid material.
    bool Follow(std::span<const kernel::Vec3> points);
    /// Goes on from where the tool is
    void GoOn(std::span<const kernel::Vec3> points);
    /// Takes the material away that the moves so far have cut, so that the next ones know about it
    void Update();
    [[nodiscard]] const kernel::Vec3& Here() const noexcept { return here_; }
    [[nodiscard]] bool IsUp() const noexcept { return isUp_; }
    void Lift();
    /// Whether there is material on the way
    [[nodiscard]] bool Touches(std::span<const kernel::Vec3> points) const;
    /// The highest material anywhere
    [[nodiscard]] double Highest() const;
    [[nodiscard]] std::size_t Count() const noexcept { return moves_.motions.size(); }
    /// Whether the tool of this operation stayed higher somewhere, because its holder would have met the block
    [[nodiscard]] bool IsTooShort() const noexcept { return isTooShort_; }
    [[nodiscard]] bool IsCanceled() const noexcept { return cancel_ != nullptr && *cancel_; }

private:
    /// The highest material under the tool, and this far around it
    [[nodiscard]] double MaterialAt(double x, double y, double around = 0.2) const;
    void Fast(const kernel::Vec3& to);
    /// Straight to there, but higher where the holder would meet the block
    void Cut(const kernel::Vec3& to);
    void CutStraight(const kernel::Vec3& to);
    void SlantDown(std::span<const kernel::Vec3> points, double from);

    MillSimulation simulation_;
    const std::atomic<bool>* cancel_;
    double safe_ = 0.0;
    Operation operation_;
    Tool tool_;
    HolderRoom room_;
    bool isTooShort_ = false;
    Program moves_; // Of all operations so far
    std::size_t first_ = 0;
    kernel::Vec3 here_{};
    bool isUp_ = false;
    bool isPlaced_ = false; // The tool is somewhere over the block
};

} // namespace spark3d::machining
