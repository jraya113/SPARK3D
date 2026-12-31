#include "spark3d/simulation/refine.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::simulation {

namespace {

/// How long the edges of the elements at a node are on average.
double SizeAt(const meshing::VolumeMesh& mesh, int node) {
    double sum = 0.0;
    int count = 0;
    for (const auto& element : mesh.elements) {
        if (std::ranges::find(element, node) == element.end()) {
            continue;
        }
        for (std::size_t i = 0; i < 4; ++i) {
            for (std::size_t k = i + 1; k < 4; ++k) {
                sum += Length(Minus(mesh.nodes[static_cast<std::size_t>(element[i])], mesh.nodes[static_cast<std::size_t>(element[k])]));
                ++count;
            }
        }
    }
    return count > 0 ? sum / count : 0.0;
}

} // namespace

bool CanRefine(StudyKind kind) {
    return kind == StudyKind::Stress || kind == StudyKind::HeatStress || kind == StudyKind::Fatigue;
}

RefineEnd JudgeRounds(const std::vector<double>& stresses, double settled) {
    const std::size_t count = stresses.size();
    if (count < 2) {
        return RefineEnd::NotYet;
    }
    const double last = stresses[count - 1];
    const double before = stresses[count - 2];
    if (std::abs(last - before) <= settled * std::abs(last)) {
        return RefineEnd::Settled;
    }
    // At a sharp corner, every halving of the elements raises the stress by about the same factor.
    // At a real peak, each rise is much smaller than the one before.
    if (count >= 3 && before > stresses[count - 3] && last > before && std::log(last / before) > 0.6 * std::log(before / stresses[count - 3])) {
        return RefineEnd::SharpCorner;
    }
    return RefineEnd::NotYet;
}

kernel::Result<RefineResult> RefineStudy(const RunRequest& given, const RefineOptions& options) {
    using Out = kernel::Result<RefineResult>;
    if (!CanRefine(given.study.kind)) {
        return Out::Failure("Only studies of stress and fatigue can be refined");
    }
    RunRequest request = given;
    RefineResult out;
    std::vector<double> stresses;
    for (int round = 0; round < std::max(2, options.mostRounds); ++round) {
        auto solved = RunStudy(request);
        if (!solved) {
            return Out::Failure(solved.error);
        }
        const auto stress = ValuesOf(solved.value, 0, Quantity::VonMises);
        const auto high = RangeOf(stress).high;
        if (high.node < 0 || !(high.value > 0.0)) {
            return Out::Failure("There is no stress in the part, so there is nothing to refine");
        }
        const auto& mesh = solved.value.mesh;
        const Vec3 at = mesh.nodes[static_cast<std::size_t>(high.node)];
        out.rounds.push_back({SizeAt(mesh, high.node), mesh.elements.size(), high.value, at});
        stresses.push_back(high.value);
        out.result = std::move(solved.value);
        if (options.onRound) {
            options.onRound(out.rounds.back());
        }
        out.end = JudgeRounds(stresses, options.settled);
        // Three rounds tell a corner from a peak that grew because the first elements were far too large.
        if (out.end == RefineEnd::Settled || (out.end == RefineEnd::SharpCorner && round >= 3)) {
            break;
        }
        request.finer.push_back({at, 0.5 * out.rounds.back().size});
    }
    if (out.end == RefineEnd::SharpCorner) {
        out.result.warnings.push_back(InWords(out).substr(0, InWords(out).size() - 1));
    }
    return Out::Success(std::move(out));
}

std::string InWords(const RefineResult& refined) {
    if (refined.rounds.empty()) {
        return {};
    }
    const std::string stress = NumberText(refined.rounds.back().stress) + " MPa";
    const std::string rounds = std::to_string(refined.rounds.size()) + " rounds";
    switch (refined.end) {
    case RefineEnd::Settled: return "The highest stress settled at " + stress + " after " + rounds + ". It is a real peak, not an effect of the elements.";
    case RefineEnd::SharpCorner:
        return "The stress at one place grows with smaller elements each time, and is now " + stress +
               ". That happens at a sharp inner corner or at the edge of a support, and is not a real value. Add a fillet there, or look at the stress a little away from it.";
    case RefineEnd::NotYet: return "The highest stress is " + stress + " after " + rounds + ", and still changes. Refine again with more rounds.";
    }
    return {};
}

} // namespace spark3d::simulation
