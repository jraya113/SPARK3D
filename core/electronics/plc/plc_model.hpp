#pragma once

#include "plc_program.hpp"

#include <map>
#include <optional>
#include <utility>

namespace spark3d::plc {

enum class Kind : std::uint8_t {
    Bool, Byte, Word, DWord, LWord,
    SInt, Int, DInt, LInt, USInt, UInt, UDInt, ULInt,
    AnyInt, // A number without a type, which takes the one of its surroundings
    Real, LReal,
    AnyReal,
    Time, Date, TimeOfDay, DateTime, // In nanoseconds
    String, Enum, Array, Struct, Block, Nothing,
};

[[nodiscard]] constexpr bool IsBits(Kind k) { return k >= Kind::Byte && k <= Kind::LWord; }
[[nodiscard]] constexpr bool IsInteger(Kind k) { return k >= Kind::SInt && k <= Kind::AnyInt; }
[[nodiscard]] constexpr bool IsReal(Kind k) { return k >= Kind::Real && k <= Kind::AnyReal; }
[[nodiscard]] constexpr bool IsNumber(Kind k) { return IsInteger(k) || IsReal(k); }
[[nodiscard]] constexpr bool IsClock(Kind k) { return k >= Kind::Time && k <= Kind::DateTime; }
[[nodiscard]] constexpr bool IsUnsigned(Kind k) { return IsBits(k) || (k >= Kind::USInt && k <= Kind::ULInt); }
[[nodiscard]] int BitsOf(Kind k);

struct Value {
    std::int64_t i = 0; // Also of times and enumerations. ULINT and LWORD use all 64 bits
    double r = 0.0;         // Of an input that waits for a change: its level
    std::string s;
    std::vector<Value> parts;  // Of an array, a structure or a block
    Value* target = nullptr;   // Of a parameter that stands for a variable of the caller
};

struct Type;

struct Member {
    enum class Role { Local, Input, Output, InOut, Temporary };
    enum class Edge { None, Rising, Falling };
    std::string name;
    const Type* type = nullptr;
    Role role = Role::Local;
    Edge edge = Edge::None; // An input that is only on when it changes
    bool isConstant = false;
    bool isRetained = false;
    std::optional<Address> address;
    std::size_t initial = 0; // Where its first value is in the text, or 0
    int line = 0;
};

struct Unit;

struct Type {
    Kind kind = Kind::Nothing;
    std::string name;
    std::vector<std::pair<std::int64_t, std::int64_t>> bounds; // Of an array
    const Type* element = nullptr;
    std::vector<Member> members;                               // Of a structure
    std::vector<std::pair<std::string, std::int64_t>> names;   // Of an enumeration
    std::optional<std::pair<std::int64_t, std::int64_t>> range;
    std::size_t length = 254; // Of a string
    const Unit* unit = nullptr; // Of a block
    std::size_t initial = 0;    // Where the first value for all of its variables is in the text
    Value first;                // The first value of a variable
    enum class State { New, Working, Ready } state = State::New;
};

enum class Op : std::uint8_t {
    // Places
    Local, Global, Part, Index, Bit, Image,
    // Values
    Constant, Convert, Negate, Not, Add, Subtract, Multiply, Divide, Modulo, Power, And, Or, Xor,
    Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual, Standard, Call, Guard,
    // Statements
    List, Assign, CallBlock, If, Case, For, While, Repeat, Exit, Continue, Return, Discard,
};

class Runner;

struct Node {
    enum class Pass : std::uint8_t { In, Out, InOut };

    Op op = Op::List;
    const Type* type = nullptr;
    int line = 0;
    std::int64_t number = 0; // The slot of a variable, a bit, or how many parts
    Value value;             // Of a constant
    Address address;
    std::vector<Node> kids;
    std::vector<std::pair<int, Pass>> passes; // Of a call: the slot for each of its arguments
    const Unit* unit = nullptr;
    Value (*standard)(Runner&, const Node&, std::vector<Value>&) = nullptr;
    std::vector<std::vector<std::pair<std::int64_t, std::int64_t>>> labels; // Of the branches of a CASE
};

/// A program, a function block or a function.
struct Unit {
    enum class Sort { Program, Block, Function };
    std::string name;
    Sort sort = Sort::Program;
    Type type; // Its variables are the members. A function returns the first one.
    int line = 0;
    std::size_t body = 0; // Where it starts in the text
    std::map<std::string, std::string> externals;
    Node code;
};

struct Task {
    std::string name;
    std::int64_t interval = 20'000'000;
    int priority = 0;
    std::vector<std::pair<std::string, const Unit*>> instances;
};

struct Code {
    std::map<std::string, std::unique_ptr<Type>> types;
    std::vector<std::unique_ptr<Type>> unnamed;
    std::map<std::string, std::unique_ptr<Unit>> units;
    Type globals;
    std::vector<Task> tasks;
    std::vector<Address> used;
};

[[nodiscard]] const Type& Simple(Kind kind);
[[noreturn]] void Fail(int line, const std::string& message);

/// A number as a variable of that kind keeps it.
[[nodiscard]] std::int64_t Wrap(Kind kind, std::int64_t value);
/// The nearest whole number.
[[nodiscard]] std::int64_t Whole(double value);
/// Turns a value into one of another type.
[[nodiscard]] Value ConvertValue(const Value& value, const Type& from, const Type& to, int line);

/// Runs the code of a unit.
class Runner {
public:
    explicit Runner(Value& globals) : globals_(globals) {}

    /// `self` holds the variables of the unit.
    void Execute(const Unit& unit, Value& self);
    [[nodiscard]] Value Evaluate(const Node& node);

    void SetTime(std::int64_t now) {
        now_ = now;
        steps_ = 0;
    }
    [[nodiscard]] std::int64_t Now() const { return now_; }
    std::map<Address, std::int64_t> image;

private:
    enum class Flow { Next, Exit, Continue, Return };
    Flow Do(const Node& node);
    Value& Place(const Node& node);
    void Store(const Node& place, Value value);
    void Count(int line);
    [[nodiscard]] Value Call(const Node& node);
    void CallBlock(const Node& node);
    void GiveBack(const Node& node, std::size_t first, Value& frame);
    [[nodiscard]] Value Calculate(const Node& node);

    Value& globals_;
    Value* self_ = nullptr;
    std::int64_t now_ = 0;
    int steps_ = 0;
    int depth_ = 0;
};

/// The standard functions, such as MAX. Gives nothing when there is none of that name. `names`
/// holds the names of the arguments, or nothing for those without one.
[[nodiscard]] std::optional<Node> StandardFunction(const std::string& name, std::vector<Node>& arguments, const std::vector<std::string>& names, int line);
/// Makes a node give a value of that type, if this needs no function such as REAL_TO_INT.
[[nodiscard]] Node Adapt(Node node, const Type& to);
[[nodiscard]] Node Binary(Op op, Node a, Node b, int line);
[[nodiscard]] Node Unary(Op op, Node a, int line);

/// The standard blocks, such as TON, in Structured Text.
[[nodiscard]] std::string StandardBlocks();

} // namespace spark3d::plc
