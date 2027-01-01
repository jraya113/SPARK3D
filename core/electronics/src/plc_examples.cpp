#include "spark3d/electronics/plc_examples.hpp"

#include "plc.hpp"

#include "plc_program.hpp"

#include <algorithm>
#include <array>
#include <charconv>

namespace spark3d::electronics {

namespace {

constexpr std::string_view kEmpty = R"(PROGRAM Main
VAR
    Button AT %IX0.0 : BOOL;
    Lamp AT %QX0.0 : BOOL;
END_VAR
    // What the controller does again and again, such as:
    Lamp := Button;
END_PROGRAM

CONFIGURATION Config
    RESOURCE Controller ON PLC
        TASK Main_Task(INTERVAL := T#20ms, PRIORITY := 1);
        PROGRAM Main_Run WITH Main_Task : Main;
    END_RESOURCE
END_CONFIGURATION
)";

constexpr std::string_view kBlink = R"(PROGRAM Main
VAR
    Lamp AT %QX0.0 : BOOL;
    Pause : TON;
END_VAR
    // The timer starts again each time it has run out.
    Pause(IN := NOT Pause.Q, PT := T#500ms);
    IF Pause.Q THEN
        Lamp := NOT Lamp;
    END_IF;
END_PROGRAM

CONFIGURATION Config
    RESOURCE Controller ON PLC
        TASK Main_Task(INTERVAL := T#20ms, PRIORITY := 1);
        PROGRAM Main_Run WITH Main_Task : Main;
    END_RESOURCE
END_CONFIGURATION
)";

constexpr std::string_view kMotor = R"(PROGRAM Main
VAR
    Start_Button AT %IX0.0 : BOOL;
    // Closed while nobody presses it, so that a broken wire stops the motor too.
    Stop_Button AT %IX0.1 : BOOL;
    Overload_Ok AT %IX0.2 : BOOL;
    Motor AT %QX0.0 : BOOL;
    Fault_Lamp AT %QX0.1 : BOOL;
END_VAR
    Motor := (Start_Button OR Motor) AND Stop_Button AND Overload_Ok;
    Fault_Lamp := NOT Overload_Ok;
END_PROGRAM

CONFIGURATION Config
    RESOURCE Controller ON PLC
        TASK Main_Task(INTERVAL := T#20ms, PRIORITY := 1);
        PROGRAM Main_Run WITH Main_Task : Main;
    END_RESOURCE
END_CONFIGURATION
)";

constexpr std::string_view kCounter = R"(PROGRAM Main
VAR
    Part_Sensor AT %IX0.0 : BOOL;
    Box_Changed AT %IX0.1 : BOOL;
    Conveyor AT %QX0.0 : BOOL;
    Box_Full AT %QX0.1 : BOOL;
    Parts : CTU;
END_VAR
    // Counts each part once, when the sensor switches on.
    Parts(CU := Part_Sensor, R := Box_Changed, PV := 10);
    Box_Full := Parts.Q;
    Conveyor := NOT Box_Full;
END_PROGRAM

CONFIGURATION Config
    RESOURCE Controller ON PLC
        TASK Main_Task(INTERVAL := T#10ms, PRIORITY := 1);
        PROGRAM Main_Run WITH Main_Task : Main;
    END_RESOURCE
END_CONFIGURATION
)";

constexpr std::string_view kLights = R"(PROGRAM Main
VAR
    Red AT %QX0.0 : BOOL;
    Yellow AT %QX0.1 : BOOL;
    Green AT %QX0.2 : BOOL;
    Phase : INT := 0;
    Duration : TIME := T#3s;
    Clock : TON;
END_VAR
    Clock(IN := TRUE, PT := Duration);
    IF Clock.Q THEN
        Clock(IN := FALSE, PT := Duration);
        Phase := (Phase + 1) MOD 4;
    END_IF;
    CASE Phase OF
        0: Duration := T#3s; // Red
        1: Duration := T#1s; // Red and yellow
        2: Duration := T#3s; // Green
        3: Duration := T#1s; // Yellow
    END_CASE;
    Red := Phase < 2;
    Yellow := Phase = 1 OR Phase = 3;
    Green := Phase = 2;
END_PROGRAM

CONFIGURATION Config
    RESOURCE Controller ON PLC
        TASK Main_Task(INTERVAL := T#20ms, PRIORITY := 1);
        PROGRAM Main_Run WITH Main_Task : Main;
    END_RESOURCE
END_CONFIGURATION
)";

constexpr std::string_view kThermostat = R"(PROGRAM Main
VAR
    // 0 to 10 V of the sensor are 0 to 65535 here, and stand for 0 to 100 degrees.
    Sensor AT %IW0 : UINT;
    Heater AT %QX0.0 : BOOL;
    Too_Hot AT %QX0.1 : BOOL;
    Temperature : REAL;
    Wanted : REAL := 40.0;
    Play : REAL := 2.0;
END_VAR
    Temperature := UINT_TO_REAL(Sensor) * 100.0 / 65535.0;
    IF Temperature < Wanted - Play THEN
        Heater := TRUE;
    ELSIF Temperature > Wanted + Play THEN
        Heater := FALSE;
    END_IF;
    Too_Hot := Temperature > 80.0;
END_PROGRAM

CONFIGURATION Config
    RESOURCE Controller ON PLC
        TASK Main_Task(INTERVAL := T#100ms, PRIORITY := 1);
        PROGRAM Main_Run WITH Main_Task : Main;
    END_RESOURCE
END_CONFIGURATION
)";

constexpr std::array kExamples{
    PlcExample{"Empty program", "A button switches a lamp. Change it to what you need", kEmpty},
    PlcExample{"Blinking lamp", "A lamp goes on and off every half second", kBlink},
    PlcExample{"Start and stop a motor", "Two buttons start and stop a motor, and an overload switch stops it too", kMotor},
    PlcExample{"Count parts", "A conveyor stops when ten parts are in the box", kCounter},
    PlcExample{"Traffic light", "Three lamps follow each other in four phases", kLights},
    PlcExample{"Thermostat", "An analog sensor switches a heater, with some play so that it does not flutter", kThermostat},
};

} // namespace

std::span<const PlcExample> PlcExamples() { return kExamples; }

std::vector<PlcTerminal> PlcTerminalsOf(const Device& device, std::string_view reference) {
    std::vector<PlcTerminal> out;
    for (const auto& component : device.components) {
        if (component.reference != reference) {
            continue;
        }
        for (const auto& pin : component.pins) {
            if (const auto place = PlcPlace(pin.name)) {
                out.push_back({pin.name, "%" + *place, (*place)[1] == 'W' ? "UINT" : "BOOL"});
            }
        }
    }
    return out;
}

PlcMistake FindPlcMistake(std::string_view program) {
    PlcMistake out{CheckPlcProgram(program), 0};
    constexpr std::string_view kLine = "Line ";
    if (out.text.starts_with(kLine)) {
        std::from_chars(out.text.data() + kLine.size(), out.text.data() + out.text.size(), out.line);
    }
    return out;
}

std::vector<std::string> MissingPlcPlaces(std::string_view program, const std::vector<PlcTerminal>& terminals) {
    std::vector<std::string> out;
    try {
        for (const auto& address : plc::UsedAddresses(*plc::Compile(program))) {
            const auto place = plc::ToText(address);
            if (address.area != 'M' && std::ranges::find(terminals, place, &PlcTerminal::place) == terminals.end()) {
                out.push_back(place);
            }
        }
    } catch (const plc::ProgramError&) {
        return {}; // FindPlcMistake says what is wrong.
    }
    return out;
}

} // namespace spark3d::electronics
