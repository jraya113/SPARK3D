#include "plc_model.hpp"

#include "plc_compiler_parts.hpp"

#include <cstddef>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace spark3d::plc::compiling {

const std::set<std::string>& Unsupported() {
    static const std::set<std::string> all{"CLASS", "INTERFACE", "METHOD", "PROPERTY", "NAMESPACE", "REF_TO", "POINTER", "REFERENCE", "EXTENDS", "IMPLEMENTS", "UNION", "THIS", "SUPER"};
    return all;
}

std::shared_ptr<const Code> Compiler::Run(std::string_view text) {
    // The first token is empty, so that 0 is no place in the text.
    tokens_.emplace_back();
    const std::string blocks = StandardBlocks();
    Lexer(blocks, tokens_).Run();
    for (auto& token : tokens_) {
        token.line = 0; // Not a line of the user
    }
    own_ = tokens_.size();
    Lexer(text, tokens_).Run();
    const int lastLine = tokens_.back().line;
    tokens_.push_back({Token::Sort::End, "the end of the file", lastLine});

    code_->globals.kind = Kind::Struct;
    FindNames();
    at_ = 1;
    while (Peek().sort != Token::Sort::End) {
        Declaration();
    }
    FinishTypes();
    for (auto& [name, unit] : code_->units) {
        unit_ = unit.get();
        at_ = unit->body;
        unit->code = Statements();
    }
    FinishTasks();
    return code_;
}

bool Compiler::Is(std::string_view text) const {
    const auto& t = Peek();
    return (t.sort == Token::Sort::Name || t.sort == Token::Sort::Sign) && t.text == text;
}

bool Compiler::Accept(std::string_view text) {
    const bool is = Is(text);
    at_ += is ? 1 : 0;
    return is;
}

[[noreturn]] void Compiler::Unexpected(std::string_view needed) const {
    const auto& t = Peek();
    if (t.sort == Token::Sort::Name && Unsupported().contains(t.text)) {
        Fail(t.line, t.text + " is not supported by Spark Designer");
    }
    Fail(t.line, "There is " + (t.sort == Token::Sort::End ? t.text : "\"" + t.text + "\"") + " where " + std::string(needed) + " is needed");
}

void Compiler::Expect(std::string_view text) {
    if (!Accept(text)) {
        Unexpected("\"" + std::string(text) + "\"");
    }
}

std::string Compiler::Name(std::string_view what) {
    if (Peek().sort != Token::Sort::Name || Unsupported().contains(Peek().text)) {
        Unexpected(what);
    }
    return tokens_[at_++].text;
}

void Compiler::SkipTo(std::string_view word) {
    const int line = Peek().line;
    while (!Accept(word)) {
        if (Peek().sort == Token::Sort::End) {
            Fail(line, "There is no " + std::string(word) + " for this");
        }
        ++at_;
    }
}

void Compiler::Finish(Type& type) {
    if (type.state == Type::State::Ready) {
        return;
    }
    if (type.state == Type::State::Working) {
        Fail(type.unit ? type.unit->line : 0, type.name + " contains itself");
    }
    type.state = Type::State::Working;
    if (type.kind == Kind::Array) {
        Finish(const_cast<Type&>(*type.element));
        std::size_t count = 1;
        for (const auto& [from, to] : type.bounds) {
            count *= static_cast<std::size_t>(to - from + 1);
        }
        type.first.parts.assign(count, type.element->first);
    } else if (type.kind == Kind::Struct || type.kind == Kind::Block) {
        for (auto& m : type.members) {
            Finish(const_cast<Type&>(*m.type));
            Value first = m.type->first;
            if (m.initial > 0) {
                const auto before = at_;
                at_ = m.initial;
                const Unit* const outer = std::exchange(unit_, type.unit);
                InitialValue(*m.type, first);
                unit_ = outer;
                if (!Is(";")) {
                    Unexpected("\";\"");
                }
                at_ = before;
            }
            type.first.parts.push_back(std::move(first));
        }
        if (type.unit && type.kind == Kind::Block && type.members.size() >= 2 && type.unit->sort == Unit::Sort::Block) {
            type.first.parts[type.members.size() - 2].i = 1;
        }
    } else if (type.kind == Kind::Enum && !type.names.empty()) {
        type.first.i = type.names[0].second;
    }
    if (type.initial > 0) {
        const auto before = at_;
        at_ = type.initial;
        InitialValue(type, type.first);
        at_ = before;
    }
    type.state = Type::State::Ready;
}

} // namespace spark3d::plc::compiling

namespace spark3d::plc {

using namespace compiling;

std::shared_ptr<const Code> Compile(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    return Compiler().Run(text);
}

} // namespace spark3d::plc
