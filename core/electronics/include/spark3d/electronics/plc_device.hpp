#pragma once

#include "spark3d/electronics/kicad_device.hpp"

namespace spark3d::electronics {

/// The terminals of a programmable logic controller besides those for its supply.
struct PlcTerminals {
    int inputs = 8;  // I0.0, I0.1 and so on
    int outputs = 6; // Q0.0, Q0.1 and so on
    int analogInputs = 2;
    int analogOutputs = 0;
};

/// Makes a controller for a mounting rail, with its housing and two terminal blocks: X1 for the
/// supply and the inputs, X2 for the outputs. It is of no maker, and its sizes are the usual ones.
[[nodiscard]] kernel::Result<DeviceModel> MakePlc(const PlcTerminals& terminals);

} // namespace spark3d::electronics
