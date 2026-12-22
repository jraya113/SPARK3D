#include "spark3d/aircraft/ready_designs.hpp"

#include "spark3d/kernel/shape_placement.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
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
};

MassSum Weigh(const std::vector<MassItem>& masses, const Axes& axes) {
    std::vector<MassItem> turned = masses;
    for (MassItem& item : turned) {
        const Vec3 size = axes.Turn(item.size);
        item.at = axes.Turn(item.at);
        item.size = {std::abs(size.x), std::abs(size.y), std::abs(size.z)};
    }
    auto sum = AddMasses(turned);
    if (!sum) {
        throw std::runtime_error(sum.error);
    }
    return sum.value;
}

ElectricDrive ReadDrive(const json& in, int motors) {
    ElectricDrive out;
    out.motorCount = motors;
    const json& motor = in.at("motor");
    out.motor = {motor.at("turnsPerVolt").get<double>(), motor.at("resistanceOhm").get<double>(),
                 motor.at("noLoadCurrentA").get<double>(), motor.at("maxCurrentA").get<double>()};
    const json& propeller = in.at("propeller");
    out.propeller.diameterMm = propeller.at("diameterMm").get<double>();
    for (const json& point : propeller.at("points")) {
        const Vec3 p = ReadVector(point);
        out.propeller.points.push_back({p.x, p.y, p.z});
    }
    const json& battery = in.at("battery");
    out.battery = {battery.at("cells").get<int>(), battery.at("cellVoltage").get<double>(),
                   battery.at("capacityMah").get<double>(), battery.at("resistanceOhm").get<double>(),
                   battery.at("usablePart").get<double>()};
    return out;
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
    }
    for (const json& c : in.at("controls")) {
        out.shape.controls.push_back(
            {c.at("name").get<std::string>(), c.at("wing").get<std::size_t>(), c.at("fromMm").get<double>(),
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
    a.propeller = ReadVector(in.at("propellerAt"));
    a.pitchControl = in.at("elevator").get<std::size_t>();
    return out;
}

std::filesystem::path ExistingFile(const std::filesystem::path& folder, const std::string& name) {
    const auto file = (folder / std::filesystem::path(name)).lexically_normal();
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) {
        throw std::runtime_error("The file \"" + name + "\" is missing");
    }
    return file;
}

ReadyDesign ReadDesign(const std::filesystem::path& folder) {
    std::ifstream file(folder / "design.json");
    const json in = json::parse(file);
    ReadyDesign out;
    out.id = folder.filename().string();
    out.name = in.at("name").get<std::string>();
    out.summary = in.at("summary").get<std::string>();
    out.notes = in.value("notes", "");
    out.author = in.at("author").get<std::string>();
    out.license = in.at("license").get<std::string>();
    out.licenseLink = in.value("licenseUrl", "");
    if (in.contains("licenseFile")) {
        out.licenseFile = ExistingFile(folder, in.at("licenseFile").get<std::string>());
    }
    out.source = in.value("source", "");
    out.changes = in.value("changes", "");
    for (const json& part : in.value("parts", json::array())) {
        DesignPart read{
            part.at("name").get<std::string>(), ExistingFile(folder, part.at("file").get<std::string>()), {}};
        for (const json& place : part.value("places", json::array({json::object()}))) {
            read.places.push_back({ReadVector(place, "turnDeg"), ReadVector(place, "moveMm")});
        }
        out.parts.push_back(std::move(read));
    }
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

} // namespace spark3d::aircraft
