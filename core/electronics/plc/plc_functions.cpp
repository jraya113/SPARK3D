#include "plc_model.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace spark3d::plc {

namespace {

constexpr auto kNames = std::to_array<std::pair<std::string_view, Kind>>({
    {"BOOL", Kind::Bool}, {"BYTE", Kind::Byte}, {"WORD", Kind::Word}, {"DWORD", Kind::DWord}, {"LWORD", Kind::LWord}, {"SINT", Kind::SInt},
    {"INT", Kind::Int}, {"DINT", Kind::DInt}, {"LINT", Kind::LInt}, {"USINT", Kind::USInt}, {"UINT", Kind::UInt}, {"UDINT", Kind::UDInt},
    {"ULINT", Kind::ULInt}, {"REAL", Kind::Real}, {"LREAL", Kind::LReal}, {"TIME", Kind::Time}, {"LTIME", Kind::Time}, {"DATE", Kind::Date},
    {"LDATE", Kind::Date}, {"TOD", Kind::TimeOfDay}, {"TIME_OF_DAY", Kind::TimeOfDay}, {"LTOD", Kind::TimeOfDay}, {"DT", Kind::DateTime},
    {"DATE_AND_TIME", Kind::DateTime}, {"LDT", Kind::DateTime}, {"STRING", Kind::String}, {"WSTRING", Kind::String}, {"CHAR", Kind::String}, {"WCHAR", Kind::String},
});

constexpr std::int64_t kSecond = 1'000'000'000;

/// How many nanoseconds one is when a time becomes a number.
std::int64_t UnitOf(Kind k) { return k == Kind::Time || k == Kind::TimeOfDay ? 1'000'000 : kSecond; }

bool IsFloat(const Type& t) { return t.kind == Kind::Real; }
double Rounded(const Type& type, double r) { return IsFloat(type) ? static_cast<double>(static_cast<float>(r)) : r; }

std::string TextOf(const Value& value, const Type& type) {
    std::array<char, 64> text{};
    if (type.kind == Kind::Bool) {
        return value.i != 0 ? "TRUE" : "FALSE";
    }
    if (IsReal(type.kind)) {
        std::snprintf(text.data(), text.size(), "%g", value.r);
        return text.data();
    }
    if (type.kind == Kind::Time) {
        // Such as T#1s500ms
        std::string out = value.i < 0 ? "T#-" : "T#";
        std::int64_t rest = std::abs(value.i) / 1'000'000;
        const std::size_t before = out.size();
        for (const auto& [name, size] : std::to_array<std::pair<const char*, std::int64_t>>({{"d", 86'400'000}, {"h", 3'600'000}, {"m", 60'000}, {"s", 1000}, {"ms", 1}})) {
            if (rest >= size) {
                out += std::to_string(rest / size) + name;
                rest %= size;
            }
        }
        return out.size() == before ? out + "0ms" : out;
    }
    if (IsUnsigned(type.kind)) {
        return std::to_string(static_cast<std::uint64_t>(value.i));
    }
    return std::to_string(value.i);
}

} // namespace

const Type& Simple(Kind kind) {
    static const auto all = [] {
        std::array<Type, static_cast<std::size_t>(Kind::Nothing) + 1> out;
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i].kind = static_cast<Kind>(i);
            out[i].state = Type::State::Ready;
            const auto it = std::ranges::find(kNames, out[i].kind, &std::pair<std::string_view, Kind>::second);
            out[i].name = it != kNames.end() ? it->first : out[i].kind == Kind::AnyInt ? "a whole number" : out[i].kind == Kind::AnyReal ? "a number" : "nothing";
        }
        return out;
    }();
    return all[static_cast<std::size_t>(kind)];
}

Value ConvertValue(const Value& value, const Type& from, const Type& to, int) {
    if (from.kind == to.kind && !IsReal(from.kind)) {
        return value;
    }
    Value out;
    if (to.kind == Kind::String) {
        out.s = TextOf(value, from);
        return out;
    }
    if (from.kind == Kind::String) {
        const char* text = value.s.c_str();
        if (to.kind == Kind::Bool) {
            std::string upper = value.s;
            std::ranges::transform(upper, upper.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
            out.i = upper == "TRUE" || upper == "1" ? 1 : 0;
        } else if (IsReal(to.kind)) {
            out.r = Rounded(to, std::strtod(text, nullptr));
        } else {
            out.i = Wrap(to.kind, IsUnsigned(to.kind) ? static_cast<std::int64_t>(std::strtoull(text, nullptr, 10)) : std::strtoll(text, nullptr, 10));
        }
        return out;
    }
    if (IsReal(to.kind)) {
        out.r = IsReal(from.kind) ? value.r : IsClock(from.kind) ? static_cast<double>(value.i) / static_cast<double>(UnitOf(from.kind))
                : from.kind == Kind::ULInt || from.kind == Kind::LWord ? static_cast<double>(static_cast<std::uint64_t>(value.i)) : static_cast<double>(value.i);
        out.r = Rounded(to, out.r);
        return out;
    }
    if (IsReal(from.kind)) {
        out.i = to.kind == Kind::Bool ? (value.r != 0.0 ? 1 : 0) : IsClock(to.kind) ? Whole(value.r * static_cast<double>(UnitOf(to.kind))) : Wrap(to.kind, Whole(value.r));
        return out;
    }
    if (from.kind == Kind::DateTime && (to.kind == Kind::Date || to.kind == Kind::TimeOfDay)) {
        const std::int64_t inDay = (value.i % (86'400 * kSecond) + 86'400 * kSecond) % (86'400 * kSecond);
        out.i = to.kind == Kind::Date ? value.i - inDay : inDay;
        return out;
    }
    const bool isBool = to.kind == Kind::Bool || from.kind == Kind::Bool;
    out.i = IsClock(from.kind) == IsClock(to.kind) || isBool ? Wrap(to.kind, value.i)
            : IsClock(from.kind) ? Wrap(to.kind, value.i / UnitOf(from.kind)) : value.i * UnitOf(to.kind);
    return out;
}

Node Adapt(Node node, const Type& to) {
    const Type& from = *node.type;
    if (&from == &to) {
        return node;
    }
    const Kind a = from.kind;
    const Kind b = to.kind;
    const bool isWhole = IsInteger(a) || IsBits(a) || a == Kind::Enum;
    const bool isFine = a == b ? (a != Kind::Array && a != Kind::Struct && a != Kind::Block) || from.name == to.name
                               : (isWhole && (IsNumber(b) || IsBits(b) || b == Kind::Enum)) || (IsReal(a) && IsReal(b)) ||
                                     (b == Kind::Bool && a == Kind::AnyInt && node.op == Op::Constant && (node.value.i == 0 || node.value.i == 1));
    if (a == Kind::Array && b == Kind::Array && from.bounds == to.bounds && (from.element == to.element || from.element->name == to.element->name)) {
        return node;
    }
    if (!isFine) {
        const auto name = [](const Type& t) { return t.kind == Kind::Array ? std::string("a list") : t.name; };
        Fail(node.line, IsReal(a) && !IsReal(b) && (IsInteger(b) || IsBits(b)) ? "A number of the type " + name(from) + " needs a function such as REAL_TO_INT to become " + name(to)
                                                                               : "This is " + name(from) + ", but " + name(to) + " is needed");
    }
    if (a == b && !IsReal(a)) {
        return node; // Such as two strings
    }
    if (node.op == Op::Constant) {
        node.value = ConvertValue(node.value, from, to, node.line);
        node.type = &to;
        return node;
    }
    Node out;
    out.op = Op::Convert;
    out.type = &to;
    out.line = node.line;
    out.kids.push_back(std::move(node));
    return out;
}

namespace {

/// The type that values of two types become before they are compared or calculated with each other.
const Type& Common(const Node& a, const Node& b, int line) {
    const Kind x = a.type->kind;
    const Kind y = b.type->kind;
    if (x == y) {
        return *a.type;
    }
    if (x == Kind::AnyInt && y != Kind::AnyReal) {
        return *b.type; // Adapt finds out whether this is possible.
    }
    if (y == Kind::AnyInt && x != Kind::AnyReal) {
        return *a.type;
    }
    if (IsReal(x) || IsReal(y)) {
        const Kind real = IsReal(x) && x != Kind::AnyReal ? x : IsReal(y) && y != Kind::AnyReal ? y : Kind::LReal;
        return Simple(x == Kind::LReal || y == Kind::LReal ? Kind::LReal : real);
    }
    if (x == Kind::Enum || y == Kind::Enum) {
        return Simple(Kind::DInt);
    }
    if (!(IsInteger(x) || IsBits(x)) || !(IsInteger(y) || IsBits(y))) {
        Fail(line, a.type->name + " and " + b.type->name + " do not fit together");
    }
    return BitsOf(x) != BitsOf(y) ? (BitsOf(x) > BitsOf(y) ? *a.type : *b.type) : IsUnsigned(x) ? *a.type : *b.type;
}

Node Make(Op op, const Type& type, std::vector<Node> kids, int line) {
    Node out;
    out.op = op;
    out.type = &type;
    out.line = line;
    const bool isConstant = std::ranges::all_of(kids, [](const Node& n) { return n.op == Op::Constant; });
    out.kids = std::move(kids);
    if (!isConstant) {
        return out;
    }
    Value nothing;
    Node constant;
    constant.op = Op::Constant;
    constant.type = &type;
    constant.line = line;
    constant.value = Runner(nothing).Evaluate(out);
    return constant;
}

} // namespace

Node Binary(Op op, Node a, Node b, int line) {
    const auto make = [&](const Type& type) {
        std::vector<Node> kids;
        kids.push_back(std::move(a));
        kids.push_back(std::move(b));
        return Make(op, type, std::move(kids), line);
    };
    const Kind x = a.type->kind;
    const Kind y = b.type->kind;
    const bool isLogic = op == Op::And || op == Op::Or || op == Op::Xor;
    const bool isComparison = op >= Op::Equal && op <= Op::GreaterEqual;
    if (op == Op::Power) {
        const Type& type = x == Kind::Real && y != Kind::LReal ? *a.type : Simple(Kind::LReal);
        a = Adapt(std::move(a), type);
        b = Adapt(std::move(b), type);
        return make(type);
    }
    if (!isComparison && (IsClock(x) || IsClock(y))) {
        const bool isSum = op == Op::Add || op == Op::Subtract;
        if ((op == Op::Multiply || op == Op::Divide) && x == Kind::Time && IsNumber(y)) {
            return make(*a.type);
        }
        if (op == Op::Multiply && y == Kind::Time && IsNumber(x)) {
            std::swap(a, b);
            return make(*a.type);
        }
        if (isSum && y == Kind::Time) {
            return make(*a.type);
        }
        if (op == Op::Subtract && x == y) {
            return make(Simple(Kind::Time));
        }
        Fail(line, a.type->name + " and " + b.type->name + " cannot be calculated with each other like this");
    }
    const Type& common = Common(a, b, line);
    a = Adapt(std::move(a), common);
    b = Adapt(std::move(b), common);
    const Kind k = common.kind;
    const bool isFine = isComparison ? k < Kind::Array : isLogic ? k == Kind::Bool || IsBits(k) || IsInteger(k) : IsNumber(k) || IsBits(k);
    if (!isFine) {
        Fail(line, "This cannot be done with " + (k == Kind::Array ? std::string("a list") : common.name));
    }
    return make(isComparison ? Simple(Kind::Bool) : common);
}

Node Unary(Op op, Node a, int line) {
    if (op == Op::Negate && IsUnsigned(a.type->kind)) { // Needs a sign
        const int bits = BitsOf(a.type->kind);
        a = Adapt(std::move(a), Simple(bits == 8 ? Kind::Int : bits == 16 ? Kind::DInt : Kind::LInt));
    }
    const Kind k = a.type->kind;
    if (op == Op::Not ? !(k == Kind::Bool || IsBits(k) || IsInteger(k)) : !(IsNumber(k) || k == Kind::Time)) {
        Fail(line, "This cannot be done with " + a.type->name);
    }
    const Type& type = *a.type;
    std::vector<Node> kids;
    kids.push_back(std::move(a));
    return Make(op, type, std::move(kids), line);
}

namespace {

using Values = std::vector<Value>;
using Function = Value (*)(Runner&, const Node&, Values&);

/// How the types of the arguments and of the result belong together.
enum class Shape { Real, Same, Selection, Choice, Shift, Text, Position };

struct Standard {
    std::string_view name;
    std::string_view arguments; // Their names
    Shape shape;
    Function function;
};

template <auto F>
Value OfReal(Runner&, const Node& node, Values& v) {
    v[0].r = Rounded(*node.type, F(v[0].r));
    return std::move(v[0]);
}

Value Integer(std::int64_t i) {
    Value out;
    out.i = i;
    return out;
}

/// The bits from which a text with places counted from 1 is cut.
std::string Cut(const std::string& text, std::int64_t from, std::int64_t count) {
    from = std::max<std::int64_t>(from, 0);
    return count <= 0 || from >= static_cast<std::int64_t>(text.size()) ? std::string() : text.substr(static_cast<std::size_t>(from), static_cast<std::size_t>(count));
}

bool IsLess(const Value& a, const Value& b, const Type& type) {
    return type.kind == Kind::String ? a.s < b.s : IsReal(type.kind) ? a.r < b.r
           : type.kind == Kind::ULInt || type.kind == Kind::LWord    ? static_cast<std::uint64_t>(a.i) < static_cast<std::uint64_t>(b.i) : a.i < b.i;
}

Value Shifted(const Node& node, Values& v, bool isLeft, bool isRound) {
    const Kind kind = node.type->kind;
    const int bits = kind == Kind::AnyInt ? 64 : BitsOf(kind);
    const std::uint64_t mask = bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1;
    const std::uint64_t x = static_cast<std::uint64_t>(v[0].i) & mask;
    std::int64_t n = v[1].i;
    if (isRound) {
        n = (n % bits + bits) % bits;
    }
    std::uint64_t out = 0;
    if (n >= 0 && n < bits) {
        const auto by = static_cast<unsigned>(n);
        const auto back = static_cast<unsigned>(bits) - by;
        out = isLeft ? x << by : x >> by;
        if (isRound && by > 0) {
            out |= isLeft ? x >> back : x << back;
        }
    }
    return Integer(Wrap(kind, static_cast<std::int64_t>(out & mask)));
}

const auto kStandard = std::to_array<Standard>({
    {"SQRT", "IN", Shape::Real, OfReal<[](double x) { return std::sqrt(x); }>}, {"LN", "IN", Shape::Real, OfReal<[](double x) { return std::log(x); }>}, {"LOG", "IN", Shape::Real, OfReal<[](double x) { return std::log10(x); }>},
    {"EXP", "IN", Shape::Real, OfReal<[](double x) { return std::exp(x); }>}, {"SIN", "IN", Shape::Real, OfReal<[](double x) { return std::sin(x); }>}, {"COS", "IN", Shape::Real, OfReal<[](double x) { return std::cos(x); }>},
    {"TAN", "IN", Shape::Real, OfReal<[](double x) { return std::tan(x); }>}, {"ASIN", "IN", Shape::Real, OfReal<[](double x) { return std::asin(x); }>}, {"ACOS", "IN", Shape::Real, OfReal<[](double x) { return std::acos(x); }>},
    {"ATAN", "IN", Shape::Real, OfReal<[](double x) { return std::atan(x); }>}, {"ROUND", "IN", Shape::Real, OfReal<[](double x) { return std::round(x); }>},
    {"ATAN2", "IN1,IN2", Shape::Real, [](Runner&, const Node& node, Values& v) {
         v[0].r = Rounded(*node.type, std::atan2(v[0].r, v[1].r));
         return std::move(v[0]);
     }},
    {"ABS", "IN", Shape::Same, [](Runner&, const Node& node, Values& v) {
         v[0].r = std::abs(v[0].r);
         v[0].i = !IsUnsigned(node.type->kind) && v[0].i < 0 ? Wrap(node.type->kind, static_cast<std::int64_t>(0 - static_cast<std::uint64_t>(v[0].i))) : v[0].i;
         return std::move(v[0]);
     }},
    {"MOVE", "IN", Shape::Same, [](Runner&, const Node&, Values& v) { return std::move(v[0]); }},
    {"MAX", "*", Shape::Same, [](Runner&, const Node& node, Values& v) {
         return *std::ranges::max_element(v, [&](const Value& a, const Value& b) { return IsLess(a, b, *node.type); });
     }},
    {"MIN", "*", Shape::Same, [](Runner&, const Node& node, Values& v) {
         return *std::ranges::min_element(v, [&](const Value& a, const Value& b) { return IsLess(a, b, *node.type); });
     }},
    {"LIMIT", "MN,IN,MX", Shape::Same, [](Runner&, const Node& node, Values& v) {
         Value low = IsLess(v[1], v[0], *node.type) ? v[0] : v[1];
         return IsLess(v[2], low, *node.type) ? v[2] : low;
     }},
    {"SEL", "G,IN0,IN1", Shape::Selection, [](Runner&, const Node&, Values& v) { return std::move(v[v[0].i != 0 ? 2 : 1]); }},
    {"MUX", "K,*", Shape::Choice, [](Runner&, const Node& node, Values& v) {
         if (v[0].i < 0 || v[0].i + 1 >= static_cast<std::int64_t>(v.size())) {
             Fail(node.line, "MUX has no input " + std::to_string(v[0].i));
         }
         return std::move(v[static_cast<std::size_t>(v[0].i) + 1]);
     }},
    {"SHL", "IN,N", Shape::Shift, [](Runner&, const Node& node, Values& v) { return Shifted(node, v, true, false); }},
    {"SHR", "IN,N", Shape::Shift, [](Runner&, const Node& node, Values& v) { return Shifted(node, v, false, false); }},
    {"ROL", "IN,N", Shape::Shift, [](Runner&, const Node& node, Values& v) { return Shifted(node, v, true, true); }},
    {"ROR", "IN,N", Shape::Shift, [](Runner&, const Node& node, Values& v) { return Shifted(node, v, false, true); }},
    {"LEN", "IN", Shape::Position, [](Runner&, const Node&, Values& v) { return Integer(static_cast<std::int64_t>(v[0].s.size())); }},
    {"FIND", "IN1,IN2", Shape::Position, [](Runner&, const Node&, Values& v) {
         const auto at = v[0].s.find(v[1].s);
         return Integer(at == std::string::npos ? 0 : static_cast<std::int64_t>(at) + 1);
     }},
    {"LEFT", "IN,L#", Shape::Text, [](Runner&, const Node&, Values& v) {
         v[0].s = Cut(v[0].s, 0, v[1].i);
         return std::move(v[0]);
     }},
    {"RIGHT", "IN,L#", Shape::Text, [](Runner&, const Node&, Values& v) {
         v[0].s = Cut(v[0].s, static_cast<std::int64_t>(v[0].s.size()) - v[1].i, v[1].i);
         return std::move(v[0]);
     }},
    {"MID", "IN,L#,P#", Shape::Text, [](Runner&, const Node&, Values& v) {
         v[0].s = Cut(v[0].s, v[2].i - 1, v[1].i);
         return std::move(v[0]);
     }},
    {"CONCAT", "*", Shape::Text, [](Runner&, const Node&, Values& v) {
         for (std::size_t i = 1; i < v.size(); ++i) {
             v[0].s += v[i].s;
         }
         return std::move(v[0]);
     }},
    {"INSERT", "IN1,IN2,P#", Shape::Text, [](Runner&, const Node&, Values& v) {
         v[0].s.insert(static_cast<std::size_t>(std::clamp<std::int64_t>(v[2].i, 0, static_cast<std::int64_t>(v[0].s.size()))), v[1].s);
         return std::move(v[0]);
     }},
    {"DELETE", "IN,L#,P#", Shape::Text, [](Runner&, const Node&, Values& v) {
         if (v[2].i >= 1 && v[1].i > 0 && v[2].i <= static_cast<std::int64_t>(v[0].s.size())) {
             v[0].s.erase(static_cast<std::size_t>(v[2].i - 1), static_cast<std::size_t>(v[1].i));
         }
         return std::move(v[0]);
     }},
    {"REPLACE", "IN1,IN2,L#,P#", Shape::Text, [](Runner&, const Node&, Values& v) {
         if (v[3].i >= 1 && v[2].i >= 0 && v[3].i <= static_cast<std::int64_t>(v[0].s.size()) + 1) {
             v[0].s.replace(static_cast<std::size_t>(v[3].i - 1), static_cast<std::size_t>(v[2].i), v[1].s);
         }
         return std::move(v[0]);
     }},
});

/// Functions that are written as an operator too. Most take any number of arguments.
constexpr auto kOperators = std::to_array<std::pair<std::string_view, Op>>({
    {"ADD", Op::Add}, {"SUB", Op::Subtract}, {"MUL", Op::Multiply}, {"DIV", Op::Divide}, {"MOD", Op::Modulo}, {"EXPT", Op::Power},
    {"AND", Op::And}, {"OR", Op::Or}, {"XOR", Op::Xor}, {"GT", Op::Greater}, {"GE", Op::GreaterEqual}, {"EQ", Op::Equal}, {"LE", Op::LessEqual},
    {"LT", Op::Less}, {"NE", Op::NotEqual}, {"ADD_TIME", Op::Add}, {"SUB_TIME", Op::Subtract}, {"MULTIME", Op::Multiply}, {"MUL_TIME", Op::Multiply},
    {"DIVTIME", Op::Divide}, {"DIV_TIME", Op::Divide},
});

/// Brings the arguments into their order. `expected` holds the names, and "*" stands for any number of IN1, IN2 and so on.
void SortArguments(const std::string& function, std::string_view expected, std::vector<Node>& arguments, const std::vector<std::string>& names, int line) {
    std::vector<std::string> order;
    bool isOpen = false;
    while (!expected.empty()) {
        const auto end = std::min(expected.find(','), expected.size());
        const auto name = expected.substr(0, end);
        expected.remove_prefix(std::min(end + 1, expected.size()));
        if (name == "*") {
            isOpen = true;
            const int first = function == "MUX" ? 0 : 1;
            for (int i = 0; order.size() < arguments.size(); ++i) {
                order.push_back("IN" + std::to_string(first + i));
            }
        } else {
            order.emplace_back(name.ends_with('#') ? name.substr(0, name.size() - 1) : name);
        }
    }
    if (arguments.size() != order.size() || (isOpen && arguments.size() < (function == "MUX" ? 3U : 2U))) {
        Fail(line, function + " needs " + (isOpen ? "at least two" : std::to_string(order.size())) + " inputs");
    }
    if (std::ranges::all_of(names, &std::string::empty)) {
        return;
    }
    std::vector<Node> sorted;
    for (const auto& name : order) {
        const auto it = std::ranges::find(names, name);
        if (it == names.end()) {
            Fail(line, function + " needs the input " + name);
        }
        sorted.push_back(std::move(arguments[static_cast<std::size_t>(it - names.begin())]));
    }
    arguments = std::move(sorted);
}

std::optional<Kind> KindNamed(std::string_view name) {
    const auto it = std::ranges::find(kNames, name, &std::pair<std::string_view, Kind>::first);
    return it == kNames.end() ? std::nullopt : std::optional(it->second);
}

Node ConvertTo(Node node, const Type& to, int line) {
    if (node.type->kind >= Kind::Array) {
        Fail(line, "This cannot become " + to.name);
    }
    std::vector<Node> kids;
    kids.push_back(std::move(node));
    return Make(Op::Convert, to, std::move(kids), line);
}

/// INT_TO_REAL, TO_REAL, TRUNC and the like.
std::optional<Node> Conversion(const std::string& name, std::vector<Node>& arguments, const std::vector<std::string>& names, int line) {
    const auto toWhole = [&](std::string_view target) -> std::optional<Node> {
        const auto kind = target.empty() ? Kind::DInt : KindNamed(target).value_or(Kind::Nothing);
        if (kind == Kind::Nothing) {
            return std::nullopt;
        }
        SortArguments(name, "IN", arguments, names, line);
        Node inner = IsReal(arguments[0].type->kind) ? std::move(arguments[0]) : Adapt(std::move(arguments[0]), Simple(Kind::LReal));
        Node cut;
        cut.op = Op::Standard;
        cut.type = inner.type;
        cut.line = line;
        cut.standard = OfReal<[](double x) { return std::trunc(x); }>;
        cut.kids.push_back(std::move(inner));
        return ConvertTo(std::move(cut), Simple(kind), line);
    };
    if (name == "TRUNC" || name.starts_with("TRUNC_")) {
        return toWhole(name.size() > 6 ? std::string_view(name).substr(6) : std::string_view());
    }
    if (const auto at = name.find("_TRUNC_"); at != std::string::npos) {
        return toWhole(std::string_view(name).substr(at + 7));
    }
    const auto at = name.starts_with("TO_") ? 0 : name.find("_TO_");
    if (at == std::string::npos) {
        return std::nullopt;
    }
    const auto to = KindNamed(std::string_view(name).substr(at == 0 ? 3 : at + 4));
    const auto from = at == 0 ? std::nullopt : KindNamed(std::string_view(name).substr(0, at));
    if (!to || (at != 0 && !from)) {
        return std::nullopt;
    }
    SortArguments(name, "IN", arguments, names, line);
    Node inner = std::move(arguments[0]);
    if (from && inner.type->kind != *from) {
        inner = Adapt(std::move(inner), Simple(*from));
    }
    return ConvertTo(std::move(inner), Simple(*to), line);
}

} // namespace

std::optional<Node> StandardFunction(const std::string& name, std::vector<Node>& arguments, const std::vector<std::string>& names, int line) {
    if (name == "TIME" && arguments.empty()) {
        Node out;
        out.op = Op::Standard;
        out.type = &Simple(Kind::Time);
        out.line = line;
        out.standard = [](Runner& runner, const Node&, Values&) { return Integer(runner.Now()); };
        return out;
    }
    if (name == "NOT") {
        SortArguments(name, "IN", arguments, names, line);
        return Unary(Op::Not, std::move(arguments[0]), line);
    }
    if (const auto it = std::ranges::find(kOperators, name, &std::pair<std::string_view, Op>::first); it != kOperators.end()) {
        SortArguments(name, "*", arguments, names, line);
        const bool isComparison = it->second >= Op::Equal && it->second <= Op::GreaterEqual;
        if (!isComparison) {
            Node out = std::move(arguments[0]);
            for (std::size_t i = 1; i < arguments.size(); ++i) {
                out = Binary(it->second, std::move(out), std::move(arguments[i]), line);
            }
            return out;
        }
        std::optional<Node> out; // A > B, B > C and so on
        for (std::size_t i = 0; i + 1 < arguments.size(); ++i) {
            Node pair = Binary(it->second, arguments[i], arguments[i + 1], line);
            out = out ? Binary(Op::And, std::move(*out), std::move(pair), line) : std::move(pair);
        }
        return out;
    }
    const auto it = std::ranges::find(kStandard, name, &Standard::name);
    if (it == kStandard.end()) {
        return Conversion(name, arguments, names, line);
    }
    SortArguments(name, it->arguments, arguments, names, line);
    const auto adapt = [&](std::size_t from, const Type& type) {
        for (std::size_t i = from; i < arguments.size(); ++i) {
            arguments[i] = Adapt(std::move(arguments[i]), type);
        }
    };
    const auto common = [&](std::size_t from) -> const Type& {
        const Type* type = arguments[from].type;
        for (std::size_t i = from + 1; i < arguments.size(); ++i) {
            Node so; // Only its type counts
            so.type = type;
            type = &Common(so, arguments[i], line);
        }
        return *type;
    };
    Node out;
    out.op = Op::Standard;
    out.line = line;
    out.standard = it->function;
    switch (it->shape) {
        case Shape::Real:
            out.type = arguments[0].type->kind == Kind::Real ? arguments[0].type : &Simple(Kind::LReal);
            adapt(0, *out.type);
            break;
        case Shape::Same:
            out.type = &common(0);
            adapt(0, *out.type);
            break;
        case Shape::Selection:
        case Shape::Choice:
            arguments[0] = Adapt(std::move(arguments[0]), Simple(it->shape == Shape::Selection ? Kind::Bool : Kind::LInt));
            out.type = &common(1);
            adapt(1, *out.type);
            break;
        case Shape::Shift:
            out.type = arguments[0].type;
            if (!IsBits(out.type->kind) && !IsInteger(out.type->kind)) {
                Fail(line, name + " needs a number of bits such as WORD");
            }
            adapt(1, Simple(Kind::LInt));
            break;
        case Shape::Text:
        case Shape::Position: {
            std::string_view kinds = it->arguments;
            for (auto& argument : arguments) {
                const auto end = std::min(kinds.find(','), kinds.size());
                argument = Adapt(std::move(argument), Simple(kinds.substr(0, end).ends_with('#') ? Kind::LInt : Kind::String));
                kinds.remove_prefix(std::min(end + 1, kinds.size()));
            }
            out.type = &Simple(it->shape == Shape::Text ? Kind::String : Kind::Int);
            break;
        }
    }
    out.kids = std::move(arguments);
    return out;
}

} // namespace spark3d::plc
