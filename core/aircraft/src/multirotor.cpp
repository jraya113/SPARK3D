#include "spark3d/aircraft/multirotor.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <cmath>
#include <numbers>
#include <string>

namespace spark3d::aircraft {

namespace {

using kernel::KernelAdapter;

std::string Problem(const MultirotorSpec& s) {
    if (s.motorCount < 4 || s.motorCount > 12 || s.motorCount % 2 != 0) {
        return "A drone frame needs 4, 6, 8, 10 or 12 motors";
    }
    for (const double size : {s.diagonalMm, s.plateDiameterMm, s.plateThicknessMm, s.armWidthMm, s.armThicknessMm,
                              s.motorPadDiameterMm, s.motorHoleCircleMm, s.motorHoleDiameterMm}) {
        if (!(size > 0.0) || !std::isfinite(size)) {
            return "Every size of a drone frame must be larger than 0";
        }
    }
    if (!(s.shaftHoleDiameterMm >= 0.0)) {
        return "The hole for the motor shaft can't be negative";
    }
    if (s.plateDiameterMm + s.motorPadDiameterMm >= s.diagonalMm) {
        return "The plate reaches the motors. Make it smaller or the frame larger";
    }
    if (s.motorHoleCircleMm + s.motorHoleDiameterMm >= s.motorPadDiameterMm) {
        return "The motor mount is too small for its screw holes";
    }
    if (s.shaftHoleDiameterMm + s.motorHoleDiameterMm >= s.motorHoleCircleMm) {
        return "The hole for the motor shaft runs into the screw holes";
    }
    return {};
}

double AngleOf(const MultirotorSpec& spec, int motor) {
    const double step = 2.0 * std::numbers::pi / spec.motorCount;
    return step * (motor + (spec.motorInFront ? 0.0 : 0.5));
}

} // namespace

kernel::Result<std::vector<MotorPlace>> PlaceMotors(const MultirotorSpec& spec) {
    using Out = kernel::Result<std::vector<MotorPlace>>;
    if (const auto problem = Problem(spec); !problem.empty()) {
        return Out::Failure(problem);
    }
    std::vector<MotorPlace> motors;
    for (int i = 0; i < spec.motorCount; ++i) {
        const double angle = AngleOf(spec, i);
        motors.push_back(
            {{0.5 * spec.diagonalMm * std::cos(angle), 0.5 * spec.diagonalMm * std::sin(angle), 0.0}, i % 2 == 0});
    }
    return Out::Success(std::move(motors));
}

kernel::Result<double> LargestPropellerMm(const MultirotorSpec& spec, double gapMm) {
    using Out = kernel::Result<double>;
    if (const auto problem = Problem(spec); !problem.empty()) {
        return Out::Failure(problem);
    }
    const double apart = spec.diagonalMm * std::sin(std::numbers::pi / spec.motorCount);
    if (!(gapMm >= 0.0) || gapMm >= apart) {
        return Out::Failure("The gap leaves no room for propellers");
    }
    return Out::Success(apart - gapMm);
}

kernel::Result<kernel::Shape> MakeMultirotorFrame(const MultirotorSpec& spec) {
    using Out = kernel::Result<kernel::Shape>;
    const auto motors = PlaceMotors(spec);
    if (!motors) {
        return Out::Failure(motors.error);
    }
    auto frame = KernelAdapter::MakeCylinder(0.5 * spec.plateDiameterMm, spec.plateThicknessMm);
    std::vector<kernel::HoleSpec> holes;
    const auto drill = [&](double x, double y, double diameter) {
        kernel::HoleSpec hole;
        hole.axis = {{x, y, 0.0}, {0.0, 0.0, -1.0}};
        hole.diameter = diameter;
        hole.depth = spec.armThicknessMm;
        hole.throughAll = true;
        holes.push_back(hole);
    };
    for (int i = 0; frame && i < spec.motorCount; ++i) {
        const auto& at = motors.value[static_cast<std::size_t>(i)].at;
        const double angle = AngleOf(spec, i);
        const double c = std::cos(angle);
        const double s = std::sin(angle);
        const double half = 0.5 * spec.armWidthMm;
        const kernel::Plane3 plane{{0.0, 0.0, -spec.armThicknessMm}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
        // From the center to the motor, so that all arms meet.
        const auto outline = KernelAdapter::MakePolygonFace({{half * s, -half * c},
                                                             {at.x + half * s, at.y - half * c},
                                                             {at.x - half * s, at.y + half * c},
                                                             {-half * s, half * c}},
                                                            plane);
        const auto arm =
            outline ? KernelAdapter::Extrude(outline.value, {0.0, 0.0, 1.0}, spec.armThicknessMm) : outline;
        const auto pad = KernelAdapter::MakeCylinder(0.5 * spec.motorPadDiameterMm, spec.armThicknessMm,
                                                     {{at.x, at.y, -spec.armThicknessMm}, {0.0, 0.0, 1.0}});
        for (const auto* piece : {&arm, &pad}) {
            if (!*piece) {
                return *piece;
            }
            frame = KernelAdapter::Boolean(frame.value, piece->value, kernel::BooleanOp::Fuse);
            if (!frame) {
                return frame;
            }
        }
        for (int screw = 0; screw < 4; ++screw) {
            const double turn = angle + std::numbers::pi * (0.25 + 0.5 * screw);
            const double radius = 0.5 * spec.motorHoleCircleMm;
            drill(at.x + radius * std::cos(turn), at.y + radius * std::sin(turn), spec.motorHoleDiameterMm);
        }
        if (spec.shaftHoleDiameterMm > 0.0) {
            drill(at.x, at.y, spec.shaftHoleDiameterMm);
        }
    }
    return frame ? KernelAdapter::MakeHoles(frame.value, holes) : frame;
}

} // namespace spark3d::aircraft
