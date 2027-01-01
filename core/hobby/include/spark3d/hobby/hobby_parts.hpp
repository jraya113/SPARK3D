#pragma once

#include <optional>
#include <span>
#include <string_view>

namespace spark3d::hobby {

// Parts that people buy for drones, model airplanes, and model rockets. Each value comes from the page
// named as its source. What a maker does not publish stays empty: nothing here is a guess. Saved
// documents hold the makers and models, so never change one and only add to the tables.

struct Product {
    std::string_view maker;
    std::string_view model;  // No other part of the same kind and maker has this name.
    std::string_view number; // To order it. Empty when the source has none
    std::optional<double> weightG;
    std::string_view source; // A page on the web
};

/// A box around the part, in mm.
struct Size {
    double length = 0.0;
    double width = 0.0;
    std::optional<double> height{};
};

enum class MotorUse { Drone,
                      Airplane };

/// A brushless motor whose outside turns.
struct Motor {
    Product product;
    MotorUse use = MotorUse::Drone;
    double turnsPerVolt = 0.0; // Kv, in turns per minute
    double diameterMm = 0.0;
    double lengthMm = 0.0; // Without the shaft that stands out, unless `lengthHasShaft`
    std::optional<double> shaftMm{}; // Its diameter
    std::optional<double> shaftLengthMm{}; // What stands out of the motor
    std::optional<double> mountCircleMm{}; // Through the four holes in the bottom
    std::optional<double> mountScrewMm{};
    std::optional<double> resistanceOhm{}; // Between two of the wires
    std::optional<double> noLoadCurrentA{};
    std::optional<double> noLoadVoltage{}; // At which the current was measured
    std::optional<double> maxCurrentA{};   // For a short time, often 10 to 60 seconds
    std::optional<double> maxPowerW{};
    int leastCells = 0; // Lithium cells in series. 0 when they are not published
    int mostCells = 0;
    bool lengthHasShaft = false; // The maker gives only the whole length
};
[[nodiscard]] std::span<const Motor> Motors();

/// A small motor with a gearbox.
struct GearMotor {
    Product product;
    double ratio = 0.0;
    double voltage = 0.0;
    double noLoadTurns = 0.0; // Per minute, of the shaft of the gearbox
    std::optional<double> stallTorqueKgCm{};
    std::optional<double> stallCurrentA{};
    double widthMm = 0.0;
    double heightMm = 0.0; // The same as the width for a round one
    bool isRound = false;
    double gearboxMm = 0.0; // Its length
    double lengthMm = 0.0;  // Gearbox and motor
    double shaftMm = 0.0;
    double shaftLengthMm = 0.0;
};
[[nodiscard]] std::span<const GearMotor> GearMotors();

struct Propeller {
    Product product;
    double diameterIn = 0.0;
    double pitchIn = 0.0; // How far it would go with one turn through something solid
    int blades = 2;
    double shaftMm = 0.0; // The hole for it
    std::optional<double> hubMm{};   // The height of its middle
    std::optional<double> bladeMm{}; // The widest place of a blade
};
[[nodiscard]] std::span<const Propeller> Propellers();

/// A tube of carbon fiber, cut to any length.
struct Tube {
    Product product; // Its weight is that of 1 m.
    double outsideMm = 0.0;
    double insideMm = 0.0;
};
[[nodiscard]] std::span<const Tube> Tubes();

/// The ears that hold a servo. Makers share two patterns. Others have to be measured.
enum class ServoEars { None,
                       Micro,
                       Standard };

struct Servo {
    Product product;
    Size size; // Of the case, without the ears and the end of the shaft
    ServoEars ears = ServoEars::None;
    double torqueKgCm = 0.0; // At `voltage`
    double secondsFor60 = 0.0; // The same
    double voltage = 0.0;
    std::string_view gears; // "Metal", "Nylon" ...
};
[[nodiscard]] std::span<const Servo> Servos();

struct SpeedController {
    Product product;
    Size size;
    int motors = 1;
    double currentA = 0.0; // For each motor, all the time
    double burstA = 0.0;   // For a few seconds
    int leastCells = 0;
    int mostCells = 0;
    std::optional<double> supplyVoltage{}; // What it gives to receivers and servos. Empty without that
    std::optional<double> supplyCurrentA{};
    std::optional<double> holeSpacingMm{}; // Four holes in a square
    std::optional<double> holeMm{};
};
[[nodiscard]] std::span<const SpeedController> SpeedControllers();

enum class Chemistry { LiPo,
                       LiIon,
                       LiFe,
                       NiMH };
[[nodiscard]] std::string_view ChemistryName(Chemistry chemistry);

/// Of one cell, in V.
struct CellVoltages {
    double nominal = 0.0;
    double full = 0.0;
    double empty = 0.0; // Where a load should stop
};
[[nodiscard]] CellVoltages VoltagesOf(Chemistry chemistry);

struct Battery {
    Product product;
    Chemistry chemistry = Chemistry::LiPo;
    int series = 1;
    int parallel = 1;
    double capacityMah = 0.0;
    std::optional<double> mostCurrentA{}; // All the time. For a pack with a C rating: this times the capacity
    Size size; // For a round cell, its height and twice its diameter
    bool isRound = false;
    std::string_view plug; // Empty for a bare cell
    std::optional<double> cellResistanceMilliohm{}; // At direct current
};
[[nodiscard]] std::span<const Battery> Batteries();

/// A pair of plugs, or one of them.
struct PowerPlug {
    Product product;
    Size size;
    double currentA = 0.0; // All the time
    double burstA = 0.0;
};
[[nodiscard]] std::span<const PowerPlug> PowerPlugs();

enum class BoardKind { FlightController,
                       Receiver,
                       Gps,
                       Camera,
                       VideoUnit,
                       RemoteId,
                       Altimeter,
                       RemoteControl,
                       Switch };
enum class BoardForm { Bare,
                       Case,
                       RoundCase,
                       Camera };

/// Electronics that fly along, and their switches.
struct Board {
    Product product;
    BoardKind kind = BoardKind::Receiver;
    BoardForm form = BoardForm::Bare;
    Size size; // For a round case, its height and twice its diameter
    std::string_view supply; // "4.5 to 12 V". Empty when it is not published
    std::string_view about;  // What else helps to choose it
    std::optional<double> holeSpacingMm{}; // Four holes in a square
    std::optional<double> holeMm{};
};
[[nodiscard]] std::span<const Board> Boards();

} // namespace spark3d::hobby
