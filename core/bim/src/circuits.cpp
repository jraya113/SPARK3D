#include "spark3d/bim/circuits.hpp"

#include "spark3d/bim/equipment.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr const char* kCircuitClass = "IFCDISTRIBUTIONCIRCUIT.ELECTRICAL";
constexpr const char* kOwn = "SPARK3D circuit"; // What tells our circuits from those of other programs
constexpr const char* kOwnUs = "SPARK3D circuit 120 V";
constexpr double kLarge = 2000.0; // Watts. Such a machine has a circuit of its own.
constexpr double kSpare = 1.15;   // Of the length, for ways around doors
constexpr double kCopper = 0.0225; // Ohm mm2/m, warm: IEC 60364-5-52

struct Cable {
    double breaker = 0.0; // The largest for this cable
    double area = 0.0;    // mm2
    const char* name = "";
};
// IEC 60364-5-52, copper with PVC in conduits in the wall (B2, three loaded wires), and NEC 310.16 at 60 °C with 240.4(D)
constexpr std::array kMetric{Cable{10, 1.5, "1.5 mm²"}, Cable{13, 1.5, "1.5 mm²"}, Cable{16, 2.5, "2.5 mm²"}, Cable{20, 2.5, "2.5 mm²"},  Cable{25, 4.0, "4 mm²"},
                             Cable{32, 6.0, "6 mm²"},   Cable{40, 10.0, "10 mm²"}, Cable{50, 16.0, "16 mm²"}, Cable{63, 25.0, "25 mm²"}};
constexpr std::array kUs{Cable{15, 2.08, "AWG 14"}, Cable{20, 3.31, "AWG 12"}, Cable{30, 5.26, "AWG 10"}, Cable{40, 8.37, "AWG 8"}, Cable{50, 13.3, "AWG 6"}, Cable{60, 21.2, "AWG 4"}};

double Far(const IfcElement& a, const IfcElement& b) { // Along the walls
    const Vec3 p = a.bounds.Center();
    const Vec3 q = b.bounds.Center();
    return std::abs(p.x - q.x) + std::abs(p.y - q.y) + std::abs(p.z - q.z);
}

bool IsLight(const IfcElement& part) {
    return part.ifcClass.starts_with("IFCLIGHTFIXTURE");
}

/// Ordered from the board to the nearest one, and on to the nearest of the others
std::vector<const IfcElement*> InOrder(const IfcElement& board, std::vector<const IfcElement*> devices) {
    std::vector<const IfcElement*> out;
    const IfcElement* at = &board;
    while (!devices.empty()) {
        const auto next = std::min_element(devices.begin(), devices.end(), [&](const auto* a, const auto* b) { return Far(*at, *a) < Far(*at, *b); });
        at = *next;
        out.push_back(at);
        devices.erase(next);
    }
    return out;
}

template <std::size_t N>
const Cable* CableFor(const std::array<Cable, N>& cables, double breaker, double ohmsTimesArea, double most) {
    for (const auto& each : cables) {
        if (each.breaker >= breaker && ohmsTimesArea / each.area <= most) {
            return &each;
        }
    }
    return nullptr;
}

/// The breaker and the cable for what is on the circuit
void Dimension(Circuit& circuit, bool isUs, bool isLight) {
    circuit.phases = !isUs && circuit.load > 4600.0 ? 3 : 1;
    circuit.voltage = circuit.phases == 3 ? 400.0 : !isUs ? 230.0 : circuit.load >= kLarge && circuit.devices.size() == 1 ? 240.0 : 120.0;
    const double root = circuit.phases == 3 ? std::numbers::sqrt3 : 1.0;
    circuit.current = circuit.load / (circuit.voltage * root);
    circuit.mostDrop = isLight || isUs ? 3.0 : 5.0;
    const double least = isLight ? (isUs ? 15.0 : 10.0) : isUs ? 20.0 : 16.0;
    const auto choose = [&](const auto& cables) {
        const auto breaker = std::find_if(cables.begin(), cables.end(), [&](const Cable& each) { return each.breaker >= std::max(least, circuit.current); });
        const auto& chosen = breaker == cables.end() ? cables.back() : *breaker;
        circuit.breaker = chosen.breaker;
        const double ways = circuit.phases == 3 ? std::numbers::sqrt3 : 2.0;
        const double drop = 100.0 * ways * kCopper * circuit.length * circuit.current / circuit.voltage; // Percent times mm2
        const auto* cable = CableFor(cables, circuit.breaker, drop, circuit.mostDrop);
        const auto& used = cable ? *cable : cables.back();
        circuit.cable = used.name;
        circuit.drop = drop / used.area;
    };
    if (isUs) {
        choose(kUs);
    } else {
        choose(kMetric);
    }
}

bool IsOwn(const BuildingSystem& system) {
    return system.purpose == kOwn || system.purpose == kOwnUs;
}

class Wirer {
public:
    Wirer(IfcDocument& building, const CircuitRules& rules) : building_(building), rules_(rules) {}

    Result<bool> Run() {
        RemoveOwn();
        std::set<std::string> taken;
        for (const auto& system : building_.Systems()) {
            if (system.kind == kCircuitClass) {
                taken.insert(system.id);
            }
        }
        std::vector<const IfcElement*> boards;
        std::vector<const IfcElement*> devices;
        for (const auto& part : building_.Elements()) {
            const auto* kind = EquipmentKindOf(part);
            if (kind && kind->service == Service::Power && kind->isSource) {
                boards.push_back(&part);
            } else if (kind && PowerOf(part) > 0.0 && std::none_of(part.systems.begin(), part.systems.end(), [&](const auto& id) { return taken.contains(id); })) {
                devices.push_back(&part);
            }
        }
        if (boards.empty() || devices.empty()) {
            return Result<bool>::Failure(boards.empty() ? "The building needs a distribution board. Add one with Equipment." : "The building has no sockets, lights or machines without a circuit.");
        }
        std::map<const IfcElement*, std::vector<const IfcElement*>> byBoard;
        for (const auto* device : devices) {
            const auto far = [&](const IfcElement* board) { return Far(*board, *device) + (board->levelGlobalId == device->levelGlobalId ? 0.0 : 1000.0); };
            byBoard[*std::min_element(boards.begin(), boards.end(), [&](const auto* a, const auto* b) { return far(a) < far(b); })].push_back(device);
        }
        for (const auto* board : boards) {
            Wire(*board, byBoard[board]);
        }
        for (auto& part : building_.EditElements()) {
            if (const auto found = given_.find(part.globalId); found != given_.end()) {
                part.systems.insert(part.systems.end(), found->second.begin(), found->second.end());
            }
        }
        return Result<bool>::Success(true);
    }

private:
    void RemoveOwn() {
        std::set<std::string> gone;
        for (const auto& system : building_.Systems()) {
            if (IsOwn(system)) {
                gone.insert(system.id);
            }
        }
        std::erase_if(building_.EditSystems(), IsOwn);
        for (auto& part : building_.EditElements()) {
            std::erase_if(part.systems, [&](const auto& id) { return gone.contains(id); });
        }
    }

    void Wire(const IfcElement& board, const std::vector<const IfcElement*>& devices) {
        std::vector<const IfcElement*> lights;
        std::vector<const IfcElement*> others;
        for (const auto* device : devices) {
            if (PowerOf(*device) >= kLarge) {
                Add(board, device->name, {device});
            } else {
                (IsLight(*device) ? lights : others).push_back(device);
            }
        }
        const double volts = rules_.isUs ? 120.0 : 230.0;
        Fill(board, "Lights ", InOrder(board, lights), std::max(1, rules_.lights), 0.8 * volts * (rules_.isUs ? 15.0 : 10.0));
        Fill(board, "Sockets ", InOrder(board, others), std::max(1, rules_.sockets), 0.8 * volts * (rules_.isUs ? 20.0 : 16.0));
    }

    void Fill(const IfcElement& board, const std::string& name, const std::vector<const IfcElement*>& devices, int most, double mostLoad) {
        std::vector<const IfcElement*> now;
        double load = 0.0;
        int number = 0;
        const auto close = [&]() {
            if (!now.empty()) {
                Add(board, name + std::to_string(++number), now);
            }
            now.clear();
            load = 0.0;
        };
        for (const auto* device : devices) {
            const double own = PowerOf(*device);
            if (static_cast<int>(now.size()) >= most || (!now.empty() && load + own > mostLoad)) {
                close();
            }
            now.push_back(device);
            load += own;
        }
        close();
    }

    void Add(const IfcElement& board, const std::string& name, const std::vector<const IfcElement*>& devices) {
        std::string id;
        do {
            id = "CIRCUIT_" + std::to_string(++number_);
        } while (std::any_of(building_.Systems().begin(), building_.Systems().end(), [&](const auto& each) { return each.id == id; }));
        building_.EditSystems().push_back({id, name, kCircuitClass, rules_.isUs ? kOwnUs : kOwn});
        given_[board.globalId].push_back(id);
        for (const auto* device : devices) {
            given_[device->globalId].push_back(id);
        }
    }

    IfcDocument& building_;
    const CircuitRules& rules_;
    std::map<std::string, std::vector<std::string>> given_; // By part. Its place in the list may not change before the end.
    int number_ = 0;
};

} // namespace

Result<bool> MakeCircuits(IfcDocument& building, const CircuitRules& rules) {
    IfcDocument trial = building;
    if (const auto done = Wirer(trial, rules).Run(); !done) {
        return done;
    }
    building = std::move(trial);
    return Result<bool>::Success(true);
}

std::vector<Circuit> CircuitsOf(const IfcDocument& building) {
    std::map<std::string_view, std::vector<const IfcElement*>> members;
    for (const auto& part : building.Elements()) {
        for (const auto& id : part.systems) {
            members[id].push_back(&part);
        }
    }
    std::vector<Circuit> out;
    for (const auto& system : building.Systems()) {
        if (system.kind != kCircuitClass) {
            continue;
        }
        const IfcElement* board = nullptr;
        std::vector<const IfcElement*> devices;
        for (const auto* part : members[system.id]) {
            const auto* kind = EquipmentKindOf(*part);
            if (kind && kind->service == Service::Power && kind->isSource) {
                board = part;
            } else {
                devices.push_back(part);
            }
        }
        if (devices.empty()) {
            continue;
        }
        Circuit circuit;
        circuit.id = system.id;
        circuit.name = system.name;
        circuit.board = board ? board->name : std::string();
        const IfcElement* at = board;
        for (const auto* device : board ? InOrder(*board, devices) : devices) {
            circuit.devices.push_back(device->globalId);
            circuit.load += PowerOf(*device);
            circuit.length += at ? Far(*at, *device) * kSpare : 0.0;
            at = device;
        }
        Dimension(circuit, system.purpose == kOwnUs, std::all_of(devices.begin(), devices.end(), [](const auto* each) { return IsLight(*each); }));
        out.push_back(std::move(circuit));
    }
    return out;
}

} // namespace spark3d::bim
