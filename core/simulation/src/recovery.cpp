#include "recovery.hpp"

#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace spark3d::simulation {

namespace {

/// The strain at nodes, averaged over the elements around them.
class Mean {
public:
    explicit Mean(std::size_t nodes)
        : sum_(nodes, Strain{}),
          count_(nodes, 0) {}

    void Add(int node, const Strain& strain) {
        const auto n = static_cast<std::size_t>(node);
        ++count_[n];
        for (std::size_t i = 0; i < 6; ++i) {
            sum_[n][i] += strain[i];
        }
    }
    [[nodiscard]] bool Has(std::size_t node) const { return count_[node] > 0; }
    [[nodiscard]] Strain At(std::size_t node) const {
        Strain out = sum_[node];
        for (double& value : out) {
            value /= count_[node];
        }
        return out;
    }

private:
    std::vector<Strain> sum_;
    std::vector<int> count_;
};

/// From how the movement along each axis changes for a step along each axis.
Strain StrainOf(const Matrix<3>& g) {
    return {g[0][0], g[1][1], g[2][2], g[0][1] + g[1][0], g[1][2] + g[2][1], g[2][0] + g[0][2]};
}

/// As CalculiX does, this takes the strain at the four exact places of an element and goes on in a
/// straight line to its corners.
void AddTetrahedra(const PrintMesh& print, const std::vector<Vec3>& moved, Mean& infill, Mean& walls) {
    const auto& mesh = print.mesh;
    constexpr std::size_t ends[6][2] = {{0, 1}, {1, 2}, {2, 0}, {0, 3}, {1, 3}, {2, 3}};
    constexpr double kNear = 0.585410196624969;
    constexpr double kFar = 0.138196601125011;
    for (std::size_t element = 0; element < mesh.elements.size(); ++element) {
        const auto& e = mesh.elements[element];
        Mean& mean = print.solid[element] > 0.5 ? walls : infill;
        std::array<Strain, 4> inside{};
        for (std::size_t p = 0; p < 4; ++p) {
            std::array<double, 4> l{kFar, kFar, kFar, kFar};
            l[p] = kNear;
            double slope[10][4]{};
            for (std::size_t i = 0; i < 4; ++i) {
                slope[i][i] = 4.0 * l[i] - 1.0;
            }
            for (std::size_t i = 0; i < 6; ++i) {
                slope[4 + i][ends[i][0]] = 4.0 * l[ends[i][1]];
                slope[4 + i][ends[i][1]] = 4.0 * l[ends[i][0]];
            }
            Vec3 place[3];
            Vec3 way[3];
            for (std::size_t n = 0; n < 10; ++n) {
                const auto node = static_cast<std::size_t>(e[n]);
                for (std::size_t k = 0; k < 3; ++k) {
                    const double d = slope[n][k + 1] - slope[n][0];
                    place[k] = Plus(place[k], Times(mesh.nodes[node], d));
                    way[k] = Plus(way[k], Times(moved[node], d));
                }
            }
            // The rows of the inverse turn slopes in the element into slopes along the axes.
            const double volume = Dot(Cross(place[0], place[1]), place[2]);
            const Vec3 back[3] = {Times(Cross(place[1], place[2]), 1.0 / volume), Times(Cross(place[2], place[0]), 1.0 / volume),
                                  Times(Cross(place[0], place[1]), 1.0 / volume)};
            Matrix<3> g{}; // Movement along i for a step along j
            for (std::size_t k = 0; k < 3; ++k) {
                for (std::size_t i = 0; i < 3; ++i) {
                    for (std::size_t j = 0; j < 3; ++j) {
                        g[i][j] += Values(way[k])[i] * Values(back[k])[j];
                    }
                }
            }
            inside[p] = StrainOf(g);
        }
        std::array<Strain, 10> at{};
        for (std::size_t i = 0; i < 6; ++i) {
            const double middle = 0.25 * (inside[0][i] + inside[1][i] + inside[2][i] + inside[3][i]);
            for (std::size_t c = 0; c < 4; ++c) {
                at[c][i] = middle + (inside[c][i] - middle) / (kNear - kFar);
            }
            for (std::size_t m = 0; m < 6; ++m) {
                at[4 + m][i] = 0.5 * (at[ends[m][0]][i] + at[ends[m][1]][i]);
            }
        }
        for (std::size_t n = 0; n < 10; ++n) {
            mean.Add(e[n], at[n]);
        }
    }
}

/// The same for the walls: from three places in the plane to the corners, on both sides.
void AddWedges(const PrintMesh& print, const std::vector<Vec3>& moved, Mean& walls) {
    for (const auto& wedge : print.wedges) {
        std::array<Strain, 3> halfway{};
        for (std::size_t side = 0; side < 2; ++side) {
            std::array<Strain, 3> inside{};
            for (std::size_t p = 0; p < 3; ++p) {
                std::array<double, 3> l{1.0 / 6.0, 1.0 / 6.0, 1.0 / 6.0};
                l[p] = 2.0 / 3.0;
                const auto point = PointAt(print.mesh, wedge, l, side == 0 ? -1.0 : 1.0);
                Matrix<3> g{};
                for (std::size_t n = 0; n < wedge.size(); ++n) {
                    const auto way = Values(moved[static_cast<std::size_t>(wedge[n])]);
                    const auto slope = Values(point.slope[n]);
                    for (std::size_t i = 0; i < 3; ++i) {
                        for (std::size_t j = 0; j < 3; ++j) {
                            g[i][j] += way[i] * slope[j];
                        }
                    }
                }
                inside[p] = StrainOf(g);
            }
            std::array<Strain, 3> corner{};
            Strain middle{};
            for (std::size_t i = 0; i < 6; ++i) {
                middle[i] = (inside[0][i] + inside[1][i] + inside[2][i]) / 3.0;
                for (std::size_t c = 0; c < 3; ++c) {
                    corner[c][i] = middle[i] + 2.0 * (inside[c][i] - middle[i]);
                }
            }
            for (std::size_t c = 0; c < 3; ++c) {
                walls.Add(wedge[3 * side + c], corner[c]);
                Strain between{};
                for (std::size_t i = 0; i < 6; ++i) {
                    between[i] = 0.5 * (corner[c][i] + corner[(c + 1) % 3][i]);
                    halfway[c][i] += 0.5 * corner[c][i];
                }
                walls.Add(wedge[6 + 3 * side + c], between);
            }
        }
        for (std::size_t c = 0; c < 3; ++c) {
            walls.Add(wedge[12 + c], halfway[c]);
        }
    }
}

} // namespace

void FindPrintedStress(StudyResult& result, const PrintMesh& print) {
    if (result.study.kind != StudyKind::Stress) {
        return;
    }
    const std::size_t size = print.mesh.nodes.size();
    const PrintedPlastic plastic(result.study.material, result.study.printing);
    double warming = 0.0;
    for (const auto& load : result.study.loads) {
        warming += load.kind == LoadKind::Warming ? load.magnitude : 0.0;
    }
    for (auto& step : result.steps) {
        if (step.displacement.size() != size) {
            continue;
        }
        Mean infill(size);
        Mean walls(size);
        AddTetrahedra(print, step.displacement, infill, walls);
        AddWedges(print, step.displacement, walls);
        step.stress.assign(size, Stress{});
        step.use.assign(size, 0.0);
        step.layerUse.assign(size, 0.0);
        for (std::size_t n = 0; n < size; ++n) {
            PlasticLoad worst;
            const auto offer = [&](const Mean& mean, bool solid) {
                if (!mean.Has(n)) {
                    return;
                }
                auto strain = mean.At(n);
                for (std::size_t i = 0; i < 3; ++i) {
                    strain[i] -= warming * result.study.material.expansionPerK;
                }
                const auto load = solid ? plastic.InSolid(strain) : plastic.InInfill(strain);
                if (load.Worst() >= worst.Worst()) {
                    worst = load;
                }
            };
            offer(infill, false);
            offer(walls, true);
            step.stress[n] = worst.stress;
            step.use[n] = worst.use;
            step.layerUse[n] = worst.layerUse;
        }
    }
}

} // namespace spark3d::simulation
