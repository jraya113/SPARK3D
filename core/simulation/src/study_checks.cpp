// What a study still needs before it can be calculated.
#include "spark3d/simulation/study.hpp"

#include <algorithm>
#include <initializer_list>
#include <iomanip>
#include <locale>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>

namespace spark3d::simulation {

namespace {

bool Any(const Study& study, std::initializer_list<LoadKind> kinds) {
    return std::any_of(study.loads.begin(), study.loads.end(), [&](const Load& load) {
        return Accepts(study.kind, load.kind) && std::find(kinds.begin(), kinds.end(), load.kind) != kinds.end();
    });
}

std::string MissingInFlow(const Study& study) {
    if (!(study.fluid.densityKgM3 > 0.0) || !(study.fluid.viscosityMPas > 0.0)) {
        return "The fluid needs a density and a viscosity";
    }
    int winds = 0;
    int pressures = 0;
    bool moves = false;
    bool differ = false;
    std::optional<double> first;
    for (const auto& load : study.loads) {
        if (!Accepts(StudyKind::Flow, load.kind)) {
            continue;
        }
        if (load.kind == LoadKind::Wind) {
            winds += 1;
        } else if (load.kind == LoadKind::FlowPressure) {
            pressures += 1;
            differ = differ || (first && *first != load.magnitude);
            first = load.magnitude;
        }
        if (load.kind != LoadKind::FlowPressure) {
            moves = moves || load.magnitude != 0.0;
        }
    }
    const bool inside = Any(study, {LoadKind::FlowSpeed, LoadKind::FlowVolume, LoadKind::FlowPressure});
    if (winds == 0 && !inside) {
        return "Add a wind for a flow around the body, or a speed, a volume or a pressure at each opening for a flow through it";
    }
    if (winds > 0 && inside) {
        return "A study can have a wind around the body or a flow through it, but not both";
    }
    if (winds > 1) {
        return "A study can only have one wind";
    }
    if (winds > 0) {
        return moves ? "" : "The wind needs a speed";
    }
    if (pressures == 0) {
        return "Give one opening a flow pressure, so that the fluid can come in or leave there. 0 is an open end";
    }
    if (!moves && !differ) {
        return "Nothing moves the fluid. Give an opening a speed or a volume, or two openings different pressures";
    }
    return {};
}

std::string NotKnown(const Material& material, const char* value) {
    return "The " + std::string(value) + " of " + (material.name.empty() ? "the material" : material.name) +
           " is not known. Type it in Study Material, or choose another material";
}

std::string MissingInCooling(const Study& study) {
    for (std::size_t i = 0; i <= study.others.size(); ++i) {
        if (const Material& m = MaterialOf(study, i); !(m.conductivityWmK > 0.0)) {
            return NotKnown(m, "thermal conductivity");
        }
    }
    int winds = 0;
    bool heats = false;
    for (const auto& load : study.loads) {
        winds += load.kind == LoadKind::Wind ? 1 : 0;
        heats = heats || ((load.kind == LoadKind::HeatSource || load.kind == LoadKind::HeatSpot) && load.magnitude != 0.0);
        if (load.kind == LoadKind::Fan && !(load.diameter > 0.0)) {
            return "The fan needs a diameter";
        }
    }
    if (!heats) {
        return "Say which parts make heat, with Heat Source or Heat Spot";
    }
    return winds > 1 ? "A study can only have one wind" : "";
}

/// What one of the materials lacks for the study.
std::string MissingInMaterial(const Study& study, const Material& m) {
    const bool moves = study.kind != StudyKind::Heat;
    const bool warm = study.kind == StudyKind::Heat || study.kind == StudyKind::HeatStress;
    if (moves && !(m.youngMPa > 0.0)) {
        return NotKnown(m, "stiffness (Young's modulus)");
    }
    if (moves && !(m.poisson >= 0.0 && m.poisson < 0.5)) {
        return "Poisson's ratio of the material must be from 0 to less than 0.5";
    }
    if (warm && !(m.conductivityWmK > 0.0)) {
        return NotKnown(m, "thermal conductivity");
    }
    if ((study.kind == StudyKind::Vibration || study.kind == StudyKind::Impact || Any(study, {LoadKind::Gravity, LoadKind::Spin})) && !(m.densityKgM3 > 0.0)) {
        return NotKnown(m, "density");
    }
    if ((study.kind == StudyKind::HeatStress || (moves && Any(study, {LoadKind::Warming}))) && m.expansionPerK == 0.0) {
        return NotKnown(m, "thermal expansion");
    }
    return {};
}

std::string MissingInFatigue(const Study& study) {
    const auto& f = study.fatigue;
    if (f.cycle == LoadCycle::History && (f.history.size() < 2 || std::ranges::all_of(f.history, [&f](double v) { return v == f.history.front(); }))) {
        return "The load history needs at least two different values. Type or open it in Edit Study";
    }
    for (std::size_t i = 0; f.finish != SurfaceFinish::Welded && i <= study.others.size(); ++i) {
        if (const Material& m = MaterialOf(study, i); !(m.breakMPa > 0.0)) {
            return NotKnown(m, "tensile strength");
        }
    }
    return {};
}

} // namespace

std::string MissingInput(const Study& study) {
    const Material& m = study.material;
    const bool moves = study.kind != StudyKind::Heat;
    const bool warm = study.kind == StudyKind::Heat || study.kind == StudyKind::HeatStress;
    if (study.bodyId.empty()) {
        return "Choose the body to simulate";
    }
    if (study.kind == StudyKind::Flow) {
        return MissingInFlow(study);
    }
    if (study.kind == StudyKind::Cooling) {
        return MissingInCooling(study);
    }
    if (moves && !(m.youngMPa > 0.0)) {
        return NotKnown(m, "stiffness (Young's modulus)");
    }
    if (moves && !(m.poisson >= 0.0 && m.poisson < 0.5)) {
        return "Poisson's ratio of the material must be from 0 to less than 0.5";
    }
    if (study.printing.on && UsesPrinting(study.kind)) {
        if (auto problem = ProblemWith(study.printing); !problem.empty()) {
            return problem;
        }
    }
    if (study.kind == StudyKind::Warping) {
        const auto& heat = study.printing.heat;
        if (!study.printing.on) {
            return "Say how the part is printed, with 3D Printing";
        }
        if (m.expansionPerK == 0.0) {
            return NotKnown(m, "thermal expansion");
        }
        return heat.sets > heat.air ? "" : "The plastic must set at a higher temperature than that of the air around the part";
    }
    if (!study.others.empty() && study.printing.on && UsesPrinting(study.kind)) {
        return "Studies of several parts take each part as solid. Turn off 3D Printing, or take the other parts out of the study";
    }
    if (study.kind == StudyKind::Stress && (study.yields || study.largeMovement)) {
        if (study.printing.on) {
            return "Large movements and yielding cannot be calculated for a 3D printed part. Turn off one of the two";
        }
        bool strong = m.yieldMPa > 0.0;
        for (const auto& part : study.others) {
            strong = strong || part.material.yieldMPa > 0.0;
        }
        if (study.yields && !strong) {
            return NotKnown(m, "strength");
        }
    }
    for (std::size_t i = 0; i <= study.others.size(); ++i) {
        if (auto lacks = MissingInMaterial(study, MaterialOf(study, i)); !lacks.empty()) {
            return lacks;
        }
    }
    if (warm && !Any(study, {LoadKind::Temperature, LoadKind::Convection})) {
        return "Give a face a temperature or a convection, so that the heat has somewhere to go";
    }
    if (study.kind == StudyKind::Impact) {
        const auto speeds = std::count_if(study.loads.begin(), study.loads.end(), [](const Load& l) { return l.kind == LoadKind::Speed && l.magnitude != 0.0; });
        if (speeds != 1) {
            return speeds == 0 ? "Say how fast the part hits something, with Impact" : "An impact study takes only one speed. Delete the others";
        }
        return {};
    }
    const bool held = std::any_of(study.supports.begin(), study.supports.end(),
                                  [&](const Support& s) { return Accepts(study.kind, s.kind); });
    if (moves && study.kind != StudyKind::Vibration && !held) {
        return "Add a support that holds the part";
    }
    const bool pulled = std::any_of(study.supports.begin(), study.supports.end(), [](const Support& s) {
        return s.kind == SupportKind::Displacement &&
               std::any_of(s.displacement.begin(), s.displacement.end(), [](const auto& d) { return d.value_or(0.0) != 0.0; });
    });
    const bool loaded = std::any_of(study.loads.begin(), study.loads.end(),
                                    [&](const Load& l) { return Accepts(study.kind, l.kind) && l.magnitude != 0.0; });
    if (study.kind == StudyKind::Fatigue) {
        if (auto lacks = MissingInFatigue(study); !lacks.empty()) {
            return lacks;
        }
    }
    if (((study.kind == StudyKind::Stress || study.kind == StudyKind::Fatigue) && !loaded && !pulled) || (study.kind == StudyKind::Buckling && !loaded)) {
        return "Add a load";
    }
    return {};
}

} // namespace spark3d::simulation
