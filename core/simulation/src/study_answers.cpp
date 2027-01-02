#include "spark3d/simulation/study_answers.hpp"

#include "spark3d/simulation/weld_check.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::simulation {

namespace {

/// Three digits, rounded down for how much a part can take.
std::string FactorText(double factor) {
    const double step = factor < 10.0 ? 0.01 : 0.1;
    return NumberText(std::floor(factor / step + 1.0e-9) * step) + "\u00D7";
}

/// The nodes of a part, or all of them.
MeshPart::Range NodesOf(const StudyResult& result, std::size_t part) {
    return result.parts.empty() ? MeshPart::Range{0, result.mesh.nodes.size()} : result.parts[part].nodes;
}

std::string NameAt(const StudyResult& result, int node) {
    for (const auto& part : result.parts) {
        if (result.parts.size() > 1 && node >= 0 && static_cast<std::size_t>(node) >= part.nodes.begin && static_cast<std::size_t>(node) < part.nodes.end) {
            return part.name;
        }
    }
    return {};
}

bool HasUnknownStrength(const StudyResult& result) {
    for (std::size_t p = 0; p < std::max<std::size_t>(result.parts.size(), 1); ++p) {
        if (!(MaterialOf(result.study, p).yieldMPa > 0.0)) {
            return true;
        }
    }
    return false;
}

/// True when twice the loads cause twice the stress.
bool IsProportional(const StudyResult& result) {
    return !result.study.yields && !result.study.largeMovement && result.bolts.empty() &&
           std::ranges::none_of(result.contacts, [](const ContactForce& c) { return c.kind == ContactKind::Touching; });
}

/// The values of the parts alone. Welds are compared with the rules of a standard instead.
std::vector<double> WithoutWelds(const StudyResult& result, Quantity quantity, double harmless) {
    auto values = ValuesOf(result, 0, quantity);
    for (const auto& part : result.parts) {
        if (std::ranges::find(result.welds, part.bodyId, &WeldForce::bodyId) != result.welds.end() && part.nodes.end <= values.size()) {
            std::fill(values.begin() + static_cast<std::ptrdiff_t>(part.nodes.begin), values.begin() + static_cast<std::ptrdiff_t>(part.nodes.end), harmless);
        }
    }
    return values;
}

void AnswerStrength(const StudyResult& result, StudyAnswer& answer) {
    const auto stress = RangeOf(WithoutWelds(result, Quantity::VonMises, 0.0)).high;
    const auto safety = RangeOf(WithoutWelds(result, Quantity::Safety, kMaxSafety)).low;
    if (safety.node < 0 || (HasUnknownStrength(result) && safety.value >= kMaxSafety)) {
        answer.sentences.push_back("The highest stress is " + NumberText(stress.value) + " MPa. The strength of the material is not known, so Spark Designer cannot say whether it holds.");
        return;
    }
    const std::string weakest = NameAt(result, safety.node);
    const std::string where = weakest.empty() ? "" : " The weakest part is " + weakest + ".";
    const bool proportional = IsProportional(result);
    if (safety.value >= 1.0) {
        answer.verdict = Verdict::Good;
        if (safety.value >= kMaxSafety) {
            answer.sentences.push_back("It holds easily. The stress is less than a fifteenth of the strength.");
        } else if (proportional) {
            answer.sentences.push_back("It holds, and could take " + FactorText(safety.value) + " this load." + where);
        } else {
            answer.sentences.push_back("It holds. The stress reaches " + NumberText(std::ceil(100.0 / safety.value)) + " % of the strength." + where);
        }
        return;
    }
    answer.verdict = Verdict::Bad;
    answer.sentences.push_back("It does not hold. " + (proportional ? "It only takes " + FactorText(safety.value) + " this load before it bends for good or breaks."
                                                                    : std::string("In places, the stress is above the strength of the material.")) +
                               where);
}

/// With a material that yields, the stress says little. What counts is how much stays bent.
void AnswerYielding(const StudyResult& result, StudyAnswer& answer) {
    const auto& stretch = result.steps.front().stretch;
    bool breaks = false;
    for (std::size_t p = 0; p < std::max<std::size_t>(result.parts.size(), 1); ++p) {
        const double most = MaterialOf(result.study, p).breakStretch;
        const auto nodes = NodesOf(result, p);
        for (std::size_t n = nodes.begin; most > 0.0 && n < std::min(nodes.end, stretch.size()); ++n) {
            breaks = breaks || stretch[n] > std::log1p(most);
        }
    }
    const double most = 100.0 * RangeOf(stretch).high.value;
    const std::string stays = ShowsUnloaded(result.study) && result.steps.size() > 1
                                  ? " It stays bent by up to " + NumberText(RangeOf(ValuesOf(result, 1, Quantity::Displacement)).high.value) + " mm after the load is gone."
                                  : std::string();
    if (breaks) {
        answer.verdict = Verdict::Bad;
        answer.sentences.push_back("It breaks. The material stretches by " + NumberText(most) + " % in one place, which is more than it can take.");
    } else if (most > 0.01) {
        answer.verdict = Verdict::Bad;
        answer.sentences.push_back("It bends for good, but does not break." + stays + " The material stretches by up to " + NumberText(most) + " %.");
    } else {
        answer.verdict = Verdict::Good;
        answer.sentences.push_back("It springs back. Nothing stays bent after the load is gone.");
    }
}

void AnswerContacts(const StudyResult& result, StudyAnswer& answer) {
    const auto nameOf = [&result](const std::string& bodyId) {
        const auto part = std::ranges::find(result.parts, bodyId, &MeshPart::bodyId);
        return part == result.parts.end() ? bodyId : part->name;
    };
    double most = 0.0;
    for (const auto& contact : result.contacts) {
        most = std::max({most, contact.pressed, contact.sideways});
    }
    for (const auto& contact : result.contacts) {
        if (contact.kind != ContactKind::Touching || !contact.flat) {
            continue;
        }
        const std::string both = nameOf(contact.bodyIds[0]) + " and " + nameOf(contact.bodyIds[1]);
        if (contact.pressed <= 1.0e-3 * most) {
            answer.sentences.push_back(both + " come apart.");
            continue;
        }
        const double grip = contact.friction * contact.pressed;
        if (contact.sideways <= 0.01 * contact.pressed) {
            answer.sentences.push_back(both + " stay together, pressed with " + NumberText(contact.pressed) + " N.");
        } else if (grip < 1.02 * contact.sideways) {
            answer.sentences.push_back(both + " slip. Friction holds " + NumberText(grip) + " N there, and the load pushes them sideways.");
        } else {
            answer.sentences.push_back(both + " do not slip. Friction could hold " + FactorText(grip / contact.sideways) + " the " + NumberText(contact.sideways) +
                                       " N that push them sideways.");
        }
    }
    for (const auto& bolt : result.bolts) {
        const auto load = std::ranges::find(result.study.loads, bolt.loadId, &Load::id);
        const std::string name = load == result.study.loads.end() ? std::string("The bolt") : "\"" + load->name + "\"";
        answer.sentences.push_back(name + " was tightened with " + NumberText(bolt.preload) + " N, and pulls with " + NumberText(bolt.force) + " N under the load.");
    }
}

void AnswerWelds(const StudyResult& result, StudyAnswer& answer) {
    const auto* most = MostUsedWeld(result);
    if (!most) {
        return;
    }
    const std::string name = NameOfPart(result, most->bodyId);
    const std::string standard = std::string(" by ") + TitleOf(result.study.welds.code) + ".";
    if (most->use > 1.0) {
        answer.verdict = Verdict::Bad;
        answer.sentences.push_back("The weld " + name + " does not hold. It would need " + UseText(*most) + standard);
        return;
    }
    answer.sentences.push_back("The weld " + name + " is used most, with " + UseText(*most) + standard);
    if (answer.verdict == Verdict::Bad) {
        answer.sentences.push_back("Right beside a weld, the model has a sharper corner than the real part. A peak of stress there says less than the list of the welds.");
    }
}

void AnswerFatigue(const StudyResult& result, StudyAnswer& answer) {
    const auto& fatigue = *result.fatigue;
    const auto& wanted = result.study.fatigue;
    const bool history = wanted.cycle == LoadCycle::History;
    const auto lasts = [history](double cycles) {
        std::string text = CyclesText(cycles);
        if (history && text.ends_with("cycles")) {
            text.replace(text.size() - 6, 6, "runs through the history");
        }
        return text;
    };
    const bool good = fatigue.lowestReserve >= 1.0;
    answer.verdict = good ? Verdict::Good : Verdict::Bad;
    if (fatigue.shortest <= 1.0) {
        answer.sentences.push_back("It breaks at the first load.");
    } else {
        answer.sentences.push_back("It lasts " + (fatigue.shortest >= kEndlessCycles ? "" : std::string("about ")) + lasts(fatigue.shortest) +
                                   (good ? ", so it reaches the " : ", but should reach ") + lasts(wanted.wantedCycles) + (good ? " that you want." : "."));
    }
    if (good) {
        answer.sentences.push_back(fatigue.lowestReserve >= kMaxSafety ? "The loads could be more than 15 times as large."
                                                                       : "The loads could grow to " + FactorText(fatigue.lowestReserve) + " before that changes.");
    } else {
        answer.sentences.push_back("It would with " + FactorText(fatigue.lowestReserve) + " these loads.");
    }
    if (fatigue.weld >= 0) {
        const auto& life = fatigue.welds[static_cast<std::size_t>(fatigue.weld)];
        answer.sentences.push_back("A crack starts first at " + NameOfPart(result, life.bodyId) +
                                   (life.isAtRoot ? ", from the root of the weld." : ", beside the weld on " + NameOfPart(result, life.partId) + "."));
    } else if (const auto name = NameAt(result, fatigue.node); !name.empty()) {
        answer.sentences.push_back("A crack starts first in " + name + ".");
    }
    if (fatigue.estimated) {
        answer.sentences.push_back("The life is estimated from the tensile strength. Real parts differ by a factor of ten or more.");
    } else {
        answer.sentences.push_back("Lives scatter a lot. Two equal parts can differ by a factor of ten.");
    }
}

void AnswerVibration(const StudyResult& result, StudyAnswer& answer) {
    const auto first = std::ranges::find_if(result.steps, [](const ResultStep& s) { return s.value > 0.5; }); // The others are free movements.
    if (first != result.steps.end()) {
        answer.sentences.push_back("It vibrates most easily at " + NumberText(first->value) + " Hz. Keep motors and other shakes well away from that.");
    }
}

void AnswerBuckling(const StudyResult& result, StudyAnswer& answer) {
    double lowest = 0.0;
    for (const auto& step : result.steps) {
        lowest = step.value > 0.0 && (lowest == 0.0 || step.value < lowest) ? step.value : lowest;
    }
    if (lowest == 0.0) {
        answer.verdict = Verdict::Good;
        answer.sentences.push_back("It does not buckle in the direction of this load.");
        return;
    }
    answer.verdict = lowest >= 1.0 ? Verdict::Good : Verdict::Bad;
    answer.sentences.push_back(lowest >= 1.0 ? "It does not buckle, and could take " + FactorText(lowest) + " this load. Real parts are never quite straight, so stay well below that."
                                             : "It buckles. It only takes " + FactorText(lowest) + " this load.");
}

void AnswerHeat(const StudyResult& result, StudyAnswer& answer) {
    const auto range = RangeOf(ValuesOf(result, 0, Quantity::Temperature));
    if (range.high.node >= 0) {
        answer.sentences.push_back("The hottest place has " + NumberText(range.high.value) + " \u00B0C, the coolest one " + NumberText(range.low.value) + " \u00B0C.");
    }
}

void AnswerCooling(const StudyResult& result, StudyAnswer& answer) {
    const auto hottest = std::ranges::max_element(result.cooling->parts, {}, &CoolingResult::Part::hottest);
    if (hottest == result.cooling->parts.end()) {
        return;
    }
    const double limit = result.study.air.limit;
    answer.verdict = hottest->hottest <= limit ? Verdict::Good : Verdict::Bad;
    answer.sentences.push_back(hottest->name + " gets hottest, with " + NumberText(hottest->hottest) + " \u00B0C. That is " +
                               (hottest->hottest <= limit ? "below" : "above") + " the limit of " + NumberText(limit) + " \u00B0C.");
}

} // namespace

StudyAnswer InWords(const StudyResult& result) {
    StudyAnswer answer;
    if (result.steps.empty()) {
        return answer;
    }
    switch (result.study.kind) {
    case StudyKind::Stress:
        if (!result.steps.front().stretch.empty()) {
            AnswerYielding(result, answer);
        } else if (!result.steps.front().stress.empty()) {
            AnswerStrength(result, answer);
        }
        AnswerWelds(result, answer);
        AnswerContacts(result, answer);
        break;
    case StudyKind::HeatStress:
        AnswerStrength(result, answer);
        AnswerWelds(result, answer);
        AnswerHeat(result, answer);
        break;
    case StudyKind::Fatigue:
        if (result.fatigue) {
            AnswerFatigue(result, answer);
        }
        break;
    case StudyKind::Vibration: AnswerVibration(result, answer); break;
    case StudyKind::Buckling: AnswerBuckling(result, answer); break;
    case StudyKind::Heat: AnswerHeat(result, answer); break;
    case StudyKind::Flow:
        if (const auto drag = DragOf(result)) {
            answer.sentences.push_back("The fluid pushes with a drag of " + NumberText(drag->force) + " N.");
        }
        break;
    case StudyKind::Warping:
        if (result.warp) {
            answer.sentences.push_back("After the print, the bottom of the part is " + NumberText(result.warp->lift) + " mm from flat.");
            answer.verdict = result.warp->loose > 0.0 ? Verdict::Bad : Verdict::Good;
        }
        break;
    case StudyKind::Impact:
        if (result.impact) {
            answer.sentences.push_back("The highest force is " + NumberText(result.impact->force) + " N, and the parts touch for " + NumberText(result.impact->lastsMs) + " ms.");
            const bool bent = result.impact->bent > 1.0e-3 * result.impact->energyBefore;
            answer.verdict = bent ? Verdict::Bad : Verdict::Good;
            answer.sentences.push_back(bent ? "Part of the material stays bent." : "Nothing stays bent.");
        }
        break;
    case StudyKind::Cooling:
        if (result.cooling) {
            AnswerCooling(result, answer);
        }
        break;
    }
    return answer;
}

} // namespace spark3d::simulation
