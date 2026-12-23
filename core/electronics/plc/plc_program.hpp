#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

/// Runs programs of programmable logic controllers in Structured Text, the text form of the
/// languages of IEC 61131-3. The OpenPLC Editor writes ladder diagrams and function blocks in it
/// too, as "program.st". A program runs as fast as it can and reads the time from its caller, so it
/// can stay in step with a simulation.
namespace spark3d::plc {

struct Code; // What the compiler makes of a program

/// A mistake in a program, with its line, or something that this does not support.
class ProgramError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// A place in the memory for inputs and outputs, such as %QX0.3. As in OpenPLC, places of a
/// different size are different places: %QW0 does not contain %QX0.0.
struct Address {
    char area = 'I'; // I for inputs, Q for outputs, M for memory
    char size = 'X'; // X for a bit, B, W, D and L for 8 to 64 bits
    int index = 0;
    int bit = 0; // Only of X

    auto operator<=>(const Address&) const = default;
};

/// Reads a place such as "QX0.3", without the percent sign. Nothing when it is none.
[[nodiscard]] std::optional<Address> ParseAddress(std::string_view text);
/// The way a program writes it, such as "%QX0.3".
[[nodiscard]] std::string ToText(const Address& address);

/// Reads the text of a program. Throws ProgramError.
[[nodiscard]] std::shared_ptr<const Code> Compile(std::string_view text);

/// The places that a program uses, each once.
[[nodiscard]] std::vector<Address> UsedAddresses(const Code& code);

/// How often the task that runs most often starts, in nanoseconds.
[[nodiscard]] std::int64_t ShortestInterval(const Code& code);

/// A controller that runs a program.
class Machine {
public:
    explicit Machine(std::shared_ptr<const Code> code);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;

    /// Starts again. Only variables that are marked with RETAIN keep their values.
    void Restart();

    void Set(const Address& address, std::int64_t value);
    [[nodiscard]] std::int64_t Get(const Address& address) const;

    /// When the next task starts, in nanoseconds since the start.
    [[nodiscard]] std::int64_t Next() const;
    /// Runs the tasks that start at that time. Throws ProgramError when the program fails.
    void Run();

    /// The value of a variable for tests, such as "MAIN.COUNTER", as a number.
    [[nodiscard]] double Look(std::string_view path) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace spark3d::plc
