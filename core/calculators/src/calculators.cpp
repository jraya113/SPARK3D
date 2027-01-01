#include "calculator_parts.hpp"

#include <algorithm>
#include <cstdio>
#include <iterator>

namespace spark3d::calculators {

namespace {

std::string Text(double value) {
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.5g", value);
    return buffer;
}

} // namespace

const std::vector<Calculator>& Calculators() {
    static const std::vector<Calculator> kAll = []() {
        std::vector<Calculator> all = DriveCalculators();
        for (auto part : {LoadCalculators(), JointCalculators(), VehicleCalculators()}) {
            std::move(part.begin(), part.end(), std::back_inserter(all));
        }
        return all;
    }();
    return kAll;
}

const Calculator* Find(std::string_view id) {
    const auto& all = Calculators();
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == id; });
    return found == all.end() ? nullptr : &*found;
}

Values UsualValues(const Calculator& calculator) {
    Values values;
    for (const auto& input : calculator.inputs) {
        values[input.key] = input.usual;
    }
    return values;
}

bool Counts(const Input& input, const Values& values) {
    if (input.needs.empty()) {
        return true;
    }
    const auto choice = values.find(input.needs);
    const int now = choice == values.end() ? 0 : static_cast<int>(std::lround(choice->second));
    return std::find(input.needsOneOf.begin(), input.needsOneOf.end(), now) != input.needsOneOf.end();
}

kernel::Result<Answer> Calculate(const Calculator& calculator, Values values) {
    auto all = UsualValues(calculator);
    for (const auto& [key, value] : values) {
        if (const auto known = all.find(key); known != all.end()) {
            known->second = value;
        }
    }
    for (const auto& input : calculator.inputs) {
        const double value = all[input.key];
        if (Counts(input, all) && !(value >= input.least && value <= input.most)) {
            return Outcome::Failure(input.label + " must be from " + Text(input.least) + " to " + Text(input.most));
        }
    }
    auto answer = calculator.run(all);
    if (answer) {
        for (const auto& output : answer.value.outputs) {
            if (output.text.empty() && !std::isfinite(output.value)) {
                return Outcome::Failure("There is no result for these values");
            }
        }
    }
    return answer;
}

std::string ReportOf(const Calculator& calculator, const Values& values, const Answer& answer) {
    std::string text = calculator.name + "\n\nInputs\n";
    const auto line = [&](const std::string& label, const std::string& value, const std::string& unit) {
        text += "  " + label + ": " + value + (unit.empty() ? "" : " " + unit) + "\n";
    };
    for (const auto& input : calculator.inputs) {
        if (!Counts(input, values)) {
            continue;
        }
        const auto found = values.find(input.key);
        const double value = found == values.end() ? input.usual : found->second;
        const auto place = static_cast<std::size_t>(std::max(0.0, std::round(value)));
        line(input.label, input.choices.empty() ? Text(value) : input.choices[std::min(place, input.choices.size() - 1)], input.unit);
    }
    text += "\nResults\n";
    for (const auto& output : answer.outputs) {
        line(output.label, output.text.empty() ? Text(output.value) : output.text,
             output.unit + (output.verdict == Verdict::Good ? (output.unit.empty() ? "(OK)" : " (OK)")
                            : output.verdict == Verdict::Bad ? (output.unit.empty() ? "(not OK)" : " (not OK)")
                                                             : ""));
    }
    if (!answer.notes.empty()) {
        text += "\nNotes\n";
        for (const auto& note : answer.notes) {
            text += "  " + note + "\n";
        }
    }
    return text + "\nFormulas\n" + calculator.formulas + "\n";
}

} // namespace spark3d::calculators
