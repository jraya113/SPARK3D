#include "drive_json.hpp"

#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <stdexcept>
#include <utility>

namespace spark3d::aircraft {

using json = nlohmann::json;

ElectricDrive ReadDrive(const json& in, int motors) {
    ElectricDrive out;
    out.motorCount = motors;
    const json& motor = in.at("motor");
    out.motor = {motor.at("turnsPerVolt").get<double>(), motor.at("resistanceOhm").get<double>(),
                 motor.at("noLoadCurrentA").get<double>(), motor.at("maxCurrentA").get<double>()};
    const json& propeller = in.at("propeller");
    out.propeller.diameterMm = propeller.at("diameterMm").get<double>();
    for (const json& point : propeller.at("points")) {
        if (!point.is_array() || point.size() != 3) {
            throw std::runtime_error("A test value of the propeller needs three numbers");
        }
        out.propeller.points.push_back({point[0].get<double>(), point[1].get<double>(), point[2].get<double>()});
    }
    const json& battery = in.at("battery");
    out.battery = {package::WholeNumber(battery.at("cells")), battery.at("cellVoltage").get<double>(),
                   battery.at("capacityMah").get<double>(), battery.at("resistanceOhm").get<double>(),
                   battery.at("usablePart").get<double>()};
    return out;
}

json MotorJson(const Motor& motor) {
    return {{"turnsPerVolt", motor.turnsPerVolt},
            {"resistanceOhm", motor.resistanceOhm},
            {"noLoadCurrentA", motor.noLoadCurrentA},
            {"maxCurrentA", motor.maxCurrentA}};
}

json PropellerJson(const Propeller& propeller) {
    json points = json::array();
    for (const auto& p : propeller.points) {
        points.push_back({p.advanceRatio, p.thrustCoefficient, p.powerCoefficient});
    }
    return {{"diameterMm", propeller.diameterMm}, {"points", std::move(points)}};
}

json BatteryJson(const Battery& battery) {
    return {{"cells", battery.cells},
            {"cellVoltage", battery.cellVoltage},
            {"capacityMah", battery.capacityMah},
            {"resistanceOhm", battery.resistanceOhm},
            {"usablePart", battery.usablePart}};
}

json DriveJson(const Motor& motor, const Propeller& propeller, const Battery& battery) {
    return {{"motor", MotorJson(motor)}, {"propeller", PropellerJson(propeller)}, {"battery", BatteryJson(battery)}};
}

} // namespace spark3d::aircraft
