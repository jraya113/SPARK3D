#pragma once

#include "spark3d/machining/cut_grid.hpp"
#include "spark3d/machining/program_reader.hpp"
#include "spark3d/machining/program_writer.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <vector>

namespace spark3d::machining {

/// Finished programs on a time line, to watch them
class ProgramTimes {
public:
    ProgramTimes(const std::vector<ProgramFile>& files, const Machine& machine);

    /// Where the tool is, in the coordinates of the program
    struct Place {
        std::size_t file = 0;
        std::size_t motion = 0; // In its program
        int line = 0;
        int tool = 0;
        bool rapid = false;
        kernel::Vec3 tip{};
    };
    [[nodiscard]] double Seconds() const noexcept { return seconds_; }
    [[nodiscard]] Place At(double seconds) const;
    /// When the machine has done this line
    [[nodiscard]] double TimeOf(std::size_t file, int line) const;
    /// The lines that are cut within this time, without the moves above the material
    [[nodiscard]] std::vector<std::vector<kernel::Vec3>> Cuts(double from, double to) const;

    [[nodiscard]] const std::vector<Program>& Programs() const noexcept { return programs_; }

private:
    struct Step {
        std::size_t file = 0;
        std::size_t motion = 0;
        double end = 0.0;
    };
    [[nodiscard]] std::size_t StepAt(double seconds) const;
    [[nodiscard]] double StartOf(std::size_t step) const { return step == 0 ? 0.0 : steps_[step - 1].end; }

    std::vector<Program> programs_;
    std::vector<int> onlyTool_; // Of each file, or 0
    std::vector<Step> steps_;
    double seconds_ = 0.0;
};

/// The block at any time of the programs. It keeps some blocks on the way, so that going back is quick too.
/// Coarser than the check, because it is only to look at.
class BlockReplay {
public:
    /// Goes through all programs once. Of no use after `cancel` became true.
    BlockReplay(const ProgramTimes& times, const std::vector<ProgramFile>& files, const Stock& before, std::vector<Tool> tools,
                const std::atomic<bool>* cancel = nullptr);

    [[nodiscard]] Stock At(double seconds) const;

private:
    struct Kept {
        std::size_t file = 0;
        std::size_t motion = 0; // The next one
        Stock block;
    };
    /// Cuts with the moves of one program from the kept one to just before `motion`.
    [[nodiscard]] Stock GoOn(const Kept& from, std::size_t motion, const std::atomic<bool>* cancel) const;

    const ProgramTimes& times_;
    std::vector<std::vector<Tool>> tools_; // By file
    std::vector<Kept> kept_;
};

/// Triangles with a direction at each corner for the light. Flat sides stay flat, and slight bends look round.
struct ShadedTriangles {
    std::vector<std::array<float, 3>> points; // Three for each triangle
    std::vector<std::array<float, 3>> normals;
};
[[nodiscard]] ShadedTriangles Shaded(const kernel::Triangles& mesh);

} // namespace spark3d::machining
