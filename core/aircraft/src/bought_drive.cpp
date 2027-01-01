#include "spark3d/aircraft/bought_drive.hpp"

#include <algorithm>

namespace spark3d::aircraft {

namespace {

int SeriesOf(const hobby::Battery& battery, int cells) {
    return IsBareCell(battery) ? std::max(1, cells) : battery.series;
}

BatteryType TypeOf(hobby::Chemistry chemistry) {
    return BatteryTypeNamed(hobby::ChemistryName(chemistry)).value_or(BatteryType::LiPo);
}

} // namespace

bool IsBareCell(const hobby::Battery& battery) {
    return battery.plug.empty() && battery.series == 1;
}

Battery BatteryFrom(const hobby::Battery& battery, int cells) {
    const auto& usual = ChemistryOf(TypeOf(battery.chemistry));
    Battery out;
    out.type = usual.type;
    out.cells = SeriesOf(battery, cells);
    out.cellVoltage = usual.cellVoltage;
    out.usablePart = usual.usablePart;
    out.capacityMah = battery.capacityMah;
    const double ofCells = battery.cellResistanceMilliohm ? 1.0e-3 * *battery.cellResistanceMilliohm / battery.parallel
                                                          : usual.ohmMah / battery.capacityMah;
    out.resistanceOhm = ofCells * out.cells;
    return out;
}

double WeightFrom(const hobby::Battery& battery, int cells) {
    return 1.0e-3 * battery.product.weightG.value_or(0.0) * (IsBareCell(battery) ? SeriesOf(battery, cells) : 1);
}

Motor MotorFrom(const hobby::Motor& motor, const Motor& before) {
    return {motor.turnsPerVolt, motor.resistanceOhm.value_or(before.resistanceOhm), motor.noLoadCurrentA.value_or(before.noLoadCurrentA),
            motor.maxCurrentA.value_or(before.maxCurrentA)};
}

} // namespace spark3d::aircraft
