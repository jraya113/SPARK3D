#include "plc_compiler_parts.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// Expressions, constants, and the places of variables.
namespace spark3d::plc::compiling {

std::optional<Node> Compiler::FindVariable(const std::string& name) const {
    const auto find = [&](const std::vector<Member>& members, Op op) -> std::optional<Node> {
        const auto it = std::ranges::find(members, name, &Member::name);
        if (it == members.end()) {
            return std::nullopt;
        }
        Node out = New(op, Peek().line);
        out.type = it->type;
        out.number = it - members.begin();
        return out;
    };
    if (unit_) {
        if (auto own = find(unit_->type.members, Op::Local)) {
            return own;
        }
    }
    return find(code_->globals.members, Op::Global);
}

Node Compiler::Place() {
    const int line = Peek().line;
    if (Peek().sort == Token::Sort::Address) {
        Node out = New(Op::Image, line);
        out.address = ReadAddress();
        out.type = &Simple(out.address.size == 'X' ? Kind::Bool : out.address.size == 'B' ? Kind::Byte
                                                              : out.address.size == 'W'   ? Kind::Word
                                                              : out.address.size == 'D'   ? Kind::DWord
                                                                                          : Kind::LWord);
        return out;
    }
    const std::string name = Name("a variable");
    auto found = FindVariable(name);
    if (!found) {
        Fail(line, "The variable " + name + " is not known");
    }
    Node out = std::move(*found);
    for (;;) {
        if (Accept("^")) {
            Fail(line, "References are not supported by Spark Designer");
        }
        if (Accept("[")) {
            if (out.type->kind != Kind::Array) {
                Fail(line, name + " is not a list");
            }
            const Type& type = *out.type;
            Node next = New(Op::Index, line);
            next.type = type.element;
            next.kids.push_back(std::move(out));
            do {
                next.kids.push_back(Adapt(Expression(), Simple(Kind::LInt)));
            } while (Accept(","));
            Expect("]");
            if (next.kids.size() != type.bounds.size() + 1) {
                Fail(line, name + " needs " + std::to_string(type.bounds.size()) + " numbers for a place in it");
            }
            out = std::move(next);
            continue;
        }
        if (!Is(".")) {
            return out;
        }
        ++at_;
        if (Peek().sort == Token::Sort::Number || Peek().sort == Token::Sort::Address) { // One bit, such as x.3 or x.%X3
            const std::int64_t bit = Peek().sort == Token::Sort::Number ? std::atoll(Peek().text.c_str()) : std::atoll(Peek().text.c_str() + 1);
            ++at_;
            if (!(IsBits(out.type->kind) || IsInteger(out.type->kind)) || bit < 0 || bit >= BitsOf(out.type->kind)) {
                Fail(line, name + " has no bit " + std::to_string(bit));
            }
            Node next = New(Op::Bit, line);
            next.type = &Simple(Kind::Bool);
            next.number = bit;
            next.kids.push_back(std::move(out));
            return next;
        }
        const std::string part = Name("the name of a part");
        const bool isBlock = out.type->kind == Kind::Block;
        if (!isBlock && out.type->kind != Kind::Struct) {
            Fail(line, name + " has no parts");
        }
        const auto& members = isBlock ? out.type->unit->type.members : out.type->members;
        const auto it = std::ranges::find(members, part, &Member::name);
        if (it == members.end()) {
            Fail(line, name + " has no " + part);
        }
        Node next = New(Op::Part, line);
        next.type = it->type;
        next.number = it - members.begin();
        next.kids.push_back(std::move(out));
        out = std::move(next);
    }
}

Node Compiler::Literal() {
    const auto& t = Peek();
    Node out = New(Op::Constant, t.line);
    ++at_;
    if (t.sort == Token::Sort::Text) {
        out.type = &Simple(Kind::String);
        out.value.s = t.text;
        return out;
    }
    if (t.sort == Token::Sort::Literal) {
        const auto cut = t.text.find('#');
        std::string kind = t.text.substr(0, cut);
        const std::string value = t.text.substr(cut + 1);
        kind = kind.starts_with('L') ? kind.substr(1) : kind;
        const bool isDuration = kind == "T" || kind == "TIME";
        const bool isDate = kind == "D" || kind == "DATE";
        const bool isTime = kind == "TOD" || kind == "TIME_OF_DAY";
        const auto read = isDuration ? ReadDuration(value) : ReadClock(value, !isTime, !isDate);
        if (!read) {
            Fail(t.line, t.text + " is not a time");
        }
        out.type = &Simple(isDuration ? Kind::Time : isDate ? Kind::Date
                                                 : isTime   ? Kind::TimeOfDay
                                                            : Kind::DateTime);
        out.value.i = *read;
        return out;
    }
    if (const auto cut = t.text.find('#'); cut != std::string::npos) { // Such as 16#FF
        const int base = std::atoi(t.text.c_str());
        std::string digits = t.text.substr(cut + 1);
        std::erase(digits, '_');
        std::uint64_t value = 0;
        const auto [end, error] = base >= 2 && base <= 16 ? std::from_chars(digits.data(), digits.data() + digits.size(), value, base)
                                                          : std::from_chars_result{digits.data(), std::errc::invalid_argument};
        if (error != std::errc() || end != digits.data() + digits.size()) {
            Fail(t.line, t.text + " is not a number");
        }
        out.type = &Simple(Kind::AnyInt);
        out.value.i = static_cast<std::int64_t>(value);
        return out;
    }
    if (t.text.find_first_of(".E") != std::string::npos) {
        out.type = &Simple(Kind::AnyReal);
        out.value.r = io::detail::ParseDouble(t.text).value_or(0.0);
        return out;
    }
    std::uint64_t value = 0;
    if (std::from_chars(t.text.data(), t.text.data() + t.text.size(), value).ec != std::errc()) {
        Fail(t.line, t.text + " is too large");
    }
    out.type = &Simple(Kind::AnyInt);
    out.value.i = static_cast<std::int64_t>(value);
    return out;
}

Node Compiler::Primary() {
    const auto& t = Peek();
    const int line = t.line;
    if (Accept("(")) {
        Node out = Expression();
        Expect(")");
        return out;
    }
    if (t.sort == Token::Sort::Number || t.sort == Token::Sort::Text || t.sort == Token::Sort::Literal) {
        return Literal();
    }
    if (t.sort == Token::Sort::Address) {
        return Place();
    }
    if (t.sort != Token::Sort::Name) {
        Unexpected("a value");
    }
    const std::string name = t.text;
    if (Accept("TRUE") || Accept("FALSE")) {
        Node out = New(Op::Constant, line);
        out.type = &Simple(Kind::Bool);
        out.value.i = name == "TRUE" ? 1 : 0;
        return out;
    }
    const auto member = [&](const Type& type) {
        const std::string of = Name("a member of " + type.name);
        const auto it = std::ranges::find(type.names, of, &std::pair<std::string, std::int64_t>::first);
        if (it == type.names.end()) {
            Fail(line, type.name + " has no " + of);
        }
        Node out = New(Op::Constant, line);
        out.type = &type;
        out.value.i = it->second;
        return out;
    };
    if (Peek(1).sort == Token::Sort::Sign && Peek(1).text == "#") {
        at_ += 2;
        if (const Type* simple = name == "STRING" || name == "WSTRING" ? &Simple(Kind::String) : SimpleNamed(name)) {
            const bool isNegative = Accept("-");
            Node value = Primary();
            if (isNegative) {
                value = Unary(Op::Negate, std::move(value), line);
            }
            return Adapt(std::move(value), *simple);
        }
        const auto it = code_->types.find(name);
        if (it == code_->types.end() || it->second->kind != Kind::Enum) {
            Fail(line, "The type " + name + " is not known");
        }
        return member(*it->second);
    }
    if (FindVariable(name)) {
        Node out = Place();
        if (out.type->kind == Kind::Block && Is("(")) {
            Fail(line, "A block gives no value. Its outputs can be read after the call");
        }
        return Fixed(std::move(out));
    }
    if (Peek(1).sort == Token::Sort::Sign && Peek(1).text == "(") {
        ++at_;
        return CallOfFunction(name, line);
    }
    if (const auto it = code_->types.find(name); it != code_->types.end() && it->second->kind == Kind::Enum && Peek(1).text == ".") {
        at_ += 2;
        return member(*it->second);
    }
    if (const auto it = enumNames_.find(name); it != enumNames_.end()) {
        ++at_;
        Node out = New(Op::Constant, line);
        out.type = it->second.first;
        out.value.i = it->second.second;
        return out;
    }
    if (Unsupported().contains(name)) {
        Unexpected("a value");
    }
    Fail(line, "The variable " + name + " is not known");
}

Node Compiler::Fixed(Node node) {
    if ((node.op != Op::Local && node.op != Op::Global) || node.type->kind >= Kind::Array) {
        return node;
    }
    const auto& type = node.op == Op::Global ? code_->globals : unit_->type;
    const auto slot = static_cast<std::size_t>(node.number);
    const auto& m = type.members[slot];
    if (!m.isConstant || m.role != Member::Role::Local) {
        return node;
    }
    Node out = New(Op::Constant, node.line);
    out.type = m.type;
    if (slot < type.first.parts.size()) {
        out.value = type.first.parts[slot];
    } else if (m.initial > 0 && m.initial != at_ && depth_ < 50) { // Not made yet
        const auto before = std::exchange(at_, m.initial);
        ++depth_;
        out.value = Constant(Adapt(Expression(), *m.type)).value;
        --depth_;
        at_ = before;
    } else {
        return node;
    }
    return out;
}

Node Compiler::Expression(int level) {
    // From the one that binds least to the one that binds most
    static const std::vector<std::vector<std::pair<std::string_view, Op>>> levels{
        {{"OR", Op::Or}}, {{"XOR", Op::Xor}}, {{"AND", Op::And}, {"&", Op::And}}, {{"=", Op::Equal}, {"<>", Op::NotEqual}}, {{"<", Op::Less}, {">", Op::Greater}, {"<=", Op::LessEqual}, {">=", Op::GreaterEqual}}, {{"+", Op::Add}, {"-", Op::Subtract}}, {{"*", Op::Multiply}, {"/", Op::Divide}, {"MOD", Op::Modulo}}};
    if (level >= static_cast<int>(levels.size())) {
        return Signed();
    }
    Node out = Expression(level + 1);
    for (;;) {
        const auto& own = levels[static_cast<std::size_t>(level)];
        const auto it = std::ranges::find_if(own, [this](const auto& o) { return Is(o.first); });
        if (it == own.end()) {
            return out;
        }
        const int line = Peek().line;
        ++at_;
        out = Binary(it->second, std::move(out), Expression(level + 1), line);
    }
}

Node Compiler::Signed() {
    const int line = Peek().line;
    if (Accept("NOT")) {
        return Unary(Op::Not, Signed(), line);
    }
    if (Accept("-")) {
        return Unary(Op::Negate, Signed(), line);
    }
    if (Accept("+")) {
        return Signed();
    }
    Node out = Primary();
    while (Accept("**")) {
        const bool isNegative = Accept("-");
        Node power = Primary();
        out = Binary(Op::Power, std::move(out), isNegative ? Unary(Op::Negate, std::move(power), line) : std::move(power), line);
    }
    return out;
}

} // namespace spark3d::plc::compiling
