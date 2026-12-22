#include "device_program.hpp"
#include "display_program.hpp"

#include "spark3d/electronics/wiring.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::electronics;

Component Part(std::string reference, std::string value, const std::vector<std::vector<std::string>>& pins, bool isConnector = false) {
    Component c;
    c.reference = std::move(reference);
    c.value = std::move(value);
    c.isConnector = isConnector;
    for (const auto& pin : pins) {
        c.pins.push_back({pin[0], pin[1], pin[2], {}});
    }
    return c;
}

PlacedDevice Placed(std::string id, std::string name, std::vector<Component> components) {
    PlacedDevice out;
    out.id = std::move(id);
    out.name = std::move(name);
    out.device.components = std::move(components);
    return out;
}

/// Only a connector, with 12 V applied to it.
PlacedDevice PowerSupply() {
    return Placed("f1", "Power:1", {Part("J1", "Out", {{"1", "", "+12V"}, {"2", "", "GND"}, {"3", "", ""}}, true)});
}

/// A lamp of 12 ohms, which was also tried alone with 12 V.
PlacedDevice Lamp(std::string id = "f2", std::string name = "Lamp:1") {
    return Placed(std::move(id), std::move(name),
                  {Part("J1", "In", {{"1", "", "+12V"}, {"2", "", "GND"}}, true), Part("R1", "12", {{"1", "", "+12V"}, {"2", "", "GND"}})});
}

std::vector<Wire> Pair(double area, double meters, const std::string& to = "f2") {
    return {{{"f1", "J1", "1"}, {to, "J1", "1"}, area, meters}, {{"f1", "J1", "2"}, {to, "J1", "2"}, area, meters}};
}

TEST(WiringTest, WiresAreKeptAsText) {
    auto wires = Pair(0.75, 1.5);
    wires[1].harness = "f9";
    wires[1].harnessWire = 3;
    const auto back = ParseWires(Serialize(wires));
    ASSERT_TRUE(back) << back.error;
    EXPECT_EQ(back.value, wires);
    EXPECT_FALSE(ParseWires("{}"));
    EXPECT_FALSE(ParseWires("["));
    EXPECT_FALSE(ParseWires(R"({"version": 99, "wires": []})"));
}

TEST(WiringTest, ThickWiresLoseLessAndCarryMore) {
    EXPECT_NEAR(WireResistance(1.0, 10.0), 0.19, 0.01);
    EXPECT_DOUBLE_EQ(WireResistance(0.5, 1.0), 2.0 * WireResistance(1.0, 1.0));
    EXPECT_DOUBLE_EQ(WireCurrentLimit(0.01), 0.0);
    double before = 0.0;
    for (const double area : {0.14, 0.25, 0.34, 0.5, 0.75, 1.0, 1.5, 2.5, 4.0, 6.0, 10.0, 16.0, 25.0}) {
        EXPECT_GT(WireCurrentLimit(area), before) << area;
        before = WireCurrentLimit(area);
        EXPECT_DOUBLE_EQ(WireCurrentLimit(area * 1.05), before);
    }
}

TEST(WiringTest, DevicesBecomeOneWithNamesOfTheirOwn) {
    const auto system = ConnectDevices({PowerSupply(), Lamp()}, Pair(0.5, 2.0));
    ASSERT_TRUE(system) << system.error;
    const auto& device = system.value.device;
    ASSERT_EQ(device.components.size(), 3u);
    EXPECT_EQ(device.components[2].reference, "R1 (Lamp:1)");
    EXPECT_EQ(device.components[2].pins[0].net, "Lamp:1/+12V");
    ASSERT_EQ(device.links.size(), 2u);
    EXPECT_EQ(device.links[0].name, "Wire 1: Power:1 J1.1 to Lamp:1 J1.1");
    EXPECT_EQ(device.links[0].to, "Lamp:1/+12V");
    EXPECT_EQ(system.value.setup.ground, "Power:1/GND");
    ASSERT_EQ(system.value.setup.supplies.size(), 1u); // The lamp gets its voltage from the wire
    EXPECT_EQ(system.value.setup.supplies[0].net, "Power:1/+12V");
    EXPECT_TRUE(system.value.notes.empty());
    EXPECT_TRUE(BuildCircuit(device, system.value.setup));
}

TEST(WiringTest, RegulatorOnAnotherDeviceFeedsTheWire) {
    const auto power = Placed("f1", "Power:1",
                              {Part("U1", "7812", {{"1", "VI", "+24V"}, {"2", "GND", "GND"}, {"3", "VO", "+12V"}}),
                               Part("J1", "Out", {{"1", "", "+12V"}, {"2", "", "GND"}}, true)});
    const auto system = ConnectDevices({power, Lamp()}, Pair(0.5, 2.0));
    ASSERT_TRUE(system) << system.error;
    ASSERT_EQ(system.value.setup.supplies.size(), 1u);
    EXPECT_EQ(system.value.setup.supplies[0].net, "Power:1/+24V");
}

TEST(WiringTest, LikelyMistakesAreNamed) {
    auto wires = Pair(0.5, 2.0);
    wires.pop_back();
    const auto system = ConnectDevices({PowerSupply(), Lamp(), Lamp("f3", "Lamp:2")}, wires);
    ASSERT_TRUE(system) << system.error;
    ASSERT_EQ(system.value.notes.size(), 2u);
    EXPECT_EQ(system.value.notes[0], "Lamp:1 has no ground wire to Power:1.");
    EXPECT_EQ(system.value.notes[1], "No wire leads to Lamp:2.");
}

TEST(WiringTest, WiresThatLeadNowhereAreRefused) {
    const std::vector<PlacedDevice> devices{PowerSupply(), Lamp()};
    const auto refused = [&devices](Wire wire) {
        const auto system = ConnectDevices(devices, {std::move(wire)});
        EXPECT_FALSE(system);
        return system.error;
    };
    const WireEnd good{"f1", "J1", "1"};
    EXPECT_NE(refused({good, {"f7", "J1", "1"}}).find("Wire 1"), std::string::npos);
    EXPECT_FALSE(refused({good, {"f2", "J9", "1"}}).empty());
    EXPECT_FALSE(refused({good, {"f2", "J1", "9"}}).empty());
    EXPECT_FALSE(refused({good, good}).empty());
    EXPECT_FALSE(refused({good, {"f2", "J1", "1"}, 0.0, 1.0}).empty());
    EXPECT_FALSE(refused({good, {"f2", "J1", "1"}, 0.5, NAN}).empty());
    EXPECT_FALSE(ConnectDevices({}, {}));
    // A pin that is connected to nothing on its board is fine.
    EXPECT_TRUE(ConnectDevices(devices, {{{"f1", "J1", "3"}, {"f2", "J1", "1"}}}));
}

TEST(WiringTest, SavedSetupFollowsTheDevicesAndTheWires) {
    auto lamp = Lamp();
    lamp.device.components.push_back(Part("U1", "ATmega328P-PU", {{"7", "VCC", "+12V"}, {"8", "GND", "GND"}}));
    lamp.setup = SuggestSetup(lamp.device);
    lamp.setup->firmware = {{"U1", "blink.hex", kDeviceProgram, 16e6}};
    const auto loose = ConnectDevices({PowerSupply(), lamp}, {});
    ASSERT_TRUE(loose) << loose.error;
    ASSERT_EQ(loose.value.setup.supplies.size(), 2u);
    ASSERT_EQ(loose.value.setup.firmware.size(), 1u);
    EXPECT_EQ(loose.value.setup.firmware[0].reference, "U1 (Lamp:1)");

    auto saved = SetupToSave(loose.value, loose.value.setup);
    EXPECT_TRUE(saved.firmware.empty()); // It comes from the device again next time.
    saved.supplies.push_back({"Gone:1/VCC", 5.0});
    const auto wired = ConnectDevices({PowerSupply(), lamp}, Pair(0.5, 2.0));
    ASSERT_TRUE(wired) << wired.error;
    const auto used = UseSavedSetup(wired.value, saved);
    ASSERT_EQ(used.supplies.size(), 1u);
    EXPECT_EQ(used.supplies[0].net, "Power:1/+12V");
    ASSERT_EQ(used.firmware.size(), 1u);

    auto changed = used;
    changed.firmware[0].hertz = 8e6;
    EXPECT_EQ(SetupToSave(wired.value, changed).firmware.size(), 1u);
}

TEST(WiringTest, WireListSaysWhereEachWireGoes) {
    auto wires = Pair(0.5, 2.0);
    wires.push_back({{"f1", "J1", "1"}, {"gone", "J1", "1"}, 0.25, 0.15, "h1", 2});
    auto lamp = Lamp();
    lamp.name = "Lamp \"A\":1";
    EXPECT_EQ(WireListCsv({PowerSupply(), lamp}, wires, {{"h1", "Harness1"}}),
              "Wire,From device,Connector,Pin,Connection,To device,Connector,Pin,Connection,Runs in,Copper (mm2),Length (mm)\n"
              "1,\"Power:1\",\"J1\",\"1\",\"+12V\",\"Lamp \"\"A\"\":1\",\"J1\",\"1\",\"+12V\",\"\",0.5,2000.0\n"
              "2,\"Power:1\",\"J1\",\"2\",\"GND\",\"Lamp \"\"A\"\":1\",\"J1\",\"2\",\"GND\",\"\",0.5,2000.0\n"
              "3,\"Power:1\",\"J1\",\"1\",\"+12V\",\"?\",\"J1\",\"1\",\"\",\"Harness1, wire 3\",0.25,150.0\n"
              "\nCopper (mm2),Wires,Total length (m)\n0.25,1,0.150\n0.5,2,4.000\n");
}

TEST(WiringTest, SwitchesKeepTheirPositionFromTheDeviceOrTheAssembly) {
    auto lamp = Lamp();
    lamp.device.components.push_back(Part("SW1", "SW_Push", {{"1", "", "+12V"}, {"2", "", "GND"}}));
    lamp.setup = SuggestSetup(lamp.device);
    lamp.setup->operations = {{"SW1", 1.0, 0.001, 0.002}};
    const auto wired = ConnectDevices({PowerSupply(), lamp}, Pair(0.5, 2.0));
    ASSERT_TRUE(wired) << wired.error;
    ASSERT_EQ(wired.value.setup.operations.size(), 1u);
    EXPECT_EQ(wired.value.setup.operations[0].reference, "SW1 (Lamp:1)");

    auto saved = wired.value.setup;
    saved.operations = {{"SW1 (Lamp:1)", 0.0}, {"SW9 (Gone:1)", 1.0}};
    const auto used = UseSavedSetup(wired.value, saved);
    ASSERT_EQ(used.operations.size(), 1u);
    EXPECT_DOUBLE_EQ(used.operations[0].position, 0.0);
    saved.operations.clear();
    EXPECT_EQ(UseSavedSetup(wired.value, saved).operations.size(), 1u);
}

#ifdef SPARK3D_CIRCUIT_PROGRAM
CircuitResult Simulate(const std::vector<PlacedDevice>& devices, const std::vector<Wire>& wires) {
    const auto system = ConnectDevices(devices, wires);
    EXPECT_TRUE(system) << system.error;
    const auto circuit = BuildCircuit(system.value.device, system.value.setup);
    EXPECT_TRUE(circuit) << circuit.error;
    auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, circuit.value);
    EXPECT_TRUE(result) << result.error;
    return std::move(result.value);
}

PartResult Named(const CircuitResult& result, const std::string& start) {
    const auto it = std::ranges::find_if(result.parts, [&start](const PartResult& p) { return p.reference.starts_with(start); });
    EXPECT_NE(it, result.parts.end()) << start;
    return it == result.parts.end() ? PartResult{} : *it;
}

TEST(WiringTest, VoltageIsLostInBothWires) {
    const auto result = Simulate({PowerSupply(), Lamp()}, Pair(0.5, 10.0));
    const double wire = WireResistance(0.5, 10.0);
    const double amps = 12.0 / (12.0 + 2.0 * wire + 0.05); // 0.05 is inside the supply
    EXPECT_NEAR(result.volts.at("Lamp:1/GND").back(), amps * wire, 1e-3);
    EXPECT_NEAR(result.volts.at("Lamp:1/+12V").back(), amps * (wire + 12.0), 1e-3);
    EXPECT_NEAR(Named(result, "R1 (Lamp:1)").peakVoltage, amps * 12.0, 1e-3);
    const auto first = Named(result, "Wire 1");
    EXPECT_NEAR(first.peakCurrent, amps, 1e-3);
    EXPECT_NEAR(first.peakVoltage, amps * wire, 1e-3);
    EXPECT_FALSE(first.overLimit);
}

TEST(WiringTest, ThinWireIsOverItsLimit) {
    auto lamp = Lamp();
    lamp.device.components[1].value = "1";
    const auto result = Simulate({PowerSupply(), lamp}, Pair(0.14, 0.2));
    EXPECT_TRUE(Named(result, "Wire 1").overLimit);
    EXPECT_TRUE(Named(result, "Wire 2").overLimit);
    EXPECT_FALSE(Named(Simulate({PowerSupply(), lamp}, Pair(2.5, 0.2)), "Wire 1").overLimit);
}

TEST(WiringTest, SupplyOfADeviceIsMeasuredFromItsOwnGround) {
    // Only the ground wire joins the two, and it carries the current of the first lamp.
    auto lamp = Lamp();
    lamp.device.components[1].pins[1].net = "Return";
    lamp.device.components[0].pins.push_back({"3", "", "Return", {}});
    const auto result = Simulate({PowerSupply(), lamp}, {{{"f1", "J1", "2"}, {"f2", "J1", "3"}, 0.5, 10.0}, {{"f2", "J1", "3"}, {"f2", "J1", "2"}, 0.5, 10.0}});
    EXPECT_NEAR(result.volts.at("Lamp:1/+12V").back() - result.volts.at("Lamp:1/GND").back(), 12.0, 0.06);
    EXPECT_LT(result.volts.at("Lamp:1/GND").back(), -0.1);
}

TEST(WiringTest, ProgramOnOneDeviceSwitchesAnother) {
    const auto controller = Placed("f1", "Controller:1",
                                   {Part("U1", "ATmega328P-PU", {{"7", "VCC", "VCC"}, {"8", "GND", "GND"}, {"19", "PB5", "SIGNAL"}}),
                                    Part("J1", "Out", {{"1", "", "SIGNAL"}, {"2", "", "GND"}}, true)});
    auto device = controller;
    device.setup = SuggestSetup(device.device);
    device.setup->seconds = 0.01;
    device.setup->firmware = {{"U1", "device.hex", kDeviceProgram, 16e6}};
    auto lamp = Placed("f2", "Lamp:1",
                       {Part("J1", "In", {{"1", "", "INPUT"}, {"2", "", "GND"}}, true), Part("R1", "1k", {{"1", "", "INPUT"}, {"2", "", "GND"}})});
    const auto result = Simulate({device, lamp}, Pair(0.25, 1.0));
    const auto& input = result.volts.at("Lamp:1/INPUT");
    EXPECT_GT(*std::ranges::max_element(input), 4.5);
    int changes = 0;
    for (std::size_t i = 1; i < input.size(); ++i) {
        changes += (input[i] > 2.5) != (input[i - 1] > 2.5) ? 1 : 0;
    }
    EXPECT_GE(changes, 5); // It switches every millisecond
    EXPECT_TRUE(result.serial.at("U1 (Controller:1)").starts_with("ready"));
}

TEST(WiringTest, DisplayShowsWhatAProgramOnAnotherDeviceWrites) {
    auto controller = Placed("f1", "Controller:1",
                             {Part("U1", "ATmega328P-PU", {{"7", "VCC", "VCC"}, {"8", "GND", "GND"}, {"27", "PC4", "DATA"}, {"28", "PC5", "CLOCK"}}),
                              Part("J1", "Out", {{"1", "", "VCC"}, {"2", "", "GND"}, {"3", "", "DATA"}, {"4", "", "CLOCK"}}, true)});
    controller.setup = SuggestSetup(controller.device);
    controller.setup->seconds = 0.1;
    controller.setup->firmware = {{"U1", "display.hex", kDisplayProgram, 16e6}};
    const auto display = Placed("f2", "Display:1",
                                {Part("J1", "LCD1602_I2C", {{"1", "VCC", "PLUS"}, {"2", "GND", "GND"}, {"3", "SDA", "SDA"}, {"4", "SCL", "SCL"}}, true)});
    auto wires = Pair(0.25, 0.5);
    wires.push_back({{"f1", "J1", "3"}, {"f2", "J1", "3"}, 0.25, 0.5});
    wires.push_back({{"f1", "J1", "4"}, {"f2", "J1", "4"}, 0.25, 0.5});
    const auto result = Simulate({controller, display}, wires);
    ASSERT_EQ(result.screens.size(), 1u);
    EXPECT_EQ(result.screens[0].reference, "J1 (Display:1)");
    EXPECT_TRUE(result.screens[0].frames.back().content.starts_with("25°C")) << result.screens[0].frames.back().content;
}
#endif

} // namespace
