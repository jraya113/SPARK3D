#include "spark3d/simulation/fatigue.hpp"

#include "spark3d/simulation/results.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spark3d::simulation {

namespace {

constexpr double kEndless = std::numeric_limits<double>::infinity();
constexpr double kMostReserve = kMaxSafety;

enum class Family { Steel, Iron, OtherMetal, Plastic };

/// The library also has materials of the user without a category, so the values have to say it.
Family FamilyOf(const Material& m) {
    if (m.youngMPa >= 170000.0) {
        return Family::Steel;
    }
    if (m.youngMPa < 20000.0) {
        return Family::Plastic;
    }
    return m.densityKgM3 > 6800.0 && m.densityKgM3 < 7600.0 ? Family::Iron : Family::OtherMetal;
}

/// How much weaker a surface is than a polished one, after the tests of Noll and Lipson.
double FinishFactor(SurfaceFinish finish, double strength) {
    double a = 1.0;
    double b = 0.0;
    switch (finish) {
    case SurfaceFinish::Polished:
    case SurfaceFinish::Welded: return 1.0;
    case SurfaceFinish::Ground: a = 1.58, b = -0.085; break;
    case SurfaceFinish::Machined: a = 4.51, b = -0.265; break;
    case SurfaceFinish::Rolled: a = 57.7, b = -0.718; break;
    case SurfaceFinish::Forged: a = 272.0, b = -0.995; break;
    }
    return std::min(1.0, a * std::pow(strength, b));
}

constexpr std::array<std::array<double, 2>, 5> kSurvival{{{0.5, 1.0}, {0.9, 0.897}, {0.95, 0.868}, {0.99, 0.814}, {0.999, 0.753}}};

double SurvivalFactor(double share) {
    double factor = 1.0;
    for (const auto& [known, value] : kSurvival) {
        if (share + 1.0e-9 >= known) {
            factor = value;
        }
    }
    return factor;
}

/// A welded seam as in the recommendations of the International Institute of Welding, for the stress right
/// beside the seam. They already hold for more than 95 of 100 seams.
EnduranceCurve SeamCurve(const Material& m) {
    const double classed = FamilyOf(m) == Family::Steel || FamilyOf(m) == Family::Iron ? 90.0 : 36.0; // MPa of range at 2 million
    constexpr double at = 2.0e6;
    constexpr double knee = 1.0e7;
    constexpr double end = 1.0e9;
    const double kneeStress = 0.5 * classed * std::pow(at / knee, 1.0 / 3.0);
    EnduranceCurve curve;
    curve.points = {{1.0e4, 0.5 * classed * std::pow(at / 1.0e4, 1.0 / 3.0)}, {knee, kneeStress}, {end, kneeStress * std::pow(knee / end, 1.0 / 22.0)}};
    curve.strongest = m.breakMPa > 0.0 ? m.breakMPa : kEndless;
    curve.welded = true;
    return curve;
}

/// The usual estimate from the tensile strength, for a polished sample.
void Estimate(EnduranceCurve& curve, const Material& m) {
    const double strength = m.breakMPa;
    switch (FamilyOf(m)) {
    case Family::Steel:
        curve.points = {{1.0e3, 0.9 * strength}, {1.0e6, std::min(0.5 * strength, 700.0)}};
        curve.limit = curve.points.back()[1];
        break;
    case Family::Iron:
        curve.points = {{1.0e3, 0.9 * strength}, {1.0e6, 0.4 * strength}};
        curve.limit = curve.points.back()[1];
        break;
    case Family::OtherMetal: curve.points = {{1.0e3, 0.9 * strength}, {5.0e8, std::min(0.4 * strength, 130.0 + 0.25 * std::max(0.0, strength - 500.0))}}; break;
    case Family::Plastic: curve.points = {{1.0e3, 0.7 * strength}, {1.0e7, 0.25 * strength}}; break;
    }
}

/// The sign tells a pull from a push, by the stronger of the two.
double SignedStress(const Stress& s) {
    const auto principal = PrincipalStresses(s);
    return std::abs(principal[2]) > std::abs(principal[0]) ? -VonMises(s) : VonMises(s);
}

/// The lives between 0 and the highest stress, so that a long history is not counted again for each node.
class LifeTable {
public:
    template <typename Life>
    LifeTable(double highest, const Life& life) : highest_(std::max(highest, 1.0e-9)) {
        for (std::size_t i = 0; i < kSteps; ++i) {
            logs_[i] = std::log10(std::clamp(life(highest_ * static_cast<double>(i) / (kSteps - 1)), 1.0, kEndlessCycles));
        }
    }
    [[nodiscard]] double At(double stress) const {
        const double place = std::clamp(stress / highest_, 0.0, 1.0) * (kSteps - 1);
        const auto low = std::min(static_cast<std::size_t>(place), kSteps - 2);
        return std::pow(10.0, std::lerp(logs_[low], logs_[low + 1], place - static_cast<double>(low)));
    }

private:
    static constexpr std::size_t kSteps = 2000;
    double highest_;
    std::array<double, kSteps> logs_{};
};

/// The highest stress in this direction that still lasts for the wanted cycles.
template <typename Life>
double AllowedStress(const Life& life, double wanted, double strongest) {
    double low = 0.0;
    double high = std::isfinite(strongest) ? strongest : 1.0e5;
    while (life(high) >= wanted && high < 1.0e7) {
        high *= 2.0; // A push can be far above the strength in tension.
    }
    for (int i = 0; i < 60; ++i) {
        const double middle = 0.5 * (low + high);
        (life(middle) >= wanted ? low : high) = middle;
    }
    return low;
}

} // namespace

const std::vector<double>& SurvivalShares() {
    static const std::vector<double> shares{0.5, 0.9, 0.95, 0.99, 0.999};
    return shares;
}

const char* TitleOf(LoadCycle cycle) {
    switch (cycle) {
    case LoadCycle::OnAndOff: return "On and off";
    case LoadCycle::BackAndForth: return "Back and forth";
    case LoadCycle::Ratio: return "Between two values";
    case LoadCycle::History: return "Load history";
    }
    return "";
}

const char* TitleOf(MeanCorrection mean) {
    switch (mean) {
    case MeanCorrection::Goodman: return "Goodman";
    case MeanCorrection::Gerber: return "Gerber";
    case MeanCorrection::Soderberg: return "Soderberg";
    case MeanCorrection::None: return "None";
    }
    return "";
}

const char* TitleOf(SurfaceFinish finish) {
    switch (finish) {
    case SurfaceFinish::Polished: return "Polished";
    case SurfaceFinish::Ground: return "Ground";
    case SurfaceFinish::Machined: return "Machined";
    case SurfaceFinish::Rolled: return "Hot rolled";
    case SurfaceFinish::Forged: return "Forged";
    case SurfaceFinish::Welded: return "Welded seam";
    }
    return "";
}

double EnduranceCurve::CyclesAt(double amplitude) const {
    if (!(amplitude > 0.0) || (limit > 0.0 && amplitude <= limit)) {
        return kEndless;
    }
    if (amplitude >= strongest || points.size() < 2) {
        return 1.0;
    }
    std::size_t next = 1;
    while (next + 1 < points.size() && amplitude < points[next][1]) {
        ++next;
    }
    const auto& a = points[next - 1];
    const auto& b = points[next];
    const double slope = std::log(b[0] / a[0]) / std::log(b[1] / a[1]);
    return std::max(1.0, a[0] * std::pow(amplitude / a[1], slope));
}

kernel::Result<EnduranceCurve> CurveOf(const Material& material, const FatigueSettings& settings) {
    using Out = kernel::Result<EnduranceCurve>;
    if (settings.finish == SurfaceFinish::Welded) {
        return Out::Success(SeamCurve(material));
    }
    if (!(material.breakMPa > 0.0)) {
        return Out::Failure("The tensile strength of " + (material.name.empty() ? std::string("the material") : material.name) +
                            " is not known. Type it in Study Material, or choose another material");
    }
    EnduranceCurve curve;
    curve.strongest = material.breakMPa;
    if (material.fatigue.size() >= 2) {
        curve.points = material.fatigue;
        curve.estimated = false;
    } else {
        Estimate(curve, material);
    }
    // At few cycles, neither the finish nor the scatter counts. Their weight grows up to the last point.
    const double weaker = FinishFactor(settings.finish, material.breakMPa) * SurvivalFactor(settings.survive);
    constexpr double few = 1.0e3;
    const double most = std::log(std::max(1.0e6, curve.limit > 0.0 ? 0.0 : curve.points.back()[0]) / few);
    for (auto& [cycles, stress] : curve.points) {
        stress *= std::pow(weaker, std::clamp(std::log(cycles / few) / most, 0.0, 1.0));
    }
    curve.limit *= weaker;
    return Out::Success(std::move(curve));
}

double WithoutMean(double amplitude, double mean, const Material& material, MeanCorrection correction) {
    if (mean <= 0.0 || correction == MeanCorrection::None) {
        return amplitude;
    }
    const double strength = correction == MeanCorrection::Soderberg && material.yieldMPa > 0.0 ? material.yieldMPa : material.breakMPa;
    if (!(strength > 0.0)) {
        return amplitude;
    }
    const double share = mean / strength;
    const double left = 1.0 - (correction == MeanCorrection::Gerber ? share * share : share);
    return left > 0.0 ? amplitude / left : kEndless;
}

double LifeAt(double stress, const std::vector<LoadSwing>& swings, const EnduranceCurve& curve, const Material& material, MeanCorrection correction) {
    double harm = 0.0; // In one cycle, or in one run through the history. 1 starts a crack.
    for (const auto& swing : swings) {
        const double amplitude = 0.5 * swing.range * std::abs(stress);
        const double mean = swing.mean * stress;
        if (amplitude + std::abs(mean) >= curve.strongest && amplitude + mean > 0.0) {
            return 1.0;
        }
        harm += swing.count / curve.CyclesAt(curve.welded ? amplitude : WithoutMean(amplitude, mean, material, correction));
    }
    return harm > 0.0 ? std::max(1.0, 1.0 / harm) : kEndless;
}

kernel::Result<FatigueResult> FindFatigue(const StudyResult& result) {
    using Out = kernel::Result<FatigueResult>;
    if (result.steps.empty() || result.steps.front().stress.empty()) {
        return Out::Failure("There is no stress from which to find the life");
    }
    const auto& settings = result.study.fatigue;
    const auto swings = SwingsOf(settings);
    std::vector<double> stress;
    stress.reserve(result.steps.front().stress.size());
    std::ranges::transform(result.steps.front().stress, std::back_inserter(stress), SignedStress);

    FatigueResult out;
    out.estimated = false;
    out.cycles.resize(stress.size(), kEndlessCycles);
    out.reserve.resize(stress.size(), kMostReserve);
    out.shortest = kEndless;
    out.lowestReserve = kEndless;
    for (std::size_t part = 0; part < std::max<std::size_t>(result.parts.size(), 1); ++part) {
        const Material& material = MaterialOf(result.study, part);
        const auto curve = CurveOf(material, settings);
        if (!curve) {
            return Out::Failure(curve.error);
        }
        out.estimated = out.estimated || curve.value.estimated;
        const auto nodes = result.parts.empty() ? MeshPart::Range{0, stress.size()} : result.parts[part].nodes;
        double highest = 0.0;
        for (std::size_t n = nodes.begin; n < nodes.end; ++n) {
            highest = std::max(highest, std::abs(stress[n]));
        }
        const auto life = [&](double sign) {
            return [&, sign](double size) { return LifeAt(sign * size, swings, curve.value, material, settings.mean); };
        };
        const std::array<LifeTable, 2> tables{LifeTable(highest, life(1.0)), LifeTable(highest, life(-1.0))};
        const std::array<double, 2> allowed{AllowedStress(life(1.0), settings.wantedCycles, curve.value.strongest),
                                            AllowedStress(life(-1.0), settings.wantedCycles, curve.value.strongest)};
        for (std::size_t n = nodes.begin; n < nodes.end; ++n) {
            const std::size_t push = stress[n] < 0.0 ? 1 : 0;
            const double size = std::abs(stress[n]);
            const double reserve = allowed[push] / std::max(size, 1.0e-12);
            out.cycles[n] = tables[push].At(size);
            out.reserve[n] = std::min(reserve, kMostReserve);
            if (reserve < out.lowestReserve) {
                out.lowestReserve = reserve;
                out.node = static_cast<int>(n);
                out.part = part;
                out.stress = stress[n];
                out.shortest = std::min(life(push == 1 ? -1.0 : 1.0)(size), kEndlessCycles);
            }
        }
    }
    return Out::Success(std::move(out));
}

Study StressStudyOf(const Study& fatigue) {
    Study study = fatigue;
    study.kind = StudyKind::Stress;
    study.printing.on = false;
    study.yields = false;
    study.largeMovement = false;
    return study;
}

std::string CyclesText(double cycles) {
    if (cycles >= kEndlessCycles) {
        return "practically for ever";
    }
    if (cycles >= 1.0e9) {
        return NumberText(cycles * 1.0e-9) + " billion cycles";
    }
    if (cycles >= 1.0e6) {
        return NumberText(cycles * 1.0e-6) + " million cycles";
    }
    return NumberText(std::floor(cycles)) + (cycles < 2.0 ? " cycle" : " cycles");
}

} // namespace spark3d::simulation
