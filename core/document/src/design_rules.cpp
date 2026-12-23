#include "spark3d/document/design_rules.hpp"

#include "parameter_sheet_text.hpp"
#include "spark3d/document/document_types.hpp"

#include <exprtk.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

namespace {

using SymbolTable = exprtk::symbol_table<double>;
using Expression = exprtk::expression<double>;
using Parser = exprtk::parser<double>;
using Function = exprtk::igeneric_function<double>;
using Arguments = Function::parameter_list_t;
using Argument = Function::generic_type;

// Enough for every sensible rule, and done in a moment.
constexpr std::uint64_t kMostLoopTurns = 1'000'000;
constexpr std::uint64_t kMostTurns = 10'000'000; // Of all loops of a rule together
constexpr std::size_t kLongestVector = 100'000;
constexpr std::size_t kMostNotes = 50;

/// Ends the rule at once.
struct RuleError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class LoopLimit final : public exprtk::loop_runtime_check {
public:
    LoopLimit() {
        loop_set = e_all_loops;
        max_loop_iterations = kMostLoopTurns;
    }
    /// ExprTk counts each loop by itself, so loops inside each other need a count of their own.
    bool check() override { return ++turns_ <= kMostTurns; }
    void handle_runtime_violation(const violation_context&) override {
        throw RuleError("a loop does not end");
    }

private:
    std::uint64_t turns_ = 0;
};

/// Texts and numbers in a row, such as ('The width is ', width).
std::string Joined(Arguments arguments) {
    std::string out;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        Argument& argument = arguments[i];
        if (argument.type == Argument::e_string) {
            out += exprtk::to_str(Argument::string_view(argument));
        } else if (argument.type == Argument::e_scalar) {
            out += NumberText(Argument::scalar_view(argument)());
        }
    }
    return out;
}

/// include('Hole1', condition) and suppress('Hole1', condition). Without a condition it is always so.
class IncludeFeature final : public Function {
public:
    IncludeFeature(const std::vector<FeatureNode>& features, std::map<std::string, bool>& included, bool include)
        : Function("S|ST"), features_(features), included_(included), include_(include) {}

    using Function::operator();
    double operator()(const std::size_t&, Arguments arguments) override {
        const std::string wanted = exprtk::to_str(Argument::string_view(arguments[0]));
        const bool holds = arguments.size() < 2 || Argument::scalar_view(arguments[1])() != 0.0;
        const FeatureNode* found = nullptr;
        for (const auto& f : features_) {
            if (f.id != wanted && ToLower(f.name) != ToLower(wanted)) {
                continue;
            }
            if (found) {
                throw RuleError("two features are called '" + wanted + "'");
            }
            found = &f;
        }
        if (!found) {
            throw RuleError("there is no feature '" + wanted + "'");
        }
        included_[found->id] = holds == include_;
        return holds ? 1.0 : 0.0;
    }

private:
    const std::vector<FeatureNode>& features_;
    std::map<std::string, bool>& included_;
    bool include_;
};

class Note final : public Function {
public:
    explicit Note(std::vector<std::string>& notes) : notes_(notes) {}
    using Function::operator();
    double operator()(Arguments arguments) override {
        if (notes_.size() < kMostNotes) {
            notes_.push_back(Joined(arguments));
        }
        return 0.0;
    }

private:
    std::vector<std::string>& notes_;
};

class Refuse final : public Function {
public:
    using Function::operator();
    double operator()(Arguments arguments) override { throw RuleError(Joined(arguments)); }
};

/// "line 3: ..." without the number of the library's own error list.
std::string ParserMessage(const Parser& parser, const std::string& text) {
    auto error = parser.get_error(0);
    std::string message = error.diagnostic;
    if (const auto start = message.find(" - "); message.starts_with("ERR") && start != std::string::npos) {
        message.erase(0, start + 3);
    }
    return exprtk::parser_error::update_error(error, text) ? "line " + std::to_string(error.line_no + 1) + ": " + message
                                                           : message;
}

} // namespace

kernel::Result<RuleOutcome> RunRule(
    const DesignRule& rule, const ParameterTable& parameters, const std::vector<FeatureNode>& features) {
    using Out = kernel::Result<RuleOutcome>;
    const auto fail = [&](const std::string& reason) { return Out::Failure("Rule " + rule.name + ": " + reason); };

    RuleOutcome outcome;
    const auto list = parameters.List();
    std::vector<double> values;
    values.reserve(list.size()); // The symbol table refers to the values.
    SymbolTable symbols;
    symbols.add_constants();
    for (const auto& p : list) {
        values.push_back(p.value);
        symbols.add_variable(p.name, values.back());
    }
    IncludeFeature include(features, outcome.included, true);
    IncludeFeature suppress(features, outcome.included, false);
    Note note(outcome.notes);
    Refuse refuse;
    symbols.add_function("include", include);
    symbols.add_function("suppress", suppress);
    symbols.add_function("note", note);
    symbols.add_function("refuse", refuse);

    if (Trimmed(rule.text).empty()) {
        return Out::Success(std::move(outcome));
    }
    Expression expression;
    expression.register_symbol_table(symbols);
    Parser parser;
    parser.settings().set_max_local_vector_size(kLongestVector);
    LoopLimit limit;
    parser.register_loop_runtime_check(limit);
    if (!parser.compile(rule.text, expression)) {
        return fail(ParserMessage(parser, rule.text));
    }
    try {
        static_cast<void>(expression.value());
    } catch (const std::exception& ex) {
        return fail(ex.what());
    }
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (!std::isfinite(values[i])) {
            return fail(list[i].name + " gets a value that is not a number");
        }
        // The text of a number has twelve digits, so a smaller difference would never settle.
        if (std::abs(values[i] - list[i].value) > 1.0e-10 * std::max(1.0, std::abs(values[i]))) {
            outcome.parameters.push_back({list[i].name, NumberText(values[i])});
        }
    }
    return Out::Success(std::move(outcome));
}

std::string RenameInQuotes(std::string_view text, std::string_view from, std::string_view to) {
    const std::string wanted = ToLower(std::string(from));
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto end = text[i] == '\'' ? text.find('\'', i + 1) : std::string_view::npos;
        if (end == std::string_view::npos) {
            out += text[i++];
            continue;
        }
        const std::string inside(text.substr(i + 1, end - i - 1));
        out += '\'' + (ToLower(inside) == wanted ? std::string(to) : inside) + '\'';
        i = end + 1;
    }
    return out;
}

} // namespace spark3d::document
