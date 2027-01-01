#include "plc_compiler_parts.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Types and variables of a program, with their first values.
namespace spark3d::plc::compiling {

void Compiler::FindNames() {
    for (std::size_t i = 1; i + 1 < tokens_.size(); ++i) {
        const auto& t = tokens_[i];
        if (t.sort != Token::Sort::Name) {
            continue;
        }
        const auto sort = t.text == "PROGRAM" ? std::optional(Unit::Sort::Program) : t.text == "FUNCTION_BLOCK" ? std::optional(Unit::Sort::Block)
                                                                                 : t.text == "FUNCTION"         ? std::optional(Unit::Sort::Function)
                                                                                                                : std::nullopt;
        if (t.text == "CONFIGURATION") {
            while (i + 1 < tokens_.size() && tokens_[i].text != "END_CONFIGURATION") {
                ++i; // "PROGRAM" has another meaning there.
            }
        } else if (sort) {
            const auto& name = tokens_[i + 1].text;
            auto unit = std::make_unique<Unit>();
            unit->name = name;
            unit->sort = *sort;
            unit->line = t.line;
            unit->type.kind = Kind::Block;
            unit->type.name = name;
            unit->type.unit = unit.get();
            // A program may bring its own form of a standard block.
            if (const auto it = code_->units.find(name); it != code_->units.end() && it->second->line > 0) {
                Fail(t.line, name + " is there twice");
            }
            code_->units[name] = std::move(unit);
        } else if (t.text == "TYPE") {
            for (++i; i + 1 < tokens_.size() && tokens_[i].text != "END_TYPE"; ++i) {
                if (tokens_[i].text == "STRUCT") {
                    while (i + 1 < tokens_.size() && tokens_[i].text != "END_STRUCT") {
                        ++i;
                    }
                } else if (tokens_[i].sort == Token::Sort::Name && tokens_[i + 1].text == ":" && tokens_[i + 1].sort == Token::Sort::Sign) {
                    auto& type = code_->types[tokens_[i].text];
                    type = std::make_unique<Type>();
                    type->name = tokens_[i].text;
                }
            }
        }
    }
}

void Compiler::Declaration() {
    const auto& t = Peek();
    const bool isStandard = at_ < own_;
    if (Accept("TYPE")) {
        Types();
    } else if (Is("PROGRAM") || Is("FUNCTION_BLOCK") || Is("FUNCTION")) {
        const std::string end = "END_" + t.text;
        ++at_;
        const std::string name = Name();
        auto& unit = *code_->units.at(name);
        if (isStandard && unit.line > 0) { // The program has its own.
            SkipTo(end);
            return;
        }
        Header(unit);
        unit.body = at_;
        SkipTo(end);
    } else if (Is("VAR_GLOBAL")) {
        Variables(code_->globals.members, nullptr);
    } else if (Accept("CONFIGURATION")) {
        Configuration();
    } else if (!Accept(";")) {
        Unexpected("PROGRAM, FUNCTION_BLOCK, FUNCTION, TYPE or CONFIGURATION");
    }
}

void Compiler::Types() {
    while (!Accept("END_TYPE")) {
        const std::string name = Name();
        Expect(":");
        Type& type = *code_->types.at(name);
        if (Accept("STRUCT")) {
            type.kind = Kind::Struct;
            while (!Accept("END_STRUCT")) {
                Variable(type.members, {});
            }
            Accept(";");
            continue;
        }
        if (Is("(")) {
            Enumeration(type);
        } else {
            const Type& base = TypeName();
            if (base.kind == Kind::Struct || base.kind == Kind::Block || (base.kind == Kind::Enum && !Is("("))) {
                // Another name for the same type
                alias_[name] = &base;
            } else if (Is("(")) { // An enumeration that says how its numbers are kept
                Enumeration(type);
            } else {
                type = base;
                type.name = base.kind == Kind::Array || base.kind == Kind::Enum ? name : base.name;
                type.state = Type::State::New;
            }
        }
        if (Accept(":=")) {
            type.initial = at_;
            SkipValue();
        }
        Expect(";");
    }
}

void Compiler::Enumeration(Type& type) {
    type.kind = Kind::Enum;
    Expect("(");
    std::int64_t next = 0;
    do {
        const std::string name = Name();
        if (Accept(":=")) {
            next = WholeConstant();
        }
        type.names.emplace_back(name, next);
        enumNames_.emplace(name, std::pair(&type, next));
        ++next;
    } while (Accept(","));
    Expect(")");
}

const Type& Compiler::TypeName() {
    const int line = Peek().line;
    if (Accept("ARRAY")) {
        auto made = std::make_unique<Type>();
        Type& type = *code_->unnamed.emplace_back(std::move(made));
        type.kind = Kind::Array;
        Expect("[");
        double count = 1.0;
        do {
            if (Is("*")) {
                Fail(line, "Lists of any length are not supported by Spark Designer");
            }
            const std::int64_t from = WholeConstant();
            Expect("..");
            const std::int64_t to = WholeConstant();
            if (to < from) {
                Fail(line, "The list ends before it starts");
            }
            type.bounds.emplace_back(from, to);
            count *= static_cast<double>(to - from) + 1.0;
        } while (Accept(","));
        if (count > 1e6) {
            Fail(line, "The list is too long. Spark Designer supports a million places");
        }
        Expect("]");
        Expect("OF");
        type.element = &TypeName();
        return type;
    }
    const std::string name = Name("a type");
    if (name == "STRING" || name == "WSTRING") {
        if (Is("[") || Is("(")) {
            const bool isRound = Accept("(");
            if (!isRound) {
                Expect("[");
            }
            auto type = std::make_unique<Type>(Simple(Kind::String));
            type->length = static_cast<std::size_t>(std::clamp<std::int64_t>(WholeConstant(), 1, 65535));
            Expect(isRound ? ")" : "]");
            return *code_->unnamed.emplace_back(std::move(type));
        }
        return Simple(Kind::String);
    }
    const Type* simple = SimpleNamed(name);
    if (simple) {
        // A range such as INT (0..100), but not the first value of a block or the numbers of an enumeration
        if (Is("(") && (IsInteger(simple->kind)) && !(Peek(1).sort == Token::Sort::Name && (Peek(2).text == "," || Peek(2).text == ":=" || Peek(2).text == ")"))) {
            ++at_;
            auto type = std::make_unique<Type>(*simple);
            const std::int64_t from = WholeConstant();
            Expect("..");
            const std::int64_t to = WholeConstant();
            Expect(")");
            type->range = std::pair(from, to);
            type->first.i = from;
            return *code_->unnamed.emplace_back(std::move(type));
        }
        return *simple;
    }
    if (const auto it = alias_.find(name); it != alias_.end()) {
        return *it->second;
    }
    if (const auto it = code_->types.find(name); it != code_->types.end()) {
        return *it->second;
    }
    if (const auto it = code_->units.find(name); it != code_->units.end() && it->second->sort == Unit::Sort::Block) {
        return it->second->type;
    }
    Fail(line, "The type or block " + name + " is not known");
}

const Type* Compiler::SimpleNamed(const std::string& name) {
    static const std::map<std::string, Kind> names{
        {"BOOL", Kind::Bool}, {"BYTE", Kind::Byte}, {"WORD", Kind::Word}, {"DWORD", Kind::DWord}, {"LWORD", Kind::LWord}, {"SINT", Kind::SInt}, {"INT", Kind::Int}, {"DINT", Kind::DInt}, {"LINT", Kind::LInt}, {"USINT", Kind::USInt}, {"UINT", Kind::UInt}, {"UDINT", Kind::UDInt}, {"ULINT", Kind::ULInt}, {"REAL", Kind::Real}, {"LREAL", Kind::LReal}, {"TIME", Kind::Time}, {"LTIME", Kind::Time}, {"DATE", Kind::Date}, {"LDATE", Kind::Date}, {"TOD", Kind::TimeOfDay}, {"TIME_OF_DAY", Kind::TimeOfDay}, {"LTOD", Kind::TimeOfDay}, {"DT", Kind::DateTime}, {"DATE_AND_TIME", Kind::DateTime}, {"LDT", Kind::DateTime}, {"CHAR", Kind::String}, {"WCHAR", Kind::String}};
    const auto it = names.find(name);
    return it == names.end() ? nullptr : &Simple(it->second);
}

void Compiler::Header(Unit& unit) {
    auto& members = unit.type.members;
    if (unit.sort == Unit::Sort::Function) {
        Member result;
        result.name = unit.name;
        result.line = Peek().line;
        result.type = Accept(":") ? &TypeName() : &Simple(Kind::Nothing);
        members.push_back(std::move(result));
    }
    Accept(";");
    while (Peek().sort == Token::Sort::Name && Peek().text.starts_with("VAR")) {
        Variables(members, &unit);
    }
    if (Is("METHOD") || Is("EXTENDS") || Is("IMPLEMENTS") || Is("PROPERTY")) {
        Unexpected("the program");
    }
    if (unit.sort == Unit::Sort::Block) {
        for (const char* name : {"EN", "ENO"}) {
            Member m;
            m.name = std::ranges::find(members, name, &Member::name) == members.end() ? name : "";
            m.role = m.name == "EN" ? Member::Role::Input : Member::Role::Output;
            m.type = &Simple(Kind::Bool);
            members.push_back(std::move(m));
        }
    }
}

void Compiler::Variables(std::vector<Member>& members, Unit* unit) {
    const std::string sort = Name();
    Member as;
    as.role = sort == "VAR_INPUT" ? Member::Role::Input : sort == "VAR_OUTPUT" ? Member::Role::Output
                                                      : sort == "VAR_IN_OUT"   ? Member::Role::InOut
                                                      : sort == "VAR_TEMP"     ? Member::Role::Temporary
                                                                               : Member::Role::Local;
    if (sort != "VAR" && sort != "VAR_EXTERNAL" && sort != "VAR_GLOBAL" && as.role == Member::Role::Local) {
        --at_;
        Unexpected("VAR");
    }
    for (;;) {
        if (Accept("CONSTANT")) {
            as.isConstant = true;
        } else if (Accept("RETAIN") || Accept("PERSISTENT")) {
            as.isRetained = true;
        } else if (!Accept("NON_RETAIN")) {
            break;
        }
    }
    std::vector<Member> external;
    while (!Accept("END_VAR")) {
        if (sort == "VAR_EXTERNAL") {
            Variable(external, as);
        } else {
            Variable(members, as);
        }
    }
    for (const auto& m : external) {
        unit->externals.emplace(m.name, m.name);
    }
}

void Compiler::Variable(std::vector<Member>& members, Member as) {
    std::vector<std::string> names;
    as.line = Peek().line;
    do {
        names.push_back(Name("the name of a variable"));
    } while (Accept(","));
    if (Accept("AT")) {
        as.address = ReadAddress();
    }
    Expect(":");
    as.type = &TypeName();
    if (Accept("AT")) { // OpenPLC writes it here in the files of a project.
        as.address = ReadAddress();
    }
    if (as.role == Member::Role::Input && as.type->kind == Kind::Bool) {
        as.edge = Accept("R_EDGE") ? Member::Edge::Rising : Accept("F_EDGE") ? Member::Edge::Falling
                                                                             : Member::Edge::None;
    }
    if (as.address && as.type->kind >= Kind::Real) {
        Fail(as.line, names[0] + " is at a place for inputs and outputs, so it needs a type such as BOOL, INT or WORD");
    }
    if (Accept(":=")) {
        as.initial = at_;
        SkipValue();
    }
    Expect(";");
    for (auto& name : names) {
        if (std::ranges::find(members, name, &Member::name) != members.end()) {
            Fail(as.line, "The variable " + name + " is there twice");
        }
        as.name = name;
        members.push_back(as);
    }
}

void Compiler::SkipValue() {
    int depth = 0;
    while (Peek().sort != Token::Sort::End && (depth > 0 || !Is(";"))) {
        depth += Is("(") || Is("[") ? 1 : Is(")") || Is("]") ? -1
                                                             : 0;
        ++at_;
    }
}

Address Compiler::ReadAddress() {
    const auto& t = Peek();
    if (t.sort != Token::Sort::Address) {
        Unexpected("a place such as %IX0.0");
    }
    ++at_;
    const auto address = ParseAddress(t.text);
    if (!address) {
        Fail(t.line, "%" + t.text + " is not a place for an input or output, such as %IX0.0 or %QW1");
    }
    const Address out = *address;
    used_.insert(out);
    return out;
}

void Compiler::FinishTypes() {
    const auto finish = [this](Type& type) { Finish(type); };
    finish(code_->globals);
    for (auto& [name, type] : code_->types) {
        if (!alias_.contains(name)) {
            finish(*type);
        }
    }
    for (auto& [name, unit] : code_->units) {
        finish(unit->type);
    }
}

void Compiler::InitialValue(const Type& type, Value& out) {
    const int line = Peek().line;
    if (type.kind == Kind::Array) {
        const bool hasBrackets = Accept("[");
        std::size_t at = 0;
        ArrayValues(type, out, at, hasBrackets);
        return;
    }
    if (type.kind == Kind::Struct || type.kind == Kind::Block) {
        const auto& members = type.kind == Kind::Block ? type.unit->type.members : type.members;
        Expect("(");
        do {
            const std::string name = Name();
            const auto it = std::ranges::find(members, name, &Member::name);
            if (it == members.end()) {
                Fail(line, type.name + " has no " + name);
            }
            Expect(":=");
            InitialValue(*it->type, out.parts[static_cast<std::size_t>(it - members.begin())]);
        } while (Accept(","));
        Expect(")");
        return;
    }
    out = Constant(Adapt(Expression(), type)).value;
    if (type.kind == Kind::String && out.s.size() > type.length) {
        out.s.resize(type.length);
    }
    if (type.range && (out.i < type.range->first || out.i > type.range->second)) {
        Fail(line, "The first value is outside the range of the variable");
    }
}

void Compiler::ArrayValues(const Type& type, Value& out, std::size_t& at, bool hasBrackets) {
    do {
        const int line = Peek().line;
        if (hasBrackets && Accept("[")) { // One row of a list with several dimensions
            ArrayValues(type, out, at, true);
            continue;
        }
        std::int64_t times = 1;
        // Such as 10(0)
        const bool isRepeated = Peek().sort == Token::Sort::Number && Peek(1).text == "(" && Peek(1).sort == Token::Sort::Sign;
        if (isRepeated) {
            times = WholeNumber();
            Expect("(");
        }
        Value value = type.element->first;
        InitialValue(*type.element, value);
        if (isRepeated) {
            Expect(")");
        }
        for (; times > 0; --times, ++at) {
            if (at >= out.parts.size()) {
                Fail(line, "There are more values than places in the list");
            }
            out.parts[at] = value;
        }
    } while (Accept(","));
    if (hasBrackets) {
        Expect("]");
    }
}

std::int64_t Compiler::WholeNumber() {
    const Node value = Primary();
    return value.value.i;
}

Node Compiler::Constant(Node node) {
    if (node.op != Op::Constant) {
        Fail(node.line, "A fixed value is needed here");
    }
    return node;
}

std::int64_t Compiler::WholeConstant() {
    const Node node = Constant(Expression());
    if (IsReal(node.type->kind) || node.type->kind >= Kind::Time) {
        if (node.type->kind != Kind::Enum) {
            Fail(node.line, "A whole number is needed here");
        }
    }
    return node.value.i;
}

Node Compiler::New(Op op, int line) const {
    Node out;
    out.op = op;
    out.line = line;
    out.type = &Simple(Kind::Nothing);
    return out;
}

} // namespace spark3d::plc::compiling
