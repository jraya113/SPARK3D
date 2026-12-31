#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

/// Shapes that are more than a line or an outline that is pushed up: sloped roofs, stairs, ramps, railings, glass walls.
namespace spark3d::bim {

/// Nothing for parts that are pushed up. Empty when the values make no sense.
[[nodiscard]] std::optional<ElementMesh> SpecialShape(IfcElementType type, const PartForm& form);

/// What is wrong with the values that only these shapes have, or nothing
[[nodiscard]] std::string ProblemOfSpecial(IfcElementType type, const PartForm& form);

/// The lower side of a sloped roof as triangles. Empty for others.
[[nodiscard]] std::vector<std::array<Vec3, 3>> UndersideOf(const PartForm& roof);

[[nodiscard]] std::string ProblemOfRoof(const PartForm& form);
[[nodiscard]] ElementMesh RoofShape(const PartForm& form);
[[nodiscard]] ElementMesh StairShape(const PartForm& form);
[[nodiscard]] ElementMesh RampShape(const PartForm& form);
[[nodiscard]] ElementMesh RailingShape(const PartForm& form);
[[nodiscard]] ElementMesh CurtainWallShape(const PartForm& form);
/// How many posts and bars, or frames and panes, these would have
[[nodiscard]] double RailingPieces(const PartForm& form);
[[nodiscard]] double GlassWallPieces(const PartForm& form);
/// A round rod or tube along a line in space, with mitered corners. Empty for a line without a length.
[[nodiscard]] ElementMesh RodShape(const std::vector<Vec3>& line, double radius, double innerRadius, int sides);
inline constexpr int kPipeSides = 12;
inline constexpr int kBarSides = 6; // Of a reinforcement bar. There can be thousands of them.

struct GlassWall {
    ElementMesh frames;
    ElementMesh panes;
};
[[nodiscard]] GlassWall GlassWallOf(const PartForm& form);

/// Where a stair or a ramp goes up, and where it is level
struct Climb {
    struct Flight {
        Vec3 start{}; // In the middle of its width, on the level that it starts from
        Vec3 end{};   // On the level that it leads to
        int steps = 0;
        bool isLast = false; // Its last step is level with the floor above.
    };
    struct Landing {
        std::vector<std::array<double, 2>> outline; // Counterclockwise
        double top = 0.0;
        std::size_t after = 0; // The flights before it
    };
    std::vector<Flight> flights;
    std::vector<Landing> landings;
};
/// Empty when the line is too short for the landings and the steps
[[nodiscard]] Climb ClimbOf(const PartForm& form, bool hasSteps);

/// Adds a flat outline that is pushed along `by`. `at` puts a point of the outline into space.
template <typename At>
void AddPushed(ElementMesh& mesh, const std::vector<std::array<double, 2>>& outline, const std::vector<std::array<std::uint32_t, 3>>& triangles, const Vec3& by, const At& at) {
    const auto first = static_cast<std::uint32_t>(mesh.points.size());
    const auto count = static_cast<std::uint32_t>(outline.size());
    for (const double end : {0.0, 1.0}) {
        for (const auto& p : outline) {
            const Vec3 q = at(p[0], p[1]);
            mesh.points.push_back({q.x + by.x * end, q.y + by.y * end, q.z + by.z * end});
        }
    }
    for (const auto& t : triangles) {
        mesh.triangles.push_back({first + t[0], first + t[2], first + t[1]});
        mesh.triangles.push_back({first + count + t[0], first + count + t[1], first + count + t[2]});
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t next = (i + 1) % count;
        mesh.triangles.push_back({first + i, first + next, first + count + next});
        mesh.triangles.push_back({first + i, first + count + next, first + count + i});
    }
}

} // namespace spark3d::bim
