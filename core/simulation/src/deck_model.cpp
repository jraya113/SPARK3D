// The first half of the text for CalculiX: nodes, elements, materials and contacts.
#include "deck_writer.hpp"

#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <ios>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::simulation {

namespace {

constexpr double kUnknownHardening = 1.0e-3; // Of Young's modulus
constexpr double kWeakSpring = 1.0e-8;     // Compared with the stiffness of the part
constexpr double kContactStiffness = 20.0; // Of the surfaces that press on each other, compared with one element
constexpr double kPullBeforeOpening = 1.0e-7; // Smooths the moment at which a contact opens, compared with Young's modulus
constexpr double kStickStiffness = 0.1;    // Against sliding before friction gives way, compared with that
constexpr int kLevels = 10; // Of tetrahedra that lie in the solid walls in part

} // namespace

void DeckWriter::WriteSprings() {
    std::vector<bool> loose(parts_.size(), false);
    for (const auto& pair : deck_.pairs) {
        if (moves_ && pair.kind != ContactKind::Glued) {
            loose[pair.follower] = loose[pair.leader] = true;
        }
    }
    std::size_t next = mesh_.elements.size() + 1;
    for (std::size_t p = 0; p < parts_.size(); ++p) {
        if (!loose[p]) {
            continue;
        }
        const auto& nodes = parts_[p].nodes;
        std::array<std::size_t, 6> ends{};
        ends.fill(nodes.begin);
        for (std::size_t n = nodes.begin; n < nodes.end; ++n) {
            const auto v = Values(mesh_.nodes[n]);
            for (std::size_t i = 0; i < 3; ++i) {
                ends[2 * i] = v[i] < Values(mesh_.nodes[ends[2 * i]])[i] ? n : ends[2 * i];
                ends[2 * i + 1] = v[i] > Values(mesh_.nodes[ends[2 * i + 1]])[i] ? n : ends[2 * i + 1];
            }
        }
        double size = 0.0;
        for (std::size_t i = 0; i < 3; ++i) {
            size = std::max(size, Length(Minus(mesh_.nodes[ends[2 * i]], mesh_.nodes[ends[2 * i + 1]])));
        }
        const double stiffness = kWeakSpring * MaterialOf(study_, p).youngMPa * size / static_cast<double>(ends.size());
        for (int axis = 1; axis <= 3; ++axis) {
            const std::string name = "WEAK" + std::to_string(p + 1) + "X" + std::to_string(axis);
            out_ << "*ELEMENT, TYPE=SPRING1, ELSET=" << name << '\n';
            for (const auto n : ends) {
                out_ << next++ << ", " << n + 1 << '\n';
            }
            out_ << "*SPRING, ELSET=" << name << '\n' << axis << '\n' << std::scientific << stiffness << std::defaultfloat << '\n';
        }
    }
}

void DeckWriter::WriteContacts() {
    for (std::size_t i = 0; i < touching_.size(); ++i) {
        if (!deck_.pairs[i].solved) {
            continue;
        }
        const auto& pair = touching_[i];
        const std::string number = std::to_string(i + 1);
        const auto surface = [&](const std::string& name, const std::vector<int>& faces) {
            out_ << "*SURFACE, NAME=" << name << number << ", TYPE=ELEMENT\n";
            ForEachSide(faces, [&](std::size_t element, std::size_t side) { out_ << element << ", S" << side << '\n'; });
        };
        surface("FOLLOW", pair.followerFaces);
        surface("LEAD", pair.leaderFaces);
        const double young = std::min(MaterialOf(study_, pair.follower).youngMPa, MaterialOf(study_, pair.leader).youngMPa);
        const double stiffness = kContactStiffness * young / pair.edge;
        out_ << "*SURFACE INTERACTION, NAME=PRESS" << number << "\n*SURFACE BEHAVIOR, PRESSURE-OVERCLOSURE=LINEAR\n" << std::scientific
             << stiffness << ", " << kPullBeforeOpening * young << '\n';
        if (friction_[i] > 0.0) {
            out_ << "*FRICTION\n" << friction_[i] << ", " << kStickStiffness * stiffness << '\n';
        }
        out_ << std::defaultfloat << "*CONTACT PAIR, INTERACTION=PRESS" << number << ", TYPE=NODE TO SURFACE\nFOLLOW" << number << ", LEAD"
             << number << '\n';
    }
}

void DeckWriter::WriteWarmTies() {
    std::set<int> done;
    for (const auto* touch : warmTies_) {
        if (temperatures_.contains(touch->node) || !done.insert(touch->node).second) {
            continue;
        }
        std::vector<std::size_t> used;
        for (std::size_t n = 0; n < 6; ++n) {
            if (std::abs(touch->shape[n]) > 1.0e-9) {
                used.push_back(n);
            }
        }
        out_ << "*EQUATION\n" << used.size() + 1 << '\n' << touch->node + 1 << ", " << kTemperatureDof << ", 1.0\n";
        for (const auto n : used) {
            out_ << (*touch->on)[n] + 1 << ", " << kTemperatureDof << ", " << -touch->shape[n] << '\n';
        }
    }
}

void DeckWriter::WriteBolts() {
    if (deck_.bolts.empty()) {
        return;
    }
    out_ << "*NODE, NSET=NALL\n"; // They start as warm as the others.
    for (const auto& [node, upper] : upperNodes_) {
        const auto& p = mesh_.nodes[static_cast<std::size_t>(node)];
        out_ << upper << ", " << p.x << ", " << p.y << ", " << p.z << '\n';
    }
    for (const auto node : boltNodes_) {
        out_ << node << ", 0.0, 0.0, 0.0\n";
    }
    for (std::size_t b = 0; b < deck_.bolts.size(); ++b) {
        const auto axis = Values(deck_.bolts[b].axis);
        for (const int node : deck_.bolts[b].nodes) {
            for (std::size_t i = 0; i < 3; ++i) {
                const bool moved = std::abs(axis[i]) > 1.0e-12;
                out_ << "*EQUATION\n" << (moved ? 3 : 2) << '\n' << upperNodes_.at(node) << ", " << i + 1 << ", 1.0\n" << node + 1 << ", " << i + 1 << ", -1.0\n";
                if (moved) {
                    out_ << boltNodes_[b] << ", 1, " << -axis[i] << '\n';
                }
            }
        }
    }
}

void DeckWriter::ForEachSide(const std::vector<int>& faces, const std::function<void(std::size_t element, std::size_t side)>& use) {
    if (sides_.empty()) {
        // The sides of an element in the numbering of CalculiX.
        constexpr std::size_t corners[4][3] = {{0, 1, 2}, {0, 3, 1}, {1, 3, 2}, {2, 3, 0}};
        for (std::size_t e = 0; e < mesh_.elements.size(); ++e) {
            for (std::size_t s = 0; s < 4; ++s) {
                std::array<int, 3> key{mesh_.elements[e][corners[s][0]], mesh_.elements[e][corners[s][1]],
                                       mesh_.elements[e][corners[s][2]]};
                std::sort(key.begin(), key.end());
                sides_[key] = {e + 1, s + 1};
            }
        }
    }
    for (const int f : faces) {
        for (const auto& t : mesh_.faces[static_cast<std::size_t>(f)].triangles) {
            std::array<int, 3> key{t[0], t[1], t[2]};
            std::sort(key.begin(), key.end());
            if (const auto it = sides_.find(key); it != sides_.end()) {
                use(it->second.first, it->second.second);
            }
        }
    }
}

void DeckWriter::WriteModel() {
    out_ << "*HEADING\nSpark Designer\n*NODE, NSET=NALL\n";
    for (std::size_t i = 0; i < mesh_.nodes.size(); ++i) {
        const auto& p = mesh_.nodes[i];
        out_ << i + 1 << ", " << p.x << ", " << p.y << ", " << p.z << '\n';
    }
    WriteBolts();
    if (print_) {
        WritePrinted();
    } else {
        for (std::size_t p = 0; p < parts_.size(); ++p) {
            const std::string name = "PART" + std::to_string(p + 1);
            out_ << "*ELEMENT, TYPE=C3D10, ELSET=" << name << '\n';
            for (std::size_t e = parts_[p].elements.begin; e < parts_[p].elements.end; ++e) {
                auto nodes = mesh_.elements[e];
                if (upperElements_.contains(e)) {
                    for (auto& node : nodes) {
                        const auto upper = upperNodes_.find(node);
                        node = upper == upperNodes_.end() ? node : static_cast<int>(upper->second) - 1;
                    }
                }
                WriteElement(e, nodes);
            }
            WriteMaterial(name.c_str(), MaterialOf(study_, p), 1.0, nullptr);
            out_ << "*SOLID SECTION, ELSET=" << name << ", MATERIAL=" << name << '\n';
        }
    }
    WriteSprings();
    if (moves_) {
        WriteHolds();
    }
    WriteWarmTies();
    WriteContacts();
    if (warm_ || Expands()) {
        out_ << "*INITIAL CONDITIONS, TYPE=TEMPERATURE\nNALL, " << study_.freeTemperature << '\n';
    }
}

template <typename Nodes>
void DeckWriter::WriteElement(std::size_t index, const Nodes& nodes) {
    out_ << index + 1;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        out_ << (i == 10 ? ",\n" : ", ") << nodes[i] + 1; // At most 16 numbers fit in a line.
    }
    out_ << '\n';
}

void DeckWriter::WritePrinted() {
    const auto write = [&](const std::string& name, double density, double solid) {
        Printing printing = study_.printing;
        printing.infill = density;
        const PrintedPlastic plastic(study_.material, printing);
        Stiffness mixed = plastic.Infill();
        for (std::size_t i = 0; i < 6; ++i) {
            for (std::size_t j = 0; j < 6; ++j) {
                mixed[i][j] += solid * (plastic.Solid()[i][j] - mixed[i][j]);
            }
        }
        WriteMaterial(name.c_str(), study_.material, density + (1.0 - density) * solid, &mixed);
        out_ << "*SOLID SECTION, ELSET=" << name << ", MATERIAL=" << name << '\n';
    };
    std::map<std::pair<double, int>, std::vector<std::size_t>> groups; // By density and level
    for (std::size_t e = 0; e < mesh_.elements.size(); ++e) {
        groups[{fill_[e], static_cast<int>(std::lround(print_->solid[e] * kLevels))}].push_back(e);
    }
    std::size_t number = 0;
    for (const auto& [kind, elements] : groups) {
        const std::string name = "FILL" + std::to_string(++number);
        out_ << "*ELEMENT, TYPE=C3D10, ELSET=" << name << '\n';
        for (const std::size_t e : elements) {
            WriteElement(e, mesh_.elements[e]);
        }
        write(name, kind.first, static_cast<double>(kind.second) / kLevels);
    }
    if (!wedges_.empty()) {
        out_ << "*ELEMENT, TYPE=C3D15, ELSET=WALLS\n";
        for (std::size_t e = 0; e < wedges_.size(); ++e) {
            WriteElement(mesh_.elements.size() + e, wedges_[e]);
        }
        write("WALLS", 1.0, 1.0);
    }
}

void DeckWriter::WriteMaterial(const char* name, const Material& m, double share, const Stiffness* stiffness) {
    out_ << "*MATERIAL, NAME=" << name << '\n';
    if (stiffness) {
        // Pairs of directions in the order that CalculiX reads. It counts XY, XZ, YZ.
        constexpr std::size_t pairs[21][2] = {{0, 0}, {0, 1}, {1, 1}, {0, 2}, {1, 2}, {2, 2}, {0, 3},
                                              {1, 3}, {2, 3}, {3, 3}, {0, 5}, {1, 5}, {2, 5}, {3, 5},
                                              {5, 5}, {0, 4}, {1, 4}, {2, 4}, {3, 4}, {5, 4}, {4, 4}};
        out_ << "*ELASTIC, TYPE=ANISO\n";
        for (std::size_t i = 0; i < 21; ++i) {
            out_ << (i == 0 ? "" : i % 8 == 0 ? ",\n" : ", ") << (*stiffness)[pairs[i][0]][pairs[i][1]];
        }
        out_ << '\n';
    } else if (moves_) {
        out_ << "*ELASTIC\n" << m.youngMPa << ", " << m.poisson << '\n';
        if (study_.kind == StudyKind::Stress && study_.yields && m.yieldMPa > 0.0) {
            WriteYielding(m);
        }
    }
    if (m.densityKgM3 > 0.0) {
        out_ << "*DENSITY\n" << share * m.densityKgM3 * kTonPerMm3 << '\n';
    }
    if (warm_) {
        out_ << "*CONDUCTIVITY\n" << m.conductivityWmK << '\n'; // The same number in mW/(mm K)
    }
    if (Expands()) {
        out_ << "*EXPANSION, ZERO=" << study_.freeTemperature << '\n' << m.expansionPerK << '\n';
    }
}

void DeckWriter::WriteYielding(const Material& m) {
    // About half of the stretch at break is even. The rest is in the neck that forms before it breaks.
    const double even = std::min(0.5 * m.breakStretch, 0.25);
    double stretch = std::log1p(even);
    double stress = m.breakMPa * (1.0 + even); // For the area as it is then
    if (!(even > 0.0) || !(stress > m.yieldMPa)) {
        stretch = 0.1; // Not known: hardly any more than the strength
        stress = m.yieldMPa + stretch * kUnknownHardening * m.youngMPa;
    }
    out_ << "*PLASTIC\n" << m.yieldMPa << ", 0.0\n" << stress << ", " << stretch << '\n';
}

} // namespace spark3d::simulation
