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
#include <optional>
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

/// Writes the design of an airplane from its sizes
class AirplaneWriting {
public:
    explicit AirplaneWriting(const AirplaneSize& size) : size_(size) {}

    std::string Run();

private:
    struct Weight {
        const char* name;
        double kg;
        Vec3 at;
        Vec3 size;
    };

    void SizeTail();
    void WeighParts();
    void PlaceWeights();
    void WriteBody();

    const AirplaneSize& size_;
    double half_ = 0.0;
    WingSpec wing_;
    double bodyHeight_ = 0.0;
    WingFigures w_;
    double nose_ = 0.0;
    double end_ = 0.0;
    WingSpec tail_;
    WingSpec fin_;
    double tailArea_ = 0.0;
    double finArea_ = 0.0;
    double center_ = 0.0;
    Propeller propeller_;
    Battery battery_;
    double batteryKg_ = 0.0;
    Vec3 box_;
    double wingKg_ = 0.0;
    double tailKg_ = 0.0;
    double finKg_ = 0.0;
    double bodyKg_ = 0.0;
    double servosKg_ = 0.0;
    double fixed_ = 0.0;
    std::vector<Weight> weights_;
    ChosenMotor motor_;
    double total_ = 0.0;
    double cruise_ = 0.0;
    json out_;
    json body_;
};

std::string AirplaneWriting::Run() {
    CheckPositive({size_.spanMm, size_.rootChordMm, size_.tipChordMm, size_.lengthMm, size_.bodyWidthMm, size_.propellerMm,
                   size_.capacityMah, static_cast<double>(size_.cells)});
    if (!(size_.payloadKg >= 0.0)) {
        Refuse("The load can't be negative");
    }
    if (!(std::abs(size_.sweepDeg) <= 35.0) || !(std::abs(size_.dihedralDeg) <= 15.0)) {
        Refuse("The wing can sweep up to 35 degrees and rise up to 15 degrees");
    }
    half_ = 0.5 * size_.spanMm;
    wing_ =
        Surface(size_.airfoil, half_, size_.rootChordMm, size_.tipChordMm, half_ * std::tan(size_.sweepDeg * kPi / 180.0));
    bodyHeight_ = 1.25 * size_.bodyWidthMm;
    wing_.stations[0].dihedralDeg = size_.dihedralDeg;
    wing_.stations[1].twistDeg = -1.5; // The tip stalls last
    wing_.incidenceDeg = 1.5;
    wing_.rootLeadingEdge = {0.0, 0.0, (size_.lowWing ? -0.4 : 0.5) * bodyHeight_};
    w_ = Measured(wing_);

    SizeTail();

    propeller_ = MakePropeller(size_.propellerMm, size_.pitchMm, size_.blades);
    battery_ = MakeBattery(size_.battery, size_.cells, size_.capacityMah);
    batteryKg_ = BatteryKg(battery_);
    box_ = BatteryBox(batteryKg_);

    WeighParts();
    PlaceWeights();

    out_ = StartOf(size_.name, "airplane", "An airplane from your own dimensions.");
    out_["wings"] = {WingJson("Wing", wing_, size_.airfoil), WingJson("Tail", tail_, "0009"), WingJson("Fin", fin_, "0009")};
    body_ = json::array();
    WriteBody();
    return Finish(out_);
}

void AirplaneWriting::SizeTail() {
    // The wing starts a quarter of the length behind the nose. The tail ends where the body ends.
    nose_ = -0.25 * size_.lengthMm;
    end_ = 0.75 * size_.lengthMm;
    double arm = 0.6 * size_.lengthMm;
    for (int i = 0; i < kSteps; ++i) {
        if (arm < 1.3 * w_.meanChordMm) {
            Refuse("The airplane is too short for its wing. Make it longer or the wing chord smaller");
        }
        tailArea_ = 0.7 * w_.areaMm2 * w_.meanChordMm / arm;
        finArea_ = 0.045 * w_.areaMm2 * w_.spanMm / arm;
        const double tailSpan = std::sqrt(3.5 * tailArea_);
        const double tailChord = tailArea_ / tailSpan;
        const double finHeight = std::sqrt(1.4 * finArea_);
        const double finChord = finArea_ / finHeight;
        tail_ = Surface("0009", 0.5 * tailSpan, 1.12 * tailChord, 0.88 * tailChord, 0.16 * tailChord);
        tail_.rootLeadingEdge = {end_ - 1.12 * tailChord, 0.0, 0.0};
        fin_ = Surface("0009", finHeight, 1.28 * finChord, 0.72 * finChord, 0.48 * finChord);
        fin_.fin = true;
        fin_.mirrored = false;
        fin_.rootLeadingEdge = {end_ - 1.28 * finChord, 0.0, 5.0};
        arm = Measured(tail_).quarterChord.x - w_.quarterChord.x;
    }
    const auto balance = EstimateBalance(wing_, tail_, 0.0);
    if (!balance) {
        Refuse(balance.error);
    }
    center_ = balance.value.neutralPointMm - kStaticMargin * w_.meanChordMm;
}

void AirplaneWriting::WeighParts() {
    // Larger airplanes need stronger, heavier structures.
    const double larger = std::sqrt(size_.spanMm / 1200.0);
    wingKg_ = 1.05e-6 * larger * w_.areaMm2;
    tailKg_ = 0.7e-6 * larger * tailArea_;
    finKg_ = 0.7e-6 * larger * finArea_;
    bodyKg_ = 0.9e-6 * larger * size_.lengthMm * 0.8 * (size_.bodyWidthMm + bodyHeight_) * 1.6;
    servosKg_ = 0.045 * larger * larger + 0.015;
    fixed_ = wingKg_ + tailKg_ + finKg_ + bodyKg_ + servosKg_ + batteryKg_ + size_.payloadKg;

    total_ = fixed_;
}

void AirplaneWriting::PlaceWeights() {
    for (int i = 0; i < kSteps; ++i) {
        cruise_ = std::sqrt(2.0 * total_ * kGravity / (kAirDensity * w_.areaMm2 * 1.0e-6 * kCruiseLift));
        // Where the propeller gives no more thrust, it must be well above the usual speed.
        const double turns = 1.9 * cruise_ / (0.7e-3 * size_.propellerMm);
        motor_ = ChooseMotor(propeller_, battery_, 1, 0.7 * total_ * kGravity, turns);
        const double motorKg = motor_.massKg + PropellerKg(size_.propellerMm);
        const double length = 0.8 * motor_.diameterMm;
        const double height = wing_.rootLeadingEdge.z;
        weights_ = {
            {"Wing",
             wingKg_,
             {w_.quarterChord.x + 0.17 * w_.meanChordMm, 0, w_.quarterChord.z},
             {0.9 * w_.meanChordMm, size_.spanMm, std::max(20.0, 2.0 * std::abs(w_.quarterChord.z - height))}},
            {"Fuselage",
             bodyKg_,
             {nose_ + 0.42 * size_.lengthMm, 0, 0},
             {0.9 * size_.lengthMm, size_.bodyWidthMm, bodyHeight_}},
            {"Tail",
             tailKg_,
             {end_ - 0.5 * tail_.stations[0].chordMm, 0, 0},
             {tail_.stations[0].chordMm, 2.0 * tail_.stations[1].spanMm, 10}},
            {"Fin",
             finKg_,
             {end_ - 0.5 * fin_.stations[0].chordMm, 0, 0.5 * fin_.stations[1].spanMm},
             {fin_.stations[0].chordMm, 10, fin_.stations[1].spanMm}},
            {"Motor and propeller", motorKg, {nose_ + 0.5 * length, 0, 0}, {length, motor_.diameterMm, motor_.diameterMm}},
            {"Speed controller", 0.25 * motor_.massKg, {nose_ + length + 30, 0, 0}, {50, 25, 10}},
            {"Servos and receiver", servosKg_, {0.6 * size_.rootChordMm, 0, 0}, {80, 0.6 * size_.bodyWidthMm, 20}},
            {"Load", size_.payloadKg, {center_, 0, 0}, {60, 0.6 * size_.bodyWidthMm, 40}},
        };
        double sum = batteryKg_;
        double moment = 0.0; // Around the center of gravity that is wanted
        for (const auto& weight : weights_) {
            sum += weight.kg;
            moment += weight.kg * (weight.at.x - center_);
        }
        const double wires = 0.05 * sum;
        weights_.push_back({"Wires, screws and glue", wires, {center_, 0, 0}, {0.4 * size_.lengthMm, 50, 40}});
        const double foremost = std::min(center_, nose_ + length + 60.0 + 0.5 * box_.x);
        const double wanted = center_ - moment / batteryKg_;
        const double at = std::clamp(wanted, foremost, std::max(foremost, 0.35 * size_.lengthMm));
        weights_.push_back({"Battery", batteryKg_, {at, 0, 0}, box_});
        total_ = sum + wires;
        if (const double left = moment + batteryKg_ * (at - center_); left > 1.0e-3) {
            const double ballast = left / (center_ - (nose_ + 15.0));
            weights_.push_back({"Weight in the nose", ballast, {nose_ + 15.0, 0, 0}, {20, 30, 30}});
            total_ += ballast;
        }
        if (total_ > 25.0 * fixed_) {
            Refuse("No motor can fly this. Use a larger propeller or a larger wing");
        }
    }
}

void AirplaneWriting::WriteBody() {
    // The shape of the trainer, stretched to this airplane.
    const double shapes[][3] = {{0.0, 0.48, 0.38},  {0.03, 0.83, 0.69}, {0.19, 1.0, 1.0},
                                {0.42, 0.94, 0.93}, {0.69, 0.48, 0.44}, {1.0, 0.17, 0.2}};
    for (const auto& s : shapes) {
        body_.push_back({{"xMm", nose_ + s[0] * size_.lengthMm},
                         {"widthMm", s[1] * size_.bodyWidthMm},
                         {"heightMm", s[2] * bodyHeight_},
                         {"zMm", 0.0}});
    }
    out_["fuselage"] = std::move(body_);
    out_["controls"] = {
        {{"name", "Elevator"}, {"wing", 1}, {"fromMm", 0.0}, {"toMm", tail_.stations[1].spanMm}, {"hinge", 0.65}},
        {{"name", "Ailerons"},
         {"wing", 0},
         {"fromMm", 0.53 * half_},
         {"toMm", 0.97 * half_},
         {"hinge", 0.75},
         {"opposite", true}},
        {{"name", "Rudder"}, {"wing", 2}, {"fromMm", 0.0}, {"toMm", fin_.stations[1].spanMm}, {"hinge", 0.6}}};
    out_["elevator"] = 0;
    out_["cruiseMs"] = Round(cruise_, 0.5);
    json masses = json::array();
    for (const auto& weight : weights_) {
        if (weight.kg > 0.0) {
            masses.push_back(MassJson(weight.name, weight.kg, weight.at, weight.size));
        }
    }
    out_["masses"] = std::move(masses);
    out_["propellerAt"] = {nose_ - 5.0, 0.0, 0.0};
    out_["drive"] = DriveJson(motor_.motor, propeller_, battery_);
    out_["otherPowerW"] = 2.0; // The receiver and the servos
    out_["bodyDragMm2"] = std::round(0.25 * kPi * size_.bodyWidthMm * bodyHeight_);
    out_["size"] = {{"spanMm", size_.spanMm},
                    {"rootChordMm", size_.rootChordMm},
                    {"tipChordMm", size_.tipChordMm},
                    {"sweepDeg", size_.sweepDeg},
                    {"dihedralDeg", size_.dihedralDeg},
                    {"airfoil", size_.airfoil},
                    {"lowWing", size_.lowWing},
                    {"lengthMm", size_.lengthMm},
                    {"bodyWidthMm", size_.bodyWidthMm},
                    {"propellerMm", size_.propellerMm},
                    {"cells", size_.cells},
                    {"capacityMah", size_.capacityMah},
                    {"payloadKg", size_.payloadKg},
                    {"pitchMm", propeller_.pitchMm},
                    {"blades", propeller_.blades},
                    {"battery", ChemistryOf(size_.battery).name}};
}

std::string WriteAirplane(const AirplaneSize& size) {
    return AirplaneWriting(size).Run();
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
