#include "print_warping_parts.hpp"
#include "spark3d/solvers/solver_runner.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <locale>
#include <map>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

// The input of CalculiX for each layer, and its answer.
namespace spark3d::simulation::warping {

namespace {

constexpr const char* kJob = "slice";

} // namespace

Vec3 Warping::SlopeOf(std::size_t corner) const {
    return {(kCorner[corner][0] ? 0.25 : -0.25) / size_[0], (kCorner[corner][1] ? 0.25 : -0.25) / size_[1],
            (kCorner[corner][2] ? 0.25 : -0.25) / size_[2]};
}

void Warping::WriteDeck(const std::vector<std::vector<std::size_t>>& groups, std::ostringstream& out,
                        const std::vector<int>& number, bool free, const std::vector<std::size_t>& used,
                        const std::vector<Vec3>& loads) {
    for (std::size_t m = 0; m < groups.size(); ++m) {
        if (groups[m].empty()) {
            continue;
        }
        out << "*ELEMENT, TYPE=C3D8I, ELSET=M" << m << '\n';
        for (const std::size_t b : groups[m]) {
            out << b + 1;
            for (const int n : bricks_[b].nodes) {
                out << ", " << number[static_cast<std::size_t>(n)];
            }
            out << '\n';
        }
        out << "*MATERIAL, NAME=M" << m << '\n';
        WriteStiffness(out, materials_[m]);
        out << "*SOLID SECTION, ELSET=M" << m << ", MATERIAL=M" << m << '\n';
    }
    if (!free && Gives()) {
        WriteSprings(out, used, number);
    }
    out << "*BOUNDARY\n";
    if (free) {
        WriteThreePoints(out, number);
    } else {
        for (const std::size_t n : used) {
            if (IsHeld(n)) {
                out << number[n] << (Gives() ? ", 3, 3\n" : ", 1, 3\n");
            }
        }
    }
    out << "*STEP\n*STATIC\n*CLOAD\n";
    for (const std::size_t n : used) {
        const auto f = Values(loads[n]);
        for (std::size_t k = 0; k < 3; ++k) {
            if (f[k] != 0.0) {
                out << number[n] << ", " << k + 1 << ", " << f[k] << '\n';
            }
        }
    }
}

std::string Warping::Solve(int slice, const std::vector<Vec3>& loads, bool free) {
    std::vector<int> number(nodes_.size(), -1);
    std::vector<std::size_t> used;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(12);
    out << "*HEADING\nSpark Designer\n*NODE, NSET=NALL\n";
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        if (from_[n] <= slice) {
            number[n] = static_cast<int>(used.size()) + 1;
            used.push_back(n);
            out << number[n] << ", " << nodes_[n].x << ", " << nodes_[n].y << ", " << nodes_[n].z << '\n';
        }
    }
    std::vector<std::vector<std::size_t>> groups(materials_.size());
    for (std::size_t b = 0; b < bricks_.size(); ++b) {
        if (bricks_[b].slice <= slice) {
            groups[static_cast<std::size_t>(bricks_[b].material)].push_back(b);
        }
    }
    WriteDeck(groups, out, number, free, used, loads);
    out << "*NODE FILE\nU, RF\n*END STEP\n";
    {
        std::ofstream file(folder_.Path() / (std::string(kJob) + ".inp"), std::ios::binary);
        file << out.str();
        file.close();
        if (!file) {
            return "The input for CalculiX could not be written. The disk may be full";
        }
    }
    solvers::CalculixJob job;
    job.jobName = kJob;
    job.workDir = folder_.Path();
    job.ccxExecutable = request_.solver;
    job.cancelToken = request_.cancel;
    const auto run = solvers::SolverRunner::RunCalculix(job);
    if (run.cancelled) {
        return {};
    }
    if (!run.ok || run.logText.find("*ERROR") != std::string::npos) {
        return "CalculiX could not solve slice " + std::to_string(slice + 1) + ". " + run.error;
    }
    auto steps = ReadFrd(folder_.Path() / (std::string(kJob) + ".frd"), used.size());
    if (!steps) {
        return steps.error;
    }
    const auto& step = steps.value.front();
    if (step.displacement.size() != used.size() || step.force.size() != used.size()) {
        return "CalculiX wrote no movement";
    }
    std::vector<Vec3> change(nodes_.size());
    for (std::size_t i = 0; i < used.size(); ++i) {
        const std::size_t n = used[i];
        change[n] = step.displacement[i];
        moved_[n] = Plus(moved_[n], change[n]);
        if (!free && IsHeld(n)) {
            Vec3 more = Minus(step.force[i], loads[n]);
            if (Gives()) {
                more.x = -SpringAt(n) * change[n].x;
                more.y = -SpringAt(n) * change[n].y;
            }
            hold_[n] = Plus(hold_[n], more);
        }
    }
    for (auto& b : bricks_) {
        if (b.slice > slice) {
            continue;
        }
        for (std::size_t c = 0; c < 8; ++c) {
            const Vec3 u = change[static_cast<std::size_t>(b.nodes[c])];
            const Vec3 g = SlopeOf(c);
            const Strain part{u.x * g.x, u.y * g.y, u.z * g.z, u.x * g.y + u.y * g.x, u.y * g.z + u.z * g.y, u.z * g.x + u.x * g.z};
            for (std::size_t i = 0; i < 6; ++i) {
                b.strain[i] += part[i];
            }
        }
    }
    return {};
}

void Warping::WriteSprings(std::ostream& out, const std::vector<std::size_t>& used, const std::vector<int>& number) const {
    std::map<double, std::vector<int>> groups; // Nodes with the same stiffness
    for (const std::size_t n : used) {
        if (IsHeld(n)) {
            groups[SpringAt(n)].push_back(number[n]);
        }
    }
    std::size_t element = bricks_.size();
    int set = 0;
    for (const auto& [stiffness, nodes] : groups) {
        for (const int direction : {1, 2}) {
            ++set;
            out << "*ELEMENT, TYPE=SPRING1, ELSET=G" << set << '\n';
            for (const int node : nodes) {
                out << ++element << ", " << node << '\n';
            }
            // CalculiX rejects a stiffness without a decimal point.
            out << "*SPRING, ELSET=G" << set << '\n'
                << direction << '\n'
                << std::showpoint << stiffness << std::noshowpoint << '\n';
        }
    }
}

void Warping::WriteStiffness(std::ostream& out, const Stiffness& c) {
    // Pairs of directions in the order that CalculiX reads. It counts XY, XZ, YZ.
    constexpr std::array<std::size_t, 6> order{0, 1, 2, 3, 5, 4};
    out << "*ELASTIC, TYPE=ANISO\n";
    int written = 0;
    for (std::size_t j = 0; j < 6; ++j) {
        for (std::size_t i = 0; i <= j; ++i) {
            out << (written == 0 ? "" : written % 8 == 0 ? ",\n"
                                                         : ", ")
                << c[order[i]][order[j]];
            ++written;
        }
    }
    out << '\n';
}

void Warping::WriteThreePoints(std::ostream& out, const std::vector<int>& number) const {
    const std::size_t a = anchors_[0];
    std::size_t b = anchors_[1];
    std::size_t c = anchors_[3];
    for (std::size_t n = 0; n < nodes_.size(); ++n) { // As far away as possible, on the bed and along both axes
        if (bed_[n] > 0.0) {
            if (nodes_[n].y == nodes_[a].y && std::abs(nodes_[n].x - nodes_[a].x) > std::abs(nodes_[b].x - nodes_[a].x)) {
                b = n;
            }
            if (nodes_[n].x == nodes_[a].x && std::abs(nodes_[n].y - nodes_[a].y) > std::abs(nodes_[c].y - nodes_[a].y)) {
                c = n;
            }
        }
    }
    out << number[a] << ", 1, 3\n"
        << number[b] << ", 2, 3\n"
        << number[c] << ", 3, 3\n";
}

} // namespace spark3d::simulation::warping
