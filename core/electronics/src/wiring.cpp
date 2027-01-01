#include "spark3d/electronics/wiring.hpp"
#include "spark3d/package/json_numbers.hpp"

#include "component_models.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <utility>

namespace spark3d::electronics {

namespace {

using nlohmann::json;

constexpr int kWiringVersion = 1;

json ToJson(const WireEnd& end) {
    return json::array({end.device, end.connector, end.pin});
}

WireEnd ToEnd(const json& j) {
    return {j.at(0).get<std::string>(), j.at(1).get<std::string>(), j.at(2).get<std::string>()};
}

std::string NetName(const PlacedDevice& placed, const std::string& net) {
    return placed.name + "/" + net;
}

std::string PartName(const PlacedDevice& placed, const std::string& reference) {
    // The letters at the start of a reference tell what kind of component it is, so they stay there.
    return reference + " (" + placed.name + ")";
}

/// Connections that are joined by wires, as groups.
class Groups {
public:
    std::string Of(const std::string& net) {
        auto& parent = parents_.try_emplace(net, net).first->second;
        if (parent != net) {
            parent = Of(std::string(parent));
        }
        return parent;
    }
    void Join(const std::string& a, const std::string& b) {
        const std::string first = Of(a);
        const std::string second = Of(b);
        parents_[second] = first;
    }

private:
    std::map<std::string, std::string> parents_;
};

/// Of the supplies on connections that wires join, only the first one stays.
void KeepOneSupply(std::vector<Supply>& supplies, Groups& groups) {
    std::set<std::string> fed;
    std::erase_if(supplies, [&](const Supply& s) { return !fed.insert(groups.Of(s.net)).second; });
}

} // namespace

std::string Serialize(const std::vector<Wire>& wires) {
    json list = json::array();
    for (const auto& w : wires) {
        json item{{"from", ToJson(w.from)}, {"to", ToJson(w.to)}, {"area", w.area}, {"meters", w.meters}};
        if (!w.harness.empty()) {
            item["harness"] = w.harness;
            item["harnessWire"] = w.harnessWire;
        }
        list.push_back(std::move(item));
    }
    return json{{"version", kWiringVersion}, {"wires", std::move(list)}}.dump(-1, ' ', false, json::error_handler_t::replace);
}

kernel::Result<std::vector<Wire>> ParseWires(std::string_view text) try {
    using Res = kernel::Result<std::vector<Wire>>;
    const json j = json::parse(text);
    if (package::WholeNumber(j.at("version")) > kWiringVersion) {
        return Res::Failure("The wiring was saved by a newer version of Spark Designer");
    }
    std::vector<Wire> out;
    for (const auto& item : j.at("wires")) {
        out.push_back({ToEnd(item.at("from")), ToEnd(item.at("to")), item.at("area").get<double>(), item.at("meters").get<double>(),
                       item.value("harness", std::string()), package::WholeNumber(item, "harnessWire", 0)});
    }
    return Res::Success(std::move(out));
} catch (const json::exception&) {
    return kernel::Result<std::vector<Wire>>::Failure("The data of the wiring is damaged");
}

double WireResistance(double area, double meters) {
    constexpr double kWarmCopper = 0.0193; // Ohm mm^2/m at 50 degrees Celsius
    return kWarmCopper * meters / area;
}

double WireCurrentLimit(double area) {
    // One core in free air at 30 degrees Celsius: DIN VDE 0298-4, and DIN VDE 0891-1 below 0.5 mm^2.
    static constexpr std::array<std::pair<double, double>, 14> kLimits{{{0.08, 3.0}, {0.14, 4.5}, {0.25, 7.0}, {0.34, 8.0}, {0.5, 12.0},
                                                                        {0.75, 15.0}, {1.0, 19.0}, {1.5, 24.0}, {2.5, 32.0}, {4.0, 42.0},
                                                                        {6.0, 54.0}, {10.0, 73.0}, {16.0, 98.0}, {25.0, 129.0}}};
    double amps = 0.0;
    for (const auto& [size, most] : kLimits) {
        if (size <= area * (1.0 + 1e-9)) {
            amps = most;
        }
    }
    return amps;
}

namespace {

/// Joins devices by their wires
class DeviceWiring {
public:
    DeviceWiring(const std::vector<PlacedDevice>& devices, const std::vector<Wire>& wires) : devices_(devices), wires_(wires) {}

    kernel::Result<WiredSystem> Run();

private:
    using Res = kernel::Result<WiredSystem>;

    void AddDevices();
    std::string AddWires();

    const std::vector<PlacedDevice>& devices_;
    const std::vector<Wire>& wires_;
    WiredSystem out_;
    std::vector<Supply> supplies_;
    std::vector<std::string> grounds_; // In the order of the devices
    double seconds_ = 0.0;
    Groups groups_;
    std::set<std::string> wired_; // Devices with at least one wire
    int number_ = 0;
};

kernel::Result<WiredSystem> DeviceWiring::Run() {
    if (devices_.empty()) {
        return Res::Failure("There is no electronic device in this assembly");
    }
    AddDevices();
    out_.setup.seconds = seconds_;

    if (const std::string problem = AddWires(); !problem.empty()) {
        return Res::Failure(problem);
    }

    // Everything is measured from one ground: that of the first device that has one.
    std::string main;
    for (std::size_t i = 0; i < devices_.size(); ++i) {
        const auto& ground = grounds_[i];
        if (ground.empty()) {
            out_.notes.push_back("The ground of " + devices_[i].name +
                                 " is not known. Choose it with Simulate Circuit in the document of this device.");
        } else if (main.empty()) {
            main = ground;
        } else if (wired_.contains(devices_[i].id) && groups_.Of(ground) != groups_.Of(main)) {
            out_.notes.push_back(devices_[i].name + " has no ground wire to " + main.substr(0, main.find('/')) + ".");
        }
        if (devices_.size() > 1 && !wired_.contains(devices_[i].id)) {
            out_.notes.push_back("No wire leads to " + devices_[i].name + ".");
        }
    }
    out_.setup.ground = main;

    // A device that was tried alone had its own supply. In the assembly a wire brings that voltage.
    std::set<std::string> fed;
    for (const auto& component : out_.device.components) {
        if (const Pin* output = RegulatorOutput(component)) {
            fed.insert(groups_.Of(output->net));
        } else if (IsBattery(component)) {
            for (const auto& pin : component.pins) {
                fed.insert(groups_.Of(pin.net));
            }
        }
    }
    std::ranges::copy_if(supplies_, std::back_inserter(out_.setup.supplies), [&](const Supply& s) { return !fed.contains(groups_.Of(s.net)); });
    KeepOneSupply(out_.setup.supplies, groups_);
    return Res::Success(std::move(out_));
}

void DeviceWiring::AddDevices() {
    for (const auto& placed : devices_) {
        const auto setup = placed.setup ? *placed.setup : SuggestSetup(placed.device);
        for (auto component : placed.device.components) {
            for (auto& pin : component.pins) {
                // A wire can also go to a pin that is connected to nothing on the board.
                pin.net = NetName(placed, pin.net.empty() ? "unconnected-(" + component.reference + "-Pad" + pin.number + ")" : pin.net);
            }
            component.reference = PartName(placed, component.reference);
            out_.device.components.push_back(std::move(component));
        }
        const std::string ground = setup.ground.empty() ? std::string() : NetName(placed, setup.ground);
        grounds_.push_back(ground);
        for (const auto& net : placed.device.Nets()) {
            if (!ground.empty()) {
                out_.device.groundOfNet[NetName(placed, net)] = ground;
            }
        }
        for (const auto& supply : setup.supplies) {
            supplies_.push_back({NetName(placed, supply.net), supply.volts});
        }
        for (auto firmware : setup.firmware) {
            firmware.reference = PartName(placed, firmware.reference);
            out_.setup.firmware.push_back(std::move(firmware));
        }
        for (auto operation : setup.operations) {
            operation.reference = PartName(placed, operation.reference);
            out_.setup.operations.push_back(std::move(operation));
        }
        seconds_ = std::max(seconds_, setup.seconds);
    }
}

std::string DeviceWiring::AddWires() {
    for (const auto& wire : wires_) {
        const std::string name = "Wire " + std::to_string(++number_);
        std::array<std::string, 2> nets;
        std::array<std::string, 2> places;
        for (std::size_t i = 0; i < 2; ++i) {
            const WireEnd& end = i == 0 ? wire.from : wire.to;
            const auto placed = std::ranges::find(devices_, end.device, &PlacedDevice::id);
            if (placed == devices_.end()) {
                return name + " leads to a device that is not in the assembly any more";
            }
            const std::string reference = PartName(*placed, end.connector);
            for (const auto& component : out_.device.components) {
                const auto pin = component.reference == reference ? std::ranges::find(component.pins, end.pin, &Pin::number) : component.pins.end();
                if (pin != component.pins.end()) {
                    nets[i] = pin->net;
                    break;
                }
            }
            if (nets[i].empty()) {
                return name + " leads to pin " + end.pin + " of " + reference + ", which is not there any more";
            }
            places[i] = placed->name + " " + end.connector + "." + end.pin;
            wired_.insert(placed->id);
        }
        if (wire.from == wire.to) {
            return name + " starts and ends at the same pin";
        }
        if (!(wire.area > 0.0) || !(wire.meters > 0.0) || !std::isfinite(wire.area) || !std::isfinite(wire.meters)) {
            return name + " needs a length and a cross-section";
        }
        groups_.Join(nets[0], nets[1]);
        out_.device.links.push_back({name + ": " + places[0] + " to " + places[1], nets[0], nets[1], WireResistance(wire.area, wire.meters),
                                     WireCurrentLimit(wire.area)});
    }
    return {};
}

} // namespace

kernel::Result<WiredSystem> ConnectDevices(const std::vector<PlacedDevice>& devices, const std::vector<Wire>& wires) {
    return DeviceWiring(devices, wires).Run();
}

std::string WireListCsv(
    const std::vector<PlacedDevice>& devices, const std::vector<Wire>& wires, const std::map<std::string, std::string>& harnesses) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    const auto text = [&out](const std::string& value) {
        out << '"';
        for (const char c : value) {
            out << (c == '"' ? "\"\"" : std::string(1, c));
        }
        out << "\",";
    };
    const auto end = [&](const WireEnd& e) {
        const auto device = std::ranges::find(devices, e.device, &PlacedDevice::id);
        std::string net;
        if (device != devices.end()) {
            const auto& components = device->device.components;
            if (const auto connector = std::ranges::find(components, e.connector, &Component::reference); connector != components.end()) {
                if (const auto pin = std::ranges::find(connector->pins, e.pin, &Pin::number); pin != connector->pins.end()) {
                    net = pin->net.starts_with("unconnected-") ? "" : pin->net;
                }
            }
        }
        text(device == devices.end() ? "?" : device->name);
        text(e.connector);
        text(e.pin);
        text(net);
    };
    out << "Wire,From device,Connector,Pin,Connection,To device,Connector,Pin,Connection,Runs in,Copper (mm2),Length (mm)\n";
    std::map<double, std::pair<int, double>> totals; // Number and length by copper
    int number = 0;
    for (const auto& wire : wires) {
        out << ++number << ',';
        end(wire.from);
        end(wire.to);
        const auto harness = harnesses.find(wire.harness);
        text(wire.harness.empty()         ? ""
             : harness == harnesses.end() ? "?"
                                          : harness->second + ", wire " + std::to_string(wire.harnessWire + 1));
        out << wire.area << ',' << std::fixed << std::setprecision(1) << wire.meters * 1000.0 << std::defaultfloat << std::setprecision(6) << '\n';
        auto& [count, meters] = totals[wire.area];
        ++count;
        meters += wire.meters;
    }
    out << "\nCopper (mm2),Wires,Total length (m)\n";
    for (const auto& [area, total] : totals) {
        out << area << ',' << total.first << ',' << std::fixed << std::setprecision(3) << total.second << std::defaultfloat << std::setprecision(6) << '\n';
    }
    return out.str();
}

CircuitSetup UseSavedSetup(const WiredSystem& system, const CircuitSetup& saved) {
    const auto nets = system.device.Nets();
    const auto isNet = [&nets](const std::string& net) { return std::ranges::binary_search(nets, net); };
    CircuitSetup out = saved;
    if (!isNet(out.ground)) {
        out.ground = system.setup.ground;
    }
    std::erase_if(out.supplies, [&isNet](const Supply& s) { return !isNet(s.net); });
    // Wires may have been added since then.
    Groups groups;
    for (const auto& link : system.device.links) {
        groups.Join(link.from, link.to);
    }
    KeepOneSupply(out.supplies, groups);
    std::erase_if(out.firmware, [&system](const Firmware& f) {
        return std::ranges::find(system.device.components, f.reference, &Component::reference) == system.device.components.end();
    });
    for (const auto& firmware : system.setup.firmware) {
        if (std::ranges::find(out.firmware, firmware.reference, &Firmware::reference) == out.firmware.end()) {
            out.firmware.push_back(firmware);
        }
    }
    std::erase_if(out.operations, [&system](const Operation& o) {
        return std::ranges::find(system.device.components, o.reference, &Component::reference) == system.device.components.end();
    });
    for (const auto& operation : system.setup.operations) {
        if (std::ranges::find(out.operations, operation.reference, &Operation::reference) == out.operations.end()) {
            out.operations.push_back(operation);
        }
    }
    return out;
}

CircuitSetup SetupToSave(const WiredSystem& system, const CircuitSetup& setup) {
    CircuitSetup out = setup;
    std::erase_if(out.firmware, [&system](const Firmware& f) {
        const auto own = std::ranges::find(system.setup.firmware, f.reference, &Firmware::reference);
        return own != system.setup.firmware.end() && own->hex == f.hex && std::abs(own->hertz - f.hertz) < 1.0;
    });
    return out;
}

} // namespace spark3d::electronics
