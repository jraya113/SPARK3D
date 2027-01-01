#pragma once

#include "print_warping.hpp"
#include "stiffness.hpp"
#include "vec.hpp"
#include "work_folder.hpp"

#include <array>
#include <cstddef>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

// Private to core/simulation: how a part bends while it is printed.
namespace spark3d::simulation::warping {

using meshing::VolumeMesh;

/// Where straight lines through the body go in and out.
struct Crossing {
    double at = 0.0;
    double slant = 0.0; // How much of the way along the line leads away from the surface
    double wall = 0.0;  // mm, of solid plastic at this place of the surface
};

/// A brick with its share of plastic.
struct Brick {
    std::array<int, 3> place{};
    std::array<int, 8> nodes{};
    int slice = 0;
    double full = 0.0;  // Share of the brick that is in the body
    double solid = 0.0; // Share of that which lies in the walls
    double density = 1.0;
    Stiffness stiffness{};
    Strain strain{};    // Of the plastic, since it set
    int material = 0;
};

class Warping {
public:
    Warping(const RunRequest& request, VolumeMesh mesh);

    kernel::Result<StudyResult> Run();

private:
    /// The bricks, what holds them, and the loads of the input file
    void WriteDeck(const std::vector<std::vector<std::size_t>>& groups, std::ostringstream& out, const std::vector<int>& number,
                   bool free, const std::vector<std::size_t>& used, const std::vector<kernel::Vec3>& loads);
    [[nodiscard]] bool Cancelled() const { return request_.cancel && request_.cancel->load(); }

    /// The body as it stands on the print bed, with the bed at Z = 0.
    void Turn();

    void ChooseSizes();

    /// Where the lines along one axis cross the surface, in the order along each line.
    std::vector<std::vector<Crossing>> CrossingsAlong(std::size_t axis) const;

    void MakeBricks();

    [[nodiscard]] std::size_t Index(const std::array<int, 3>& p) const;

    /// What starts in the air rests on supports, which do not pull on it. It joins the part in the
    /// slice that connects both. What never does is left out.
    void WaitForTheBed(const std::vector<int>& number);

    void NumberNodes();

    void ChooseMaterials();

    /// What is around the plastic at a height: the warm bed fades into the air, as in a rod that is
    /// warm at one end and cooled along its sides.
    [[nodiscard]] double Around(double z) const;

    void FindTemperatures();

    /// Adds the forces of plastic that wants to change its size by `amount` in every direction, in
    /// one slice or in all of them, and counts that as a size at which it is free of stress.
    template <typename Amount>
    void Shrink(std::vector<Vec3>& loads, int slice, const Amount& amount) {
        for (auto& b : bricks_) {
            if (slice >= 0 && b.slice != slice) {
                continue;
            }
            const double change = amount((b.place[2] + 0.5) * size_[2]);
            const auto stress = Product(b.stiffness, {change, change, change, 0.0, 0.0, 0.0});
            for (std::size_t c = 0; c < 8; ++c) {
                const Vec3 g = Times(SlopeOf(c), size_[0] * size_[1] * size_[2]);
                auto& load = loads[static_cast<std::size_t>(b.nodes[c])];
                load = Plus(load, {stress[0] * g.x + stress[3] * g.y + stress[5] * g.z, stress[3] * g.x + stress[1] * g.y + stress[4] * g.z,
                                   stress[5] * g.x + stress[4] * g.y + stress[2] * g.z});
            }
            for (std::size_t i = 0; i < 3; ++i) {
                b.strain[i] -= change;
            }
        }
        if (!waiting_.empty() && slice >= 0) {
            for (std::size_t n = 0; n < loads.size(); ++n) {
                loads[n] = Plus(loads[n], waiting_[n]);
            }
        }
    }

    /// Of the shape of a corner, in the middle of the brick.
    [[nodiscard]] Vec3 SlopeOf(std::size_t corner) const;

    [[nodiscard]] bool IsHeld(std::size_t node) const { return held_[node]; }

    /// Solves for the slices so far and adds the result to what there was. `free` takes the part off
    /// the bed. Returns why that failed, or nothing.
    std::string Solve(int slice, const std::vector<Vec3>& loads, bool free);

    /// The bed, or the first layers on it, give way a little when the part pulls along it.
    [[nodiscard]] bool Gives() const { return study_.printing.heat.bedStiffness > 0.0; }
    [[nodiscard]] double SpringAt(std::size_t node) const { return study_.printing.heat.bedStiffness * bed_[node]; }

    void WriteSprings(std::ostream& out, const std::vector<std::size_t>& used, const std::vector<int>& number) const;

    static void WriteStiffness(std::ostream& out, const Stiffness& c);

    /// Holds a part that is loaded in balance, so that it neither moves away nor turns.
    void WriteThreePoints(std::ostream& out, const std::vector<int>& number) const;

    /// Lets the bed go where the part pulls harder than it sticks. `loads` gets the forces that this
    /// sets free. False when nothing comes loose.
    bool LetGo(std::vector<Vec3>& loads);

    [[nodiscard]] double LooseShare() const;

    /// Moves and turns the part back to where it fits its own shape best.
    void Settle();

    /// How uneven the side that was on the bed is, with the part turned so that this is least.
    [[nodiscard]] double Lift() const;

    /// The movement and the stress at the nodes of the mesh, along the axes of the model.
    [[nodiscard]] ResultStep AtNodes() const;

    [[nodiscard]] const Brick* BrickNear(const std::array<double, 3>& p, const std::vector<int>& brickAt) const;

    static constexpr int kCorner[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};

    const RunRequest& request_;
    const Study& study_;
    VolumeMesh mesh_;
    std::array<Vec3, 3> axes_;
    Printing plastic_;          // With its upward direction along Z
    std::vector<Vec3> points_;  // Of the mesh, along the axes of the print
    Vec3 low_;                  // The corner of the part in those axes
    std::array<double, 3> extent_{};
    std::array<int, 3> count_{};
    std::array<double, 3> size_{}; // Of a brick
    std::vector<Brick> bricks_;
    std::vector<Stiffness> materials_;
    std::vector<int> grid_;
    std::vector<Vec3> nodes_;   // Of the bricks
    std::vector<double> share_; // Of the plastic around each node
    std::vector<int> from_;     // The slice with which a node comes
    std::vector<double> bed_;   // mm2 of the bed that a node stands for. -1 above it
    std::vector<bool> held_;
    std::vector<std::size_t> anchors_;
    std::vector<Vec3> moved_;
    std::vector<Vec3> hold_;    // N, with which the bed holds the part
    std::vector<Vec3> waiting_; // N, that came loose and still has to act
    std::vector<double> shrink_;
    double fade_ = 1.0;
    double strongest_ = 0.0;
    int slices_ = 0;
    WorkFolder folder_;
};

} // namespace spark3d::simulation::warping
