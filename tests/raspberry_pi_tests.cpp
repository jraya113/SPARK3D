#include "spark3d/electronics/circuit.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::electronics;

/// A component whose pins are given as name and connection.
Component Part(std::string reference, std::string value, const std::vector<std::pair<std::string, std::string>>& pins) {
    Component c;
    c.reference = std::move(reference);
    c.value = std::move(value);
    for (const auto& [name, net] : pins) {
        c.pins.push_back({std::to_string(c.pins.size() + 1), name, net, {}});
    }
    return c;
}

Component Two(std::string reference, std::string value, std::string a, std::string b) {
    return Part(std::move(reference), std::move(value), {{"", std::move(a)}, {"", std::move(b)}});
}

/// A Raspberry Pi as a plain connector with 40 pins, as KiCad's library has it: with numbers only.
Component Pi(const std::vector<std::pair<int, std::string>>& connections, std::string value = "Raspberry_Pi_4") {
    Component c;
    c.reference = "J1";
    c.value = std::move(value);
    for (int i = 1; i <= 40; ++i) {
        c.pins.push_back({std::to_string(i), "", "", {}});
    }
    c.pins[1].net = "+5V";
    c.pins[5].net = "GND";
    for (const auto& [number, net] : connections) {
        c.pins[static_cast<std::size_t>(number) - 1].net = net;
    }
    return c;
}

Device Board(std::vector<Component> components) {
    Device d;
    d.name = "Test";
    d.components = std::move(components);
    return d;
}

CircuitSetup SetupFor(std::string program, double seconds, std::vector<Operation> operations = {}) {
    return {"GND", {{"+5V", 5.0}}, seconds, {{"J1", "test.py", std::move(program), 1.5e9}}, std::move(operations)};
}

#ifdef SPARK3D_CIRCUIT_PROGRAM

CircuitResult Simulate(std::vector<Component> components, std::string program, double seconds, std::vector<Operation> operations = {}) {
    const auto circuit = BuildCircuit(Board(std::move(components)), SetupFor(std::move(program), seconds, std::move(operations)));
    EXPECT_TRUE(circuit) << circuit.error;
    if (!circuit) {
        return {};
    }
    for (const auto& left : circuit.value.leftOut) {
        ADD_FAILURE() << left.reference << ": " << left.reason;
    }
    SimulatorPlaces places;
    places.allowsPrograms = true;
    const auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, circuit.value, std::chrono::minutes(2), places);
    EXPECT_TRUE(result) << result.error;
    return result.value;
}

double At(const CircuitResult& result, const std::string& net, double seconds) {
    const auto it = std::ranges::lower_bound(result.seconds, seconds);
    const auto place = static_cast<std::size_t>(it - result.seconds.begin());
    return result.volts.at(net).at(std::min(place, result.seconds.size() - 1));
}

/// The times at which the voltage rises above the half of 3.3 V.
std::vector<double> Rises(const CircuitResult& result, const std::string& net) {
    std::vector<double> out;
    const auto& volts = result.volts.at(net);
    for (std::size_t i = 1; i < volts.size(); ++i) {
        if (volts[i - 1] < 1.65 && volts[i] >= 1.65) {
            out.push_back(result.seconds[i]);
        }
    }
    return out;
}

std::string Notes(const CircuitResult& result) {
    std::string out;
    for (const auto& note : result.notes) {
        out += note + "\n";
    }
    return out;
}

#endif

TEST(RaspberryPiTest, ComputersAreRecognized) {
    const auto chip = [](std::string value) {
        const auto found = FindProgrammable(Board({Pi({}, std::move(value))}));
        return found.empty() ? std::string() : found[0].chip;
    };
    for (const char* value : {"Raspberry_Pi_4", "Raspberry Pi 5", "RaspberryPi Zero 2 W", "RPi 3B+", "Raspberry_Pi_2_3"}) {
        EXPECT_EQ(chip(value), "raspberrypi") << value;
    }
    for (const char* value : {"Raspberry Pi Pico 2", "RP2350", "Raspberry Pi Camera", "Conn_02x20", "RPIN40"}) {
        EXPECT_NE(chip(value), "raspberrypi") << value;
    }
    EXPECT_EQ(SimulatorOf("raspberrypi"), ChipSimulator::Python);
    EXPECT_TRUE(SetsOwnClock("raspberrypi"));
}

TEST(RaspberryPiTest, PinsOfTheConnectorHaveTheirNames) {
    const auto circuit = BuildCircuit(Board({Pi({{11, "LED"}, {40, "LAST"}}, "Raspberry Pi 5"), Two("R1", "1k", "LED", "GND"), Two("R2", "1k", "LAST", "GND")}),
                                      SetupFor("print('x')", 0.1));
    ASSERT_TRUE(circuit) << circuit.error;
    ASSERT_EQ(circuit.value.controllers.size(), 1u);
    const auto& pi = circuit.value.controllers[0];
    ASSERT_EQ(pi.pins.size(), 2u);
    EXPECT_EQ(pi.pins[0].bit, 17);
    EXPECT_EQ(pi.pins[1].bit, 21);
    EXPECT_EQ(pi.revision, 0xD04170u);
    EXPECT_EQ(pi.name, "test.py");
}

TEST(RaspberryPiTest, OnlyPythonProgramsAreTaken) {
    EXPECT_TRUE(ReadProgramFile("import time\nprint('\xC3\xA4')\n", "raspberrypi"));
    for (const auto& program : {std::string("\x7F" "ELF\x02\x01\x00\x00", 8), std::string(":00000001FF\n"), std::string(), std::string("\n \n")}) {
        EXPECT_FALSE(ReadProgramFile(program, "raspberrypi"));
    }
}

#ifdef SPARK3D_CIRCUIT_PROGRAM

/// The program really runs on this computer, so somebody has to allow it.
TEST(RaspberryPiTest, ProgramThatNobodyAllowedDoesNotRun) {
    const auto circuit = BuildCircuit(Board({Pi({{11, "LED"}}), Two("R1", "1k", "LED", "GND")}), SetupFor("print('x')", 0.01));
    ASSERT_TRUE(circuit) << circuit.error;
    const auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, circuit.value);
    ASSERT_FALSE(result);
    EXPECT_NE(result.error.find("allowed"), std::string::npos) << result.error;
}

class RaspberryPiSimulationTest : public testing::Test {
protected:
    void SetUp() override {
        if (FindPython().empty()) {
            GTEST_SKIP() << "Python is not installed";
        }
    }
};

TEST_F(RaspberryPiSimulationTest, ProgramAndCircuitActOnEachOther) {
    const auto result = Simulate({Pi({{11, "LED"}, {13, "ECHO"}, {15, "BUTTON"}, {12, "PWM"}}), Two("R1", "330", "LED", "GND"), Two("R2", "10k", "ECHO", "GND"),
                                  Two("SW1", "SW_Push", "BUTTON", "GND"), Two("R3", "1k", "PWM", "AVERAGE"), Two("C1", "10uF", "AVERAGE", "GND")},
                                 R"(
import RPi.GPIO as GPIO
import time
GPIO.setmode(GPIO.BOARD)
GPIO.setup([11, 13], GPIO.OUT, initial=GPIO.LOW)
GPIO.setup(15, GPIO.IN, pull_up_down=GPIO.PUD_UP)
GPIO.setup(12, GPIO.OUT)
pwm = GPIO.PWM(12, 1000)
pwm.start(25)
GPIO.add_event_detect(15, GPIO.BOTH, callback=lambda c: GPIO.output(13, not GPIO.input(c)))
started = time.time()
for i in range(5):
    GPIO.output(11, True)
    time.sleep(0.02)
    GPIO.output(11, False)
    time.sleep(0.02)
print("took", round(time.time() - started, 2))
)",
                                 0.25, {{"SW1", 1.0, 0.1, 0.15}});
    ASSERT_FALSE(result.seconds.empty());
    EXPECT_EQ(Notes(result), "");
    EXPECT_EQ(result.serial.at("J1"), "took 0.2\n");
    const auto rises = Rises(result, "LED");
    ASSERT_EQ(rises.size(), 5u);
    EXPECT_NEAR(rises[4] - rises[0], 0.16, 0.001);
    EXPECT_NEAR(At(result, "AVERAGE", 0.2), 3.3 * 0.25, 0.1);
    EXPECT_LT(At(result, "ECHO", 0.09), 0.1);
    EXPECT_GT(At(result, "ECHO", 0.12), 3.0);
    EXPECT_LT(At(result, "ECHO", 0.17), 0.1);
}

TEST_F(RaspberryPiSimulationTest, GpioZeroWorks) {
    for (const char* model : {"Raspberry Pi 4", "Raspberry Pi 5", "Raspberry Pi Zero 2 W"}) {
        const auto result = Simulate({Pi({{11, "LED"}, {12, "LAMP"}, {3, "BUTTON"}, {13, "MOTOR"}}, model), Two("R1", "330", "LED", "GND"), Two("R3", "1k", "LAMP", "AVERAGE"),
                                      Two("C1", "47uF", "AVERAGE", "GND"), Two("SW1", "SW_Push", "BUTTON", "GND"), Two("SW2", "SW_Push", "BUTTON", "GND"), Two("R2", "10k", "MOTOR", "GND")},
                                     R"(
from gpiozero import LED, Button, PWMLED
from signal import pause
from time import sleep
led = LED(17)
lamp = PWMLED(18)
motor = LED(27)
button = Button(2)
button.when_pressed = motor.toggle
led.blink(on_time=0.05, off_time=0.05)
lamp.value = 0.25
sleep(0.3)
lamp.value = 0.75
pause()
)",
                                     0.6, {{"SW1", 1.0, 0.2, 0.25}, {"SW2", 1.0, 0.4, 0.45}});
        ASSERT_FALSE(result.seconds.empty());
        if (Notes(result).find("needs gpiozero") != std::string::npos) {
            GTEST_SKIP() << "GPIO Zero is not installed";
        }
        EXPECT_EQ(Notes(result), "") << model;
        const auto rises = Rises(result, "LED");
        ASSERT_EQ(rises.size(), 6u);
        EXPECT_NEAR(rises[5] - rises[0], 0.5, 0.005);
        EXPECT_NEAR(At(result, "AVERAGE", 0.29), 3.3 * 0.25, 0.1);
        EXPECT_NEAR(At(result, "AVERAGE", 0.59), 3.3 * 0.75, 0.1);
        EXPECT_LT(At(result, "MOTOR", 0.19), 0.1);
        EXPECT_GT(At(result, "MOTOR", 0.3), 3.0);
        EXPECT_LT(At(result, "MOTOR", 0.5), 0.1);
    }
}

TEST_F(RaspberryPiSimulationTest, AnalogConverterGivesTheVoltages) {
    for (const auto& [value, most] : {std::pair{"MCP3008", 1024.0}, {"MCP3208", 4096.0}}) {
        const bool isFine = most > 2000.0;
        const auto converter = Part("U2", value, {{"CH0", "HALF"}, {"CH1", "+3V3"}, {"CH2", ""}, {"CH3", "TENTH"}, {"CH4", ""}, {"CH5", ""}, {"CH6", ""}, {"CH7", ""},
                                                  {"DGND", "GND"}, {"~{CS}/SHDN", "CS"}, {"DIN", "MOSI"}, {"DOUT", "MISO"}, {"CLK", "SCK"}, {"AGND", "GND"}, {"VREF", "+3V3"}, {"VDD", "+3V3"}});
        const std::string read = isFine ? "    r = spi.xfer2([6 | n >> 2, (n & 3) << 6, 0])\n    return (r[1] & 15) << 8 | r[2]\n"
                                        : "    r = spi.xfer2([1, (8 + n) << 4, 0])\n    return (r[1] & 3) << 8 | r[2]\n";
        const auto result = Simulate({Pi({{1, "+3V3"}, {24, "CS"}, {19, "MOSI"}, {21, "MISO"}, {23, "SCK"}}), converter, Two("R1", "1k", "+3V3", "HALF"), Two("R2", "1k", "HALF", "GND"),
                                      Two("R3", "9k", "+3V3", "TENTH"), Two("R4", "1k", "TENTH", "GND")},
                                     "import spidev, time\nspi = spidev.SpiDev()\nspi.open(0, 0)\nspi.max_speed_hz = 1000000\ndef read(n):\n" + read +
                                         "time.sleep(0.02)\nprint(read(0), read(1), read(3))\n",
                                     0.05);
        ASSERT_TRUE(result.serial.contains("J1")) << Notes(result);
        EXPECT_EQ(Notes(result), "");
        int half = 0;
        int full = 0;
        int tenth = 0;
        ASSERT_EQ(std::sscanf(result.serial.at("J1").c_str(), "%d %d %d", &half, &full, &tenth), 3) << result.serial.at("J1");
        EXPECT_NEAR(half, most / 2.0, most / 200.0);
        EXPECT_EQ(full, static_cast<int>(most) - 1);
        EXPECT_NEAR(tenth, most / 10.0, most / 200.0);
    }
}

TEST_F(RaspberryPiSimulationTest, DisplaysShowWhatTheProgramWrites) {
    const auto text = Part("DS1", "LCD 16x2 HD44780", {{"VSS", "GND"}, {"VDD", "+5V"}, {"VO", "GND"}, {"RS", "RS"}, {"R/W", "GND"}, {"E", "E"}, {"D0", ""}, {"D1", ""},
                                                       {"D2", ""}, {"D3", ""}, {"D4", "D4"}, {"D5", "D5"}, {"D6", "D6"}, {"D7", "D7"}});
    const auto pixels = Part("J3", "OLED SSD1306", {{"GND", "GND"}, {"VCC", "+3V3"}, {"SCL", "SCL"}, {"SDA", "SDA"}});
    const auto result = Simulate({Pi({{1, "+3V3"}, {3, "SDA"}, {5, "SCL"}, {26, "RS"}, {24, "E"}, {22, "D4"}, {18, "D5"}, {16, "D6"}, {12, "D7"}}), text, pixels},
                                 R"(
import RPi.GPIO as GPIO
import smbus2
import time
GPIO.setmode(GPIO.BCM)
data = [25, 24, 23, 18]
GPIO.setup([7, 8] + data, GPIO.OUT, initial=0)
def half(value):
    for i, pin in enumerate(data):
        GPIO.output(pin, value >> i & 1)
    GPIO.output(8, 1)
    GPIO.output(8, 0)
    time.sleep(0.0001)
def send(value, is_text):
    GPIO.output(7, is_text)
    half(value >> 4)
    half(value & 15)
time.sleep(0.05)
for value in (3, 3, 3, 2):
    half(value)
    time.sleep(0.005)
for command in (0x28, 0x0C, 0x06, 0x01):
    send(command, 0)
time.sleep(0.002)
for letter in "Hello Pi":
    send(ord(letter), 1)
bus = smbus2.SMBus(1)
for command in (0xAE, 0x20, 0x00, 0x8D, 0x14, 0xAF):
    bus.write_byte_data(0x3C, 0, command)
bus.write_i2c_block_data(0x3C, 0x40, [0xFF] * 8)
try:
    bus.read_byte(0x50)
except OSError:
    print("nobody at 50")
)",
                                 0.15);
    EXPECT_EQ(Notes(result), "");
    EXPECT_EQ(result.serial.at("J1"), "nobody at 50\n");
    ASSERT_EQ(result.screens.size(), 2u);
    for (const auto& screen : result.screens) {
        ASSERT_FALSE(screen.frames.empty()) << screen.reference;
        const auto& content = screen.frames.back().content;
        if (screen.kind == Screen::Kind::Text) {
            EXPECT_EQ(content.substr(0, 8), "Hello Pi");
        } else {
            EXPECT_NE(content.find_first_not_of(content.back()), std::string::npos);
        }
    }
}

/// The supply rises within a thousandth of the time, and the regulator must follow at any speed.
TEST_F(RaspberryPiSimulationTest, StartsWhateverTheLengthIs) {
    for (const double seconds : {0.005, 0.03, 0.15, 0.7, 5.0, 60.0}) {
        const auto result = Simulate({Pi({{1, "+3V3"}, {3, "SDA"}, {11, "LED"}, {13, "MOTOR"}}), Two("R1", "330", "LED", "GND"), Two("R2", "100", "+3V3", "GND"), Two("C1", "10uF", "+3V3", "GND"),
                                      Two("R3", "1k", "MOTOR", "GND")},
                                     "import RPi.GPIO as GPIO\nGPIO.setmode(GPIO.BCM)\nGPIO.setup([17, 27], GPIO.OUT, initial=1)\n", seconds);
        ASSERT_FALSE(result.seconds.empty()) << seconds;
        EXPECT_NEAR(At(result, "+3V3", seconds), 3.3, 0.05) << seconds;
        EXPECT_GT(At(result, "LED", seconds), 2.8) << seconds;
    }
}

TEST_F(RaspberryPiSimulationTest, MistakesAreNamedWithTheirLine) {
    const auto noteOf = [](std::string program) {
        return Notes(Simulate({Pi({{11, "LED"}}), Two("R1", "1k", "LED", "GND")}, std::move(program), 0.02));
    };
    EXPECT_NE(noteOf("import time\nx = 1 / 0\n").find("line 2 with ZeroDivisionError"), std::string::npos);
    EXPECT_NE(noteOf("import time\nif True\n").find("mistake in line 2"), std::string::npos);
    EXPECT_NE(noteOf("import nothing_like_this\n").find("pip install nothing_like_this"), std::string::npos);
    EXPECT_NE(noteOf("import threading\nthreading.Thread(target=lambda: [].pop()).start()\n").find("IndexError"), std::string::npos);
    EXPECT_NE(noteOf("while True:\n    pass\n").find("without a pause"), std::string::npos);
}

TEST_F(RaspberryPiSimulationTest, ProgramsWithThreadsKeepTheTime) {
    const auto started = std::chrono::steady_clock::now();
    const auto result = Simulate({Pi({{11, "LED"}}), Two("R1", "1k", "LED", "GND")}, R"(
import asyncio, queue, threading, time
import RPi.GPIO as GPIO
GPIO.setmode(GPIO.BCM)
GPIO.setup(17, GPIO.OUT)
work = queue.Queue()
def worker():
    while (item := work.get()) is not None:
        GPIO.output(17, item)
thread = threading.Thread(target=worker)
thread.start()
for i in range(4):
    work.put(i % 2 == 0)
    time.sleep(0.01)
work.put(None)
thread.join()
async def tick(name, seconds):
    await asyncio.sleep(seconds)
    print(name)
async def both():
    await asyncio.gather(tick("b", 0.02), tick("a", 0.01))
asyncio.run(both())
end = time.monotonic() + 0.01
while time.monotonic() < end:
    pass
print("end")
)",
                                 0.12);
    // It takes a minute when asyncio waits for the real time. On Windows it has another way to wait.
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(40));
    EXPECT_EQ(Notes(result), "");
    EXPECT_EQ(result.serial.at("J1"), "a\nb\nend\n");
    const auto rises = Rises(result, "LED");
    ASSERT_EQ(rises.size(), 2u);
    EXPECT_NEAR(rises[1] - rises[0], 0.02, 0.0005);
}

/// While a thread gives a lock back in order to wait, it still works, and others may wait for that lock.
TEST_F(RaspberryPiSimulationTest, CircuitWaitsForAThreadThatGivesALockBack) {
    const auto result = Simulate({Pi({{11, "LED"}}), Two("R1", "1k", "LED", "GND")}, R"(
import threading
class SlowLock:
    def __init__(self):
        self.lock = threading.Lock()
        self.acquire = self.lock.acquire
        self.locked = self.lock.locked
    def release(self):
        sum(range(5000000))
        self.lock.release()
    def __enter__(self):
        return self.acquire()
    def __exit__(self, *_):
        self.release()
condition = threading.Condition(SlowLock())
def other():
    with condition:
        condition.notify()
with condition:
    threading.Thread(target=other).start()
    condition.wait()
print("both")
)",
                                 0.02);
    ASSERT_EQ(Notes(result), "");
    EXPECT_EQ(result.serial.at("J1"), "both\n");
}

TEST_F(RaspberryPiSimulationTest, ProgramStartsAgainAfterThePowerWasGone) {
    const auto result = Simulate({Pi({{2, "SUPPLY"}, {11, "LED"}}), Two("SW1", "SW_SPST", "+5V", "SUPPLY"), Two("SW2", "SW_SPST", "+5V", "SUPPLY"), Two("R2", "10", "SUPPLY", "GND"), Two("R1", "1k", "LED", "GND")},
                                 "import time\nprint('start')\ntime.sleep(1)\n", 0.12, {{"SW1", 1.0, 0.01, 0.04}, {"SW2", 1.0, 0.07, 0.11}});
    EXPECT_EQ(result.serial.at("J1"), "start\nstart\n");
}

#endif

} // namespace
