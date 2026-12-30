#include "parameter_counts.hpp"

#include "length_formula.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <iterator>
#include <set>
#include <string_view>

namespace spark3d::document {

namespace {

using length::Token;

constexpr int kDoesNotFit = 4; // Worse than some numbers without a unit
constexpr int kMostRounds = 50;

std::string Small(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

struct Formula {
    std::vector<Token> tokens;
    std::set<std::string> names; // In small letters
    ValueKind gives = ValueKind::Length;
    std::string of{}; // The parameter that has it, which can change what it gives
};

class CountFinder {
public:
    CountFinder(const Kinds& kinds, const std::set<std::string>& settled) {
        for (const auto& [name, kind] : kinds) {
            kinds_[Small(name)] = kind;
            if (kind == ValueKind::Length && !settled.contains(name)) {
                open_.insert(Small(name));
            }
        }
    }

    void Add(std::string_view text, ValueKind gives, const std::string& of) {
        Formula formula{length::Split(text), {}, gives, Small(of)};
        for (const auto& token : formula.tokens) {
            if (token.kind == Token::Kind::Name) {
                formula.names.insert(Small(token.text));
            }
        }
        if (formula.names.empty()) {
            return; // Tells nothing about a parameter.
        }
        for (const auto& name : formula.names) {
            uses_[name].insert(formulas_.size());
        }
        if (!of.empty()) {
            uses_[formula.of].insert(formulas_.size());
        }
        formulas_.push_back(std::move(formula));
    }

    Kinds Find() {
        for (int round = 0; round < kMostRounds; ++round) {
            std::map<std::string, Change> changes;
            for (const auto& name : open_) {
                if (auto change = ChangeOf(name); change.gain > 0) {
                    changes[name] = std::move(change);
                }
            }
            std::set<std::string> counts;
            for (const auto& [name, change] : changes) {
                if (IsBest(name, change, changes)) {
                    counts.insert(change.group.begin(), change.group.end());
                }
            }
            if (counts.empty()) {
                break;
            }
            for (const auto& name : counts) {
                kinds_[name] = ValueKind::Number;
                open_.erase(name);
            }
        }
        return kinds_;
    }

private:
    /// Parameters that become numbers together, and how much better everything fits then.
    struct Change {
        std::set<std::string> group;
        int gain = 0;
    };

    /// How badly the units of a formula fit: calculated values without a unit where a length has to be are worse
    /// than plain numbers there.
    [[nodiscard]] int Misfit(const Formula& formula) const {
        const auto kindOf = [this](std::string_view name) {
            const auto found = kinds_.find(Small(name));
            return found == kinds_.end() ? ValueKind::Length : found->second;
        };
        const auto found = length::FindBareLengths(formula.tokens, kindOf, formula.of.empty() ? formula.gives : kindOf(formula.of));
        if (!found.isKnown) {
            return kDoesNotFit;
        }
        return static_cast<int>(std::count_if(found.bare.begin(), found.bare.end(), [&](const auto& bare) {
            return std::any_of(formula.tokens.begin() + static_cast<std::ptrdiff_t>(bare.first), formula.tokens.begin() + static_cast<std::ptrdiff_t>(bare.last) + 1,
                               [](const Token& token) { return token.kind == Token::Kind::Name; });
        }));
    }

    [[nodiscard]] int MisfitOf(const std::set<std::size_t>& formulas) const {
        int all = 0;
        for (const auto index : formulas) {
            all += Misfit(formulas_[index]);
        }
        return all;
    }

    /// Makes the parameter a number, and also those in its own formula when that does not fit any more.
    void Turn(const std::string& name, std::set<std::string>& group) {
        std::vector<std::string> next{name};
        while (!next.empty()) {
            const std::string now = std::move(next.back());
            next.pop_back();
            if (!group.insert(now).second) {
                continue;
            }
            kinds_[now] = ValueKind::Number;
            const auto uses = uses_.find(now);
            if (uses == uses_.end()) {
                continue;
            }
            for (const auto index : uses->second) {
                const auto& formula = formulas_[index];
                if (formula.of == now && Misfit(formula) > 0) {
                    std::copy_if(formula.names.begin(), formula.names.end(), std::back_inserter(next), [&](const auto& other) { return open_.contains(other); });
                }
            }
        }
    }

    [[nodiscard]] Change ChangeOf(const std::string& name) {
        const auto own = uses_.find(name);
        if (own == uses_.end() || MisfitOf(own->second) == 0) {
            return {};
        }
        Change out;
        Turn(name, out.group);
        std::set<std::size_t> around;
        for (const auto& each : out.group) {
            if (const auto uses = uses_.find(each); uses != uses_.end()) {
                around.insert(uses->second.begin(), uses->second.end());
            }
        }
        const int after = MisfitOf(around);
        for (const auto& each : out.group) {
            kinds_[each] = ValueKind::Length;
        }
        out.gain = MisfitOf(around) - after;
        return out;
    }

    /// Whether no other parameter in the same formulas could explain them as well.
    [[nodiscard]] bool IsBest(const std::string& name, const Change& change, const std::map<std::string, Change>& changes) const {
        const auto& uses = uses_.at(name);
        return std::all_of(uses.begin(), uses.end(), [&](std::size_t index) {
            const auto isWorse = [&](const std::string& other) {
                const auto rival = changes.find(other);
                return change.group.contains(other) || rival == changes.end() || rival->second.gain < change.gain;
            };
            const auto& formula = formulas_[index];
            return isWorse(formula.of) && std::all_of(formula.names.begin(), formula.names.end(), isWorse);
        });
    }

    std::vector<Formula> formulas_;
    std::map<std::string, std::set<std::size_t>> uses_; // The formulas of each parameter
    Kinds kinds_;                                       // By the name in small letters
    std::set<std::string> open_;
};

} // namespace

void FindCounts(Kinds& kinds, const std::vector<KnownFormula>& sizes, const std::map<std::string, std::string>& expressions,
                const std::set<std::string>& settled) {
    CountFinder finder(kinds, settled);
    for (const auto& [formula, gives] : sizes) {
        finder.Add(formula, gives, {});
    }
    for (const auto& [name, formula] : expressions) {
        finder.Add(formula, ValueKind::Length, name);
    }
    const auto found = finder.Find();
    for (auto& [name, kind] : kinds) {
        kind = found.at(Small(name));
    }
}

} // namespace spark3d::document
