#include "spark3d/electronics/device.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <set>

namespace spark3d::electronics {

namespace {

using nlohmann::json;

/// Raise it when an older program could misread a new device.
constexpr int kDeviceVersion = 1;

json ToJson(const kernel::Vec3& v) {
    return json::array({v.x, v.y, v.z});
}

kernel::Vec3 ToVec3(const json& j) {
    return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()};
}

} // namespace

std::vector<std::string> Device::Nets() const {
    std::set<std::string> names;
    for (const auto& component : components) {
        for (const auto& pin : component.pins) {
            if (!pin.net.empty()) {
                names.insert(pin.net);
            }
        }
    }
    return {names.begin(), names.end()};
}

std::vector<const Component*> Device::Connectors() const {
    std::vector<const Component*> out;
    for (const auto& component : components) {
        if (component.isConnector) {
            out.push_back(&component);
        }
    }
    return out;
}

std::string Serialize(const Device& device) {
    json components = json::array();
    for (const auto& c : device.components) {
        json pins = json::array();
        for (const auto& p : c.pins) {
            pins.push_back({{"number", p.number}, {"name", p.name}, {"net", p.net}, {"at", ToJson(p.position)}});
        }
        components.push_back({{"reference", c.reference},
                              {"value", c.value},
                              {"package", c.package},
                              {"at", ToJson(c.position)},
                              {"onBottom", c.onBottom},
                              {"isConnector", c.isConnector},
                              {"pins", std::move(pins)}});
    }
    const json out{{"version", kDeviceVersion},
                   {"name", device.name},
                   {"size", json::array({device.size.u, device.size.v})},
                   {"thickness", device.thickness},
                   {"components", std::move(components)}};
    // A board can hold text that is not valid UTF-8, which must not stop the document from saving.
    return out.dump(-1, ' ', false, json::error_handler_t::replace);
}

kernel::Result<Device> ParseDevice(std::string_view text) try {
    using Res = kernel::Result<Device>;
    const json j = json::parse(text);
    if (package::WholeNumber(j.at("version")) > kDeviceVersion) {
        return Res::Failure("The electronic device was saved by a newer version of Spark Designer");
    }
    Device out;
    out.name = j.at("name").get<std::string>();
    out.size = {j.at("size").at(0).get<double>(), j.at("size").at(1).get<double>()};
    out.thickness = j.at("thickness").get<double>();
    for (const auto& c : j.at("components")) {
        Component component;
        component.reference = c.at("reference").get<std::string>();
        component.value = c.at("value").get<std::string>();
        component.package = c.at("package").get<std::string>();
        component.position = ToVec3(c.at("at"));
        component.onBottom = c.at("onBottom").get<bool>();
        component.isConnector = c.at("isConnector").get<bool>();
        for (const auto& p : c.at("pins")) {
            component.pins.push_back({p.at("number").get<std::string>(), p.at("name").get<std::string>(),
                                      p.at("net").get<std::string>(), ToVec3(p.at("at"))});
        }
        out.components.push_back(std::move(component));
    }
    return Res::Success(std::move(out));
} catch (const json::exception&) {
    return kernel::Result<Device>::Failure("The data of the electronic device is damaged");
}

} // namespace spark3d::electronics
