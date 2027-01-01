#include "plc_compiler_parts.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Statements and calls.
namespace spark3d::plc::compiling {

Node Compiler::Statements() {
    Node out = New(Op::List, Peek().line);
    for (;;) {
        const auto& t = Peek();
        if (t.sort == Token::Sort::End) {
            Unexpected("the end of the program");
        }
        if (t.sort == Token::Sort::Name && (t.text.starts_with("END_") || t.text == "ELSE" || t.text == "ELSIF" || t.text == "UNTIL")) {
            return out;
        }
        if (inCase_ > 0 && IsLabel()) {
            return out;
        }
        if (!Accept(";")) {
            out.kids.push_back(Statement());
        }
    }
}

bool Compiler::IsLabel() const {
    for (std::size_t i = 0;; ++i) {
        const auto& t = Peek(i);
        if (t.sort == Token::Sort::End || (t.sort == Token::Sort::Sign && (t.text == ";" || t.text == ":=" || t.text == "(" || t.text == "["))) {
            return false;
        }
        if (t.sort == Token::Sort::Sign && t.text == ":") {
            return true;
        }
    }
}

Node Compiler::Condition() {
    Node out = Expression();
    if (out.type->kind != Kind::Bool) {
        out = Adapt(std::move(out), Simple(Kind::Bool));
    }
    return out;
}

Node Compiler::Statement() {
    const int line = Peek().line;
    const auto nested = [this](const auto& read) {
        const int before = std::exchange(inCase_, 0);
        Node out = read();
        inCase_ = before;
        return out;
    };
    const auto body = [&] { return nested([this] { return Statements(); }); };
    if (Accept("IF")) {
        Node out = New(Op::If, line);
        do {
            out.kids.push_back(Condition());
            Expect("THEN");
            out.kids.push_back(body());
        } while (Accept("ELSIF"));
        if (Accept("ELSE")) {
            out.kids.push_back(body());
        }
        Expect("END_IF");
        return out;
    }
    if (Accept("CASE")) {
        return ReadCase(line);
    }
    if (Accept("FOR")) {
        Node out = New(Op::For, line);
        Node variable = Place();
        const Type& type = *variable.type;
        if (!IsInteger(type.kind)) {
            Fail(line, "The variable of a FOR loop needs a type such as INT");
        }
        out.kids.push_back(std::move(variable));
        Expect(":=");
        out.kids.push_back(Adapt(Expression(), type));
        Expect("TO");
        out.kids.push_back(Adapt(Expression(), Simple(Kind::LInt)));
        Node step = New(Op::Constant, line);
        step.type = &Simple(Kind::LInt);
        step.value.i = 1;
        out.kids.push_back(Accept("BY") ? Adapt(Expression(), Simple(Kind::LInt)) : std::move(step));
        Expect("DO");
        ++loops_;
        out.kids.push_back(body());
        --loops_;
        Expect("END_FOR");
        return out;
    }
    if (Accept("WHILE")) {
        Node out = New(Op::While, line);
        out.kids.push_back(Condition());
        Expect("DO");
        ++loops_;
        out.kids.push_back(body());
        --loops_;
        Expect("END_WHILE");
        return out;
    }
    if (Accept("REPEAT")) {
        Node out = New(Op::Repeat, line);
        ++loops_;
        Node what = body();
        --loops_;
        Expect("UNTIL");
        out.kids.push_back(Condition());
        Accept(";");
        Expect("END_REPEAT");
        out.kids.push_back(std::move(what));
        return out;
    }
    if (Accept("EXIT") || Accept("CONTINUE")) {
        if (loops_ == 0) {
            Fail(line, "This is only possible in a loop");
        }
        Node out = New(tokens_[at_ - 1].text == "EXIT" ? Op::Exit : Op::Continue, line);
        Expect(";");
        return out;
    }
    if (Accept("RETURN")) {
        Expect(";");
        return New(Op::Return, line);
    }
    return Simple(line);
}

Node Compiler::ReadCase(int line) {
    Node out = New(Op::Case, line);
    Node value = Expression();
    if (const Kind k = value.type->kind; !IsInteger(k) && !IsBits(k) && k != Kind::Enum) {
        Fail(line, "CASE needs a whole number");
    }
    caseType_.push_back(value.type);
    out.kids.push_back(std::move(value));
    Expect("OF");
    ++inCase_;
    while (!Is("ELSE") && !Is("END_CASE")) {
        auto& labels = out.labels.emplace_back();
        do {
            const std::int64_t from = Label();
            labels.emplace_back(from, Accept("..") ? Label() : from);
        } while (Accept(","));
        Expect(":");
        out.kids.push_back(Statements());
    }
    if (Accept("ELSE")) {
        out.kids.push_back(Statements());
    }
    --inCase_;
    caseType_.pop_back();
    Expect("END_CASE");
    return out;
}

std::int64_t Compiler::Label() {
    // The members of an enumeration can stand without its name.
    if (const Type* type = caseType_.back(); type->kind == Kind::Enum && Peek().sort == Token::Sort::Name && Peek(1).text != "#" && Peek(1).text != ".") {
        const auto it = std::ranges::find(type->names, Peek().text, &std::pair<std::string, std::int64_t>::first);
        if (it != type->names.end()) {
            ++at_;
            return it->second;
        }
    }
    return WholeConstant();
}

Node Compiler::Simple(int line) {
    if (Peek().sort == Token::Sort::Name && Peek(1).sort == Token::Sort::Sign && Peek(1).text == "(" && !FindVariable(Peek().text)) {
        Node out = New(Op::Discard, line);
        out.kids.push_back(Expression());
        Expect(";");
        return out;
    }
    Node place = Place();
    if (Is("(") && place.type->kind == Kind::Block) {
        Node out = CallOfBlock(std::move(place), line);
        Expect(";");
        return out;
    }
    Expect(":=");
    if (place.op != Op::Bit && place.op != Op::Image && IsFixed(place)) {
        Fail(line, "The program changes a constant");
    }
    Node out = New(Op::Assign, line);
    Node value = Adapt(Expression(), *place.type);
    out.kids.push_back(std::move(place));
    out.kids.push_back(std::move(value));
    Expect(";");
    return out;
}

bool Compiler::IsFixed(const Node& place) const {
    const Node* root = &place;
    while (root->op == Op::Part || root->op == Op::Index) {
        root = &root->kids[0];
    }
    const auto& members = root->op == Op::Global ? code_->globals.members : unit_->type.members;
    return (root->op == Op::Global || root->op == Op::Local) && members[static_cast<std::size_t>(root->number)].isConstant;
}

std::vector<Compiler::Argument> Compiler::Arguments() {
    std::vector<Argument> out;
    Expect("(");
    if (Accept(")")) {
        return out;
    }
    do {
        Argument a;
        a.line = Peek().line;
        const auto& after = Peek(1);
        if (Peek().sort == Token::Sort::Name && after.sort == Token::Sort::Sign && (after.text == ":=" || after.text == "=>")) {
            a.name = Name();
            a.isOutput = after.text == "=>";
            ++at_;
            if (a.isOutput && (Is(",") || Is(")"))) {
                continue; // An output that nothing takes
            }
        }
        a.node = a.isOutput ? Place() : Expression();
        out.push_back(std::move(a));
    } while (Accept(","));
    Expect(")");
    return out;
}

void Compiler::Bind(Node& call, const Unit& unit, std::vector<Argument> arguments) {
    const auto& members = unit.type.members;
    std::size_t next = 0;
    std::set<std::size_t> bound;
    for (auto& a : arguments) {
        std::size_t slot = 0;
        if (a.name.empty()) {
            while (next < members.size() && (members[next].role != Member::Role::Input && members[next].role != Member::Role::InOut)) {
                ++next;
            }
            slot = next++;
            if (slot >= members.size() || (unit.sort == Unit::Sort::Block && slot + 2 >= members.size())) {
                Fail(a.line, unit.name + " has fewer inputs");
            }
        } else {
            slot = static_cast<std::size_t>(std::ranges::find(members, a.name, &Member::name) - members.begin());
        }
        const auto role = slot < members.size() ? members[slot].role : Member::Role::Local;
        const bool isFine = a.isOutput ? role == Member::Role::Output : role == Member::Role::Input || role == Member::Role::InOut;
        if (!isFine) {
            Fail(a.line, unit.name + " has no " + (a.isOutput ? "output " : "input ") + a.name);
        }
        const Type& type = *members[slot].type;
        if (!bound.insert(slot).second) {
            Fail(a.line, "The input " + members[slot].name + " is there twice");
        }
        if (role == Member::Role::InOut) {
            if (a.node.op != Op::Local && a.node.op != Op::Global && a.node.op != Op::Part && a.node.op != Op::Index) {
                Fail(a.line, members[slot].name + " of " + unit.name + " needs a variable");
            }
            if (a.node.type->kind != type.kind) {
                Fail(a.line, members[slot].name + " of " + unit.name + " needs a variable of the type " + type.name);
            }
            static_cast<void>(Adapt(a.node, type));
            call.passes.emplace_back(static_cast<int>(slot), Node::Pass::InOut);
        } else if (a.isOutput) {
            Node value; // To find out whether it fits
            value.type = &type;
            value.line = a.line;
            static_cast<void>(Adapt(value, *a.node.type));
            call.passes.emplace_back(static_cast<int>(slot), Node::Pass::Out);
        } else {
            a.node = Adapt(std::move(a.node), type);
            call.passes.emplace_back(static_cast<int>(slot), Node::Pass::In);
        }
        call.kids.push_back(std::move(a.node));
    }
    for (std::size_t i = 0; i < members.size(); ++i) {
        if (members[i].role == Member::Role::InOut && !bound.contains(i)) {
            Fail(call.line, unit.name + " needs a variable for " + members[i].name);
        }
    }
    call.unit = &unit;
}

Node Compiler::CallOfBlock(Node place, int line) {
    Node out = New(Op::CallBlock, line);
    const Unit& unit = *place.type->unit;
    out.kids.push_back(std::move(place));
    Bind(out, unit, Arguments());
    return out;
}

Node Compiler::CallOfFunction(const std::string& name, int line) {
    auto arguments = Arguments();
    std::optional<Node> enable;
    std::optional<Node> enabled;
    const auto unit = code_->units.find(name);
    const bool isOwn = unit != code_->units.end() && unit->second->sort == Unit::Sort::Function;
    std::erase_if(arguments, [&](Argument& a) {
        if (a.name == "EN" && !a.isOutput) {
            enable = Adapt(std::move(a.node), Simple(Kind::Bool));
            return true;
        }
        if (a.name == "ENO" && a.isOutput) {
            enabled = std::move(a.node);
            return true;
        }
        return false;
    });
    Node call = New(Op::Call, line);
    if (isOwn) {
        Bind(call, *unit->second, std::move(arguments));
        call.type = unit->second->type.members[0].type;
    } else {
        std::vector<Node> nodes;
        std::vector<std::string> names;
        for (auto& a : arguments) {
            if (a.isOutput) {
                // The result of a standard function has the name OUT.
                Fail(line, name + " has no output " + a.name);
            }
            nodes.push_back(std::move(a.node));
            names.push_back(a.name);
        }
        auto standard = StandardFunction(name, nodes, names, line);
        if (!standard) {
            const bool isBlock = unit != code_->units.end();
            Fail(line, isBlock ? name + " is a block, which needs a variable of its own" : "There is no function or block " + name);
        }
        call = std::move(*standard);
    }
    if (!enable && !enabled) {
        return call;
    }
    Node out = New(Op::Guard, line);
    out.type = call.type;
    if (!enable) {
        enable = New(Op::Constant, line);
        enable->type = &Simple(Kind::Bool);
        enable->value.i = 1;
    }
    out.kids.push_back(std::move(*enable));
    out.kids.push_back(std::move(call));
    if (enabled) {
        out.kids.push_back(std::move(*enabled));
    }
    return out;
}

} // namespace spark3d::plc::compiling
