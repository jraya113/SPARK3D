// The second half of the text for CalculiX: what is held, and the steps with the loads.
#include "deck_writer.hpp"

#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::simulation {

void DeckWriter::WriteHolds() {
    std::ostringstream equations;
    std::ostringstream extra; // Nodes that carry the distances of slanted supports
    for (auto* stream : {&equations, &extra}) {
        stream->imbue(std::locale::classic());
        stream->precision(12);
    }
    const std::size_t first = nextNode_;
    auto& next = nextNode_;
    for (const auto& [node, hold] : holds_) {
        const std::size_t rows = hold.directions.size();
        std::array<std::array<double, 4>, 3> a{}; // One row for each direction: d . u = distance
        for (std::size_t r = 0; r < rows; ++r) {
            const auto v = Values(hold.directions[r]);
            a[r] = {v[0], v[1], v[2], hold.distances[r]};
        }
        auto follows = hold.follows;
        std::array<bool, 3> used{};
        std::array<std::size_t, 3> pivots{}; // The coordinate that each row determines
        for (std::size_t r = 0; r < rows; ++r) {
            std::size_t row = r;
            std::size_t column = 0;
            double largest = -1.0;
            for (std::size_t i = r; i < rows; ++i) {
                for (std::size_t c = 0; c < 3; ++c) {
                    if (!used[c] && std::abs(a[i][c]) > largest) {
                        largest = std::abs(a[i][c]);
                        row = i;
                        column = c;
                    }
                }
            }
            std::swap(a[r], a[row]);
            std::swap(follows[r], follows[row]);
            used[column] = true;
            pivots[r] = column;
            const double pivot = a[r][column];
            for (auto& value : a[r]) {
                value /= pivot;
            }
            for (auto& term : follows[r]) {
                term.factor /= pivot;
            }
            for (std::size_t i = 0; i < rows; ++i) {
                if (i != r) {
                    const double factor = a[i][column];
                    for (std::size_t c = 0; c < 4; ++c) {
                        a[i][c] -= factor * a[r][c];
                    }
                    Hold::AddTerms(follows[i], follows[r], -factor);
                }
            }
        }
        for (std::size_t r = 0; r < rows; ++r) {
            // The first coordinate of an equation must not appear in another one.
            std::vector<std::pair<std::size_t, double>> terms{{pivots[r] + 1, 1.0}};
            for (std::size_t c = 0; c < 3; ++c) {
                if (c != pivots[r] && std::abs(a[r][c]) > 1.0e-9) {
                    terms.emplace_back(c + 1, a[r][c]);
                }
            }
            const auto& others = follows[r]; // On the other side of the equation
            if (terms.size() == 1 && others.empty()) {
                boundaries_ << node + 1 << ", " << terms[0].first << ", " << terms[0].first << ", " << a[r][3] << '\n';
                continue;
            }
            const bool moved = a[r][3] != 0.0;
            equations << "*EQUATION\n" << terms.size() + others.size() + (moved ? 1U : 0U) << '\n';
            for (const auto& [dof, factor] : terms) {
                equations << node + 1 << ", " << dof << ", " << factor << '\n';
            }
            for (const auto& term : others) {
                equations << term.node + 1 << ", " << term.axis + 1 << ", " << -term.factor << '\n';
            }
            if (moved) {
                equations << next << ", 1, -1.0\n";
                extra << next << ", 0.0, 0.0, 0.0\n";
                boundaries_ << next << ", 1, 1, " << a[r][3] << '\n';
                ++next;
            }
        }
    }
    if (next > first) {
        out_ << "*NODE\n" << extra.str();
    }
    out_ << equations.str();
    // A frequency run only takes supports from here.
    if (study_.kind == StudyKind::Vibration || study_.kind == StudyKind::Buckling) {
        WriteBoundaries();
    }
}

void DeckWriter::WriteBoundaries() {
    if (const auto text = boundaries_.str(); !text.empty()) {
        out_ << "*BOUNDARY\n" << text;
    }
}

void DeckWriter::WriteStep() {
    const bool stress = study_.kind == StudyKind::Stress;
    const bool curved = stress && (study_.yields || study_.largeMovement);
    const bool steps = stress && (curved || SolvesContacts() || !deck_.bolts.empty());
    const std::string begin = steps ? std::string("*STEP, INC=1000") + (study_.largeMovement ? ", NLGEOM\n" : "\n") : "*STEP\n";
    const char* sizes = !steps ? "*STATIC\n" : curved ? "*STATIC\n0.1, 1.0, 1.0e-6, 0.25\n" : "*STATIC\n1.0, 1.0, 1.0e-5, 1.0\n";
    out_ << begin;
    if (!deck_.bolts.empty()) { // First, the bolts are tightened. Then their length stays, and the other loads come.
        out_ << sizes;
        WriteBoundaries();
        out_ << "*CLOAD\n";
        for (std::size_t b = 0; b < boltNodes_.size(); ++b) {
            out_ << boltNodes_[b] << ", 1, " << -deck_.bolts[b].force << '\n';
        }
        out_ << "*END STEP\n" << begin;
    }
    switch (study_.kind) {
    case StudyKind::Fatigue: // Its stress is that of a stress study.
    case StudyKind::Stress: out_ << sizes; break;
    case StudyKind::Vibration: out_ << "*FREQUENCY\n" << study_.modes << '\n'; break;
    case StudyKind::Buckling: out_ << "*BUCKLE\n" << study_.modes << ", 1.0e-3\n"; break;
    case StudyKind::Heat: out_ << "*HEAT TRANSFER, STEADY STATE\n"; break;
    case StudyKind::HeatStress: out_ << "*UNCOUPLED TEMPERATURE-DISPLACEMENT, STEADY STATE\n"; break;
    case StudyKind::Warping:
    case StudyKind::Impact:
    case StudyKind::Cooling:
    case StudyKind::Flow: break; // Not solved by CalculiX
    }
    if (study_.kind == StudyKind::Stress || study_.kind == StudyKind::HeatStress) {
        WriteBoundaries();
    }
    if (!temperatures_.empty()) {
        out_ << "*BOUNDARY\n";
        for (const auto& [node, value] : temperatures_) {
            out_ << node + 1 << ", " << kTemperatureDof << ", " << kTemperatureDof << ", " << value << '\n';
        }
    }
    if (moves_ && study_.kind != StudyKind::Vibration) {
        std::ostringstream loads;
        loads.imbue(std::locale::classic());
        loads.precision(12);
        for (std::size_t n = 0; n < deck_.nodeLoads.size(); ++n) {
            const auto f = Values(deck_.nodeLoads[n]);
            for (std::size_t i = 0; i < 3; ++i) {
                if (f[i] != 0.0) {
                    loads << n + 1 << ", " << i + 1 << ", " << f[i] << '\n';
                }
            }
        }
        const auto text = loads.str();
        if (!deck_.bolts.empty()) {
            out_ << "*BOUNDARY, FIXED\n";
            for (const auto node : boltNodes_) {
                out_ << node << ", 1, 1\n";
            }
            out_ << "*CLOAD, OP=NEW\n" << (text.empty() ? "1, 1, 0.0\n" : text);
        } else if (!text.empty()) {
            out_ << "*CLOAD\n" << text;
        }
    }
    if (study_.kind == StudyKind::Stress && warming_ != 0.0) {
        out_ << "*TEMPERATURE\nNALL, " << study_.freeTemperature + warming_ << '\n';
    }
    if (std::any_of(nodeHeat_.begin(), nodeHeat_.end(), [](double q) { return q != 0.0; })) {
        out_ << "*CFLUX\n";
        for (std::size_t n = 0; n < nodeHeat_.size(); ++n) {
            if (nodeHeat_[n] != 0.0) {
                out_ << n + 1 << ", " << kTemperatureDof << ", " << nodeHeat_[n] << '\n';
            }
        }
    }
    if (const auto text = films_.str(); !text.empty()) {
        out_ << "*FILM\n" << text;
    }
    switch (study_.kind) {
    case StudyKind::Fatigue:
    case StudyKind::Stress: // The stress in printed plastic is calculated from the displacements.
        out_ << "*NODE FILE" << (steps ? ", FREQUENCY=1000" : "") << "\nU, RF\n";
        if (!print_) {
            out_ << "*EL FILE" << (steps ? ", FREQUENCY=1000" : "") << (study_.yields ? "\nS, PEEQ\n" : "\nS\n");
        }
        if (ShowsUnloaded(study_)) {
            out_ << "*END STEP\n" << begin << sizes << "*CLOAD, OP=NEW\n1, 1, 0.0\n";
            if (warming_ != 0.0) {
                out_ << "*TEMPERATURE\nNALL, " << study_.freeTemperature << '\n';
            }
        }
        break;
    case StudyKind::Vibration: out_ << "*NODE FILE\nU\n"; break;
    case StudyKind::Buckling: out_ << "*NODE FILE\nU\n"; break;
    case StudyKind::Heat: out_ << "*NODE FILE\nNT\n*EL FILE\nHFL\n"; break;
    case StudyKind::HeatStress: out_ << "*NODE FILE\nU, NT, RF\n*EL FILE\nS, HFL\n"; break;
    case StudyKind::Warping:
    case StudyKind::Impact:
    case StudyKind::Cooling:
    case StudyKind::Flow: break;
    }
    out_ << "*END STEP\n";
}

} // namespace spark3d::simulation
