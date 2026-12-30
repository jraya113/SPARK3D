#include "length_formula.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace spark3d::document::length {

namespace {

using Kind = Token::Kind;

struct Node {
    enum class Op { Number,
                    WithUnit,
                    Name,
                    Sum,     // And differences
                    Product, // And quotients
                    Power,
                    Same, // Brackets, signs and functions that keep the unit, such as min
                    Root,
                    Plain }; // Functions that take and give plain numbers, such as sin
    Op op = Op::Number;
    std::size_t first = 0;
    std::size_t last = 0;
    std::vector<Node> parts{};
    std::vector<bool> below{}; // Of a product: which parts divide
    double number = 0.0;
};

constexpr int kDeepest = 100;

/// Reads the usual signs. Anything else, such as a comparison, makes it give up.
class Reader {
public:
    explicit Reader(const std::vector<Token>& tokens)
        : tokens_(tokens) {}

    std::optional<Node> Read() {
        auto all = Sum();
        return all && at_ == tokens_.size() ? std::move(all) : std::nullopt;
    }

private:
    [[nodiscard]] bool Is(std::string_view text) const { return at_ < tokens_.size() && tokens_[at_].text == text; }
    [[nodiscard]] bool IsKind(std::size_t at, Kind kind) const { return at < tokens_.size() && tokens_[at].kind == kind; }

    std::optional<Node> Row(Node::Op op, std::string_view signs, std::optional<Node> (Reader::*next)()) {
        auto first = (this->*next)();
        if (!first) {
            return std::nullopt;
        }
        Node row{op, first->first, first->last};
        row.parts.push_back(std::move(*first));
        row.below.push_back(false);
        while (at_ < tokens_.size() && tokens_[at_].text.size() == 1 && signs.find(tokens_[at_].text.front()) != std::string_view::npos) {
            const bool divides = tokens_[at_++].text == "/";
            auto part = (this->*next)();
            if (!part) {
                return std::nullopt;
            }
            row.last = part->last;
            row.parts.push_back(std::move(*part));
            row.below.push_back(divides);
        }
        return row.parts.size() == 1 ? std::optional(std::move(row.parts.front())) : std::optional(std::move(row));
    }

    std::optional<Node> Sum() { return Row(Node::Op::Sum, "+-", &Reader::Product); }

    std::optional<Node> Product() { return Row(Node::Op::Product, "*/", &Reader::Signed); }

    /// Every bracket and every exponent comes through here again, so this is where the depth is limited.
    std::optional<Node> Signed() {
        if (++deep_ > kDeepest) {
            return std::nullopt;
        }
        auto out = SignedValue();
        --deep_;
        return out;
    }

    std::optional<Node> SignedValue() {
        const std::size_t first = at_;
        while (Is("-") || Is("+")) {
            ++at_;
        }
        auto value = Power();
        if (!value || at_ == first || value->first == first) {
            return value;
        }
        const std::size_t last = value->last;
        return Node{Node::Op::Same, first, last, {std::move(*value)}};
    }

    std::optional<Node> Power() {
        auto base = Value();
        if (!base || !Is("^")) {
            return base;
        }
        ++at_;
        auto exponent = Signed();
        if (!exponent) {
            return std::nullopt;
        }
        Node out{Node::Op::Power, base->first, exponent->last};
        out.parts.push_back(std::move(*base));
        out.parts.push_back(std::move(*exponent));
        return out;
    }

    /// A number, name, function or something in brackets, with the unit behind it.
    std::optional<Node> Value() {
        if (at_ >= tokens_.size()) {
            return std::nullopt;
        }
        const std::size_t first = at_;
        std::optional<Node> out;
        if (IsKind(at_, Kind::Number)) {
            out = Node{Node::Op::Number, first, first, {}, {}, std::strtod(tokens_[at_].text.c_str(), nullptr)};
            ++at_;
            if (Is("/") && IsKind(at_ + 1, Kind::Number) && IsKind(at_ + 2, Kind::Unit)) {
                at_ += 2; // "1/2 in" is half an inch.
            }
        } else if (IsKind(at_, Kind::Name)) {
            out = Node{Node::Op::Name, first, first};
            ++at_;
        } else if (IsKind(at_, Kind::Function)) {
            out = Function();
        } else if (Is("(")) {
            out = Node{Node::Op::Same, first, first};
            if (!Arguments(*out) || out->parts.size() != 1) {
                return std::nullopt;
            }
        }
        if (out && IsKind(at_, Kind::Unit)) {
            Node measured{Node::Op::WithUnit, first, at_++};
            measured.parts.push_back(std::move(*out));
            return measured;
        }
        return out;
    }

    /// "(a, b)"
    bool Arguments(Node& to) {
        ++at_;
        while (true) {
            auto part = Sum();
            if (!part) {
                return false;
            }
            to.parts.push_back(std::move(*part));
            if (Is(")")) {
                to.last = at_++;
                return true;
            }
            if (!Is(",")) {
                return false;
            }
            ++at_;
        }
    }

    std::optional<Node> Function() {
        constexpr std::array<std::string_view, 9> kSame{"abs", "min", "max", "round", "floor", "ceil", "trunc", "avg", "clamp"};
        constexpr std::array<std::string_view, 14> kPlain{"sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "exp", "log", "log10", "deg2rad", "rad2deg"};
        const std::string_view name = tokens_[at_].text;
        const auto isIn = [&](const auto& names) { return std::find(names.begin(), names.end(), name) != names.end(); };
        Node out{Node::Op::Plain, at_, at_};
        ++at_;
        if (!Is("(")) {
            return Node{Node::Op::Number, out.first, out.first, {}, {}, 1.0}; // pi
        }
        if (isIn(kSame)) {
            out.op = Node::Op::Same;
        } else if (name == "sqrt") {
            out.op = Node::Op::Root;
        } else if (!isIn(kPlain)) {
            return std::nullopt;
        }
        return Arguments(out) ? std::optional(std::move(out)) : std::nullopt;
    }

    const std::vector<Token>& tokens_;
    std::size_t at_ = 0;
    int deep_ = 0;
};

/// Works with powers of a length: 0 for a plain number, 1 for a length and 2 for an area.
class Units {
public:
    Units(const std::vector<Token>& tokens, const KindOfName& kindOf)
        : tokens_(tokens),
          kindOf_(kindOf) {}

    /// Nothing when the parts do not fit together.
    [[nodiscard]] std::optional<double> PowerOf(const Node& node) const {
        switch (node.op) {
        case Node::Op::Number: return 0.0;
        case Node::Op::WithUnit: return 1.0;
        case Node::Op::Name:
            return !kindOf_ || kindOf_(tokens_[node.first].text) == ValueKind::Length ? 1.0 : 0.0;
        case Node::Op::Sum:
        case Node::Op::Same: return OfAlike(node);
        case Node::Op::Product: {
            double all = 0.0;
            for (std::size_t i = 0; i < node.parts.size(); ++i) {
                const auto part = PowerOf(node.parts[i]);
                if (!part) {
                    return std::nullopt;
                }
                all += node.below[i] ? -*part : *part;
            }
            return all;
        }
        case Node::Op::Power: {
            const auto base = PowerOf(node.parts[0]);
            const auto exponent = PowerOf(node.parts[1]);
            if (!base || !exponent || *exponent != 0.0) {
                return std::nullopt;
            }
            if (*base == 0.0) {
                return 0.0;
            }
            return node.parts[1].op == Node::Op::Number ? std::optional(*base * node.parts[1].number) : std::nullopt;
        }
        case Node::Op::Root: {
            const auto inside = node.parts.size() == 1 ? PowerOf(node.parts[0]) : std::nullopt;
            return inside ? std::optional(*inside / 2.0) : std::nullopt;
        }
        case Node::Op::Plain:
            return std::all_of(node.parts.begin(), node.parts.end(), [&](const Node& part) { return PowerOf(part) == 0.0; })
                       ? std::optional(0.0)
                       : std::nullopt;
        }
        return std::nullopt;
    }

    /// Collects what has to get a unit so that `node` gives this power. False when that cannot be done.
    [[nodiscard]] bool Fit(const Node& node, double wanted, Findings& to) const {
        const auto power = PowerOf(node);
        if (!power) {
            return false;
        }
        if (*power != wanted) {
            if (*power != 0.0 || wanted < 0.0 || wanted != std::round(wanted)) {
                return false;
            }
            to.bare.push_back({node.first, node.last, static_cast<int>(wanted)});
        }
        if (node.op == Node::Op::WithUnit) {
            to.withUnit.push_back({node.first, node.last});
            return Fit(node.parts[0], 0.0, to);
        }
        const bool isAlike = node.op == Node::Op::Sum || node.op == Node::Op::Same;
        return std::all_of(node.parts.begin(), node.parts.end(), [&](const Node& part) {
            const auto own = isAlike ? power : node.op == Node::Op::Root ? std::optional(2.0 * *power) : PowerOf(part);
            return own && Fit(part, *own, to);
        });
    }

private:
    /// Plain numbers beside a length count as lengths too.
    [[nodiscard]] std::optional<double> OfAlike(const Node& node) const {
        double all = 0.0;
        for (const auto& part : node.parts) {
            const auto power = PowerOf(part);
            if (!power || (*power != 0.0 && all != 0.0 && *power != all)) {
                return std::nullopt;
            }
            all = *power != 0.0 ? *power : all;
        }
        return all;
    }

    const std::vector<Token>& tokens_;
    const KindOfName& kindOf_;
};

} // namespace

Findings FindBareLengths(const std::vector<Token>& tokens, const KindOfName& kindOf, ValueKind wanted) {
    Findings out;
    const auto formula = Reader(tokens).Read();
    out.isKnown = formula && Units(tokens, kindOf).Fit(*formula, wanted == ValueKind::Length ? 1.0 : 0.0, out);
    if (!out.isKnown) {
        out.bare.clear();
        out.withUnit.clear();
    }
    return out;
}

} // namespace spark3d::document::length
