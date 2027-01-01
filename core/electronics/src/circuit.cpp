#include "spark3d/electronics/circuit.hpp"
#include "spark3d/package/json_numbers.hpp"

#include "component_models.hpp"
#include "controllers.hpp"
#include "displays.hpp"
#include "pi_computer.hpp"
#include "plc.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <optional>
#include <regex>
#include <set>
#include <utility>

namespace spark3d::electronics {

namespace {

constexpr double kMostSeconds = 1000.0;

/// The last part of a name such as "/power/VCC", in capitals.
std::string ShortName(const std::string& net) {
    const auto slash = net.rfind('/');
    return Upper(slash == std::string::npos ? net : net.substr(slash + 1));
}

/// The voltage in a name such as "+5V", "3V3", "-12V" or "VCC", or 0.
double SupplyVoltage(const std::string& net) {
    const std::string name = ShortName(net);
    static const std::regex pattern(R"(^([+-]?)(\d{1,2})(?:V(\d{1,2})?|\.(\d{1,2})V?)[A-Z_]*$)");
    std::smatch m;
    if (std::regex_match(name, m, pattern)) {
        const std::string fraction = m[3].matched ? m[3].str() : m[4].str();
        const double volts = std::stod(m[2]) + (fraction.empty() ? 0.0 : std::stod("0." + fraction));
        return m[1] == "-" ? -volts : volts;
    }
    if (name == "VCC" || name == "VBUS") {
        return 5.0;
    }
    if (name == "VDD") {
        return 3.3;
    }
    return 0.0;
}

std::string Join(const std::vector<std::string>& parts, const char* separator) {
    std::string out;
    for (const auto& part : parts) {
        out += (out.empty() ? "" : separator) + part;
    }
    return out;
}

} // namespace

std::optional<double> ParseQuantity(std::string_view text) {
    std::string clean(text);
    for (const auto& [from, to] : {std::pair<std::string, std::string>{"\xC2\xB5", "u"}, {"\xCE\xBC", "u"}, {",", "."},
                                   {"\xCE\xA9", "R"}, {"\xE2\x84\xA6", "R"}}) {
        for (auto at = clean.find(from); at != std::string::npos; at = clean.find(from, at + to.size())) {
            clean.replace(at, from.size(), to);
        }
    }
    static const std::regex pattern(
        R"(^\s*(\d*\.?\d*)\s*(meg|Meg|MEG|[pnumkKMGR])?(\d*)\s*(?:[Oo]hms?|OHMS?|[FHR])?(?:[\s/_;%-].*)?$)");
    std::smatch m;
    if (!std::regex_match(clean, m, pattern) || (m[1].length() == 0 && m[3].length() == 0) || m[1] == ".") {
        return std::nullopt;
    }
    const std::string whole = m[1].length() == 0 ? "0" : m[1].str();
    // "4k7" puts the prefix where the decimal point is.
    if (m[3].length() > 0 && (!m[2].matched || whole.find('.') != std::string::npos)) {
        return std::nullopt;
    }
    double value = 0.0;
    try {
        value = std::stod(m[3].length() > 0 ? whole + "." + m[3].str() : whole);
    } catch (const std::exception&) {
        return std::nullopt;
    }
    const std::string prefix = m[2];
    if (prefix.size() == 3) {
        return value * 1e6;
    }
    switch (prefix.empty() ? ' ' : prefix.front()) {
        case 'p': return value * 1e-12;
        case 'n': return value * 1e-9;
        case 'u': return value * 1e-6;
        case 'm': return value * 1e-3;
        case 'k':
        case 'K': return value * 1e3;
        case 'M': return value * 1e6;
        case 'G': return value * 1e9;
        default: return value;
    }
}

CircuitSetup SuggestSetup(const Device& device) {
    CircuitSetup out;
    std::map<std::string, std::size_t> pinCount;
    std::set<std::string> regulated;
    for (const auto& component : device.components) {
        for (const auto& pin : component.pins) {
            ++pinCount[pin.net];
        }
        if (const Pin* output = RegulatorOutput(component)) {
            regulated.insert(output->net);
        }
        if (IsPlc(component) || ChipOf(component) == kPiComputer) {
            out.seconds = 5.0; // What these do takes seconds.
        }
    }
    std::size_t most = 0;
    for (const auto& net : device.Nets()) {
        const std::string name = ShortName(net);
        const bool isGround = name == "0" || name == "VSS" || name.ends_with("GND") || name.starts_with("GND");
        if (isGround && pinCount[net] > most) {
            most = pinCount[net];
            out.ground = net;
        }
    }
    for (const auto& net : device.Nets()) {
        if (const double volts = SupplyVoltage(net); volts != 0.0 && !regulated.contains(net)) {
            out.supplies.push_back({net, volts});
        }
    }
    return out;
}

std::string Serialize(const CircuitSetup& setup) {
    nlohmann::json supplies = nlohmann::json::array();
    for (const auto& supply : setup.supplies) {
        supplies.push_back({{"net", supply.net}, {"volts", supply.volts}});
    }
    nlohmann::json programs = nlohmann::json::array();
    for (const auto& f : setup.firmware) {
        programs.push_back({{"component", f.reference}, {"name", f.name}, {"hertz", f.hertz}, {"hex", f.hex}});
    }
    nlohmann::json out{{"version", 1}, {"ground", setup.ground}, {"seconds", setup.seconds}, {"supplies", supplies}, {"programs", programs}};
    if (!setup.operations.empty()) {
        auto& operations = out["operations"] = nlohmann::json::array();
        for (const auto& o : setup.operations) {
            operations.push_back({{"component", o.reference}, {"position", o.position}, {"from", o.from}, {"until", o.until}});
        }
    }
    return out.dump();
}

kernel::Result<CircuitSetup> ParseCircuitSetup(std::string_view text) {
    using Res = kernel::Result<CircuitSetup>;
    try {
        const auto j = nlohmann::json::parse(text);
        if (package::WholeNumber(j.at("version")) != 1) {
            return Res::Failure("The circuit setup was made by a newer version of Spark Designer");
        }
        CircuitSetup out;
        out.ground = j.at("ground").get<std::string>();
        out.seconds = j.at("seconds").get<double>();
        for (const auto& item : j.at("supplies")) {
            out.supplies.push_back({item.at("net").get<std::string>(), item.at("volts").get<double>()});
        }
        for (const auto& item : j.value("programs", nlohmann::json::array())) {
            out.firmware.push_back({item.at("component").get<std::string>(), item.at("name").get<std::string>(),
                                    item.at("hex").get<std::string>(), item.at("hertz").get<double>()});
        }
        for (const auto& item : j.value("operations", nlohmann::json::array())) {
            out.operations.push_back({item.at("component").get<std::string>(), item.at("position").get<double>(), item.at("from").get<double>(),
                                      item.at("until").get<double>()});
        }
        return Res::Success(std::move(out));
    } catch (const nlohmann::json::exception&) {
        return Res::Failure("The circuit setup is damaged");
    }
}

namespace {

/// Makes the netlist of a device
class CircuitBuilding {
public:
    CircuitBuilding(const Device& device, const CircuitSetup& setup) : device_(device), setup_(setup) {}

    kernel::Result<Circuit> Run();

private:
    using Res = kernel::Result<Circuit>;

    bool IsNet(const std::string& net);
    /// Each device in an assembly has a ground of its own. It differs from the others by what the current loses in the wires.
    std::string GroundOf(const std::string& net);
    std::string Node(const Pin& pin);
    std::string AddComponents();
    void AddDisplaysAndLinks();
    kernel::Result<Circuit> AddSupplies();

    const Device& device_;
    const CircuitSetup& setup_;
    std::vector<std::string> nets_;
    Circuit out_;
    int free_ = 0;
    std::map<std::string, int> pinCount_;
    std::vector<const Component*> displays_;
    std::vector<const Component*> converters_;
    int id_ = 0;
    std::string rise_;
    int supply_ = 0;
};

kernel::Result<Circuit> CircuitBuilding::Run() {
    nets_ = device_.Nets();
    if (!IsNet(setup_.ground)) {
        return Res::Failure("Choose the connection that is the ground");
    }
    if (!(setup_.seconds > 0.0) || setup_.seconds > kMostSeconds) {
        return Res::Failure("The time must be more than 0 and at most 1000 seconds");
    }
    std::set<std::string> supplied;
    for (const auto& supply : setup_.supplies) {
        if (!IsNet(supply.net) || supply.net == setup_.ground || GroundOf(supply.net) == supply.net) {
            return Res::Failure("\"" + supply.net + "\" cannot be a supply. Choose another connection of the board");
        }
        if (!std::isfinite(supply.volts) || !supplied.insert(supply.net).second) {
            return Res::Failure("The supply of \"" + supply.net + "\" is not clear. Give it one voltage");
        }
    }

    out_.netlist.emplace_back("* Spark Designer device");
    int number = 0;
    for (const auto& net : nets_) {
        const std::string node = net == setup_.ground ? "0" : "n" + std::to_string(++number);
        out_.nodeOfNet[net] = node;
        if (node != "0") {
            // Keeps connections that lead nowhere at a defined voltage.
            out_.netlist.push_back("rleak" + std::to_string(number) + " " + node + " 0 1e9");
        }
    }

    for (const auto& component : device_.components) {
        for (const auto& pin : component.pins) {
            ++pinCount_[pin.net];
        }
    }
    if (const std::string problem = AddComponents(); !problem.empty()) {
        return Res::Failure(problem);
    }
    AddDisplaysAndLinks();

    // The supplies are switched on at the start, so charging capacitors can be seen.
    rise_ = SpiceNumber(setup_.seconds / 1000.0);
    return AddSupplies();
}

bool CircuitBuilding::IsNet(const std::string& net) {
    return std::ranges::find(nets_, net) != nets_.end();
}

std::string CircuitBuilding::GroundOf(const std::string& net) {
    const auto it = device_.groundOfNet.find(net);
    return it == device_.groundOfNet.end() ? setup_.ground : it->second;
}

std::string CircuitBuilding::Node(const Pin& pin) {
    const auto it = out_.nodeOfNet.find(pin.net);
    // A pin that is connected to nothing still needs a node of its own.
    return it != out_.nodeOfNet.end() ? it->second : "free" + std::to_string(++free_);
}

std::string CircuitBuilding::AddComponents() {
    for (const auto& component : device_.components) {
        if (HasNoFunction(component)) {
            continue;
        }
        if (ChipOf(component)) { // Before connectors: an Arduino on a board can be drawn as one.
            const auto firmware = std::ranges::find(setup_.firmware, component.reference, &Firmware::reference);
            if (firmware == setup_.firmware.end() || firmware->hex.empty()) {
                out_.leftOut.push_back({component.reference, "It has no program yet. Choose one to simulate it"});
                continue;
            }
            const std::string chip = *ChipOf(component);
            if (const auto program = ReadProgramFile(firmware->hex, chip); !program) {
                return component.reference + ": " + program.error;
            }
            if (!(firmware->hertz >= 1e4) || firmware->hertz > MostHertz(chip)) {
                return "The clock of " + component.reference + " must be between 0.01 and " +
                       std::to_string(std::lround(MostHertz(chip) / 1e6)) + " MHz";
            }
            AddController(out_, component, *firmware, ++id_, pinCount_, [this](const Pin& pin) { return Node(pin); });
            continue;
        }
        if (IsProgramDisplay(component)) {
            displays_.push_back(&component);
            continue;
        }
        if (IsProgramConverter(component)) {
            converters_.push_back(&component);
            continue;
        }
        if (component.isConnector) {
            continue;
        }
        const auto operation = std::ranges::find(setup_.operations, component.reference, &Operation::reference);
        auto model = ModelComponent(
            component, std::to_string(++id_), [this](const Pin& pin) { return Node(pin); },
            operation == setup_.operations.end() ? nullptr : &*operation);
        if (!model.leftOut.empty()) {
            out_.leftOut.push_back({component.reference, model.leftOut});
            continue;
        }
        std::ranges::move(model.lines, std::back_inserter(out_.netlist));
        std::ranges::move(model.parts, std::back_inserter(out_.parts));
        std::ranges::move(model.assumptions, std::back_inserter(out_.assumptions));
        std::ranges::move(model.digits, std::back_inserter(out_.digits));
    }
    return {};
}

void CircuitBuilding::AddDisplaysAndLinks() {
    for (const Component* display : displays_) {
        AddProgramDisplay(out_, device_, *display);
    }
    for (const Component* converter : converters_) {
        AddProgramConverter(out_, device_, *converter, ++id_);
    }
    for (int i = 1; i <= free_; ++i) {
        out_.netlist.push_back("rfree" + std::to_string(i) + " free" + std::to_string(i) + " 0 1e9");
    }

    int wire = 0;
    for (const auto& link : device_.links) {
        CircuitPart part;
        part.reference = link.name;
        part.description = "Wire";
        part.plus = out_.nodeOfNet.at(link.from);
        part.minus = out_.nodeOfNet.at(link.to);
        part.resistance = std::max(link.ohms, 1e-5);
        part.limit = link.amps;
        part.limitOf = link.amps > 0.0 ? CircuitPart::Limit::Current : CircuitPart::Limit::None;
        out_.netlist.push_back("rwire" + std::to_string(++wire) + " " + part.plus + " " + part.minus + " " + SpiceNumber(part.resistance));
        out_.parts.push_back(std::move(part));
    }
}

kernel::Result<Circuit> CircuitBuilding::AddSupplies() {
    for (const auto& [net, volts] : setup_.supplies) {
        const std::string name = "vsupply" + std::to_string(++supply_);
        const std::string to = out_.nodeOfNet.at(net);
        const std::string from = out_.nodeOfNet.at(GroundOf(net));
        out_.netlist.push_back(name + " " + name + "a " + from + " pwl(0 0 " + rise_ + " " + SpiceNumber(volts) + ")");
        out_.netlist.push_back("r" + name + " " + name + "a " + to + " 0.05");
        CircuitPart part;
        part.reference = net;
        part.description = "Supply";
        part.plus = to;
        part.minus = from;
        part.current = name + "#branch";
        part.currentSign = -1.0;
        part.power = CircuitPart::Power::Delivered;
        out_.parts.push_back(std::move(part));
    }

    std::vector<std::string> saved{"all"};
    for (const auto& part : out_.parts) {
        if (part.current.starts_with('@')) {
            saved.push_back(part.current);
        }
    }
    out_.netlist.push_back(".save " + Join(saved, " "));
    // Beside a program, short steps follow its pins closely. Long times get longer steps, so the
    // number of steps and the memory for them stay limited.
    double step = setup_.seconds / 1000.0;
    for (const auto& controller : out_.controllers) {
        // A logic controller only acts when one of its tasks starts.
        const double wanted = IsLogicController(controller.chip) ? PlcInterval(controller.hex) / 4.0 : 1e-6;
        step = std::min(step, std::max(wanted, setup_.seconds / 200000.0));
    }
    if (std::ranges::any_of(out_.controllers, [](const Controller& c) { return !c.hex.empty() && !IsLogicController(c.chip); })) {
        // Each exchange with Renode takes about a millisecond, and one with a Pico or an ESP32 much less.
        const bool isRenode = std::ranges::any_of(out_.controllers, [](const Controller& c) { return SimulatorOf(c.chip) == ChipSimulator::Renode; });
        // A Raspberry Pi is only asked when something happens.
        const bool isPi = std::ranges::all_of(out_.controllers, [](const Controller& c) {
            return SimulatorOf(c.chip) == ChipSimulator::Python || IsLogicController(c.chip);
        });
        step = isPi ? std::max(2e-6, setup_.seconds / 200000.0) : isRenode ? std::max(5e-6, setup_.seconds / 10000.0)
                                                                           : std::max(2e-6, setup_.seconds / 50000.0);
        for (auto& controller : out_.controllers) {
            controller.interval = step;
        }
    }
    out_.netlist.push_back(".tran " + rise_ + " " + SpiceNumber(setup_.seconds) + " 0 " + SpiceNumber(std::min(step, setup_.seconds / 1000.0)));
    out_.netlist.emplace_back(".end");
    return Res::Success(std::move(out_));
}

} // namespace

kernel::Result<Circuit> BuildCircuit(const Device& device, const CircuitSetup& setup) {
    return CircuitBuilding(device, setup).Run();
}

} // namespace spark3d::electronics
