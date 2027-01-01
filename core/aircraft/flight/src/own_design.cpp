#include "spark3d/aircraft/own_design.hpp"

#include "drive_json.hpp"
#include "spark3d/aircraft/propeller_estimate.hpp"
#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <stdexcept>

namespace spark3d::aircraft {

namespace {

using json = nlohmann::json;
using kernel::Vec3;

constexpr double kGravity = constants::kStandardGravity;
constexpr double kAirDensity = constants::kSeaLevelAirDensity;
constexpr double kPi = std::numbers::pi;
constexpr double kCarbonKgMm3 = 1.6e-6;
constexpr double kBatteryKgMm3 = 2.0e-6;
constexpr double kMotorWattsPerKg = 6000.0; // At full throttle
constexpr double kMotorKgMm3 = 2.6e-6;
constexpr double kStaticMargin = 0.15;
constexpr double kCruiseLift = 0.45;
constexpr int kSteps = 40; // Heavier motors need stronger motors, until it settles

[[noreturn]] void Refuse(const std::string& why) { throw std::runtime_error(why); }

double Round(double value, double step) { return std::round(value / step) * step; }

std::string Millimeters(double mm) {
    char text[32];
    std::snprintf(text, sizeof text, "%.0f mm", mm);
    return text;
}

void CheckPositive(std::initializer_list<double> values) {
    for (const double value : values) {
        if (!(value > 0.0) || !std::isfinite(value)) {
            Refuse("Every size must be larger than 0");
        }
    }
}

Vec3 BatteryBox(double massKg) {
    const double height = std::cbrt(massKg / kBatteryKgMm3 / 3.12);
    return {2.6 * height, 1.2 * height, height};
}

Battery MakeBattery(BatteryType type, int cells, double capacityMah) {
    const auto& usual = ChemistryOf(type);
    Battery out;
    out.type = type;
    out.cells = cells;
    out.cellVoltage = usual.cellVoltage;
    out.usablePart = usual.usablePart;
    out.capacityMah = capacityMah;
    out.resistanceOhm = cells * usual.ohmMah / capacityMah;
    return out;
}

double BatteryKg(const Battery& b) {
    return b.cells * b.cellVoltage * b.capacityMah * 1.0e-3 / ChemistryOf(b.type).wattHoursPerKg;
}

Propeller MakePropeller(double diameterMm, double pitchMm, int blades) {
    auto made = EstimatePropeller(diameterMm, pitchMm > 0.0 ? pitchMm : UsualPitchMm(diameterMm),
                                  blades > 0 ? blades : UsualBlades(diameterMm));
    if (!made) {
        Refuse(made.error);
    }
    return std::move(made.value);
}

/// Of a light plastic or carbon propeller.
double PropellerKg(double diameterMm) { return 0.004 * std::pow(diameterMm / 127.0, 1.7); }

struct ChosenMotor {
    Motor motor;
    double massKg = 0.0;
    double diameterMm = 0.0;
};

/// A motor of the usual kind that gives this thrust at full throttle while standing still, and turns at
/// least so fast.
ChosenMotor ChooseMotor(const Propeller& propeller, const Battery& battery, int count, double thrustN,
                        double leastTurnsPerSecond) {
    const auto& still = propeller.points.front();
    const double d = propeller.diameterMm * 1.0e-3;
    const double turns =
        std::max(leastTurnsPerSecond, std::sqrt(thrustN / (kAirDensity * still.thrustCoefficient * std::pow(d, 4))));
    const double shaftW = still.powerCoefficient * kAirDensity * std::pow(turns, 3) * std::pow(d, 5);
    const double full = battery.cells * battery.cellVoltage;
    double volts = full;
    double current = 0.0;
    for (int i = 0; i < kSteps; ++i) {
        current = shaftW / (0.873 * volts);
        volts = full - count * current * battery.resistanceOhm;
        if (volts < 0.7 * full) {
            Refuse("The battery is too weak for these motors. Use more capacity, more cells or larger propellers");
        }
    }
    ChosenMotor out;
    out.motor.turnsPerVolt = Round(60.0 * turns / (0.9 * volts), 10.0);
    out.motor.resistanceOhm = Round(0.1 * volts / current, 1.0e-4);
    out.motor.noLoadCurrentA = Round(0.03 * current, 0.01);
    out.motor.maxCurrentA = std::ceil(1.3 * current);
    out.massKg = std::max(0.003, current * volts / kMotorWattsPerKg);
    out.diameterMm = std::cbrt(out.massKg / kMotorKgMm3 / (0.25 * kPi * 0.8));
    return out;
}

json MassJson(const std::string& name, double kg, const Vec3& at, const Vec3& size) {
    return {{"name", name},
            {"g", Round(1000.0 * kg, 0.1)},
            {"at", {Round(at.x, 0.1), Round(at.y, 0.1), Round(at.z, 0.1)}},
            {"sizeMm", {Round(size.x, 0.1), Round(size.y, 0.1), Round(size.z, 0.1)}}};
}

json StartOf(const std::string& name, const char* kind, const char* summary) {
    return {
        {"name", name},       {"kind", kind},
        {"summary", summary}, {"author", ""},
        {"license", ""},      {"notes", "The weights, the motor and the propeller are estimates, not measurements."}};
}

/// Checks that the text can be read again.
std::string Finish(const json& design) {
    std::string text = design.dump(2);
    if (const auto read = ParseDesign(text); !read) {
        Refuse(read.error);
    }
    return text;
}

struct DroneLayout {
    MultirotorSpec frame;
    std::vector<MotorPlace> motors; // On top of the arms
    ChosenMotor motor;
    Propeller propeller;
    Battery battery;
    double frameKg = 0.0;
    double batteryKg = 0.0;
    double propellerHeightMm = 0.0;
};

DroneLayout LayOut(const DroneSize& size) {
    CheckPositive({size.diagonalMm, size.propellerMm, size.capacityMah, static_cast<double>(size.cells)});
    if (!(size.payloadKg >= 0.0) || !(size.thrustToWeight >= 1.5) || !(size.thrustToWeight <= 12.0)) {
        Refuse("The thrust must be 1.5 to 12 times the weight, and the load can't be negative");
    }
    DroneLayout out;
    MultirotorSpec& frame = out.frame;
    frame.motorCount = size.motorCount;
    frame.diagonalMm = size.diagonalMm;
    frame.motorInFront = size.motorInFront;
    frame.plateDiameterMm = Round(std::max(40.0, 0.27 * size.diagonalMm), 1.0);
    frame.plateThicknessMm = std::clamp(Round(size.diagonalMm / 150.0, 0.5), 1.5, 6.0);
    frame.armWidthMm = std::clamp(Round(0.035 * size.diagonalMm, 1.0), 6.0, 50.0);
    frame.armThicknessMm = std::clamp(Round(size.diagonalMm / 75.0, 0.5), 2.0, 20.0);
    const auto largest = LargestPropellerMm(frame, 0.02 * size.diagonalMm);
    if (!largest) {
        Refuse(largest.error);
    }
    if (size.propellerMm > largest.value) {
        Refuse("The propellers would touch each other. They can be up to " + Millimeters(std::floor(largest.value)) +
               " wide");
    }
    out.propeller = MakePropeller(size.propellerMm, size.pitchMm, size.blades);
    out.battery = MakeBattery(size.battery, size.cells, size.capacityMah);
    out.batteryKg = BatteryKg(out.battery);

    const double arms = size.motorCount * 0.5 * size.diagonalMm * frame.armWidthMm * frame.armThicknessMm;
    const double plate = 0.25 * kPi * frame.plateDiameterMm * frame.plateDiameterMm * frame.plateThicknessMm;
    out.frameKg = (arms + plate) * kCarbonKgMm3;
    const double fixed = out.frameKg + out.batteryKg + size.payloadKg + 0.02;
    double total = fixed;
    for (int i = 0; i < kSteps; ++i) {
        out.motor = ChooseMotor(out.propeller, out.battery, size.motorCount,
                                size.thrustToWeight * total * kGravity / size.motorCount, 0.0);
        const double motors = size.motorCount * (1.25 * out.motor.massKg + PropellerKg(size.propellerMm));
        total = 1.05 * (fixed + motors); // 5% for wires and screws
        if (total > 25.0 * fixed) {
            Refuse("No motor can lift this. Use larger propellers or less weight");
        }
    }
    frame.motorPadDiameterMm = Round(std::max(out.motor.diameterMm, 12.0), 1.0);
    frame.motorHoleCircleMm = Round(0.6 * frame.motorPadDiameterMm, 0.5);
    frame.motorHoleDiameterMm = std::clamp(Round(0.11 * frame.motorPadDiameterMm, 0.1), 1.6, 5.3);
    frame.shaftHoleDiameterMm = Round(0.22 * frame.motorPadDiameterMm, 0.5);
    auto motors = PlaceMotors(frame);
    if (!motors) {
        Refuse(motors.error);
    }
    out.motors = std::move(motors.value);
    out.propellerHeightMm = 0.8 * out.motor.diameterMm + 5.0;
    return out;
}

/// Blades with round ends around the hub, seen from above.
std::vector<kernel::Vec2> PropellerOutline(const Vec3& hub, double reach, int blades, double firstAngle) {
    constexpr int kPieces = 8;
    const double wide = 0.1 * reach; // Half of a blade
    std::vector<kernel::Vec2> out;
    for (int blade = 0; blade < blades; ++blade) {
        const double turn = firstAngle + 2.0 * kPi * blade / blades;
        const double c = std::cos(turn);
        const double s = std::sin(turn);
        for (int i = 0; i <= kPieces; ++i) {
            const double angle = kPi * (static_cast<double>(i) / kPieces - 0.5);
            const double along = reach - wide + wide * std::cos(angle);
            const double across = wide * std::sin(angle);
            out.push_back({hub.x + along * c - across * s, hub.y + along * s + across * c});
        }
        if (blades > 2) { // Where its edge meets that of the next one
            const double between = kPi / blades;
            const double away = wide / std::sin(between);
            out.push_back({hub.x + away * std::cos(turn + between), hub.y + away * std::sin(turn + between)});
        }
    }
    return out;
}

std::string WriteDrone(const DroneSize& size) {
    const DroneLayout at = LayOut(size);
    const Vec3 battery = BatteryBox(at.batteryKg);
    const MultirotorSpec& frame = at.frame;
    json out = StartOf(size.name, "multirotor", "A drone from your own dimensions.");
    out["forward"] = "+x";
    out["up"] = "+z";
    json masses = json::array();
    masses.push_back(MassJson("Frame", at.frameKg, {0, 0, -0.5 * frame.armThicknessMm},
                              {0.6 * size.diagonalMm, 0.6 * size.diagonalMm, frame.armThicknessMm}));
    const double motorKg = at.motor.massKg + PropellerKg(size.propellerMm);
    const double motorHeight = 0.8 * at.motor.diameterMm;
    json motors = json::array();
    for (const auto& motor : at.motors) {
        masses.push_back(MassJson("Motor and propeller", motorKg, {motor.at.x, motor.at.y, 0.5 * motorHeight},
                                  {at.motor.diameterMm, at.motor.diameterMm, motorHeight}));
        motors.push_back({{"at", {motor.at.x, motor.at.y, at.propellerHeightMm}}, {"clockwise", motor.clockwise}});
    }
    const double plate = 0.6 * frame.plateDiameterMm;
    const double controllers = 0.25 * at.motor.massKg * size.motorCount;
    masses.push_back(MassJson("Battery", at.batteryKg, {0, 0, frame.plateThicknessMm + 0.5 * battery.z}, battery));
    masses.push_back(MassJson("Speed controllers", controllers, {0, 0, -frame.armThicknessMm - 5}, {plate, plate, 8}));
    masses.push_back(MassJson("Flight controller and receiver", 0.02, {0, 0, -frame.armThicknessMm - 12}, {36, 36, 8}));
    if (size.payloadKg > 0.0) {
        const double side = std::cbrt(size.payloadKg / 1.0e-6);
        masses.push_back(
            MassJson("Load", size.payloadKg, {0, 0, -frame.armThicknessMm - 20 - 0.5 * side}, {side, side, side}));
    }
    const double wires = 0.05 * (at.frameKg + at.batteryKg + controllers + 0.02 + size.payloadKg +
                                 static_cast<double>(size.motorCount) * motorKg);
    masses.push_back(MassJson("Wires and screws", wires, {0, 0, 0}, {plate, plate, 20}));
    out["masses"] = std::move(masses);
    out["motors"] = std::move(motors);
    out["drive"] = DriveJson(at.motor.motor, at.propeller, at.battery);
    const double propellerM = size.propellerMm * 1.0e-3;
    const double bellM = 0.5e-3 * at.motor.diameterMm;
    out["rotorInertiaKgM2"] =
        PropellerKg(size.propellerMm) * propellerM * propellerM / 12.0 + 0.3 * at.motor.massKg * bellM * bellM;
    out["bodyDragMm2"] = std::round(1.2 * frame.plateDiameterMm * (battery.z + 40.0) +
                                    size.motorCount * 0.5 * size.diagonalMm * frame.armThicknessMm);
    out["otherPowerW"] = 5.0;
    out["size"] = {{"motorCount", size.motorCount},
                   {"diagonalMm", size.diagonalMm},
                   {"motorInFront", size.motorInFront},
                   {"propellerMm", size.propellerMm},
                   {"cells", size.cells},
                   {"capacityMah", size.capacityMah},
                   {"payloadKg", size.payloadKg},
                   {"thrustToWeight", size.thrustToWeight},
                   {"pitchMm", at.propeller.pitchMm},
                   {"blades", at.propeller.blades},
                   {"battery", ChemistryOf(size.battery).name}};
    return Finish(out);
}

WingSpec Surface(const std::string& airfoil, double lengthMm, double rootMm, double tipMm, double sweepMm) {
    auto section = NacaAirfoil(airfoil);
    if (!section) {
        Refuse(section.error);
    }
    WingSpec out;
    out.stations = {{0.0, rootMm, 0.0, 0.0, 0.0, section.value}, {lengthMm, tipMm, sweepMm, 0.0, 0.0, section.value}};
    return out;
}

WingFigures Measured(const WingSpec& wing) {
    const auto out = MeasureWing(wing);
    if (!out) {
        Refuse(out.error);
    }
    return out.value;
}

json WingJson(const char* name, const WingSpec& wing, const std::string& airfoil) {
    json stations = json::array();
    for (const auto& s : wing.stations) {
        stations.push_back({{"spanMm", s.spanMm},
                            {"chordMm", s.chordMm},
                            {"leadingEdgeMm", s.leadingEdgeMm},
                            {"twistDeg", s.twistDeg},
                            {"dihedralDeg", s.dihedralDeg},
                            {"naca", airfoil}});
    }
    const Vec3& at = wing.rootLeadingEdge;
    json out = {{"name", name},
                {"stations", std::move(stations)},
                {"at", {at.x, at.y, at.z}},
                {"incidenceDeg", wing.incidenceDeg}};
    if (wing.fin) {
        out["fin"] = true;
    }
    return out;
}

std::string WriteAirplane(const AirplaneSize& size) {
    CheckPositive({size.spanMm, size.rootChordMm, size.tipChordMm, size.lengthMm, size.bodyWidthMm, size.propellerMm,
                   size.capacityMah, static_cast<double>(size.cells)});
    if (!(size.payloadKg >= 0.0)) {
        Refuse("The load can't be negative");
    }
    if (!(std::abs(size.sweepDeg) <= 35.0) || !(std::abs(size.dihedralDeg) <= 15.0)) {
        Refuse("The wing can sweep up to 35 degrees and rise up to 15 degrees");
    }
    const double half = 0.5 * size.spanMm;
    WingSpec wing =
        Surface(size.airfoil, half, size.rootChordMm, size.tipChordMm, half * std::tan(size.sweepDeg * kPi / 180.0));
    const double bodyHeight = 1.25 * size.bodyWidthMm;
    wing.stations[0].dihedralDeg = size.dihedralDeg;
    wing.stations[1].twistDeg = -1.5; // The tip stalls last
    wing.incidenceDeg = 1.5;
    wing.rootLeadingEdge = {0.0, 0.0, (size.lowWing ? -0.4 : 0.5) * bodyHeight};
    const WingFigures w = Measured(wing);

    // The wing starts a quarter of the length behind the nose. The tail ends where the body ends.
    const double nose = -0.25 * size.lengthMm;
    const double end = 0.75 * size.lengthMm;
    WingSpec tail;
    WingSpec fin;
    double tailArea = 0.0;
    double finArea = 0.0;
    double arm = 0.6 * size.lengthMm;
    for (int i = 0; i < kSteps; ++i) {
        if (arm < 1.3 * w.meanChordMm) {
            Refuse("The airplane is too short for its wing. Make it longer or the wing chord smaller");
        }
        tailArea = 0.7 * w.areaMm2 * w.meanChordMm / arm;
        finArea = 0.045 * w.areaMm2 * w.spanMm / arm;
        const double tailSpan = std::sqrt(3.5 * tailArea);
        const double tailChord = tailArea / tailSpan;
        const double finHeight = std::sqrt(1.4 * finArea);
        const double finChord = finArea / finHeight;
        tail = Surface("0009", 0.5 * tailSpan, 1.12 * tailChord, 0.88 * tailChord, 0.16 * tailChord);
        tail.rootLeadingEdge = {end - 1.12 * tailChord, 0.0, 0.0};
        fin = Surface("0009", finHeight, 1.28 * finChord, 0.72 * finChord, 0.48 * finChord);
        fin.fin = true;
        fin.mirrored = false;
        fin.rootLeadingEdge = {end - 1.28 * finChord, 0.0, 5.0};
        arm = Measured(tail).quarterChord.x - w.quarterChord.x;
    }
    const auto balance = EstimateBalance(wing, tail, 0.0);
    if (!balance) {
        Refuse(balance.error);
    }
    const double center = balance.value.neutralPointMm - kStaticMargin * w.meanChordMm;

    const Propeller propeller = MakePropeller(size.propellerMm, size.pitchMm, size.blades);
    const Battery battery = MakeBattery(size.battery, size.cells, size.capacityMah);
    const double batteryKg = BatteryKg(battery);
    const Vec3 box = BatteryBox(batteryKg);

    // Larger airplanes need stronger, heavier structures.
    const double larger = std::sqrt(size.spanMm / 1200.0);
    const double wingKg = 1.05e-6 * larger * w.areaMm2;
    const double tailKg = 0.7e-6 * larger * tailArea;
    const double finKg = 0.7e-6 * larger * finArea;
    const double bodyKg = 0.9e-6 * larger * size.lengthMm * 0.8 * (size.bodyWidthMm + bodyHeight) * 1.6;
    const double servosKg = 0.045 * larger * larger + 0.015;
    const double fixed = wingKg + tailKg + finKg + bodyKg + servosKg + batteryKg + size.payloadKg;

    struct Weight {
        const char* name;
        double kg;
        Vec3 at;
        Vec3 size;
    };
    std::vector<Weight> weights;
    ChosenMotor motor;
    double total = fixed;
    double cruise = 0.0;
    for (int i = 0; i < kSteps; ++i) {
        cruise = std::sqrt(2.0 * total * kGravity / (kAirDensity * w.areaMm2 * 1.0e-6 * kCruiseLift));
        // Where the propeller gives no more thrust, it must be well above the usual speed.
        const double turns = 1.9 * cruise / (0.7e-3 * size.propellerMm);
        motor = ChooseMotor(propeller, battery, 1, 0.7 * total * kGravity, turns);
        const double motorKg = motor.massKg + PropellerKg(size.propellerMm);
        const double length = 0.8 * motor.diameterMm;
        const double height = wing.rootLeadingEdge.z;
        weights = {
            {"Wing",
             wingKg,
             {w.quarterChord.x + 0.17 * w.meanChordMm, 0, w.quarterChord.z},
             {0.9 * w.meanChordMm, size.spanMm, std::max(20.0, 2.0 * std::abs(w.quarterChord.z - height))}},
            {"Fuselage",
             bodyKg,
             {nose + 0.42 * size.lengthMm, 0, 0},
             {0.9 * size.lengthMm, size.bodyWidthMm, bodyHeight}},
            {"Tail",
             tailKg,
             {end - 0.5 * tail.stations[0].chordMm, 0, 0},
             {tail.stations[0].chordMm, 2.0 * tail.stations[1].spanMm, 10}},
            {"Fin",
             finKg,
             {end - 0.5 * fin.stations[0].chordMm, 0, 0.5 * fin.stations[1].spanMm},
             {fin.stations[0].chordMm, 10, fin.stations[1].spanMm}},
            {"Motor and propeller", motorKg, {nose + 0.5 * length, 0, 0}, {length, motor.diameterMm, motor.diameterMm}},
            {"Speed controller", 0.25 * motor.massKg, {nose + length + 30, 0, 0}, {50, 25, 10}},
            {"Servos and receiver", servosKg, {0.6 * size.rootChordMm, 0, 0}, {80, 0.6 * size.bodyWidthMm, 20}},
            {"Load", size.payloadKg, {center, 0, 0}, {60, 0.6 * size.bodyWidthMm, 40}},
        };
        double sum = batteryKg;
        double moment = 0.0; // Around the center of gravity that is wanted
        for (const auto& weight : weights) {
            sum += weight.kg;
            moment += weight.kg * (weight.at.x - center);
        }
        const double wires = 0.05 * sum;
        weights.push_back({"Wires, screws and glue", wires, {center, 0, 0}, {0.4 * size.lengthMm, 50, 40}});
        const double foremost = std::min(center, nose + length + 60.0 + 0.5 * box.x);
        const double wanted = center - moment / batteryKg;
        const double at = std::clamp(wanted, foremost, std::max(foremost, 0.35 * size.lengthMm));
        weights.push_back({"Battery", batteryKg, {at, 0, 0}, box});
        total = sum + wires;
        if (const double left = moment + batteryKg * (at - center); left > 1.0e-3) {
            const double ballast = left / (center - (nose + 15.0));
            weights.push_back({"Weight in the nose", ballast, {nose + 15.0, 0, 0}, {20, 30, 30}});
            total += ballast;
        }
        if (total > 25.0 * fixed) {
            Refuse("No motor can fly this. Use a larger propeller or a larger wing");
        }
    }

    json out = StartOf(size.name, "airplane", "An airplane from your own dimensions.");
    out["wings"] = {WingJson("Wing", wing, size.airfoil), WingJson("Tail", tail, "0009"), WingJson("Fin", fin, "0009")};
    json body = json::array();
    // The shape of the trainer, stretched to this airplane.
    const double shapes[][3] = {{0.0, 0.48, 0.38},  {0.03, 0.83, 0.69}, {0.19, 1.0, 1.0},
                                {0.42, 0.94, 0.93}, {0.69, 0.48, 0.44}, {1.0, 0.17, 0.2}};
    for (const auto& s : shapes) {
        body.push_back({{"xMm", nose + s[0] * size.lengthMm},
                        {"widthMm", s[1] * size.bodyWidthMm},
                        {"heightMm", s[2] * bodyHeight},
                        {"zMm", 0.0}});
    }
    out["fuselage"] = std::move(body);
    out["controls"] = {
        {{"name", "Elevator"}, {"wing", 1}, {"fromMm", 0.0}, {"toMm", tail.stations[1].spanMm}, {"hinge", 0.65}},
        {{"name", "Ailerons"},
         {"wing", 0},
         {"fromMm", 0.53 * half},
         {"toMm", 0.97 * half},
         {"hinge", 0.75},
         {"opposite", true}},
        {{"name", "Rudder"}, {"wing", 2}, {"fromMm", 0.0}, {"toMm", fin.stations[1].spanMm}, {"hinge", 0.6}}};
    out["elevator"] = 0;
    out["cruiseMs"] = Round(cruise, 0.5);
    json masses = json::array();
    for (const auto& weight : weights) {
        if (weight.kg > 0.0) {
            masses.push_back(MassJson(weight.name, weight.kg, weight.at, weight.size));
        }
    }
    out["masses"] = std::move(masses);
    out["propellerAt"] = {nose - 5.0, 0.0, 0.0};
    out["drive"] = DriveJson(motor.motor, propeller, battery);
    out["otherPowerW"] = 2.0; // The receiver and the servos
    out["bodyDragMm2"] = std::round(0.25 * kPi * size.bodyWidthMm * bodyHeight);
    out["size"] = {{"spanMm", size.spanMm},
                   {"rootChordMm", size.rootChordMm},
                   {"tipChordMm", size.tipChordMm},
                   {"sweepDeg", size.sweepDeg},
                   {"dihedralDeg", size.dihedralDeg},
                   {"airfoil", size.airfoil},
                   {"lowWing", size.lowWing},
                   {"lengthMm", size.lengthMm},
                   {"bodyWidthMm", size.bodyWidthMm},
                   {"propellerMm", size.propellerMm},
                   {"cells", size.cells},
                   {"capacityMah", size.capacityMah},
                   {"payloadKg", size.payloadKg},
                   {"pitchMm", propeller.pitchMm},
                   {"blades", propeller.blades},
                   {"battery", ChemistryOf(size.battery).name}};
    return Finish(out);
}

// Designs from before these could be chosen do not have them.
int BladesOf(const json& size) { return size.contains("blades") ? package::WholeNumber(size.at("blades")) : 0; }

BatteryType BatteryOf(const json& size) {
    return BatteryTypeNamed(size.value("battery", std::string())).value_or(BatteryType::LiPo);
}

template <typename Size>
kernel::Result<std::string> Try(std::string (*write)(const Size&), const Size& size) {
    try {
        return kernel::Result<std::string>::Success(write(size));
    } catch (const std::exception& problem) {
        return kernel::Result<std::string>::Failure(problem.what());
    }
}

} // namespace

kernel::Result<std::string> NewDrone(const DroneSize& size) { return Try(WriteDrone, size); }

kernel::Result<std::string> NewAirplane(const AirplaneSize& size) { return Try(WriteAirplane, size); }

std::optional<DroneSize> DroneSizeOf(const std::string& data) {
    try {
        const json in = json::parse(data);
        if (!in.contains("size") || in.at("kind") != "multirotor") {
            return std::nullopt;
        }
        const json& s = in.at("size");
        return DroneSize{
            in.at("name").get<std::string>(), package::WholeNumber(s.at("motorCount")), s.at("diagonalMm").get<double>(),
            s.at("motorInFront").get<bool>(), s.at("propellerMm").get<double>(), package::WholeNumber(s.at("cells")),
            s.at("capacityMah").get<double>(), s.at("payloadKg").get<double>(), s.at("thrustToWeight").get<double>(),
            s.value("pitchMm", 0.0), BladesOf(s), BatteryOf(s)};
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<AirplaneSize> AirplaneSizeOf(const std::string& data) {
    try {
        const json in = json::parse(data);
        if (!in.contains("size") || in.at("kind") != "airplane") {
            return std::nullopt;
        }
        const json& s = in.at("size");
        return AirplaneSize{
            in.at("name").get<std::string>(), s.at("spanMm").get<double>(), s.at("rootChordMm").get<double>(),
            s.at("tipChordMm").get<double>(), s.at("sweepDeg").get<double>(), s.at("dihedralDeg").get<double>(),
            s.at("airfoil").get<std::string>(), s.at("lowWing").get<bool>(), s.at("lengthMm").get<double>(),
            s.at("bodyWidthMm").get<double>(), s.at("propellerMm").get<double>(), package::WholeNumber(s.at("cells")),
            s.at("capacityMah").get<double>(), s.at("payloadKg").get<double>(), s.value("pitchMm", 0.0),
            BladesOf(s), BatteryOf(s)};
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

kernel::Result<std::vector<NamedShape>> MakeDroneBodies(const DroneSize& size) {
    using Out = kernel::Result<std::vector<NamedShape>>;
    using kernel::KernelAdapter;
    try {
        const DroneLayout at = LayOut(size);
        std::vector<NamedShape> out;
        const auto add = [&](const std::string& name, const kernel::Result<kernel::Shape>& made) {
            if (!made) {
                Refuse(name + ": " + made.error);
            }
            out.push_back({name, made.value});
        };
        add("Frame", MakeMultirotorFrame(at.frame));
        const Vec3 box = BatteryBox(at.batteryKg);
        add("Battery",
            KernelAdapter::MakeBox(box.x, box.y, box.z, {-0.5 * box.x, -0.5 * box.y, at.frame.plateThicknessMm}));
        const double radius = 0.5 * at.motor.diameterMm;
        const double height = 0.8 * at.motor.diameterMm;
        const double thick = std::max(1.0, 0.008 * size.propellerMm);
        for (const auto& motor : at.motors) {
            add("Motor", KernelAdapter::MakeCylinder(radius, height, {motor.at, {0.0, 0.0, 1.0}}));
            const double across = std::atan2(motor.at.x, -motor.at.y); // The first blade lies across the arm
            const auto outline = PropellerOutline(motor.at, 0.5 * size.propellerMm, at.propeller.blades, across);
            const kernel::Plane3 plane{
                {0.0, 0.0, at.propellerHeightMm - 0.5 * thick}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
            const auto face = KernelAdapter::MakePolygonFace(outline, plane);
            add("Propeller", face ? KernelAdapter::Extrude(face.value, {0.0, 0.0, 1.0}, thick) : face);
        }
        return Out::Success(std::move(out));
    } catch (const std::exception& problem) {
        return Out::Failure(problem.what());
    }
}

} // namespace spark3d::aircraft
