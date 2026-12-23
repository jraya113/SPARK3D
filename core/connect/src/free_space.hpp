#pragma once

#include "vectors.hpp"

#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/distance_field.hpp"

#include <cstddef>
#include <limits>
#include <memory>
#include <vector>

namespace spark3d::connect {

/// The space around some bodies in small cubes, to find ways that keep a distance.
class FreeSpace {
public:
    /// The space goes from `low` to `high`, in at most about 50 cubes along each side.
    FreeSpace(const Vec3& low, const Vec3& high);

    /// Everything closer than `distance` to the mesh is taken.
    void Block(const kernel::Triangles& mesh, double distance);
    /// Frees a way out of a body again. Call it before blocking what must stay out of it.
    void Open(const Vec3& from, const Vec3& to, double distance);

    [[nodiscard]] bool IsFree(const Vec3& p) const;
    /// Along a whole line
    [[nodiscard]] bool IsFree(const Vec3& from, const Vec3& to) const;
    [[nodiscard]] double Side() const { return side_; }

    static constexpr double kFar = std::numeric_limits<double>::max();
    struct Ways {
        std::vector<double> length;     // To each cube, or kFar
        std::vector<std::size_t> back;  // The cube before it
    };
    [[nodiscard]] Ways WaysFrom(const Vec3& start) const;
    [[nodiscard]] double LengthTo(const Ways& ways, const Vec3& end) const { return ways.length[IndexOf(end)]; }
    /// From `end` back to the start, with as few corners as possible.
    [[nodiscard]] std::vector<Vec3> WayTo(const Ways& ways, const Vec3& start, const Vec3& end) const;
    /// The place that all starts reach over the shortest ways in sum. Fails with an empty result.
    [[nodiscard]] std::vector<Vec3> MeetingPlace(const std::vector<Ways>& ways) const;

private:
    [[nodiscard]] std::size_t IndexOf(const Vec3& p) const;
    [[nodiscard]] Vec3 MiddleOf(std::size_t index) const;

    Vec3 low_;
    double side_ = 1.0;
    std::size_t nx_ = 1, ny_ = 1, nz_ = 1;
    std::vector<char> taken_; // 1 by a body
};

} // namespace spark3d::connect
