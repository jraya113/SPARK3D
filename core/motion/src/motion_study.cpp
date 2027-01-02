#include "spark3d/motion/motion_study.hpp"

#include "vectors.hpp"
#include "spark3d/document/feature_params.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>

namespace spark3d::motion {

using nlohmann::json;

NLOHMANN_JSON_SERIALIZE_ENUM(Driver::Kind, {{Driver::Kind::Motor, "motor"}, {Driver::Kind::Spring, "spring"}, {Driver::Kind::Force, "force"}})
NLOHMANN_JSON_SERIALIZE_ENUM(Motor::Drive, {{Motor::Drive::Speed, "speed"}, {Motor::Drive::Effort, "effort"}, {Motor::Drive::Position, "position"}})

namespace {

json List(const Vec3& v) { return json::array({v.x, v.y, v.z}); }

Vec3 VectorOf(const json& from, const char* name, const Vec3& usual) {
    const auto it = from.find(name);
    return it == from.end() ? usual : Vec3{it->at(0).get<double>(), it->at(1).get<double>(), it->at(2).get<double>()};
}

json ToJson(const Driver& d) {
    json out{{"id", d.id}, {"name", d.name}, {"kind", d.kind}, {"active", d.active}, {"value", d.value}, {"from", d.from}, {"until", d.until}};
    if (d.kind == Driver::Kind::Motor) {
        out.update({{"joint", d.jointId}, {"slides", d.slides}, {"drive", d.drive}, {"most", d.most}});
        return out;
    }
    out.update({{"body", d.bodyId}, {"item", d.itemId}, {"place", List(d.place)}});
    if (d.kind == Driver::Kind::Spring) {
        out.update({{"other_body", d.otherBodyId}, {"other_item", d.otherItemId}, {"n_per_mm", d.newtonPerMm}, {"damping", d.damping}, {"rest", d.restLength}});
    } else {
        out.update({{"along_face", d.alongFace}, {"direction", List(d.direction)}, {"flipped", d.flipped}, {"turns", d.turnsWithPart}});
    }
    return out;
}

Driver DriverFrom(const json& from) {
    Driver d;
    d.id = from.value("id", 0);
    d.name = from.value("name", std::string());
    d.kind = from.value("kind", d.kind);
    d.active = from.value("active", true);
    d.jointId = from.value("joint", std::string());
    d.slides = from.value("slides", false);
    d.drive = from.value("drive", d.drive);
    d.value = from.value("value", d.value);
    d.most = from.value("most", 0.0);
    d.bodyId = from.value("body", std::string());
    d.itemId = from.value("item", std::string());
    d.otherBodyId = from.value("other_body", std::string());
    d.otherItemId = from.value("other_item", std::string());
    d.place = VectorOf(from, "place", {});
    d.newtonPerMm = from.value("n_per_mm", d.newtonPerMm);
    d.damping = from.value("damping", 0.0);
    d.restLength = from.value("rest", 0.0);
    d.alongFace = from.value("along_face", true);
    d.direction = VectorOf(from, "direction", d.direction);
    d.flipped = from.value("flipped", false);
    d.turnsWithPart = from.value("turns", false);
    d.from = from.value("from", 0.0);
    d.until = from.value("until", 0.0);
    return d;
}

std::string FreeName(const std::string& kind, const std::set<std::string>& names) {
    int number = 1;
    while (names.contains(kind + ' ' + std::to_string(number))) {
        ++number;
    }
    return kind + ' ' + std::to_string(number);
}

template <typename T>
int FreeId(const std::vector<T>& list) {
    int id = 1;
    for (const auto& each : list) {
        id = std::max(id, each.id + 1);
    }
    return id;
}

} // namespace

std::string ToJson(const MotionBook& book) {
    if (book.studies.empty()) {
        return {};
    }
    json studies = json::array();
    for (const auto& s : book.studies) {
        json drivers = json::array();
        for (const auto& d : s.drivers) {
            drivers.push_back(ToJson(d));
        }
        studies.push_back({{"id", s.id}, {"name", s.name}, {"seconds", s.seconds}, {"gravity", s.hasGravity}, {"down", List(s.down)}, {"collides", s.collides},
                           {"floor", s.hasFloor}, {"floor_drop", s.floorDrop}, {"friction", s.friction}, {"bounce", s.bounce}, {"released", s.released},
                           {"drivers", std::move(drivers)}});
    }
    return json{{"version", 1}, {"studies", std::move(studies)}}.dump();
}

kernel::Result<MotionBook> BookFromJson(std::string_view text) {
    using Out = kernel::Result<MotionBook>;
    MotionBook out;
    if (text.empty()) {
        return Out::Success(out);
    }
    try {
        const auto read = json::parse(text);
        if (read.value("version", 1) > 1) {
            return Out::Failure("The motion studies were made with a newer version of Spark Designer");
        }
        for (const auto& from : read.at("studies")) {
            MotionStudy s;
            s.id = from.value("id", 0);
            s.name = from.value("name", std::string());
            s.seconds = from.value("seconds", s.seconds);
            s.hasGravity = from.value("gravity", true);
            s.down = VectorOf(from, "down", s.down);
            s.collides = from.value("collides", false);
            s.hasFloor = from.value("floor", false);
            s.floorDrop = from.value("floor_drop", 0.0);
            s.friction = from.value("friction", s.friction);
            s.bounce = from.value("bounce", 0.0);
            s.released = from.value("released", std::vector<std::string>{});
            for (const auto& d : from.value("drivers", json::array())) {
                s.drivers.push_back(DriverFrom(d));
            }
            if (const auto problem = ProblemOf(s); !problem.empty()) {
                return Out::Failure("The motion study " + s.name + " cannot be used. " + problem);
            }
            out.studies.push_back(std::move(s));
        }
    } catch (const json::exception&) {
        return Out::Failure("The motion studies of the document cannot be read");
    }
    return Out::Success(std::move(out));
}

MotionStudy NewStudy(const MotionBook& book, const document::ICommandSession& session) {
    MotionStudy out;
    out.id = FreeId(book.studies);
    std::set<std::string> names;
    for (const auto& s : book.studies) {
        names.insert(s.name);
    }
    out.name = FreeName("Motion", names);
    for (const auto& f : session.ListFeatures()) {
        const auto get = [&](const char* name) {
            const auto it = f.parameters.find(name);
            return it == f.parameters.end() ? 0.0 : it->second;
        };
        const auto kind = static_cast<assembly::ConstraintKind>(static_cast<int>(get(document::param::kKind)));
        if (f.type == document::FeatureType::Constraint && (kind == assembly::ConstraintKind::Angle || get(document::param::kDriven) != 0.0)) {
            out.released.push_back(f.id);
        }
    }
    return out;
}

void NameDriver(const MotionStudy& study, Driver& driver) {
    driver.id = FreeId(study.drivers);
    std::set<std::string> names;
    for (const auto& d : study.drivers) {
        names.insert(d.name);
    }
    driver.name = FreeName(driver.kind == Driver::Kind::Motor ? "Motor" : driver.kind == Driver::Kind::Spring ? "Spring" : "Force", names);
}

std::string ProblemOf(const MotionStudy& s) {
    if (!(s.seconds >= 0.05 && s.seconds <= 120.0)) {
        return "A motion lasts from 0.05 to 120 seconds.";
    }
    if (!(s.friction >= 0.0 && s.friction <= 2.0) || !(s.bounce >= 0.0 && s.bounce <= 1.0)) {
        return "Friction goes from 0 to 2, and bounce from 0 to 1.";
    }
    if (!(Length(s.down) > 1.0e-9) || !std::isfinite(Length(s.down)) || !std::isfinite(s.floorDrop)) {
        return "Gravity needs a direction.";
    }
    for (const auto& d : s.drivers) {
        if (auto problem = ProblemOf(d); !problem.empty()) {
            return d.name + ": " + problem;
        }
    }
    return {};
}

std::string ProblemOf(const Driver& d) {
    for (const double value : {d.value, d.most, d.newtonPerMm, d.damping, d.restLength, d.from, d.until, d.direction.x, d.direction.y, d.direction.z}) {
        if (!std::isfinite(value) || std::abs(value) > 1.0e9) {
            return "A value is too large.";
        }
    }
    if (d.from < 0.0 || (d.until != 0.0 && d.until <= d.from)) {
        return "The end has to be after the beginning.";
    }
    switch (d.kind) {
    case Driver::Kind::Motor:
        return d.most < 0.0 ? "The largest torque cannot be negative." : d.drive == Motor::Drive::Speed && !d.slides && std::abs(d.value) > 20000.0
               ? "A motor turns with up to 20000 rpm."
               : std::string();
    case Driver::Kind::Spring:
        return !(d.newtonPerMm >= 0.0) || d.damping < 0.0 || d.restLength < 0.0  ? "The values of a spring cannot be negative."
               : d.newtonPerMm == 0.0 && d.damping == 0.0 ? "A spring needs a stiffness or a damping."
                                                          : std::string();
    case Driver::Kind::Force: return !d.alongFace && Length(d.direction) < 1.0e-9 ? "The force needs a direction." : std::string();
    }
    return {};
}

} // namespace spark3d::motion
