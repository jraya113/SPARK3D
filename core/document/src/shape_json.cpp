#include "shape_json.hpp"

#include "json_names.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/layup.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

using nlohmann::json;

namespace {

constexpr std::array kConnectorNames{"none", "oneRow", "twoRows", "round"};
static_assert(kConnectorNames.size() == static_cast<std::size_t>(generators::kConnectorKinds));

} // namespace

json ToJson(const freeform::Cage& cage) {
    json points = json::array();
    for (const auto& p : cage.points) {
        points.push_back(json::array({Finite(p.x), Finite(p.y), Finite(p.z)}));
    }
    json out{{"points", points}, {"faces", cage.faces}, {"creases", cage.creases}};
    if (!cage.frozen.empty()) {
        out["frozen"] = cage.frozen;
    }
    if (cage.symmetry) {
        const auto& [o, n, x] = *cage.symmetry;
        out["symmetry"] = {Finite(o.x), Finite(o.y), Finite(o.z), Finite(n.x), Finite(n.y), Finite(n.z)};
    }
    return out;
}

freeform::Cage CageFrom(const json& j) {
    freeform::Cage cage;
    for (const auto& p : j.at("points")) {
        cage.points.push_back({p.at(0).get<double>(), p.at(1).get<double>(), p.at(2).get<double>()});
    }
    for (const auto& face : j.at("faces")) {
        cage.faces.push_back(package::WholeNumbers(face));
    }
    for (const auto& c : j.value("creases", json::array())) {
        cage.creases.push_back(freeform::EdgeOf(package::WholeNumber(c.at(0)), package::WholeNumber(c.at(1))));
    }
    std::sort(cage.creases.begin(), cage.creases.end());
    cage.frozen = package::WholeNumbers(j.value("frozen", json::array()));
    std::sort(cage.frozen.begin(), cage.frozen.end());
    if (const auto plane = j.find("symmetry"); plane != j.end()) {
        const auto at = [&](std::size_t i) { return plane->at(i).get<double>(); };
        cage.symmetry = kernel::Plane3{{at(0), at(1), at(2)}, {at(3), at(4), at(5)}, {}};
    }
    return cage;
}

json ToJson(const generators::HarnessPlan& plan) {
    const auto nameOf = [&](int index) {
        return index >= 0 && index < static_cast<int>(plan.connectors.size()) ? plan.connectors[static_cast<std::size_t>(index)].name
                                                                              : std::string();
    };
    json j{{"connectors", json::array()}, {"wires", json::array()}};
    for (const auto& c : plan.connectors) {
        j["connectors"].push_back({{"name", c.name}, {"end", c.end}, {"kind", kConnectorNames.at(static_cast<std::size_t>(c.kind))}, {"pins", c.pins}});
        if (!c.part.empty()) {
            j["connectors"].back()["part"] = c.part;
        }
    }
    for (const auto& w : plan.wires) {
        j["wires"].push_back({{"name", w.name}, {"from", nameOf(w.from)}, {"fromPin", w.fromPin}, {"to", nameOf(w.to)}, {"toPin", w.toPin}, {"area", w.area}});
        if (!w.color.empty()) {
            j["wires"].back()["color"] = w.color;
        }
        if (!w.signal.empty()) {
            j["wires"].back()["signal"] = w.signal;
        }
    }
    return j;
}

generators::HarnessPlan HarnessFrom(const json& j) {
    generators::HarnessPlan plan;
    std::set<int> withPins;
    for (const auto& c : j.at("connectors")) {
        generators::PlanConnector connector;
        const auto index = static_cast<int>(plan.connectors.size());
        connector.name = c.at("name").get<std::string>();
        connector.end = package::WholeNumber(c, "end", index);
        const auto kind = std::find(kConnectorNames.begin(), kConnectorNames.end(), c.value("kind", std::string("oneRow")));
        if (kind == kConnectorNames.end()) {
            throw std::runtime_error("unknown kind of connector");
        }
        connector.kind = static_cast<generators::ConnectorKind>(kind - kConnectorNames.begin());
        connector.part = c.value("part", std::string());
        if (const auto pins = c.find("pins"); pins != c.end()) {
            connector.pins = pins->is_string() ? generators::PinsFrom(pins->get<std::string>()) : pins->get<std::vector<std::string>>();
            withPins.insert(index);
        }
        plan.connectors.push_back(std::move(connector));
    }
    for (const auto& w : j.at("wires")) {
        generators::PlanWire wire;
        wire.name = w.value("name", "W" + std::to_string(plan.wires.size() + 1));
        const auto read = [&](const char* key, const char* pinKey, int& index, std::string& pin) {
            const auto name = w.at(key).get<std::string>();
            const auto it = std::find_if(plan.connectors.begin(), plan.connectors.end(), [&](const auto& c) { return c.name == name; });
            if (it == plan.connectors.end()) {
                throw std::runtime_error("there is no connector " + name);
            }
            index = static_cast<int>(it - plan.connectors.begin());
            pin = w.at(pinKey).get<std::string>();
            if (!withPins.contains(index) && std::find(it->pins.begin(), it->pins.end(), pin) == it->pins.end()) {
                it->pins.push_back(pin);
            }
        };
        read("from", "fromPin", wire.from, wire.fromPin);
        read("to", "toPin", wire.to, wire.toPin);
        wire.area = w.value("area", wire.area);
        wire.color = w.value("color", std::string());
        wire.signal = w.value("signal", std::string());
        plan.wires.push_back(std::move(wire));
    }
    return plan;
}

json ToJson(const Layup& layup) {
    json j = json::array();
    for (const auto& ply : layup.plies) {
        j.push_back({{"material", ply.material}, {"thickness", ply.thickness}, {"angle", ply.angle}});
        if (ply.boundary >= 0) {
            j.back()["boundary"] = ply.boundary;
        }
    }
    return j;
}

Layup LayupFrom(const json& j) {
    Layup layup;
    if (!j.is_array() || j.size() > kMostPlies) {
        throw std::runtime_error("the layers are not a list, or too many");
    }
    for (const auto& p : j) {
        LayupPly ply;
        ply.material = p.value("material", std::string());
        ply.thickness = p.at("thickness").get<double>();
        ply.angle = p.value("angle", 0.0);
        ply.boundary = std::max(-1, package::WholeNumber(p, "boundary", -1));
        layup.plies.push_back(std::move(ply));
    }
    return layup;
}

std::string SerializeHarness(const generators::HarnessPlan& plan) {
    return ToJson(plan).dump();
}

kernel::Result<generators::HarnessPlan> ParseHarness(std::string_view text) {
    using Out = kernel::Result<generators::HarnessPlan>;
    try {
        return Out::Success(HarnessFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The wires are damaged: ") + ex.what());
    }
}

std::string SerializeLayup(const Layup& layup) {
    return ToJson(layup).dump();
}

kernel::Result<Layup> ParseLayup(std::string_view text) {
    using Out = kernel::Result<Layup>;
    try {
        return Out::Success(LayupFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The layers are damaged: ") + ex.what());
    }
}

std::string SerializeCage(const freeform::Cage& cage) {
    return ToJson(cage).dump();
}

kernel::Result<freeform::Cage> ParseCage(std::string_view text) {
    using Out = kernel::Result<freeform::Cage>;
    try {
        return Out::Success(CageFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The form is damaged: ") + ex.what());
    }
}

} // namespace spark3d::document
