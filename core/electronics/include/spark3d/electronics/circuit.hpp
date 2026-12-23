#pragma once

#include "spark3d/electronics/device.hpp"

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

/// A voltage that is applied to a connection from outside the board.
struct Supply {
    std::string net;
    double volts = 0.0;
};

/// The program of a microcontroller on the board. Its whole text is kept, so a document does not
/// depend on a file on one computer.
struct Firmware {
    std::string reference; // The component that runs it, such as "U1"
    std::string name;      // Of the file it came from, without the folder
    std::string hex;       // In the Intel HEX format, which Arduino and other compilers write. Of a logic controller or a Raspberry Pi its text
    double hertz = 0.0;    // Clock of the chip
};

/// How a switch or a potentiometer is moved during the simulation.
struct Operation {
    std::string reference;
    /// Of a switch: 1 when it is pressed or switched, 0 when not. Of a potentiometer: the part of
    /// its way, from 0 to 1.
    double position = 1.0;
    double from = 0.0; // Seconds. With `until` above it, a switch is only pressed between the two
    double until = 0.0;

    [[nodiscard]] bool IsTimed() const { return until > from; }
};

/// A component that can be moved.
struct Operable {
    enum class Kind { Switch, Potentiometer };
    std::string reference;
    std::string description; // Such as "SW_Push"
    Kind kind = Kind::Switch;
    double position = 0.0; // As it is drawn in the circuit
};
[[nodiscard]] std::vector<Operable> FindOperable(const Device& device);

/// How a device is connected and for how long it is simulated.
struct CircuitSetup {
    std::string ground; // The connection that all voltages are measured from
    std::vector<Supply> supplies;
    double seconds = 0.01;
    std::vector<Firmware> firmware{};
    std::vector<Operation> operations{}; // Parts that are not here stay as they are drawn
};

/// A component that can run a program in the simulation.
struct Programmable {
    std::string reference;
    std::string chip;   // Such as "atmega328p"
    double hertz = 0.0; // From the crystal on the board, or the usual clock
};
[[nodiscard]] std::vector<Programmable> FindProgrammable(const Device& device);

/// The bytes of a program in the Intel HEX format, from address 0. Gaps are filled with 0xFF.
[[nodiscard]] kernel::Result<std::vector<unsigned char>> ReadIntelHex(std::string_view text);

/// Checks the content of a program file for a chip and gives it in the Intel HEX format. The file
/// can be in that format already, or in the ELF or UF2 format that compilers make. The program of a
/// logic controller is Structured Text, that of a Raspberry Pi is Python, and both stay as they are.
[[nodiscard]] kernel::Result<std::string> ReadProgramFile(std::string_view content, std::string_view chip);
/// The same for a file. An ESP32 needs more than its program, and compilers put the rest into files beside it.
[[nodiscard]] kernel::Result<std::string> OpenProgramFile(const std::filesystem::path& file, std::string_view chip);

/// What runs the program of a chip.
enum class ChipSimulator {
    BuiltIn, // Comes with SPARK3D: for AVR chips, the ESP32 and logic controllers
    Renode,  // A separate program: for most ARM and RISC-V chips
    Node,    // Node.js, another one: for the chip of the Raspberry Pi Pico
    Python,  // And another one. It really runs the program of a Raspberry Pi on this computer
};
[[nodiscard]] ChipSimulator SimulatorOf(std::string_view chip);
/// Whether this is a programmable logic controller and not a chip.
[[nodiscard]] bool IsLogicController(std::string_view chip);
/// Whether the program of a chip sets the clock itself.
[[nodiscard]] bool SetsOwnClock(std::string_view chip);
/// The highest clock of a chip.
[[nodiscard]] double MostHertz(std::string_view chip);

/// Finds Renode, a separate program: in `chosen`, a folder or the program itself, then where it is
/// usually installed, then in PATH. Empty when it is nowhere.
[[nodiscard]] std::filesystem::path FindRenode(const std::filesystem::path& chosen = {});
/// Whether Renode is in this folder or in a folder inside it.
[[nodiscard]] bool HasRenode(const std::filesystem::path& folder);

/// The same for Node.js.
[[nodiscard]] std::filesystem::path FindNode(const std::filesystem::path& chosen = {});
[[nodiscard]] bool HasNode(const std::filesystem::path& folder);

/// The same for Python.
[[nodiscard]] std::filesystem::path FindPython(const std::filesystem::path& chosen = {});
[[nodiscard]] bool HasPython(const std::filesystem::path& folder);

/// Proposes the ground and the supplies from the names of the connections, such as GND and +5V.
/// Connections that a voltage regulator on the board feeds are left alone.
[[nodiscard]] CircuitSetup SuggestSetup(const Device& device);

/// The text that a document keeps for the setup.
[[nodiscard]] std::string Serialize(const CircuitSetup& setup);
[[nodiscard]] kernel::Result<CircuitSetup> ParseCircuitSetup(std::string_view text);

/// Reads a component value such as "4k7", "0.1 Ohm", "100nF/50V" or "2,2 µH" in base units.
[[nodiscard]] std::optional<double> ParseQuantity(std::string_view text);

/// A component that has a model in the simulation.
struct CircuitPart {
    enum class Limit { None, Power, Current, Voltage };
    /// What becomes of the voltage times the current of the part.
    enum class Power {
        Heat,
        Stored,    // Given back later, as by a capacitor
        Work,      // Mostly movement, as in a motor
        Partial,   // Only one path through a component that has more, so its heat is not known from this alone
        Delivered, // Made by a supply
    };
    /// What can be seen or heard of the part.
    enum class Shows { Nothing, Lamp, Led, Speed, Angle, Tone, Buzz, Contact, Terminal };

    std::string reference;
    std::string description; // Such as "Resistor 10k"
    std::string plus;        // The voltage across the part is between these two nodes
    std::string minus;
    double resistance = 0.0;  // Above zero: the current follows from the voltage
    std::string current;      // Otherwise the name of the simulated current, or nothing
    double currentSign = 1.0; // Makes a current from plus to minus positive
    Power power = Power::Heat;
    Limit limitOf = Limit::None;
    double limit = 0.0; // What the part can stand, in W, A or V
    Shows shows = Shows::Nothing;
    std::string shown{}; // The simulated value for it, or nothing when the voltage and current are enough
    double rated = 0.0;  // Power of a lamp in W, or the speed of a motor in turns per minute if it is known
    std::string group{}; // Of the parts with the same group, only the one with the most current is reported
};

/// A microcontroller in the circuit, whose program runs beside the circuit simulator.
struct Controller {
    struct Pin {
        char port = 'A'; // Or a digit, for chips that number their ports
        int bit = -1;     // -1: an input for analog values only
        int channel = -1; // Of the analog converter, or -1
        std::string node;
        std::string high; // Sources that hold how well the pin conducts to the supply and to ground
        std::string low;
        std::string address{}; // Of a logic controller: the place in its memory, such as "QX0.0"
    };

    std::string reference;
    std::string chip;
    double hertz = 0.0;
    std::vector<unsigned char> program;
    std::string hex;       // The program instead, when another program runs it: see SimulatorOf
    std::string name{};    // Of the file with the program of a Raspberry Pi
    unsigned revision = 0; // What a Raspberry Pi tells programs about its model
    double interval = 0.0; // Then the time between two exchanges with that, in seconds
    std::string supply;    // Nodes
    std::string ground;
    std::string analogReference; // Or nothing
    std::string enable;          // Low holds the chip at its start. Or nothing
    std::vector<Pin> pins;
};

/// A display of digits that are made of segments.
struct DigitDisplay {
    std::string reference;
    std::vector<std::vector<std::string>> currents; // For each digit those of the segments A to G and the point. Or nothing
};

/// A display that a program writes to. The signals between the two pass directly and not through
/// the circuit simulator, which would need very short steps for them.
struct ProgramDisplay {
    enum class Kind { Text, Pixels };
    struct Pin {
        char port = 0; // 0: not connected to the microcontroller
        int bit = 0;
    };
    std::string reference;
    std::string controller; // The reference of the microcontroller
    Kind kind = Kind::Text;
    int columns = 16;
    int rows = 2;
    int address = -1; // On the I2C bus, or -1 with single wires
    bool isSh1106 = false;
    std::vector<Pin> pins; // RS, R/W, E and D0 to D7
    std::string supply;    // Nodes
    std::string ground;
};

/// A converter of analog values, such as an MCP3008, that a program reads. The two talk directly.
struct ProgramConverter {
    std::string reference;
    std::string controller; // The reference of the Raspberry Pi
    int select = 0;         // The pin of that which chooses the converter
    int bits = 10;
    std::vector<std::string> inputs; // Nodes
    std::string analogReference;
    std::string ground;
};

struct LeftOut {
    std::string reference;
    std::string reason;
};

/// A device in the language of the circuit simulator.
struct Circuit {
    std::vector<std::string> netlist;
    std::map<std::string, std::string> nodeOfNet;
    std::vector<CircuitPart> parts;
    std::vector<Controller> controllers;
    std::vector<DigitDisplay> digits;
    std::vector<ProgramDisplay> displays;
    std::vector<ProgramConverter> converters;
    std::vector<LeftOut> leftOut;         // Components that take no part in the simulation
    std::vector<std::string> assumptions; // What the board does not say
};

[[nodiscard]] kernel::Result<Circuit> BuildCircuit(const Device& device, const CircuitSetup& setup);

/// What happened in one component.
struct PartResult {
    std::string reference;
    std::string description;
    double peakVoltage = 0.0; // Largest magnitudes
    double peakCurrent = 0.0;
    double averageCurrent = 0.0; // Of the magnitude
    CircuitPart::Power power = CircuitPart::Power::Heat;
    double averageProduct = 0.0;        // Of the voltage and the current, in W. `power` says what it is
    std::optional<double> averagePower; // Heat, or for a supply the power it delivers. Of a whole display
    CircuitPart::Limit limitOf = CircuitPart::Limit::None;
    double limit = 0.0;
    bool overLimit = false;
    std::string state; // What can be seen or heard, such as "Lit 50 % of the time". Or nothing
};

/// What a display showed during the simulation.
struct Screen {
    enum class Kind { Text, Pixels, Digits };
    struct Frame {
        double seconds = 0.0; // Since when
        /// Text: the lines, each with its end. Pixels: "1" for a lit one and "0", line by line.
        /// Digits: two hexadecimal figures for each, bit 0 is segment A and bit 7 the point.
        std::string content;
    };
    std::string reference;
    Kind kind = Kind::Text;
    int columns = 0;
    int rows = 0;
    std::vector<Frame> frames;
};
/// The digits of a frame as text, with "?" for a pattern that is no figure.
[[nodiscard]] std::string DigitText(std::string_view content);

struct CircuitResult {
    std::vector<double> seconds;
    std::map<std::string, std::vector<double>> volts; // By connection
    std::vector<PartResult> parts;
    std::map<std::string, std::string> serial; // What each program sent through its serial port
    std::vector<Screen> screens;
    std::vector<std::string> notes;            // Such as a program that has ended
};

/// Where the user says that the programs are. Without it, the usual places are searched.
struct SimulatorPlaces {
    std::filesystem::path renode; // See FindRenode
    std::filesystem::path node;   // See FindNode
    std::filesystem::path python{}; // See FindPython
    /// Whether the user allows the Python programs in the circuit. They can do on this computer
    /// what any other program can, and a document from somebody else may hold them.
    bool allowsPrograms = false;
};

/// Runs a circuit in SPARK3D's own simulation program, a separate process that contains ngspice.
/// `places` says where the user has the other programs that some chips need, see SimulatorOf.
[[nodiscard]] kernel::Result<CircuitResult> RunCircuit(
    const std::filesystem::path& program,
    const Circuit& circuit,
    std::chrono::milliseconds timeLimit = std::chrono::minutes(2),
    const SimulatorPlaces& places = {});

} // namespace spark3d::electronics
