#pragma once

#include "plc_model.hpp"
#include "text_parsing.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Private to the PLC interpreter: reads the text of a program and makes the steps that it runs.
namespace spark3d::plc::compiling {

struct Token {
    enum class Sort { End,
                      Name,
                      Number,
                      Text,
                      Literal,
                      Address,
                      Sign };
    Sort sort = Sort::End;
    std::string text; // Names are in capital letters.
    int line = 0;
};

/// Cuts a text into its words, numbers and signs.
class Lexer {
public:
    Lexer(std::string_view text, std::vector<Token>& out) : text_(text), out_(out) {}

    void Run();

private:
    [[nodiscard]] char Peek(std::size_t ahead = 0) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }
    void Add(Token::Sort sort, std::string text) { out_.push_back({sort, std::move(text), line_}); }

    std::string Take(const auto& isPart);

    /// Passes over spaces and comments. Returns false at the end.
    bool Skip();

    void Comment(std::string_view open, std::string_view close);

    void Word();

    void Number();

    void String(char quote);

    void Sign();

    std::string_view text_;
    std::vector<Token>& out_;
    std::size_t at_ = 0;
    int line_ = 1;
};

/// Reads "1d2h3m4s5.5ms" in nanoseconds.
std::optional<std::int64_t> ReadDuration(std::string text);

/// Reads "2026-01-31", "12:30:00.5" or both with a "-" between them, in nanoseconds.
std::optional<std::int64_t> ReadClock(std::string_view text, bool hasDate, bool hasTime);

const std::set<std::string>& Unsupported();

class Compiler {
public:
    std::shared_ptr<const Code> Run(std::string_view text);

private:
    // ---- Tokens
    [[nodiscard]] const Token& Peek(std::size_t ahead = 0) const { return tokens_[std::min(at_ + ahead, tokens_.size() - 1)]; }
    [[nodiscard]] bool Is(std::string_view text) const;
    bool Accept(std::string_view text);
    [[noreturn]] void Unexpected(std::string_view needed) const;
    void Expect(std::string_view text);
    std::string Name(std::string_view what = "a name");
    void SkipTo(std::string_view word);

    // ---- What there is in the text
    void FindNames();

    void Declaration();

    void Types();

    void Enumeration(Type& type);

    const Type& TypeName();

    static const Type* SimpleNamed(const std::string& name);

    void Header(Unit& unit);

    void Variables(std::vector<Member>& members, Unit* unit);

    void Variable(std::vector<Member>& members, Member as);

    /// Passes over the first value of a variable, which can only be read once all types are known.
    void SkipValue();

    Address ReadAddress();

    void Configuration();

    void ReadTask();

    struct Instance {
        std::string name;
        std::string task;
        std::string program;
        int line = 0;
    };

    Instance ReadInstance();

    void FinishTasks();

    // ---- First values
    void FinishTypes();

    /// Makes the first value of a type.
    void Finish(Type& type);

    void InitialValue(const Type& type, Value& out);

    void ArrayValues(const Type& type, Value& out, std::size_t& at, bool hasBrackets);

    std::int64_t WholeNumber();

    static Node Constant(Node node);

    std::int64_t WholeConstant();

    // ---- Statements
    [[nodiscard]] Node New(Op op, int line) const;

    Node Statements();

    /// Whether the next branch of a CASE starts here.
    [[nodiscard]] bool IsLabel() const;

    Node Condition();

    Node Statement();
    static const Type& Simple(Kind kind) { return plc::Simple(kind); }

    Node ReadCase(int line);

    std::int64_t Label();

    /// An assignment or a call.
    Node Simple(int line);

    [[nodiscard]] bool IsFixed(const Node& place) const;

    struct Argument {
        std::string name;
        bool isOutput = false;
        Node node;
        int line = 0;
    };

    /// What stands between the brackets of a call. `slots` gives the variable for a name, if it is known.
    std::vector<Argument> Arguments();

    /// Puts the arguments of a call into the node, each with the variable of the unit that it is for.
    void Bind(Node& call, const Unit& unit, std::vector<Argument> arguments);

    Node CallOfBlock(Node place, int line);

    Node CallOfFunction(const std::string& name, int line);

    // ---- Expressions
    [[nodiscard]] std::optional<Node> FindVariable(const std::string& name) const;

    /// A variable, or a part of one.
    Node Place();

    Node Literal();

    Node Primary();

    /// A constant of the program can stand where a fixed value is needed.
    Node Fixed(Node node);

    Node Expression(int level = 0);

    Node Signed();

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

} // namespace spark3d::plc::compiling
