#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Hand calculations of machine design, with the formulas of the usual textbooks. All texts are in English.
namespace spark3d::calculators {

/// What fills an input in by itself.
enum class Source { None,
                    Yield,         // Of the material, MPa
                    Tensile,       // Of the material, MPa
                    Elasticity,    // Of the material, MPa
                    FaceDiameter, // Of the round face that is selected
                    Mass };       // Of all bodies, kg

struct Input {
    std::string key;
    std::string label;
    std::string unit; // "mm" for a length. Empty for a plain number
    double usual = 0.0;
    double least = 0.0;
    double most = 1.0e9;
    std::vector<std::string> choices{}; // The value is then a place in this list
    Source source = Source::None;
    /// The input only counts while this choice has one of these values. Always when it is empty.
    std::string needs{};
    std::vector<int> needsOneOf{};
    std::string tip{};
};

enum class Verdict { None, Good, Bad };
struct Output {
    std::string label;
    double value = 0.0;
    std::string unit; // As above
    Verdict verdict = Verdict::None;
    std::string text{}; // Shown in place of the value, when it is not a number
};
struct Answer {
    std::vector<Output> outputs;
    std::vector<std::string> notes{}; // What a designer should know
};

using Values = std::map<std::string, double, std::less<>>;

struct Calculator {
    std::string id;
    std::string name;
    std::string about;    // One sentence
    std::string formulas; // Lines of plain text, with where they are from
    std::vector<Input> inputs;
    std::function<kernel::Result<Answer>(const Values&)> run;
};

[[nodiscard]] const std::vector<Calculator>& Calculators();
[[nodiscard]] const Calculator* Find(std::string_view id);

/// What the inputs are at first.
[[nodiscard]] Values UsualValues(const Calculator& calculator);
[[nodiscard]] bool Counts(const Input& input, const Values& values);
/// Checks the values and calculates. Values that are missing are the usual ones.
[[nodiscard]] kernel::Result<Answer> Calculate(const Calculator& calculator, Values values);

/// A plain text with the inputs, results, notes and formulas, for a report.
[[nodiscard]] std::string ReportOf(const Calculator& calculator, const Values& values, const Answer& answer);

} // namespace spark3d::calculators
