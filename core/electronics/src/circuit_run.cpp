#include "spark3d/electronics/circuit.hpp"

#include "esp32_chips.hpp"
#include "pi_computer.hpp"
#include "pico_chip.hpp"
#include "renode_chips.hpp"
#include "temporary_folder.hpp"

#include "spark3d/package/json_numbers.hpp"
#include "spark3d/process/process_runner.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <system_error>
#include <utility>

namespace spark3d::electronics {

namespace {

namespace fs = std::filesystem;

/// What the simulation program writes.
struct Output {
    std::map<std::string, std::vector<double>> signals;
    std::map<std::string, std::string> serial;
    std::vector<std::string> notes;
    std::map<std::string, std::vector<Screen::Frame>> screens; // By display
};
using Signals = decltype(Output::signals);

/// More points than a screen can show only take memory.
constexpr std::size_t kMostPoints = 20000;

nlohmann::json ToJson(const Controller& c) {
    nlohmann::json pins = nlohmann::json::array();
    for (const auto& p : c.pins) {
        pins.push_back({{"port", std::string(1, p.port)}, {"bit", p.bit}, {"channel", p.channel}, {"node", p.node}, {"high", p.high}, {"low", p.low}, {"address", p.address}});
    }
    return {{"reference", c.reference}, {"chip", c.chip}, {"hertz", c.hertz}, {"program", c.program}, {"supply", c.supply},
            {"ground", c.ground}, {"analogReference", c.analogReference}, {"enable", c.enable}, {"pins", pins}};
}

bool WriteText(const fs::path& file, std::string_view text) {
    std::ofstream out(file, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(out);
}

/// Writes the files with which Renode simulates a chip, and says where they are.
kernel::Result<nlohmann::json> PrepareRenode(const Controller& c, const fs::path& program, const fs::path& folder) {
    using Res = kernel::Result<nlohmann::json>;
    const auto* chip = RenodeChipNamed(c.chip);
    const auto image = ReadProgramImage(c.hex);
    if (!chip || !image) {
        return Res::Failure("The program of " + c.reference + " cannot be used");
    }
    const auto start = FindStart(*chip, image.value);
    if (!start) {
        return Res::Failure(c.reference + ": " + start.error);
    }
    std::error_code ec;
    // PATH can hold a link to the program, but the descriptions of the chips are beside the program itself.
    const fs::path real = fs::canonical(program, ec);
    const std::string name = std::string(chip->platform) + ".repl";
    std::ifstream in(real.parent_path() / "platforms" / "cpus" / name, std::ios::binary);
    if (!in) {
        in.clear();
        in.open(real.parent_path().parent_path() / "platforms" / "cpus" / name, std::ios::binary);
    }
    const std::string platform(std::istreambuf_iterator<char>(in), {});
    if (platform.empty()) {
        return Res::Failure("Renode has no description of the chip of " + c.reference + ". Spark Designer needs Renode 1.17");
    }
    std::string place = process::PathToUtf8(folder);
    std::ranges::replace(place, '\\', '/');
    fs::create_directory(folder, ec);
    if (ec || !WriteText(folder / "chip.repl", PlatformWithoutDownloads(platform)) ||
        !WriteText(folder / "additions.repl", PlatformAdditions(*chip, c.hertz, platform)) || !WriteText(folder / "program.hex", c.hex) ||
        !WriteText(folder / "chip.resc", StartScript(*chip, start.value, c.hertz, place)) ||
        !WriteText(folder / "restart.resc", RestartScript(*chip, start.value))) {
        return Res::Failure("The files for Renode could not be written to the temporary folder");
    }
    using Ports = RenodeChip::Ports;
    using Converter = RenodeChip::Converter;
    const char* ports = chip->ports == Ports::Stm32 ? "stm32" : chip->ports == Ports::Stm32F1 ? "stm32f1" : chip->ports == Ports::Nrf52 ? "nrf52" : "sifive";
    const char* converter = chip->converter == Converter::Own ? "own" : chip->converter == Converter::Renode ? "adc" : "";
    return Res::Success({{"program", process::PathToUtf8(real)}, {"folder", process::PathToUtf8(folder)}, {"ports", ports}, {"firstPort", chip->firstPort},
                         {"portDistance", chip->portDistance}, {"interval", c.interval}, {"converter", converter},
                         {"serialPorts", std::ranges::count(chip->serial, ' ') + 1}});
}

/// Writes the file with which rp2040js simulates the chip of a Pico, and says where everything is.
kernel::Result<nlohmann::json> PreparePico(const Controller& c, const fs::path& node, const fs::path& parts, const fs::path& folder) {
    using Res = kernel::Result<nlohmann::json>;
    const auto image = ReadProgramImage(c.hex);
    const auto flash = image ? PicoFlash(image.value) : kernel::Result<std::vector<unsigned char>>::Failure(image.error);
    if (!flash) {
        return Res::Failure(c.reference + ": " + flash.error);
    }
    std::error_code ec;
    const fs::path script = parts / "pico_chip.mjs";
    const fs::path library = parts / "rp2040js";
    if (!fs::is_regular_file(script, ec) || !fs::is_directory(library, ec)) {
        return Res::Failure("The part that simulates the chip of a Raspberry Pi Pico is missing. Install Spark Designer again");
    }
    fs::create_directory(folder, ec);
    const fs::path file = folder / "program.bin";
    if (ec || !WriteText(file, {reinterpret_cast<const char*>(flash.value.data()), flash.value.size()})) {
        return Res::Failure("The program of " + c.reference + " could not be written to the temporary folder");
    }
    return Res::Success({{"program", process::PathToUtf8(node)}, {"script", process::PathToUtf8(script)}, {"library", process::PathToUtf8(library)},
                         {"image", process::PathToUtf8(file)}, {"interval", c.interval}});
}

/// Writes the content of the flash memory of an ESP32 and says where the parts are that simulate it.
kernel::Result<nlohmann::json> PrepareEsp32(const Controller& c, const Esp32Chip& chip, const fs::path& parts, const fs::path& folder) {
    using Res = kernel::Result<nlohmann::json>;
    const auto image = ReadProgramImage(c.hex);
    const auto flash = image ? Esp32Flash(chip, image.value) : kernel::Result<std::vector<unsigned char>>::Failure(image.error);
    if (!flash) {
        return Res::Failure(c.reference + ": " + flash.error);
    }
    std::error_code ec;
#ifdef _WIN32
    const fs::path library = parts / "spark3d-esp32.dll";
#else
    const fs::path library = parts / "spark3d-esp32.so";
#endif
    const fs::path rom = parts / chip.rom;
    if (!fs::is_regular_file(library, ec) || !fs::is_regular_file(rom, ec)) {
        return Res::Failure("The part that runs programs of the ESP32 is missing. Install Spark Designer again");
    }
    fs::create_directory(folder, ec);
    const fs::path file = folder / "flash.bin";
    if (ec || !WriteText(file, {reinterpret_cast<const char*>(flash.value.data()), flash.value.size()})) {
        return Res::Failure("The program of " + c.reference + " could not be written to the temporary folder");
    }
    return Res::Success({{"number", chip.number}, {"bootPin", chip.bootPin}, {"library", process::PathToUtf8(library)}, {"rom", process::PathToUtf8(rom)},
                         {"image", process::PathToUtf8(file)}, {"interval", c.interval}});
}

/// Writes the program of a Raspberry Pi and says what runs it, and where.
kernel::Result<nlohmann::json> PreparePi(const Controller& c, const Circuit& circuit, const fs::path& python, const fs::path& parts, const fs::path& folder) {
    using Res = kernel::Result<nlohmann::json>;
    std::error_code ec;
    const fs::path script = parts / "pi_board.py";
    if (!fs::is_regular_file(script, ec)) {
        return Res::Failure("The part that runs programs of a Raspberry Pi is missing. Install Spark Designer again");
    }
    nlohmann::json wires = nlohmann::json::array(); // The pins E of displays that are connected with wires
    for (const auto& display : circuit.displays) {
        if (display.controller == c.reference && display.address < 0) {
            wires.push_back(display.pins.at(2).bit);
        }
    }
    std::uint32_t used = 0;
    for (const auto& pin : c.pins) {
        used |= 1U << pin.bit;
    }
    const nlohmann::json settings{{"name", c.name.empty() ? "program.py" : c.name}, {"revision", c.revision}, {"used", used}, {"wires", wires},
                                  {"settling", std::llround(std::max(1e-4, 4.0 * c.interval) * 1e9)}};
    nlohmann::json converters = nlohmann::json::array();
    for (const auto& a : circuit.converters) {
        if (a.controller == c.reference) {
            converters.push_back({{"select", a.select}, {"bits", a.bits}, {"inputs", a.inputs}, {"reference", a.analogReference}, {"ground", a.ground}});
        }
    }
    fs::create_directory(folder, ec);
    const fs::path source = folder / "program.py";
    const fs::path file = folder / "settings.json";
    if (ec || !WriteText(source, c.hex) || !WriteText(file, settings.dump())) {
        return Res::Failure("The program of " + c.reference + " could not be written to the temporary folder");
    }
    return Res::Success({{"program", process::PathToUtf8(python)}, {"script", process::PathToUtf8(script)}, {"source", process::PathToUtf8(source)},
                         {"settings", process::PathToUtf8(file)}, {"interval", c.interval}, {"converters", converters}});
}

nlohmann::json ToJson(const ProgramDisplay& d) {
    nlohmann::json pins = nlohmann::json::array();
    for (const auto& p : d.pins) {
        pins.push_back({{"port", p.port ? std::string(1, p.port) : std::string()}, {"bit", p.bit}});
    }
    return {{"reference", d.reference}, {"controller", d.controller}, {"isText", d.kind == ProgramDisplay::Kind::Text}, {"columns", d.columns},
            {"rows", d.rows}, {"address", d.address}, {"isSh1106", d.isSh1106}, {"pins", pins}, {"supply", d.supply}, {"ground", d.ground}};
}

/// Reads the file of the simulation program: a line of JSON with the names and the number of
/// points, then the values of each signal as 8-byte numbers.
kernel::Result<Output> ReadOutput(const fs::path& file) {
    using Res = kernel::Result<Output>;
    const auto damaged = [] { return Res::Failure("The result of the simulation is not complete"); };
    std::ifstream in(file, std::ios::binary);
    std::string header;
    if (!in || !std::getline(in, header)) {
        return damaged();
    }
    try {
        const auto j = nlohmann::json::parse(header);
        if (const auto error = j.find("error"); error != j.end()) {
            return Res::Failure("The circuit could not be simulated: " + error->get<std::string>());
        }
        const auto points = package::WholeNumber<std::size_t>(j.at("points"));
        const auto names = j.at("names").get<std::vector<std::string>>();
        std::error_code ec;
        const auto size = fs::file_size(file, ec);
        if (ec || points < 2 || names.empty() || (size - header.size() - 1) / sizeof(double) / names.size() != points) {
            return damaged();
        }
        Output out;
        out.serial = j.value("serial", out.serial);
        out.notes = j.value("notes", out.notes);
        for (const auto& screen : j.value("screens", nlohmann::json::array())) {
            auto& frames = out.screens[screen.at("reference").get<std::string>()];
            for (const auto& frame : screen.at("frames")) {
                frames.push_back({frame.at("seconds").get<double>(), frame.at("content").get<std::string>()});
            }
        }
        for (const auto& name : names) {
            auto& values = out.signals[name];
            values.resize(points);
            in.read(reinterpret_cast<char*>(values.data()), static_cast<std::streamsize>(points * sizeof(double)));
        }
        return in && out.signals.contains("time") ? Res::Success(std::move(out)) : damaged();
    } catch (const nlohmann::json::exception&) {
        return damaged();
    }
}

double Largest(const std::vector<double>& values) {
    double out = 0.0;
    for (const double v : values) {
        out = std::max(out, std::abs(v));
    }
    return out;
}

/// The average over the time, whose steps are not equally long.
double Average(const std::vector<double>& time, const std::vector<double>& values) {
    double sum = 0.0;
    for (std::size_t i = 1; i < time.size(); ++i) {
        sum += (time[i] - time[i - 1]) * (values[i] + values[i - 1]) / 2.0;
    }
    const double length = time.back() - time.front();
    return length > 0.0 ? sum / length : 0.0;
}

/// The part of the time in which a condition holds.
double Share(const std::vector<double>& time, const auto& holds) {
    double sum = 0.0;
    for (std::size_t i = 1; i < time.size(); ++i) {
        sum += holds(i) ? time[i] - time[i - 1] : 0.0;
    }
    return sum / std::max(time.back() - time.front(), 1e-12);
}

std::string Percent(double share) {
    return std::to_string(std::lround(share * 100.0)) + " %";
}

/// "Lit", "Lit 40 % of the time" or "Off". At the start the supply needs a moment, which does not count.
std::string OnOff(double share, const std::string& on, const std::string& off) {
    return share < 0.005 ? off : share > 0.97 ? on : on + " " + Percent(share) + " of the time";
}

/// The angle that the last whole pulse asks a servo for, or nothing.
std::optional<double> ServoAngle(const std::vector<double>& time, const std::vector<double>& signal) {
    std::optional<double> start;
    std::optional<double> length;
    for (std::size_t i = 1; i < time.size(); ++i) {
        const bool was = signal[i - 1] > 1.5;
        const bool is = signal[i] > 1.5;
        if (is && !was) {
            start = time[i];
        } else if (was && !is && start) {
            const double width = time[i] - *start;
            if (width > 0.3e-3 && width < 3e-3) {
                length = width;
            }
        }
    }
    return length ? std::optional(std::clamp((*length - 0.544e-3) / (2.4e-3 - 0.544e-3), 0.0, 1.0) * 180.0) : std::nullopt;
}

/// The frequency of a tone in Hz, or 0 when nothing can be heard. Pauses between tones do not count.
double ToneHertz(const std::vector<double>& time, const std::vector<double>& volts) {
    const auto [low, high] = std::ranges::minmax(volts);
    if (high - low < 0.2) {
        return 0.0;
    }
    std::vector<double> periods;
    std::optional<double> last;
    bool isHigh = false;
    for (std::size_t i = 0; i < time.size(); ++i) {
        if (!isHigh && volts[i] > low + 0.7 * (high - low)) {
            isHigh = true;
            if (last) {
                periods.push_back(time[i] - *last);
            }
            last = time[i];
        } else if (isHigh && volts[i] < low + 0.3 * (high - low)) {
            isHigh = false;
        }
    }
    if (periods.size() < 3) {
        return 0.0;
    }
    std::ranges::nth_element(periods, periods.begin() + static_cast<std::ptrdiff_t>(periods.size() / 2));
    const double hertz = 1.0 / periods[periods.size() / 2];
    return hertz >= 20.0 && hertz <= 20000.0 ? hertz : 0.0;
}

/// What can be seen or heard of a part.
std::string StateOf(const CircuitPart& part, const std::vector<double>& time, const std::vector<double>& volts, const std::vector<double>& amps,
                    const std::vector<double>* shown) {
    using Shows = CircuitPart::Shows;
    switch (part.shows) {
        case Shows::Lamp: {
            const auto power = [&](std::size_t i) { return volts[i] * amps[i]; };
            const auto isLit = [&](std::size_t i) { return power(i) > 0.1 * part.rated; };
            const double share = Share(time, isLit);
            std::string out = OnOff(share, "Lit", "Off");
            double energy = 0.0;
            for (std::size_t i = 1; i < time.size(); ++i) {
                energy += isLit(i) ? power(i) * (time[i] - time[i - 1]) : 0.0;
            }
            const double level = energy / std::max(share * (time.back() - time.front()) * part.rated, 1e-12);
            return share < 0.005 || (level > 0.9 && level < 1.1) ? out : out + ", with " + Percent(level) + " of its power";
        }
        case Shows::Led: return OnOff(Share(time, [&](std::size_t i) { return amps[i] > 2e-4; }), "Lit", "Off");
        case Shows::Buzz: return OnOff(Share(time, [&](std::size_t i) { return volts[i] > 2.0; }), "Sounds", "Silent");
        case Shows::Terminal: return OnOff(Share(time, [&](std::size_t i) { return volts[i] > 10.0; }), "On", "Off");
        case Shows::Contact:
            return OnOff(shown ? Share(time, [&](std::size_t i) { return (*shown)[i] > 0.5; }) : 0.0, "Pulled in", "Released");
        case Shows::Speed: {
            const double speed = shown ? shown->back() : 0.0;
            if (std::abs(speed) < 0.01) {
                return "Stands still at the end";
            }
            return std::string("Turns ") + (speed < 0.0 ? "backwards " : "") + "at " +
                   (part.rated > 0.0 ? std::to_string(std::lround(std::abs(speed) * part.rated)) + " rpm" : Percent(std::abs(speed)) + " of its speed") +
                   " at the end";
        }
        case Shows::Angle: {
            const auto angle = shown ? ServoAngle(time, *shown) : std::nullopt;
            return angle ? "Turned to " + std::to_string(std::lround(*angle)) + "° at the end" : "No signal";
        }
        case Shows::Tone: {
            const double hertz = ToneHertz(time, volts);
            return hertz > 0.0 ? "Sounds at " + std::to_string(std::lround(hertz)) + " Hz" : "Silent";
        }
        case Shows::Nothing: break;
    }
    return {};
}

/// Reads the digits from the currents of their segments. A circuit that lights one digit after
/// the other is so fast that the eye sees all of them, so this looks at short stretches of time.
Screen ReadDigits(const DigitDisplay& display, const Signals& signals, const std::vector<double>& time) {
    Screen out;
    out.reference = display.reference;
    out.kind = Screen::Kind::Digits;
    out.columns = static_cast<int>(display.currents.size());
    out.rows = 1;
    const double length = time.back() - time.front();
    const auto count = static_cast<std::size_t>(std::clamp(std::floor(length / 0.02), 1.0, 5000.0));
    // For each stretch the charge that flows through each segment
    std::vector<std::vector<double>> charge(count, std::vector<double>(display.currents.size() * 8));
    for (std::size_t digit = 0; digit < display.currents.size(); ++digit) {
        for (std::size_t segment = 0; segment < 8; ++segment) {
            const auto current = signals.find(display.currents[digit][segment]);
            for (std::size_t i = 1; current != signals.end() && i < time.size(); ++i) {
                const auto window = std::min(count - 1, static_cast<std::size_t>((time[i] - time.front()) / length * static_cast<double>(count)));
                charge[window][digit * 8 + segment] += std::max(0.0, current->second[i]) * (time[i] - time[i - 1]);
            }
        }
    }
    std::vector<std::string> contents;
    for (const auto& window : charge) {
        const double most = *std::ranges::max_element(window);
        std::string content;
        for (std::size_t digit = 0; digit < display.currents.size(); ++digit) {
            unsigned lit = 0;
            for (std::size_t segment = 0; segment < 8; ++segment) {
                const double amount = window[digit * 8 + segment];
                lit |= amount > 0.2 * most && amount > 5e-5 * length / static_cast<double>(count) ? 1U << segment : 0U;
            }
            content += "0123456789ABCDEF"[lit / 16];
            content += "0123456789ABCDEF"[lit % 16];
        }
        contents.push_back(std::move(content));
    }
    for (std::size_t i = 0; i < count; ++i) {
        // A stretch in which the digits change shows a mixture. It is left out.
        const bool isSteady = i + 1 == count ? count == 1 : contents[i] == contents[i + 1];
        if (isSteady && (out.frames.empty() || out.frames.back().content != contents[i])) {
            out.frames.push_back({time.front() + length * static_cast<double>(i) / static_cast<double>(count), contents[i]});
        }
    }
    if (out.frames.empty()) {
        out.frames.push_back({time.front(), contents.back()});
    }
    return out;
}

PartResult Summarize(const CircuitPart& part, const Signals& signals, const std::vector<double>& time) {
    PartResult out;
    out.reference = part.reference;
    out.description = part.description;
    out.limitOf = part.limitOf;
    out.limit = part.limit;
    const auto at = [&signals](const std::string& name) {
        const auto it = signals.find(name);
        return it == signals.end() ? nullptr : &it->second;
    };
    const auto* plus = at(part.plus);
    const auto* minus = at(part.minus);
    const auto* current = part.current.empty() ? nullptr : at(part.current);
    std::vector<double> volts(time.size());
    std::vector<double> amps(time.size());
    std::vector<double> watts(time.size());
    for (std::size_t i = 0; i < time.size(); ++i) {
        volts[i] = (plus ? (*plus)[i] : 0.0) - (minus ? (*minus)[i] : 0.0);
        amps[i] = part.resistance > 0.0 ? volts[i] / part.resistance : current ? (*current)[i] * part.currentSign : 0.0;
        watts[i] = volts[i] * amps[i];
    }
    out.peakVoltage = Largest(volts);
    out.peakCurrent = Largest(amps);
    out.power = part.power;
    out.averageProduct = Average(time, watts);
    if (part.power == CircuitPart::Power::Heat || part.power == CircuitPart::Power::Delivered) {
        out.averagePower = out.averageProduct;
    }
    out.state = StateOf(part, time, volts, amps, part.shown.empty() ? nullptr : at(part.shown));
    std::ranges::transform(amps, amps.begin(), [](double a) { return std::abs(a); });
    out.averageCurrent = Average(time, amps);
    // Heat builds up slowly, so averages count for power and current. Too much voltage harms at once.
    switch (part.limitOf) {
        case CircuitPart::Limit::Power: out.overLimit = out.averagePower.value_or(0.0) > part.limit; break;
        case CircuitPart::Limit::Current: out.overLimit = out.averageCurrent > part.limit; break;
        case CircuitPart::Limit::Voltage: out.overLimit = out.peakVoltage > part.limit; break;
        case CircuitPart::Limit::None: break;
    }
    return out;
}

} // namespace

std::string DigitText(std::string_view content) {
    static constexpr std::pair<unsigned, char> kLetters[] = {
        {0x00, ' '}, {0x3F, '0'}, {0x06, '1'}, {0x30, '1'}, {0x5B, '2'}, {0x4F, '3'}, {0x66, '4'}, {0x6D, '5'}, {0x7D, '6'}, {0x7C, '6'}, {0x07, '7'},
        {0x27, '7'}, {0x7F, '8'}, {0x6F, '9'}, {0x67, '9'}, {0x77, 'A'}, {0x39, 'C'}, {0x5E, 'd'}, {0x79, 'E'}, {0x71, 'F'}, {0x76, 'H'}, {0x38, 'L'},
        {0x73, 'P'}, {0x50, 'r'}, {0x3E, 'U'}, {0x54, 'n'}, {0x5C, 'o'}, {0x78, 't'}, {0x40, '-'}, {0x08, '_'}, {0x58, 'c'}, {0x74, 'h'}};
    std::string out;
    for (std::size_t i = 0; i + 1 < content.size(); i += 2) {
        const auto lit = static_cast<unsigned>(std::strtoul(std::string(content.substr(i, 2)).c_str(), nullptr, 16));
        const auto* letter = std::ranges::find(kLetters, lit & 0x7FU, &std::pair<unsigned, char>::first);
        out += letter == std::end(kLetters) ? '?' : letter->second;
        if (lit & 0x80U) {
            out += '.';
        }
    }
    return out;
}

namespace {

/// Runs a circuit in the program for simulations
class CircuitRun {
public:
    CircuitRun(const fs::path& program, const Circuit& circuit, std::chrono::milliseconds timeLimit,
               const SimulatorPlaces& places)
        : program_(program), circuit_(circuit), timeLimit_(std::move(timeLimit)), places_(places) {}

    kernel::Result<CircuitResult> Run();

private:
    using Res = kernel::Result<CircuitResult>;

    std::string AddController(const Controller& controller);
    std::string ReadCurves();

    const fs::path& program_;
    const Circuit& circuit_;
    std::chrono::milliseconds timeLimit_;
    const SimulatorPlaces& places_;
    fs::path executable_;
    std::optional<TemporaryFolder> folder_;
    nlohmann::json content_;
    kernel::Result<Output> output_;
    const Signals* signals_ = nullptr;
    CircuitResult out_;
};

kernel::Result<CircuitResult> CircuitRun::Run() {
    std::error_code ec;
    executable_ = fs::absolute(program_, ec);
    if (ec || !fs::is_regular_file(executable_, ec)) {
        return Res::Failure("The program that simulates circuits is missing. Install Spark Designer again");
    }
    folder_.emplace("spark3d_circuit_");
    if (folder_->Path().empty()) {
        return Res::Failure("No temporary folder could be created");
    }
    const fs::path job = folder_->Path() / "job.json";
    const fs::path result = folder_->Path() / "result.bin";
    {
        std::ofstream out(job, std::ios::binary);
        content_ = nlohmann::json{{"netlist", circuit_.netlist}, {"controllers", nlohmann::json::array()}, {"displays", nlohmann::json::array()}};
        for (const auto& controller : circuit_.controllers) {
            if (const std::string problem = AddController(controller); !problem.empty()) {
                return Res::Failure(problem);
            }
        }
        for (const auto& display : circuit_.displays) {
            content_["displays"].push_back(ToJson(display));
        }
        out << content_.dump();
        if (!out) {
            return Res::Failure("The circuit could not be written to the temporary folder");
        }
    }
    const int code = process::RunProcess(
        {process::PathToUtf8(executable_), process::PathToUtf8(job), process::PathToUtf8(result)}, {timeLimit_, folder_->Path()});
    if (code == process::kTimedOut) {
        return Res::Failure("The simulation did not finish in time. Try a shorter time");
    }
    if (!fs::exists(result, ec)) {
        return Res::Failure("The simulation stopped without a result (exit code " + std::to_string(code) + ")");
    }
    output_ = ReadOutput(result);
    if (!output_) {
        return Res::Failure(output_.error);
    }
    signals_ = &output_.value.signals;

    if (const std::string problem = ReadCurves(); !problem.empty()) {
        return Res::Failure(problem);
    }
    return Res::Success(std::move(out_));
}

std::string CircuitRun::AddController(const Controller& controller) {
    auto& j = content_["controllers"].emplace_back(ToJson(controller));
    if (controller.hex.empty()) {
        return {};
    }
    if (IsLogicController(controller.chip)) {
        j["plc"] = controller.hex;
        return {};
    }
    const auto own = folder_->Path() / ("chip" + std::to_string(content_["controllers"].size()));
    if (const auto* chip = Esp32ChipNamed(controller.chip)) {
        const auto files = PrepareEsp32(controller, *chip, executable_.parent_path() / "esp32", own);
        if (!files) {
            return files.error;
        }
        j["esp32"] = files.value;
        return {};
    }
    if (SimulatorOf(controller.chip) == ChipSimulator::Node) {
        const auto node = FindNode(places_.node);
        if (node.empty()) {
            return controller.reference +
                   " needs Node.js, a free program with which Spark Designer simulates the chip of a Raspberry Pi Pico. "
                   "Install it from nodejs.org";
        }
        const auto files = PreparePico(controller, node, executable_.parent_path() / "pico", own);
        if (!files) {
            return files.error;
        }
        j["pico"] = files.value;
        return {};
    }
    if (SimulatorOf(controller.chip) == ChipSimulator::Python) {
        if (!places_.allowsPrograms) {
            return "The program of " + controller.reference + " would really run on this computer, and nobody has allowed that yet";
        }
        const auto python = FindPython(places_.python);
        if (python.empty()) {
            return controller.reference + " needs Python, a free program that runs the programs of a Raspberry Pi. Install it from python.org";
        }
        const auto files = PreparePi(controller, circuit_, python, executable_.parent_path() / "pi", own);
        if (!files) {
            return files.error;
        }
        j["pi"] = files.value;
        return {};
    }
    const auto found = FindRenode(places_.renode);
    if (found.empty()) {
        return controller.reference + " needs Renode, a free program that simulates ARM and RISC-V chips. Install it from renode.io";
    }
    const auto files = PrepareRenode(controller, found, own);
    if (!files) {
        return files.error;
    }
    j["renode"] = files.value;
    return {};
}

std::string CircuitRun::ReadCurves() {
    out_.serial = std::move(output_.value.serial);
    out_.notes = std::move(output_.value.notes);
    out_.seconds = signals_->at("time");
    for (const auto& display : circuit_.digits) {
        out_.screens.push_back(ReadDigits(display, (*signals_), out_.seconds));
    }
    for (const auto& display : circuit_.displays) {
        Screen screen;
        screen.reference = display.reference;
        screen.kind = display.kind == ProgramDisplay::Kind::Text ? Screen::Kind::Text : Screen::Kind::Pixels;
        screen.columns = display.columns;
        screen.rows = display.rows;
        screen.frames = std::move(output_.value.screens[display.reference]);
        out_.screens.push_back(std::move(screen));
    }
    std::map<std::string, std::size_t> groups; // Where the part of a group is that has the most current so far
    for (const auto& part : circuit_.parts) {
        // A current that is not there must not pass for a current of zero.
        if (!part.current.empty() && !signals_->contains(part.current)) {
            return "The simulator gave no current for " + part.reference;
        }
        auto summary = Summarize(part, (*signals_), out_.seconds);
        if (!part.group.empty()) {
            if (const auto [group, isNew] = groups.try_emplace(part.group, out_.parts.size()); !isNew) {
                auto& most = out_.parts[group->second];
                const double product = most.averageProduct + summary.averageProduct;
                const auto power = most.averagePower && summary.averagePower ? std::optional(*most.averagePower + *summary.averagePower) : std::nullopt;
                if (summary.averageCurrent > most.averageCurrent) {
                    summary.state = most.state;
                    most = std::move(summary);
                }
                most.averageProduct = product;
                most.averagePower = power;
                continue;
            }
            const auto screen = std::ranges::find(out_.screens, part.reference, &Screen::reference);
            if (screen != out_.screens.end()) {
                summary.state = "Shows \"" + DigitText(screen->frames.back().content) + "\" at the end";
            }
        }
        out_.parts.push_back(std::move(summary));
    }
    for (const auto& [net, node] : circuit_.nodeOfNet) {
        if (node == "0") {
            out_.volts[net] = std::vector<double>(out_.seconds.size(), 0.0);
        } else if (const auto it = signals_->find(node); it != signals_->end()) {
            out_.volts[net] = it->second;
        }
    }
    if (const std::size_t every = out_.seconds.size() / kMostPoints + 1; every > 1) {
        const auto thin = [every](std::vector<double>& values) {
            const double last = values.back();
            for (std::size_t i = 0; i * every < values.size(); ++i) {
                values[i] = values[i * every];
            }
            values.resize((values.size() - 1) / every + 1);
            values.back() = last;
        };
        thin(out_.seconds);
        for (auto& [net, volts] : out_.volts) {
            thin(volts);
        }
    }
    return {};
}

} // namespace

kernel::Result<CircuitResult> RunCircuit(const fs::path& program, const Circuit& circuit, std::chrono::milliseconds timeLimit, const SimulatorPlaces& places) {
    return CircuitRun(program, circuit, std::move(timeLimit), places).Run();
}

} // namespace spark3d::electronics
