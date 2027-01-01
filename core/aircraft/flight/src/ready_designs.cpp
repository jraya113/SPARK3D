#include "spark3d/aircraft/ready_designs.hpp"

#include "drive_json.hpp"
#include "spark3d/aircraft/propeller_estimate.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace spark3d::aircraft {

namespace {

using json = nlohmann::json;
using kernel::Vec3;

Vec3 ReadVector(const json& in) {
    if (!in.is_array() || in.size() != 3) {
        throw std::runtime_error("A position needs three numbers");
    }
    return {in[0].get<double>(), in[1].get<double>(), in[2].get<double>()};
}

Vec3 ReadVector(const json& in, const char* key) { return in.contains(key) ? ReadVector(in.at(key)) : Vec3{}; }

Vec3 ReadAxis(const std::string& text) {
    if (text.size() == 2 && (text[0] == '+' || text[0] == '-') && text[1] >= 'x' && text[1] <= 'z') {
        const double sign = text[0] == '+' ? 1.0 : -1.0;
        return {text[1] == 'x' ? sign : 0.0, text[1] == 'y' ? sign : 0.0, text[1] == 'z' ? sign : 0.0};
    }
    throw std::runtime_error("\"" + text + "\" is no axis, such as \"+x\"");
}

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

/// Turns the axes of a file into X forward, Y left and Z up.
struct Axes {
    Vec3 forward;
    Vec3 left;
    Vec3 up;

    Axes(const Vec3& f, const Vec3& u)
        : forward(f), left{u.y * f.z - u.z * f.y, u.z * f.x - u.x * f.z, u.x * f.y - u.y * f.x}, up(u) {
        if (std::abs(Dot(f, u)) > 0.5) {
            throw std::runtime_error("Forward and up can't be the same axis");
        }
    }
    [[nodiscard]] Vec3 Turn(const Vec3& v) const { return {Dot(v, forward), Dot(v, left), Dot(v, up)}; }
    [[nodiscard]] Vec3 TurnBack(const Vec3& v) const {
        return {v.x * forward.x + v.y * left.x + v.z * up.x, v.x * forward.y + v.y * left.y + v.z * up.y,
                v.x * forward.z + v.y * left.z + v.z * up.z};
    }
};

std::vector<MassItem> InAxes(std::vector<MassItem> masses, const Axes& axes, bool flight) {
    for (MassItem& item : masses) {
        const Vec3 size = flight ? axes.Turn(item.size) : axes.TurnBack(item.size);
        item.at = flight ? axes.Turn(item.at) : axes.TurnBack(item.at);
        item.size = {std::abs(size.x), std::abs(size.y), std::abs(size.z)};
    }
    return masses;
}

MassSum Weigh(const std::vector<MassItem>& masses, const Axes& axes) {
    auto sum = AddMasses(InAxes(masses, axes, true));
    if (!sum) {
        throw std::runtime_error(sum.error);
    }
    return sum.value;
}

Multirotor ReadMultirotor(const json& in, const Axes& axes, const std::vector<MassItem>& masses) {
    Multirotor out;
    for (const json& motor : in.at("motors")) {
        out.motors.push_back({axes.Turn(ReadVector(motor.at("at"))), motor.at("clockwise").get<bool>()});
    }
    out.drive = ReadDrive(in.at("drive"), static_cast<int>(out.motors.size()));
    const MassSum sum = Weigh(masses, axes);
    out.massKg = sum.massKg;
    out.centerOfGravity = sum.centerOfGravity;
    out.inertia = sum.inertia;
    out.rotorInertiaKgM2 = in.at("rotorInertiaKgM2").get<double>();
    out.bodyDragMm2 = in.at("bodyDragMm2").get<double>();
    out.otherPowerW = in.value("otherPowerW", 0.0);
    return out;
}

AirplaneDesign ReadAirplane(const json& in, const std::vector<MassItem>& masses) {
    AirplaneDesign out;
    for (const json& wing : in.at("wings")) {
        WingSpec spec;
        for (const json& station : wing.at("stations")) {
            auto airfoil = NacaAirfoil(station.at("naca").get<std::string>());
            if (!airfoil) {
                throw std::runtime_error(airfoil.error);
            }
            spec.stations.push_back({station.at("spanMm").get<double>(), station.at("chordMm").get<double>(),
                                     station.value("leadingEdgeMm", 0.0), station.value("twistDeg", 0.0),
                                     station.value("dihedralDeg", 0.0), std::move(airfoil.value)});
        }
        spec.rootLeadingEdge = ReadVector(wing, "at");
        spec.incidenceDeg = wing.value("incidenceDeg", 0.0);
        spec.fin = wing.value("fin", false);
        spec.mirrored = !spec.fin;
        out.shape.wings.push_back(std::move(spec));
        out.wingNames.push_back(wing.value("name", "Wing"));
    }
    for (const json& section : in.value("fuselage", json::array())) {
        out.fuselage.push_back({section.at("xMm").get<double>(), section.at("widthMm").get<double>(),
                                section.at("heightMm").get<double>(), section.value("zMm", 0.0)});
    }
    for (const json& c : in.at("controls")) {
        out.shape.controls.push_back(
            {c.at("name").get<std::string>(), package::WholeNumber<std::size_t>(c.at("wing")), c.at("fromMm").get<double>(),
             c.at("toMm").get<double>(), c.at("hinge").get<double>(),
             c.value("opposite", false) ? ControlSurface::Sides::Opposite : ControlSurface::Sides::Together});
    }
    out.cruiseMs = in.at("cruiseMs").get<double>();
    // The wings have X backwards and Y to the right.
    const MassSum sum = Weigh(masses, Axes({-1.0, 0.0, 0.0}, {0.0, 0.0, 1.0}));
    Airplane& a = out.airplane;
    a.massKg = sum.massKg;
    a.centerOfGravity = {-sum.centerOfGravity.x, -sum.centerOfGravity.y, sum.centerOfGravity.z};
    a.inertia = sum.inertia;
    a.bodyDragMm2 = in.at("bodyDragMm2").get<double>();
    a.drive = ReadDrive(in.at("drive"), 1);
    a.otherPowerW = in.value("otherPowerW", 0.0);
    a.propeller = ReadVector(in.at("propellerAt"));
    a.pitchControl = package::WholeNumber<std::size_t>(in.at("elevator"));
    return out;
}

/// With new test values when it has another shape than before. Without a pitch nobody can tell them.
kernel::Result<Propeller> ChangePropeller(const Propeller& before, const Propeller& wanted) {
    const bool same = std::abs(before.diameterMm - wanted.diameterMm) < 1.0e-6 && std::abs(before.pitchMm - wanted.pitchMm) < 1.0e-6 && before.blades == wanted.blades;
    if (!same && wanted.pitchMm > 0.0) {
        return EstimatePropeller(wanted.diameterMm, wanted.pitchMm, wanted.blades);
    }
    Propeller out = before;
    out.diameterMm = wanted.diameterMm;
    out.pitchMm = wanted.pitchMm;
    out.blades = wanted.blades;
    return kernel::Result<Propeller>::Success(std::move(out));
}

std::filesystem::path ExistingFile(const std::filesystem::path& folder, const std::string& name) {
    const auto file = (folder / std::filesystem::path(name)).lexically_normal();
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) {
        throw std::runtime_error("The file \"" + name + "\" is missing");
    }
    return file;
}

ReadyDesign Parse(const std::string& data) {
    const json in = json::parse(data);
    ReadyDesign out;
    out.data = data;
    out.name = in.at("name").get<std::string>();
    out.summary = in.at("summary").get<std::string>();
    out.notes = in.value("notes", "");
    out.author = in.at("author").get<std::string>();
    out.license = in.at("license").get<std::string>();
    out.licenseLink = in.value("licenseUrl", "");
    out.source = in.value("source", "");
    out.changes = in.value("changes", "");
    for (const json& mass : in.at("masses")) {
        out.masses.push_back({mass.at("name").get<std::string>(), mass.at("g").get<double>() * 1.0e-3,
                              ReadVector(mass, "at"), ReadVector(mass, "sizeMm")});
    }
    const std::string kind = in.at("kind").get<std::string>();
    if (kind == "multirotor") {
        out.forward = ReadAxis(in.at("forward").get<std::string>());
        out.up = ReadAxis(in.at("up").get<std::string>());
        out.multirotor = ReadMultirotor(in, Axes(out.forward, out.up), out.masses);
    } else if (kind == "airplane") {
        out.forward = {-1.0, 0.0, 0.0};
        out.airplane = ReadAirplane(in, out.masses);
    } else {
        throw std::runtime_error("\"" + kind + "\" is no kind of aircraft");
    }
    return out;
}

ReadyDesign ReadDesign(const std::filesystem::path& folder) {
    std::ifstream file(folder / "design.json", std::ios::binary);
    ReadyDesign out = Parse(std::string(std::istreambuf_iterator<char>(file), {}));
    out.id = folder.filename().string();
    const json in = json::parse(out.data);
    if (in.contains("licenseFile")) {
        out.licenseFile = ExistingFile(folder, in.at("licenseFile").get<std::string>());
    }
    for (const json& part : in.value("parts", json::array())) {
        DesignPart read{
            part.at("name").get<std::string>(), ExistingFile(folder, part.at("file").get<std::string>()), {}};
        for (const json& place : part.value("places", json::array({json::object()}))) {
            read.places.push_back({ReadVector(place, "turnDeg"), ReadVector(place, "moveMm")});
        }
        out.parts.push_back(std::move(read));
    }
    return out;
}

} // namespace

kernel::Result<kernel::Shape> PlacePart(const kernel::Shape& part, const PartPlace& place) {
    kernel::Result<kernel::Shape> out = kernel::Result<kernel::Shape>::Success(part);
    const auto turn = [&](const Vec3& axis, double degrees) {
        if (out && degrees != 0.0) {
            out = kernel::RotateShape(out.value, {{}, axis}, degrees);
        }
    };
    turn({1.0, 0.0, 0.0}, place.turnDeg.x);
    turn({0.0, 1.0, 0.0}, place.turnDeg.y);
    turn({0.0, 0.0, 1.0}, place.turnDeg.z);
    if (out && Dot(place.moveMm, place.moveMm) > 0.0) {
        out = kernel::TranslateShape(out.value, place.moveMm);
    }
    return out;
}

kernel::Result<std::vector<ReadyDesign>> ReadDesigns(const std::filesystem::path& folder) {
    using Out = kernel::Result<std::vector<ReadyDesign>>;
    std::vector<ReadyDesign> designs;
    std::error_code error;
    std::filesystem::directory_iterator entry(folder, error);
    for (; !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        if (!std::filesystem::is_regular_file(entry->path() / "design.json", error)) {
            error.clear();
            continue;
        }
        try {
            designs.push_back(ReadDesign(entry->path()));
        } catch (const std::exception& problem) {
            return Out::Failure("The design \"" + entry->path().filename().string() +
                                "\" can't be read: " + problem.what());
        }
    }
    if (error) {
        return Out::Failure("The folder with the designs can't be read");
    }
    std::sort(designs.begin(), designs.end(),
              [](const ReadyDesign& a, const ReadyDesign& b) { return a.name < b.name; });
    return Out::Success(std::move(designs));
}

kernel::Result<ReadyDesign> ParseDesign(const std::string& data) {
    using Out = kernel::Result<ReadyDesign>;
    try {
        return Out::Success(Parse(data));
    } catch (const std::exception& problem) {
        return Out::Failure(std::string("The data of the aircraft can't be read: ") + problem.what());
    }
}

DesignChange ValuesOf(const ReadyDesign& design) {
    DesignChange out;
    out.masses = InAxes(design.masses, Axes(design.forward, design.up), true);
    if (design.multirotor) {
        out.drive = design.multirotor->drive;
        out.otherPowerW = design.multirotor->otherPowerW;
    } else if (design.airplane) {
        out.drive = design.airplane->airplane.drive;
        out.cruiseMs = design.airplane->cruiseMs;
        out.otherPowerW = design.airplane->airplane.otherPowerW;
    }
    return out;
}

kernel::Result<std::string> ChangeDesign(const std::string& data, const DesignChange& change) {
    using Out = kernel::Result<std::string>;
    const auto before = ParseDesign(data);
    if (!before) {
        return Out::Failure(before.error);
    }
    const Motor& m = change.drive.motor;
    const Battery& b = change.drive.battery;
    if (!(m.turnsPerVolt > 0.0) || !(m.resistanceOhm > 0.0) || !(m.maxCurrentA > 0.0) || !(b.cells > 0) ||
        !(b.capacityMah > 0.0) || !(change.drive.propeller.diameterMm > 0.0) ||
        (before.value.airplane && !(change.cruiseMs > 0.0))) {
        return Out::Failure("The motor, the propeller, the battery and the speed need values above 0");
    }
    if (!(b.cellVoltage > 0.0) || !(b.usablePart > 0.0) || !(b.usablePart <= 1.0) || !(change.otherPowerW >= 0.0)) {
        return Out::Failure(
            "The battery needs a voltage and a usable part of up to 100%, and the power of other devices "
            "can't be negative");
    }
    const auto propeller = ChangePropeller(ValuesOf(before.value).drive.propeller, change.drive.propeller);
    if (!propeller) {
        return Out::Failure(propeller.error);
    }
    // In mg, so that a mass that was typed in grams stays a short number.
    const auto grams = [](double kg) { return std::round(kg * 1.0e6) * 1.0e-3; };
    json out = json::parse(data);
    json masses = json::array();
    for (const MassItem& item : InAxes(change.masses, Axes(before.value.forward, before.value.up), false)) {
        if (!(item.massKg >= 0.0)) {
            return Out::Failure("A mass can't be negative");
        }
        masses.push_back({{"name", item.name},
                          {"g", grams(item.massKg)},
                          {"at", {item.at.x, item.at.y, item.at.z}},
                          {"sizeMm", {item.size.x, item.size.y, item.size.z}}});
    }
    out["masses"] = std::move(masses);
    json& drive = out["drive"];
    drive["motor"] = MotorJson(m);
    drive["propeller"] = PropellerJson(propeller.value);
    drive["battery"] = BatteryJson(b);
    out["otherPowerW"] = change.otherPowerW;
    if (before.value.airplane) {
        out["cruiseMs"] = change.cruiseMs;
    }
    std::string text = out.dump(2);
    if (const auto after = ParseDesign(text); !after) {
        return Out::Failure(after.error);
    }
    return Out::Success(std::move(text));
}

kernel::Result<kernel::Shape> TurnToFlight(const ReadyDesign& design, const kernel::Shape& part) {
    const Vec3& f = design.forward;
    const Vec3& u = design.up;
    if (std::abs(Dot(f, u)) > 0.5) {
        return kernel::Result<kernel::Shape>::Failure("Forward and up can't be the same axis");
    }
    const Axes axes(f, u);
    return kernel::PlaceOnFrame(part, {{}, axes.Turn({0.0, 0.0, 1.0}), axes.Turn({1.0, 0.0, 0.0})});
}

Vec3 CenterInFlight(const ReadyDesign& design) {
    if (design.multirotor) {
        return design.multirotor->centerOfGravity;
    }
    const Vec3 at = design.airplane ? design.airplane->airplane.centerOfGravity : Vec3{};
    return {-at.x, -at.y, at.z};
}

kernel::Result<std::vector<NamedShape>> MakeAirplaneBodies(const ReadyDesign& design) {
    using Out = kernel::Result<std::vector<NamedShape>>;
    if (!design.airplane) {
        return Out::Failure("This design is not an airplane");
    }
    const AirplaneDesign& airplane = *design.airplane;
    std::vector<NamedShape> out;
    std::string problem;
    const auto add = [&](const std::string& name, const kernel::Result<kernel::Shape>& made) {
        const auto turned = made ? TurnToFlight(design, made.value) : made;
        if (turned) {
            out.push_back({name, turned.value});
        } else if (problem.empty()) {
            problem = name + ": " + turned.error;
        }
    };
    if (!airplane.fuselage.empty()) {
        add("Fuselage", MakeFuselage(airplane.fuselage));
    }
    for (std::size_t i = 0; i < airplane.shape.wings.size(); ++i) {
        add(airplane.wingNames[i], MakeWing(airplane.shape.wings[i]));
    }
    return problem.empty() ? Out::Success(std::move(out)) : Out::Failure(problem);
}

} // namespace spark3d::aircraft
