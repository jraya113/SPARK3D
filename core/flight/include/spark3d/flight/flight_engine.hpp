#pragma once

#include "spark3d/flight/flight_record.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::flight {

/// Around the center of gravity, in kg * m^2.
struct Inertia {
    double xx = 0.0;
    double yy = 0.0;
    double zz = 0.0;
    double xz = 0.0; // Integral of x * z over the mass
};

/// A mass that can change and move during the flight, such as fuel.
struct PointMass {
    double massKg = 0.0;
    kernel::Vec3 at{};
};

/// What JSBSim needs to know about any aircraft, drone or rocket. Positions are in meters, with
/// X forward, Y left and Z up from an origin of your choice.
struct Vehicle {
    std::string name = "vehicle";
    double wingAreaM2 = 1.0; // Or another area that the aerodynamics refer to
    double wingSpanM = 1.0;
    double chordM = 1.0;
    kernel::Vec3 aerodynamicCenter{}; // Where the aerodynamic forces act

    double massKg = 1.0; // Without the point masses
    kernel::Vec3 centerOfGravity{};
    Inertia inertia{};
    std::vector<PointMass> pointMasses;

    /// The contents of these sections of a JSBSim aircraft file. Each may be empty. JSBSim's own
    /// axes and units apply inside.
    std::string groundReactions;
    std::string propulsion;
    std::string flightControl;
    std::string aerodynamics;
    /// Engine and propeller files that `propulsion` refers to, by name without ".xml".
    std::map<std::string, std::string> engineFiles;
};

struct FlightStart {
    double heightM = 0.0;       // Of the center of gravity above the ground
    double headingDeg = 0.0;    // Clockwise from north
    double pitchDeg = 0.0;      // Nose up is positive. 90 stands on its tail
    double rollDeg = 0.0;       // Right side down is positive
    kernel::Vec3 velocity{};    // Over the ground, in the axes of the world (north, west, up)
    kernel::Vec3 turnRate{};    // In the axes of the vehicle, in radians per second
    kernel::Vec3 wind{};        // Where the air moves to, in the axes of the world
    double groundHeightM = 0.0; // Above sea level, which sets the density of the air
    double latitudeDeg = 45.0;  // Sets the gravity
};

/// Moves one vehicle through the air, step by step. Uses JSBSim.
class FlightEngine {
public:
    FlightEngine();
    ~FlightEngine();
    FlightEngine(FlightEngine&&) noexcept;
    FlightEngine& operator=(FlightEngine&&) noexcept;

    [[nodiscard]] static kernel::Result<FlightEngine> Load(const Vehicle& vehicle, double stepSeconds = 0.002);

    /// Puts the vehicle at the start, at time 0. Can be called again for another flight. Properties
    /// set before keep their values.
    [[nodiscard]] kernel::Result<FlightSample> Start(const FlightStart& start);

    /// Moves on by one step. Fails when the flight has no meaningful result any more.
    [[nodiscard]] kernel::Result<FlightSample> Step();

    [[nodiscard]] double StepSeconds() const;

    // These hold until the next change.

    /// A force and a turning moment from outside JSBSim, in N and N * m in the axes of the vehicle.
    void SetOutsideForce(const kernel::Vec3& force, const kernel::Vec3& at, const kernel::Vec3& moment = {});
    void SetWind(const kernel::Vec3& wind);
    /// `index` counts the vehicle's point masses from 0. False when there is no such mass.
    bool SetPointMass(std::size_t index, const PointMass& mass);

    /// JSBSim's properties, such as "fcs/elevator-cmd-norm". False or a failure for an unknown name.
    bool SetProperty(const std::string& name, double value);
    [[nodiscard]] kernel::Result<double> Property(const std::string& name) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct Flight {
    FlightRecord record;
    std::string problem; // Why the flight ended early. Empty when it did not
};

/// Flies from the start for some seconds and records every `sampleSeconds`. Before each step it calls
/// `control`, which may steer, and ends the flight by returning false.
[[nodiscard]] kernel::Result<Flight> Fly(FlightEngine& engine, const FlightStart& start, double seconds,
                                         double sampleSeconds = 0.02,
                                         const std::function<bool(FlightEngine&, const FlightSample&)>& control = {});

} // namespace spark3d::flight
