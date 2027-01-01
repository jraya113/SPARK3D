#include "plc_program.hpp"

#include "spark3d/electronics/circuit.hpp"
#include "spark3d/electronics/plc_device.hpp"
#include "spark3d/electronics/plc_examples.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::electronics;
namespace plc = spark3d::plc;

/// A program with these variables and instructions, which runs every 10 ms.
std::string Program(const std::string& variables, const std::string& code, const std::string& before = {}) {
    return before + "PROGRAM Main\nVAR\n" + variables + "\nEND_VAR\n" + code +
           "\nEND_PROGRAM\nCONFIGURATION Config\nRESOURCE Res ON PLC\nTASK Fast(INTERVAL := T#10ms, PRIORITY := 1);\n"
           "PROGRAM Run WITH Fast : Main;\nEND_RESOURCE\nEND_CONFIGURATION\n";
}

/// The value of `variable` after some runs.
double After(const std::string& program, const std::string& variable, int runs = 1) {
    plc::Machine machine(plc::Compile(program));
    for (int i = 0; i < runs; ++i) {
        machine.Run();
    }
    return machine.Look("Run." + variable);
}

std::string ErrorOf(const std::string& program) {
    try {
        static_cast<void>(plc::Compile(program));
    } catch (const plc::ProgramError& e) {
        return e.what();
    }
    return {};
}

TEST(PlcProgramTest, CalculatesLikeTheStandardSays) {
    const auto value = [](const std::string& type, const std::string& expression) {
        return After(Program("x : " + type + "; i : INT := 7; r : REAL := 2.5; s : STRING := 'it''s';", "x := " + expression + ";"), "x");
    };
    EXPECT_DOUBLE_EQ(value("INT", "2 + 3 * 4"), 14.0);
    EXPECT_DOUBLE_EQ(value("INT", "-i / 2"), -3.0);
    EXPECT_DOUBLE_EQ(value("INT", "i MOD 4"), 3.0);
    EXPECT_DOUBLE_EQ(value("INT", "16#FF"), 255.0);
    EXPECT_DOUBLE_EQ(value("LREAL", "r ** 2"), 6.25);
    EXPECT_DOUBLE_EQ(value("INT", "REAL_TO_INT(r)"), 3.0);
    EXPECT_DOUBLE_EQ(value("BOOL", "i > 5 AND NOT (r = 0.0)"), 1.0);
    EXPECT_DOUBLE_EQ(value("INT", "LEN(s)"), 4.0);
    EXPECT_DOUBLE_EQ(value("INT", "LIMIT(0, i, 5)"), 5.0);
    EXPECT_DOUBLE_EQ(value("INT", "SEL(TRUE, 1, 2)"), 2.0);
}

TEST(PlcProgramTest, ControlsTheFlow) {
    const std::string sum = Program("i, total : INT; list : ARRAY[1..5] OF INT := [1, 2, 3, 4, 5];",
                                    "total := 0; FOR i := 1 TO 5 DO IF list[i] = 4 THEN EXIT; END_IF; total := total + list[i]; END_FOR;");
    EXPECT_DOUBLE_EQ(After(sum, "total"), 6.0);
    const std::string choice = Program("n : INT; x : INT;", "CASE n OF 0: x := 10; 1..3: x := 20; ELSE x := 30; END_CASE; n := n + 1;");
    EXPECT_DOUBLE_EQ(After(choice, "x", 1), 10.0);
    EXPECT_DOUBLE_EQ(After(choice, "x", 3), 20.0);
    EXPECT_DOUBLE_EQ(After(choice, "x", 5), 30.0);
}

TEST(PlcProgramTest, TimersAndCountersKeepTheirState) {
    const std::string timer = Program("t : TON; on : BOOL;", "t(IN := TRUE, PT := T#50ms); on := t.Q;");
    EXPECT_DOUBLE_EQ(After(timer, "on", 5), 0.0);
    EXPECT_DOUBLE_EQ(After(timer, "on", 6), 1.0);
    const std::string counter = Program("c : CTU; clock : BOOL; n : INT;", "clock := NOT clock; c(CU := clock, PV := 3); n := c.CV;");
    EXPECT_DOUBLE_EQ(After(counter, "n", 6), 3.0);
}

TEST(PlcProgramTest, OwnBlocksAndFunctionsWork) {
    const std::string before = "FUNCTION Twice : INT VAR_INPUT v : INT; END_VAR Twice := 2 * v; END_FUNCTION\n"
                               "FUNCTION_BLOCK Adder VAR_INPUT by : INT; END_VAR VAR_OUTPUT total : INT; END_VAR total := total + by; END_FUNCTION_BLOCK\n";
    EXPECT_DOUBLE_EQ(After(Program("a : Adder; x : INT;", "a(by := Twice(3)); x := a.total;", before), "x", 3), 18.0);
}

TEST(PlcProgramTest, PlacesOfInputsAndOutputs) {
    // OpenPLC writes AT on both sides of the type.
    const auto code = plc::Compile(Program("a AT %IX0.3 : BOOL; b : BOOL AT %QX1.0; level AT %IW2 : UINT;", "b := a; %QW0 := level;"));
    std::vector<std::string> used;
    for (const auto& address : plc::UsedAddresses(*code)) {
        used.push_back(plc::ToText(address));
    }
    std::ranges::sort(used);
    EXPECT_EQ(used, (std::vector<std::string>{"%IW2", "%IX0.3", "%QW0", "%QX1.0"}));
    EXPECT_EQ(plc::ShortestInterval(*code), 10'000'000);
    plc::Machine machine(code);
    machine.Set(*plc::ParseAddress("IX0.3"), 1);
    machine.Set(*plc::ParseAddress("IW2"), 40000);
    machine.Run();
    EXPECT_EQ(machine.Get(*plc::ParseAddress("QX1.0")), 1);
    EXPECT_EQ(static_cast<std::uint16_t>(machine.Get(*plc::ParseAddress("QW0"))), 40000);
    EXPECT_EQ(machine.Next(), 10'000'000);
    for (const char* text : {"", "Q", "X0.0", "QX0.8", "QX0.", "QW1.2", "IX-1.0", "QX0.0 "}) {
        EXPECT_FALSE(plc::ParseAddress(text)) << text;
    }
}

TEST(PlcProgramTest, MistakesAreNamedWithTheirLine) {
    EXPECT_NE(ErrorOf(Program("x : INT;", "y := 1;")).find("Line 5: The variable Y"), std::string::npos);
    EXPECT_NE(ErrorOf(Program("x : INT;", "x := TRUE;")).find("Line 5"), std::string::npos);
    for (const char* text : {"", "hello", "PROGRAM", "PROGRAM Main x := 1; END_PROGRAM", ":100000000C94", "PROGRAM Main VAR x : INT; END_VAR IF x THEN"}) {
        EXPECT_FALSE(ErrorOf(text).empty()) << text;
    }
    // A program that runs forever is stopped, and so is a division by zero.
    for (const char* code : {"WHILE TRUE DO x := x; END_WHILE;", "x := 1 / x;"}) {
        plc::Machine machine(plc::Compile(Program("x : INT;", code)));
        EXPECT_THROW(machine.Run(), plc::ProgramError) << code;
    }
}

TEST(PlcProgramTest, OnlyRetainedVariablesSurviveARestart) {
    plc::Machine machine(plc::Compile(Program("a : INT;\nEND_VAR\nVAR RETAIN\nb : INT;", "a := a + 1; b := b + 1;")));
    machine.Run();
    machine.Run();
    machine.Restart();
    machine.Run();
    EXPECT_DOUBLE_EQ(machine.Look("Run.a"), 1.0);
    EXPECT_DOUBLE_EQ(machine.Look("Run.b"), 3.0);
}

Component Two(std::string reference, std::string value, std::string a, std::string b) {
    return {std::move(reference), std::move(value), {}, {}, false, false, {{"1", "", std::move(a), {}}, {"2", "", std::move(b), {}}}};
}

Component Plc(const std::vector<std::pair<std::string, std::string>>& pins) {
    Component c;
    c.reference = "PLC1";
    c.value = "OpenPLC";
    c.pins = {{"1", "L+", "24V", {}}, {"2", "M", "GND", {}}};
    for (const auto& [name, net] : pins) {
        c.pins.push_back({std::to_string(c.pins.size() + 1), name, net, {}});
    }
    return c;
}

Device Board(std::vector<Component> components) {
    Device d;
    d.components = std::move(components);
    return d;
}

TEST(PlcTest, ControllerIsRecognizedByItsNameAndTerminals) {
    const auto found = FindProgrammable(Board({Plc({{"I0.0", "A"}}), Two("J1", "PLC", "24V", "GND")}));
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].reference, "PLC1");
    EXPECT_TRUE(IsLogicController(found[0].chip));
    EXPECT_TRUE(SetsOwnClock(found[0].chip));
    EXPECT_FALSE(ReadProgramFile("PROGRAM Main", found[0].chip));
    EXPECT_TRUE(ReadProgramFile(Program("x : INT;", "x := 1;"), found[0].chip));
    EXPECT_DOUBLE_EQ(SuggestSetup(Board({Plc({{"I0.0", "A"}})})).seconds, 5.0);
}

TEST(PlcTest, TerminalsThatAreMissingAreNamed) {
    const auto circuit = BuildCircuit(Board({Plc({{"DI0", "A"}}), Two("R1", "1k", "A", "24V")}),
                                      {"GND", {{"24V", 24.0}}, 1.0, {{"PLC1", "a.st", Program("a AT %IX0.0 : BOOL; q AT %QX2.1 : BOOL;", "q := a;"), 8e6}}});
    ASSERT_TRUE(circuit) << circuit.error;
    ASSERT_EQ(circuit.value.controllers.size(), 1u);
    EXPECT_EQ(circuit.value.controllers[0].pins.size(), 1u);
    ASSERT_EQ(circuit.value.assumptions.size(), 1u);
    EXPECT_NE(circuit.value.assumptions[0].find("no terminal for %QX2.1,"), std::string::npos);
}

TEST(PlcTest, MadeControllerHasAShapeAndItsTerminals) {
    const auto made = MakePlc({10, 4, 1, 2});
    ASSERT_TRUE(made) << made.error;
    ASSERT_EQ(made.value.parts.size(), 3u);
    for (const auto& part : made.value.parts) {
        const auto box = spark3d::kernel::KernelAdapter::ComputeBoundingBox(part.shape);
        ASSERT_TRUE(box) << part.name;
        EXPECT_NEAR(box.value.max.x + box.value.min.x, 0.0, 0.01) << part.name;
    }
    const auto& device = made.value.device;
    ASSERT_EQ(device.Connectors().size(), 2u);
    EXPECT_EQ(device.Connectors()[0]->pins.size(), 13u);
    EXPECT_EQ(device.Connectors()[1]->pins.size(), 7u);
    EXPECT_EQ(device.Connectors()[0]->pins[11].name, "I1.1");
    EXPECT_EQ(FindProgrammable(device).size(), 1u);
    const auto setup = SuggestSetup(device);
    EXPECT_EQ(setup.ground, "GND");
    ASSERT_EQ(setup.supplies.size(), 1u);
    EXPECT_DOUBLE_EQ(setup.supplies[0].volts, 24.0);
    EXPECT_FALSE(MakePlc({0, 0, 0, 0}));
    EXPECT_FALSE(MakePlc({65, 0, 0, 0}));
}

TEST(PlcTest, ExamplesRunOnTheUsualController) {
    const auto made = MakePlc({});
    ASSERT_TRUE(made) << made.error;
    const auto terminals = PlcTerminalsOf(made.value.device, FindProgrammable(made.value.device).front().reference);
    ASSERT_EQ(terminals.size(), 16u);
    EXPECT_EQ(terminals.front().place, "%IX0.0");
    ASSERT_GE(PlcExamples().size(), 5u);
    for (const auto& example : PlcExamples()) {
        EXPECT_EQ(FindPlcMistake(example.program).text, "") << example.name;
        EXPECT_TRUE(MissingPlcPlaces(example.program, terminals).empty()) << example.name;
        plc::Machine machine(plc::Compile(example.program));
        for (int i = 0; i < 1000; ++i) {
            machine.Run();
        }
    }
}

TEST(PlcTest, ExamplesDoWhatTheySay) {
    const auto place = [](const char* text) { return *plc::ParseAddress(text); };
    const auto machineOf = [](std::string_view name) {
        return std::make_unique<plc::Machine>(plc::Compile(std::ranges::find(PlcExamples(), name, &PlcExample::name)->program));
    };
    const auto run = [](plc::Machine& machine, int times) {
        for (int i = 0; i < times; ++i) {
            machine.Run();
        }
    };
    const auto motor = machineOf("Start and stop a motor");
    motor->Set(place("IX0.1"), 1);
    motor->Set(place("IX0.2"), 1);
    run(*motor, 1);
    EXPECT_EQ(motor->Get(place("QX0.0")), 0);
    motor->Set(place("IX0.0"), 1);
    run(*motor, 1);
    motor->Set(place("IX0.0"), 0);
    run(*motor, 5);
    EXPECT_EQ(motor->Get(place("QX0.0")), 1) << "goes on after the button is let go";
    motor->Set(place("IX0.1"), 0);
    run(*motor, 1);
    EXPECT_EQ(motor->Get(place("QX0.0")), 0);

    const auto count = machineOf("Count parts");
    for (int part = 0; part < 10; ++part) {
        run(*count, 2);
        EXPECT_EQ(count->Get(place("QX0.0")), 1) << part;
        count->Set(place("IX0.0"), 1);
        run(*count, 2);
        count->Set(place("IX0.0"), 0);
    }
    EXPECT_EQ(count->Get(place("QX0.1")), 1);
    EXPECT_EQ(count->Get(place("QX0.0")), 0);

    const auto lights = machineOf("Traffic light");
    int green = 0, yellow = 0;
    for (int i = 0; i < 800; ++i) { // Two rounds of 8 seconds
        run(*lights, 1);
        green += static_cast<int>(lights->Get(place("QX0.2")));
        yellow += static_cast<int>(lights->Get(place("QX0.1")));
    }
    EXPECT_NEAR(green, 300, 10);
    EXPECT_NEAR(yellow, 200, 10);

    const auto heat = machineOf("Thermostat");
    heat->Set(place("IW0"), 20LL * 655);
    run(*heat, 1);
    EXPECT_EQ(heat->Get(place("QX0.0")), 1);
    heat->Set(place("IW0"), 40LL * 655);
    run(*heat, 1);
    EXPECT_EQ(heat->Get(place("QX0.0")), 1) << "within the play";
    heat->Set(place("IW0"), 90LL * 655);
    run(*heat, 1);
    EXPECT_EQ(heat->Get(place("QX0.0")), 0);
    EXPECT_EQ(heat->Get(place("QX0.1")), 1);
}

TEST(PlcTest, MistakesHaveTheirLineAndMissingPlacesTheirName) {
    const auto mistake = FindPlcMistake(Program("x : INT;", "y := 1;"));
    EXPECT_EQ(mistake.line, 5);
    EXPECT_FALSE(mistake.text.empty());
    const auto program = Program("a AT %IX0.0 : BOOL; q AT %QX2.1 : BOOL; m AT %MX0.0 : BOOL;", "q := a; m := a;");
    EXPECT_EQ(MissingPlcPlaces(program, {{"I0.0", "%IX0.0", "BOOL"}}), std::vector<std::string>{"%QX2.1"});
}

#ifdef SPARK3D_CIRCUIT_PROGRAM

CircuitResult Simulate(std::vector<Component> components, const std::string& program, double seconds, std::vector<Operation> operations = {}, double volts = 24.0) {
    const auto circuit = BuildCircuit(Board(std::move(components)), {"GND", {{"24V", volts}}, seconds, {{"PLC1", "main.st", program, 8e6}}, std::move(operations)});
    EXPECT_TRUE(circuit) << circuit.error;
    auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, circuit.value);
    EXPECT_TRUE(result) << result.error;
    return std::move(result.value);
}

double At(const CircuitResult& result, const std::string& net, double seconds) {
    const auto it = std::ranges::lower_bound(result.seconds, seconds);
    return result.volts.at(net)[static_cast<std::size_t>(std::min(it, result.seconds.end() - 1) - result.seconds.begin())];
}

const PartResult& Find(const CircuitResult& result, const std::string& description) {
    return *std::ranges::find_if(result.parts, [&](const PartResult& p) { return p.reference == "PLC1" && p.description == description; });
}

TEST(PlcSimulationTest, ButtonStartsALampAfterADelay) {
    const auto result = Simulate({Plc({{"I0.0", "BUTTON"}, {"Q0.0", "LAMP"}}), Two("SW1", "SW_Push", "24V", "BUTTON"), Two("LA1", "24V 5W", "LAMP", "GND")},
                                 Program("button AT %IX0.0 : BOOL; lamp AT %QX0.0 : BOOL; wait : TON;", "wait(IN := button, PT := T#500ms); lamp := wait.Q;"), 3.0,
                                 {{"SW1", 1.0, 0.5, 2.0}});
    EXPECT_LT(At(result, "LAMP", 0.95), 0.5);
    EXPECT_GT(At(result, "LAMP", 1.05), 23.0);
    EXPECT_GT(At(result, "LAMP", 1.95), 23.0);
    EXPECT_LT(At(result, "LAMP", 2.05), 0.5);
    EXPECT_EQ(Find(result, "Output Q0.0").state.substr(0, 3), "On ");
    EXPECT_NEAR(Find(result, "Input I0.0").peakCurrent, 0.0035, 0.0002);
    EXPECT_FALSE(Find(result, "Output Q0.0").overLimit);
    EXPECT_TRUE(result.notes.empty());
}

TEST(PlcSimulationTest, AnalogValuesFollowTheVoltage) {
    const auto result = Simulate({Plc({{"AI0", "SENSOR"}, {"AO0", "SPEED"}}), Two("R1", "20k", "24V", "SENSOR"), Two("R2", "5k", "SENSOR", "GND"), Two("R3", "10k", "SPEED", "GND")},
                                 Program("sensor AT %IW0 : UINT; speed AT %QW0 : UINT;", "speed := sensor / 2;"), 1.0);
    const double sensor = At(result, "SENSOR", 0.9);
    EXPECT_NEAR(sensor, 4.62, 0.05); // The input itself takes a little.
    EXPECT_NEAR(At(result, "SPEED", 0.9), sensor / 2.0, 0.01);
}

TEST(PlcSimulationTest, RelayCoilDoesNoHarmWhenItIsSwitchedOff) {
    const auto result = Simulate({Plc({{"Q0.0", "COIL"}}), {"K1", "G5LE 24V", {}, {}, false, false, {{"A1", "", "COIL", {}}, {"A2", "", "GND", {}}, {"11", "", "24V", {}}, {"12", "", "NC", {}}, {"14", "", "NO", {}}}}, Two("R1", "1k", "NO", "GND")},
                                 Program("q AT %QX0.0 : BOOL; t : TON;", "t(IN := NOT t.Q, PT := T#200ms); IF t.Q THEN q := NOT q; END_IF;"), 1.0);
    const auto& coil = result.volts.at("COIL");
    EXPECT_GT(std::ranges::max(coil), 23.0);
    EXPECT_GT(std::ranges::min(coil), -2.0);
    EXPECT_GT(At(result, "NO", 0.35), 23.0);
    EXPECT_LT(At(result, "NO", 0.55), 0.5);
}

TEST(PlcSimulationTest, OverloadLowSupplyAndFailuresShow) {
    const std::string on = Program("q AT %QX0.0 : BOOL;", "q := TRUE;");
    EXPECT_TRUE(Find(Simulate({Plc({{"Q0.0", "OUT"}}), Two("R1", "10", "OUT", "GND")}, on, 0.5), "Output Q0.0").overLimit);
    EXPECT_LT(At(Simulate({Plc({{"Q0.0", "OUT"}}), Two("R1", "1k", "OUT", "GND")}, on, 0.5, {}, 12.0), "OUT", 0.4), 0.5);
    const auto failed = Simulate({Plc({{"Q0.0", "OUT"}}), Two("R1", "1k", "OUT", "GND")},
                                 Program("q AT %QX0.0 : BOOL; n : INT := 10; x : INT;", "q := TRUE; n := n - 1; x := 100 / n;"), 0.5);
    ASSERT_EQ(failed.notes.size(), 1u);
    EXPECT_NE(failed.notes[0].find("The program of PLC1 stopped"), std::string::npos) << failed.notes[0];
    EXPECT_GT(At(failed, "OUT", 0.06), 23.0);
    EXPECT_LT(At(failed, "OUT", 0.4), 0.5);
}

#endif

} // namespace
