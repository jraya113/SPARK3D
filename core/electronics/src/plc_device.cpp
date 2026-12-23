#include "spark3d/electronics/plc_device.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace spark3d::electronics {

namespace {

using kernel::KernelAdapter;
using ShapeResult = kernel::Result<kernel::Shape>;

constexpr double kPitch = 5.08; // Between two terminals
constexpr double kHeight = 90.0;
constexpr double kDepth = 62.0;
constexpr double kStep = 45.0; // Depth of the housing below the terminal blocks
constexpr double kBlock = 14.0; // Height of a terminal block
constexpr double kBlockDepth = 10.0;
constexpr int kMost = 64;

/// The housing: a base with a narrower front between the terminal blocks, and a slot for the rail.
ShapeResult Housing(double width) {
    const auto base = KernelAdapter::MakeBox(width, kHeight, kStep, {-width / 2.0, -kHeight / 2.0, 0.0});
    const double front = kHeight - 2.0 * (kBlock + 2.0);
    const auto top = KernelAdapter::MakeBox(width, front, kDepth - kStep, {-width / 2.0, -front / 2.0, kStep});
    const auto rail = KernelAdapter::MakeBox(width + 2.0, 35.0, 7.5, {-width / 2.0 - 1.0, -17.5, 0.0});
    for (const auto* part : {&base, &top, &rail}) {
        if (!*part) {
            return *part;
        }
    }
    const auto body = KernelAdapter::Boolean(base.value, top.value, kernel::BooleanOp::Fuse);
    return body ? KernelAdapter::Boolean(body.value, rail.value, kernel::BooleanOp::Cut) : body;
}

/// A row of terminals, with a hole above the screw of each.
ShapeResult Block(const Component& connector) {
    const double width = static_cast<double>(connector.pins.size()) * kPitch;
    auto body = KernelAdapter::MakeBox(width, kBlock, kBlockDepth, {connector.position.x - width / 2.0, connector.position.y - kBlock / 2.0, kStep});
    for (const auto& pin : connector.pins) {
        if (!body) {
            return body;
        }
        const auto hole = KernelAdapter::MakeCylinder(1.8, 4.0, {{pin.position.x, connector.position.y, kStep + kBlockDepth - 3.0}, {0.0, 0.0, 1.0}});
        if (!hole) {
            return hole;
        }
        body = KernelAdapter::Boolean(body.value, hole.value, kernel::BooleanOp::Cut);
    }
    return body;
}

} // namespace

kernel::Result<DeviceModel> MakePlc(const PlcTerminals& t) {
    using Res = kernel::Result<DeviceModel>;
    for (const int count : {t.inputs, t.outputs, t.analogInputs, t.analogOutputs}) {
        if (count < 0 || count > kMost) {
            return Res::Failure("A controller can have up to 64 terminals of each kind");
        }
    }
    if (t.inputs + t.outputs + t.analogInputs + t.analogOutputs == 0) {
        return Res::Failure("The controller needs an input or an output");
    }
    const auto add = [](std::vector<std::string>& names, const std::string& kind, int count, bool isAnalog) {
        for (int i = 0; i < count; ++i) {
            names.push_back(isAnalog ? kind + std::to_string(i) : kind + std::to_string(i / 8) + "." + std::to_string(i % 8));
        }
    };
    std::vector<std::string> top{"24V", "GND"};
    add(top, "I", t.inputs, false);
    add(top, "AI", t.analogInputs, true);
    std::vector<std::string> bottom{"GND"};
    add(bottom, "Q", t.outputs, false);
    add(bottom, "AQ", t.analogOutputs, true);

    DeviceModel out;
    const double width = static_cast<double>(std::max(top.size(), bottom.size())) * kPitch + 6.0;
    out.device.name = "Logic controller";
    out.device.size = {width, kHeight};
    out.device.thickness = kDepth;
    Component plc;
    plc.reference = "PLC1";
    plc.value = "PLC";
    plc.package = "Housing for a mounting rail";
    plc.position = {0.0, 0.0, kDepth};
    const auto connector = [&](const char* reference, const char* value, const std::vector<std::string>& names, double side) {
        Component c;
        c.reference = reference;
        c.value = value;
        c.isConnector = true;
        c.position = {0.0, side * (kHeight - kBlock) / 2.0, kStep + kBlockDepth};
        const double first = -0.5 * kPitch * static_cast<double>(names.size() - 1);
        for (std::size_t i = 0; i < names.size(); ++i) {
            // A wire enters at the outer side of the block.
            const kernel::Vec3 place{first + kPitch * static_cast<double>(i), side * kHeight / 2.0, kStep + 4.0};
            c.pins.push_back({std::to_string(i + 1), names[i], names[i], place});
            if (std::ranges::find(plc.pins, names[i], &Pin::name) == plc.pins.end()) {
                plc.pins.push_back({std::to_string(plc.pins.size() + 1), names[i], names[i], place});
            }
        }
        return c;
    };
    auto inputs = connector("X1", "Supply and inputs", top, 1.0);
    auto outputs = connector("X2", "Outputs", bottom, -1.0);
    auto housing = Housing(width);
    auto upper = Block(inputs);
    auto lower = Block(outputs);
    for (const auto* shape : {&housing, &upper, &lower}) {
        if (!*shape) {
            return Res::Failure(shape->error);
        }
    }
    out.parts = {{"PLC1", std::move(housing.value)}, {"X1", std::move(upper.value)}, {"X2", std::move(lower.value)}};
    out.device.components = {std::move(plc), std::move(inputs), std::move(outputs)};
    return Res::Success(std::move(out));
}

} // namespace spark3d::electronics
