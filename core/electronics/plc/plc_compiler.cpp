#include "plc_model.hpp"

#include "text_parsing.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <set>

namespace spark3d::plc {

namespace {

struct Token {
    enum class Sort { End, Name, Number, Text, Literal, Address, Sign };
    Sort sort = Sort::End;
    std::string text; // Names are in capital letters.
    int line = 0;
};

bool IsLetter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }
char Upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

/// Cuts a text into its words, numbers and signs.
class Lexer {
public:
    Lexer(std::string_view text, std::vector<Token>& out) : text_(text), out_(out) {}

    void Run() {
        while (Skip()) {
            const char c = text_[at_];
            if (IsLetter(c)) {
                Word();
            } else if (IsDigit(c)) {
                Number();
            } else if (c == '\'' || c == '"') {
                String(c);
            } else if (c == '%') {
                ++at_;
                Add(Token::Sort::Address, Take([](char x) { return IsLetter(x) || IsDigit(x) || x == '.' || x == '*'; }));
            } else {
                Sign();
            }
        }
    }

private:
    [[nodiscard]] char Peek(std::size_t ahead = 0) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }
    void Add(Token::Sort sort, std::string text) { out_.push_back({sort, std::move(text), line_}); }

    std::string Take(const auto& isPart) {
        std::string out;
        while (at_ < text_.size() && isPart(text_[at_])) {
            out += Upper(text_[at_++]);
        }
        return out;
    }

    /// Passes over spaces and comments. Returns false at the end.
    bool Skip() {
        while (at_ < text_.size()) {
            const char c = Peek();
            const char d = Peek(1);
            if (c == '\n') {
                ++line_;
                ++at_;
            } else if (c == ' ' || c == '\t' || c == '\r' || c == '\f') {
                ++at_;
            } else if (c == '/' && d == '/') {
                at_ = std::min(text_.find('\n', at_), text_.size());
            } else if (c == '(' && d == '*') {
                Comment("(*", "*)");
            } else if (c == '/' && d == '*') {
                Comment("/*", "*/");
            } else if (c == '{') {
                Comment("{", "}");
            } else {
                return true;
            }
        }
        return false;
    }

    void Comment(std::string_view open, std::string_view close) {
        const int start = line_;
        int depth = 0;
        do {
            const auto rest = text_.substr(at_);
            if (rest.empty()) {
                Fail(start, "A comment has no end");
            }
            if (rest.starts_with(open)) {
                ++depth;
                at_ += open.size();
            } else if (rest.starts_with(close)) {
                --depth;
                at_ += close.size();
            } else {
                line_ += rest[0] == '\n' ? 1 : 0;
                ++at_;
            }
        } while (depth > 0);
    }

    void Word() {
        std::string word = Take([](char c) { return IsLetter(c) || IsDigit(c); });
        if (Peek() != '#') {
            Add(Token::Sort::Name, std::move(word));
            return;
        }
        // Such as T#1s, INT#5, 'text' of a type or Color#Red
        ++at_;
        static const std::set<std::string> clocks{"T", "TIME", "LT", "LTIME", "D", "DATE", "LD", "LDATE", "TOD", "TIME_OF_DAY", "LTOD", "DT", "DATE_AND_TIME", "LDT"};
        if (clocks.contains(word)) {
            Add(Token::Sort::Literal, word + "#" + Take([](char c) { return IsLetter(c) || IsDigit(c) || c == '.' || c == '-' || c == '+' || c == ':'; }));
            return;
        }
        Add(Token::Sort::Name, std::move(word));
        Add(Token::Sort::Sign, "#");
    }

    void Number() {
        std::string out = Take([](char c) { return IsDigit(c) || c == '_'; });
        if (Peek() == '#') {
            ++at_;
            out += "#" + Take([](char c) { return IsDigit(c) || IsLetter(c); });
        } else {
            if (Peek() == '.' && IsDigit(Peek(1))) {
                ++at_;
                out += "." + Take([](char c) { return IsDigit(c) || c == '_'; });
            }
            const bool isSigned = Peek(1) == '-' || Peek(1) == '+';
            if ((Peek() == 'e' || Peek() == 'E') && IsDigit(Peek(isSigned ? 2 : 1))) {
                ++at_;
                out += 'E';
                if (isSigned) {
                    out += text_[at_++];
                }
                out += Take(IsDigit);
            }
        }
        std::erase(out, '_');
        Add(Token::Sort::Number, std::move(out));
    }

    void String(char quote) {
        std::string out;
        for (++at_; Peek() != quote || Peek(1) == quote; ++at_) {
            if (at_ >= text_.size() || Peek() == '\n') {
                Fail(line_, "A text has no end");
            }
            if (Peek() == quote) { // Two of them stand for one in the text.
                out += text_[++at_];
                continue;
            }
            if (Peek() != '$') {
                out += text_[at_];
                continue;
            }
            const char c = Upper(Peek(1));
            unsigned code = 0;
            const auto [end, error] = std::from_chars(text_.data() + at_ + 1, text_.data() + std::min(at_ + 3, text_.size()), code, 16);
            if (error == std::errc() && end == text_.data() + at_ + 3) {
                out += static_cast<char>(code);
                at_ += 2;
                continue;
            }
            out += c == 'N' || c == 'L' ? '\n' : c == 'R' ? '\r' : c == 'T' ? '\t' : c == 'P' ? '\f' : Peek(1);
            ++at_;
        }
        ++at_;
        Add(Token::Sort::Text, std::move(out));
    }

    void Sign() {
        const auto rest = text_.substr(at_);
        for (const std::string_view sign : {":=", "=>", "<=", ">=", "<>", "**", ".."}) {
            if (rest.starts_with(sign)) {
                at_ += sign.size();
                Add(Token::Sort::Sign, std::string(sign));
                return;
            }
        }
        if (std::string_view("+-*/&=<>()[],;:.#^").find(rest[0]) == std::string_view::npos) {
            Fail(line_, std::string("The program has a sign that does not belong there: ") + rest[0]);
        }
        ++at_;
        Add(Token::Sort::Sign, std::string(1, rest[0]));
    }

    std::string_view text_;
    std::vector<Token>& out_;
    std::size_t at_ = 0;
    int line_ = 1;
};

/// Takes a number such as "12.5" from the start of a text.
std::optional<double> TakeNumber(std::string_view& text) {
    const auto end = std::min(text.find_first_not_of("0123456789."), text.size());
    const auto out = io::detail::ParseDouble(text.substr(0, end));
    text.remove_prefix(end);
    return out;
}

/// Reads "1d2h3m4s5.5ms" in nanoseconds.
std::optional<std::int64_t> ReadDuration(std::string text) {
    std::erase(text, '_');
    const bool isNegative = text.starts_with('-');
    std::string_view rest = text;
    rest.remove_prefix(isNegative ? 1 : 0);
    double sum = 0.0;
    if (rest.empty()) {
        return std::nullopt;
    }
    while (!rest.empty()) {
        const auto number = TakeNumber(rest);
        if (!number) {
            return std::nullopt;
        }
        static constexpr auto kUnits = std::to_array<std::pair<std::string_view, double>>(
            {{"MS", 1e6}, {"US", 1e3}, {"NS", 1.0}, {"D", 86400e9}, {"H", 3600e9}, {"M", 60e9}, {"S", 1e9}});
        const auto unit = std::ranges::find_if(kUnits, [&rest](const auto& u) { return rest.starts_with(u.first); });
        if (unit == kUnits.end()) {
            return std::nullopt;
        }
        sum += *number * unit->second;
        rest.remove_prefix(unit->first.size());
    }
    return static_cast<std::int64_t>(std::llround(isNegative ? -sum : sum));
}

/// Reads "2026-01-31", "12:30:00.5" or both with a "-" between them, in nanoseconds.
std::optional<std::int64_t> ReadClock(std::string_view text, bool hasDate, bool hasTime) {
    const auto number = [&text](char after) -> std::optional<double> {
        const auto out = TakeNumber(text);
        if (!out) {
            return std::nullopt;
        }
        if (after != '\0' && !text.empty()) {
            if (text.front() != after) {
                return std::nullopt;
            }
            text.remove_prefix(1);
        }
        return out;
    };
    double seconds = 0.0;
    if (hasDate) {
        const auto year = number('-');
        const auto month = number('-');
        const auto day = number(hasTime ? '-' : '\0');
        if (!year || !month || !day) {
            return std::nullopt;
        }
        const std::chrono::year_month_day date{std::chrono::year(static_cast<int>(*year)), std::chrono::month(static_cast<unsigned>(std::max(0.0, *month))),
                                               std::chrono::day(static_cast<unsigned>(std::max(0.0, *day)))};
        if (!date.ok()) {
            return std::nullopt;
        }
        seconds = static_cast<double>(std::chrono::sys_days(date).time_since_epoch().count()) * 86400.0;
    }
    std::int64_t out = static_cast<std::int64_t>(seconds) * 1'000'000'000;
    if (hasTime) {
        const auto hours = number(':');
        const auto minutes = number(':');
        const auto rest = text.empty() ? std::optional(0.0) : number('\0');
        if (!hours || !minutes || !rest) {
            return std::nullopt;
        }
        out += static_cast<std::int64_t>(std::llround((*hours * 3600.0 + *minutes * 60.0 + *rest) * 1e9));
    }
    return text.empty() ? std::optional(out) : std::nullopt;
}

const std::set<std::string>& Unsupported() {
    static const std::set<std::string> all{"CLASS", "INTERFACE", "METHOD", "PROPERTY", "NAMESPACE", "REF_TO", "POINTER", "REFERENCE", "EXTENDS", "IMPLEMENTS", "UNION", "THIS", "SUPER"};
    return all;
}

class Compiler {
public:
    std::shared_ptr<const Code> Run(std::string_view text) {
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

private:
    // ---- Tokens
    [[nodiscard]] const Token& Peek(std::size_t ahead = 0) const { return tokens_[std::min(at_ + ahead, tokens_.size() - 1)]; }
    [[nodiscard]] bool Is(std::string_view text) const {
        const auto& t = Peek();
        return (t.sort == Token::Sort::Name || t.sort == Token::Sort::Sign) && t.text == text;
    }
    bool Accept(std::string_view text) {
        const bool is = Is(text);
        at_ += is ? 1 : 0;
        return is;
    }
    [[noreturn]] void Unexpected(std::string_view needed) const {
        const auto& t = Peek();
        if (t.sort == Token::Sort::Name && Unsupported().contains(t.text)) {
            Fail(t.line, t.text + " is not supported by SPARK3D");
        }
        Fail(t.line, "There is " + (t.sort == Token::Sort::End ? t.text : "\"" + t.text + "\"") + " where " + std::string(needed) + " is needed");
    }
    void Expect(std::string_view text) {
        if (!Accept(text)) {
            Unexpected("\"" + std::string(text) + "\"");
        }
    }
    std::string Name(std::string_view what = "a name") {
        if (Peek().sort != Token::Sort::Name || Unsupported().contains(Peek().text)) {
            Unexpected(what);
        }
        return tokens_[at_++].text;
    }
    void SkipTo(std::string_view word) {
        const int line = Peek().line;
        while (!Accept(word)) {
            if (Peek().sort == Token::Sort::End) {
                Fail(line, "There is no " + std::string(word) + " for this");
            }
            ++at_;
        }
    }

    // ---- What there is in the text
    void FindNames() {
        for (std::size_t i = 1; i + 1 < tokens_.size(); ++i) {
            const auto& t = tokens_[i];
            if (t.sort != Token::Sort::Name) {
                continue;
            }
            const auto sort = t.text == "PROGRAM" ? std::optional(Unit::Sort::Program) : t.text == "FUNCTION_BLOCK" ? std::optional(Unit::Sort::Block)
                              : t.text == "FUNCTION" ? std::optional(Unit::Sort::Function) : std::nullopt;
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

    void Declaration() {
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

    void Types() {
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

    void Enumeration(Type& type) {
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

    const Type& TypeName() {
        const int line = Peek().line;
        if (Accept("ARRAY")) {
            auto made = std::make_unique<Type>();
            Type& type = *code_->unnamed.emplace_back(std::move(made));
            type.kind = Kind::Array;
            Expect("[");
            double count = 1.0;
            do {
                if (Is("*")) {
                    Fail(line, "Lists of any length are not supported by SPARK3D");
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
                Fail(line, "The list is too long. SPARK3D supports a million places");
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

    static const Type* SimpleNamed(const std::string& name) {
        static const std::map<std::string, Kind> names{
            {"BOOL", Kind::Bool}, {"BYTE", Kind::Byte}, {"WORD", Kind::Word}, {"DWORD", Kind::DWord}, {"LWORD", Kind::LWord}, {"SINT", Kind::SInt},
            {"INT", Kind::Int}, {"DINT", Kind::DInt}, {"LINT", Kind::LInt}, {"USINT", Kind::USInt}, {"UINT", Kind::UInt}, {"UDINT", Kind::UDInt},
            {"ULINT", Kind::ULInt}, {"REAL", Kind::Real}, {"LREAL", Kind::LReal}, {"TIME", Kind::Time}, {"LTIME", Kind::Time}, {"DATE", Kind::Date},
            {"LDATE", Kind::Date}, {"TOD", Kind::TimeOfDay}, {"TIME_OF_DAY", Kind::TimeOfDay}, {"LTOD", Kind::TimeOfDay}, {"DT", Kind::DateTime},
            {"DATE_AND_TIME", Kind::DateTime}, {"LDT", Kind::DateTime}, {"CHAR", Kind::String}, {"WCHAR", Kind::String}};
        const auto it = names.find(name);
        return it == names.end() ? nullptr : &Simple(it->second);
    }

    void Header(Unit& unit) {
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

    void Variables(std::vector<Member>& members, Unit* unit) {
        const std::string sort = Name();
        Member as;
        as.role = sort == "VAR_INPUT" ? Member::Role::Input : sort == "VAR_OUTPUT" ? Member::Role::Output : sort == "VAR_IN_OUT" ? Member::Role::InOut
                  : sort == "VAR_TEMP" ? Member::Role::Temporary : Member::Role::Local;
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

    void Variable(std::vector<Member>& members, Member as) {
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
            as.edge = Accept("R_EDGE") ? Member::Edge::Rising : Accept("F_EDGE") ? Member::Edge::Falling : Member::Edge::None;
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

    /// Passes over the first value of a variable, which can only be read once all types are known.
    void SkipValue() {
        int depth = 0;
        while (Peek().sort != Token::Sort::End && (depth > 0 || !Is(";"))) {
            depth += Is("(") || Is("[") ? 1 : Is(")") || Is("]") ? -1 : 0;
            ++at_;
        }
    }

    Address ReadAddress() {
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

    void Configuration() {
        Name();
        while (!Accept("END_CONFIGURATION")) {
            if (Is("VAR_GLOBAL")) {
                Variables(code_->globals.members, nullptr);
            } else if (Accept("RESOURCE")) {
                Name();
                if (Accept("ON")) {
                    Name();
                }
            } else if (Accept("TASK")) {
                ReadTask();
            } else if (Accept("PROGRAM")) {
                instances_.push_back(ReadInstance());
            } else if (!Accept("END_RESOURCE") && !Accept(";")) {
                Unexpected("TASK or PROGRAM");
            }
        }
    }

    void ReadTask() {
        Task task;
        const int line = Peek().line;
        task.name = Name();
        task.interval = 0;
        Expect("(");
        do {
            const std::string what = Name();
            Expect(":=");
            if (what == "INTERVAL") {
                const Node value = Expression();
                task.interval = value.op == Op::Constant && value.type->kind == Kind::Time ? value.value.i : 0;
            } else if (what == "PRIORITY") {
                task.priority = static_cast<int>(WholeConstant());
            } else {
                Fail(line, "The task " + task.name + " starts with a signal. SPARK3D only supports tasks with an interval");
            }
        } while (Accept(","));
        Expect(")");
        Expect(";");
        if (task.interval < 10'000) {
            Fail(line, "The task " + task.name + " needs an interval such as T#20ms");
        }
        code_->tasks.push_back(std::move(task));
    }

    struct Instance {
        std::string name;
        std::string task;
        std::string program;
        int line = 0;
    };

    Instance ReadInstance() {
        Instance out;
        out.line = Peek().line;
        out.name = Name();
        if (Accept("WITH")) {
            out.task = Name();
        }
        Expect(":");
        out.program = Name();
        if (Is("(")) {
            Fail(out.line, "Inputs of a program in the configuration are not supported by SPARK3D");
        }
        Expect(";");
        return out;
    }

    void FinishTasks() {
        auto& tasks = code_->tasks;
        if (instances_.empty()) { // Without a configuration, all programs run every 20 ms.
            for (const auto& [name, unit] : code_->units) {
                if (unit->sort == Unit::Sort::Program) {
                    instances_.push_back({name, {}, name, unit->line});
                }
            }
        }
        if (instances_.empty()) {
            Fail(0, "The file has no PROGRAM");
        }
        for (const auto& instance : instances_) {
            const auto unit = code_->units.find(instance.program);
            if (unit == code_->units.end() || unit->second->sort != Unit::Sort::Program) {
                Fail(instance.line, "There is no program " + instance.program);
            }
            auto task = std::ranges::find(tasks, instance.task, &Task::name);
            if (task == tasks.end()) {
                if (!instance.task.empty()) {
                    Fail(instance.line, "There is no task " + instance.task);
                }
                tasks.emplace_back();
                tasks.back().priority = 1 << 20;
                task = tasks.end() - 1;
            }
            task->instances.emplace_back(instance.name, unit->second.get());
        }
        std::erase_if(tasks, [](const Task& t) { return t.instances.empty(); });
        std::ranges::stable_sort(tasks, {}, &Task::priority);
        code_->used.assign(used_.begin(), used_.end());
    }

    // ---- First values
    void FinishTypes() {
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

    /// Makes the first value of a type.
    void Finish(Type& type) {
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

    void InitialValue(const Type& type, Value& out) {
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

    void ArrayValues(const Type& type, Value& out, std::size_t& at, bool hasBrackets) {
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

    std::int64_t WholeNumber() {
        const Node value = Primary();
        return value.value.i;
    }

    static Node Constant(Node node) {
        if (node.op != Op::Constant) {
            Fail(node.line, "A fixed value is needed here");
        }
        return node;
    }

    std::int64_t WholeConstant() {
        const Node node = Constant(Expression());
        if (IsReal(node.type->kind) || node.type->kind >= Kind::Time) {
            if (node.type->kind != Kind::Enum) {
                Fail(node.line, "A whole number is needed here");
            }
        }
        return node.value.i;
    }

    // ---- Statements
    [[nodiscard]] Node New(Op op, int line) const {
        Node out;
        out.op = op;
        out.line = line;
        out.type = &Simple(Kind::Nothing);
        return out;
    }

    Node Statements() {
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

    /// Whether the next branch of a CASE starts here.
    [[nodiscard]] bool IsLabel() const {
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

    Node Condition() {
        Node out = Expression();
        if (out.type->kind != Kind::Bool) {
            out = Adapt(std::move(out), Simple(Kind::Bool));
        }
        return out;
    }

    Node Statement() {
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
    static const Type& Simple(Kind kind) { return plc::Simple(kind); }

    Node ReadCase(int line) {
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

    std::int64_t Label() {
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

    /// An assignment or a call.
    Node Simple(int line) {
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

    [[nodiscard]] bool IsFixed(const Node& place) const {
        const Node* root = &place;
        while (root->op == Op::Part || root->op == Op::Index) {
            root = &root->kids[0];
        }
        const auto& members = root->op == Op::Global ? code_->globals.members : unit_->type.members;
        return (root->op == Op::Global || root->op == Op::Local) && members[static_cast<std::size_t>(root->number)].isConstant;
    }

    struct Argument {
        std::string name;
        bool isOutput = false;
        Node node;
        int line = 0;
    };

    /// What stands between the brackets of a call. `slots` gives the variable for a name, if it is known.
    std::vector<Argument> Arguments() {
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

    /// Puts the arguments of a call into the node, each with the variable of the unit that it is for.
    void Bind(Node& call, const Unit& unit, std::vector<Argument> arguments) {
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

    Node CallOfBlock(Node place, int line) {
        Node out = New(Op::CallBlock, line);
        const Unit& unit = *place.type->unit;
        out.kids.push_back(std::move(place));
        Bind(out, unit, Arguments());
        return out;
    }

    Node CallOfFunction(const std::string& name, int line) {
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

    // ---- Expressions
    [[nodiscard]] std::optional<Node> FindVariable(const std::string& name) const {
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

    /// A variable, or a part of one.
    Node Place() {
        const int line = Peek().line;
        if (Peek().sort == Token::Sort::Address) {
            Node out = New(Op::Image, line);
            out.address = ReadAddress();
            out.type = &Simple(out.address.size == 'X' ? Kind::Bool : out.address.size == 'B' ? Kind::Byte : out.address.size == 'W' ? Kind::Word
                               : out.address.size == 'D' ? Kind::DWord : Kind::LWord);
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
                Fail(line, "References are not supported by SPARK3D");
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

    Node Literal() {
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
            out.type = &Simple(isDuration ? Kind::Time : isDate ? Kind::Date : isTime ? Kind::TimeOfDay : Kind::DateTime);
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

    Node Primary() {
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

    /// A constant of the program can stand where a fixed value is needed.
    Node Fixed(Node node) {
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

    Node Expression(int level = 0) {
        // From the one that binds least to the one that binds most
        static const std::vector<std::vector<std::pair<std::string_view, Op>>> levels{
            {{"OR", Op::Or}}, {{"XOR", Op::Xor}}, {{"AND", Op::And}, {"&", Op::And}}, {{"=", Op::Equal}, {"<>", Op::NotEqual}},
            {{"<", Op::Less}, {">", Op::Greater}, {"<=", Op::LessEqual}, {">=", Op::GreaterEqual}}, {{"+", Op::Add}, {"-", Op::Subtract}},
            {{"*", Op::Multiply}, {"/", Op::Divide}, {"MOD", Op::Modulo}}};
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

    Node Signed() {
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

    std::shared_ptr<Code> code_ = std::make_shared<Code>();
    std::vector<Token> tokens_;
    std::size_t at_ = 0;
    std::size_t own_ = 0; // Where the text of the user starts
    std::map<std::string, const Type*> alias_;
    std::map<std::string, std::pair<const Type*, std::int64_t>> enumNames_;
    std::vector<Instance> instances_;
    std::set<Address> used_;
    std::vector<const Type*> caseType_;
    const Unit* unit_ = nullptr;
    int inCase_ = 0;
    int loops_ = 0;
    int depth_ = 0;
};

} // namespace

std::shared_ptr<const Code> Compile(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    return Compiler().Run(text);
}

std::optional<Address> ParseAddress(std::string_view text) {
    Address out;
    if (text.empty() || std::string_view("IQM").find(text[0]) == std::string_view::npos) {
        return std::nullopt;
    }
    out.area = text[0];
    text.remove_prefix(1);
    if (!text.empty() && std::string_view("XBWDL").find(text[0]) != std::string_view::npos) {
        out.size = text[0];
        text.remove_prefix(1);
    }
    const auto number = [&text](int& value) {
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        text.remove_prefix(static_cast<std::size_t>(end - text.data()));
        return error == std::errc() && value >= 0;
    };
    if (!number(out.index)) {
        return std::nullopt;
    }
    if (out.size == 'X' && text.starts_with('.')) {
        text.remove_prefix(1);
        if (!number(out.bit) || out.bit > 7) {
            return std::nullopt;
        }
    }
    return text.empty() ? std::optional(out) : std::nullopt;
}

std::string ToText(const Address& address) {
    std::string out = std::string("%") + address.area + address.size + std::to_string(address.index);
    return address.size == 'X' ? out + "." + std::to_string(address.bit) : out;
}

std::vector<Address> UsedAddresses(const Code& code) {
    return code.used;
}

std::int64_t ShortestInterval(const Code& code) {
    return std::ranges::min_element(code.tasks, {}, &Task::interval)->interval;
}

} // namespace spark3d::plc
