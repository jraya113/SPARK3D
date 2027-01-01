#include "openrocket_parts.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/materials.hpp"

#include <cctype>
#include <cmath>
#include <optional>
#include <utility>

namespace spark3d::document::openrocket {

bool Is(const Node& n, std::string_view name) { return n.name == name; }

bool IsBody(const Node& n) { return Is(n, "nosecone") || Is(n, "bodytube") || Is(n, "transition"); }

bool IsFins(const Node& n) { return Is(n, "trapezoidfinset") || Is(n, "ellipticalfinset") || Is(n, "freeformfinset"); }

bool IsBeside(const Node& n) { return Is(n, "podset") || Is(n, "parallelstage") || Is(n, "booster"); }

std::string NameOf(const Node& n) {
    auto name = n.Text("name");
    return name.empty() ? "Part" : name;
}

std::vector<const Node*> PartsIn(const Node& n) {
    std::vector<const Node*> out;
    if (const auto* list = n.Child("subcomponents")) {
        for (const auto& child : list->children) {
            out.push_back(&child);
        }
    }
    return out;
}

double TubeVolume(double length, double outer, double inner) {
    return kPi * length * std::max(0.0, outer * outer - inner * inner);
}

int MaterialOf(const Node& n) {
    std::string name = n.Text("material");
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    constexpr std::pair<std::string_view, std::string_view> kWords[] = {
        {"balsa", "Balsa"},           {"plywood", "Birch plywood"},     {"basswood", "Basswood"},
        {"fiberglass", "Fiberglass"}, {"carbon fiber", "Carbon fiber"}, {"aluminum", "Aluminum"},
        {"polycarbonate", "Polycarbonate"}, {"polystyrene", "Polystyrene"}, {"cardboard", "Cardboard"},
        {"phenolic", "Phenolic tube"}};
    for (const auto& [word, material] : kWords) {
        if (name.find(word) != std::string::npos) {
            const auto& all = rocketry::RocketMaterials();
            const auto it = std::ranges::find(all, material, [](const auto& m) { return std::string_view(m.name); });
            return it == all.end() ? -1 : static_cast<int>(it - all.begin());
        }
    }
    return -1;
}

double Density(const Node& n, std::string_view material) {
    const auto* m = n.Child(material);
    return m ? std::max(0.0, m->AttributeNumber("density", 0.0)) : 0.0;
}

int Instances(const Node& n) {
    return std::clamp(static_cast<int>(n.Number("instancecount", 1.0)), 1, 100);
}

int TubesOf(const Node& n) {
    const auto kind = n.Text("clusterconfiguration");
    if (kind == "double") {
        return 2;
    }
    return !kind.empty() && kind.front() >= '2' && kind.front() <= '9' ? kind.front() - '0' : 1;
}

double Volume(const BodySection& section) {
    rocketry::RocketDesign alone;
    alone.body.push_back(section);
    alone.body.back().density = 1.0;
    return rocketry::EmptyMass(alone).mass;
}

double Volume(const FinSet& fins) {
    rocketry::RocketDesign alone;
    alone.fins.push_back(fins);
    alone.fins.back().density = 1.0;
    return rocketry::EmptyMass(alone).mass;
}

double LengthOf(const Node& n) {
    if (IsFins(n)) {
        if (Is(n, "freeformfinset")) {
            const auto* points = n.Child("finpoints");
            return points && !points->children.empty() ? std::max(0.0, points->children.back().AttributeNumber("x", 0.0)) : 0.0;
        }
        return n.Number("rootchord", 0.0);
    }
    return std::max(0.0, n.Number("length").value_or(n.Number("packedlength", 0.0)));
}

double StartOf(const Node& n, double length, double hostStart, double hostLength) {
    const auto* offset = n.Child("axialoffset");
    std::string method = offset ? offset->Attribute("method") : std::string();
    if (!offset) { // Older versions
        offset = n.Child("position");
        method = offset ? offset->Attribute("type") : std::string();
    }
    const double by = offset ? n.Number(offset->name, 0.0) : 0.0;
    if (method == "absolute") {
        return by;
    }
    if (method == "bottom") {
        return hostStart + hostLength - length + by;
    }
    if (method == "middle") {
        return hostStart + 0.5 * (hostLength - length) + by;
    }
    if (method == "after") {
        return hostStart + hostLength + by;
    }
    return hostStart + by;
}

std::vector<rocketry::FinPoint> OutlineOf(const Node& n) {
    std::vector<rocketry::FinPoint> out;
    if (const auto* points = n.Child("finpoints")) {
        for (const auto& p : points->children) {
            out.push_back({p.AttributeNumber("x", 0.0), std::max(0.0, p.AttributeNumber("y", 0.0))});
        }
    }
    return out;
}

Trapezoid LikeOutline(const std::vector<rocketry::FinPoint>& outline) {
    Trapezoid t;
    double area = 0.0;
    double moment = 0.0; // Along the root
    for (std::size_t i = 0; i + 1 < outline.size(); ++i) {
        const auto& a = outline[i];
        const auto& b = outline[i + 1];
        const double cross = b.x * a.y - a.x * b.y;
        area += 0.5 * cross;
        moment += cross * (a.x + b.x) / 6.0;
        t.span = std::max(t.span, b.y);
    }
    if (outline.size() < 3 || area <= 0.0 || t.span <= 0.0) {
        return {};
    }
    t.root = outline.back().x - outline.front().x;
    t.tip = std::max(0.0, 2.0 * area / t.span - t.root);
    // The center of a trapezoid lies at (sweep (root + 2 tip) + root² + root tip + tip²) / (3 (root + tip)).
    const double center = moment / area - outline.front().x;
    t.sweep = (3.0 * center * (t.root + t.tip) - t.root * t.root - t.root * t.tip - t.tip * t.tip) / (t.root + 2.0 * t.tip);
    return t;
}

FinSet FinsOf(const Node& n) {
    FinSet fins;
    fins.count = std::max(1, static_cast<int>(n.Number("fincount").value_or(n.Number("instancecount", 3.0))));
    fins.thickness = n.Number("thickness", 0.0);
    const auto edge = n.Text("crosssection");
    fins.crossSection = edge == "airfoil"   ? rocketry::FinCrossSection::Airfoil
                        : edge == "rounded" ? rocketry::FinCrossSection::Rounded
                                            : rocketry::FinCrossSection::Square;
    if (Is(n, "ellipticalfinset")) {
        fins.outline = rocketry::EllipticalFin(n.Number("rootchord", 0.0), n.Number("height", 0.0));
    } else if (Is(n, "trapezoidfinset")) {
        fins.outline = rocketry::TrapezoidalFin(n.Number("rootchord", 0.0), n.Number("tipchord", 0.0),
                                                n.Number("sweeplength", 0.0), n.Number("height", 0.0));
    } else {
        fins.outline = OutlineOf(n);
    }
    return fins;
}

double ExtraFinMass(const Node& n, int count) {
    const double fillet = n.Number("filletradius", 0.0);
    const double corner = 2.0 * fillet * fillet * (1.0 - kPi / 4.0) * LengthOf(n); // On both sides
    const double tab = n.Number("tabheight", 0.0) * n.Number("tablength", 0.0) * n.Number("thickness", 0.0);
    return count * (corner * Density(n, "filletmaterial") + tab * Density(n));
}

std::string Plain(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (std::isalnum(static_cast<unsigned char>(c)) != 0) {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return out;
}

const rocketry::Motor* FindMotor(const std::vector<rocketry::Motor>& motors, const Node& wanted) {
    const auto maker = Plain(wanted.Text("manufacturer")).substr(0, 4);
    const auto name = Plain(wanted.Text("designation"));
    const double diameter = wanted.Number("diameter", 0.0);
    const auto it = std::find_if(motors.begin(), motors.end(), [&](const auto& m) {
        return Plain(m.name) == name && Plain(m.manufacturer).starts_with(maker) &&
               (diameter <= 0.0 || std::abs(m.diameter - diameter) < 1.0e-3);
    });
    return it == motors.end() ? nullptr : &*it;
}

void FindRadii(std::vector<Piece>& pieces) {
    const auto fill = [](double& radius, double other) { radius = radius < 0.0 ? other : radius; };
    const auto both = [&fill](Piece& p) { // A tube has one radius.
        if (Is(*p.node, "bodytube")) {
            fill(p.section.foreRadius, p.section.aftRadius);
            fill(p.section.aftRadius, p.section.foreRadius);
        }
    };
    for (std::size_t i = 1; i < pieces.size(); ++i) {
        fill(pieces[i].section.foreRadius, pieces[i - 1].section.aftRadius);
        both(pieces[i]);
    }
    for (std::size_t i = pieces.size(); i-- > 1;) {
        fill(pieces[i - 1].section.aftRadius, pieces[i].section.foreRadius);
        both(pieces[i - 1]);
    }
    for (auto& p : pieces) {
        BodySection& s = p.section;
        const Node& n = *p.node;
        const bool tube = Is(n, "bodytube");
        fill(s.foreRadius, n.Number(tube ? "radius" : "foreradius", 0.0));
        fill(s.aftRadius, tube ? s.foreRadius : n.Number("aftradius", 0.0));
        if (n.Text("isflipped") == "true" && s.foreRadius <= 0.0) { // A nose cone as the tail
            std::swap(s.foreRadius, s.aftRadius);
        }
        const double widest = std::max(s.foreRadius, s.aftRadius);
        s.wallThickness = n.Text("thickness") == "filled" ? widest : n.Number("thickness", 0.0);
        if (s.wallThickness <= 0.0 || s.wallThickness >= widest) {
            s.wallThickness = widest;
        }
    }
}

Piece ReadPiece(const Node& n) {
    Piece p;
    p.node = &n;
    BodySection& s = p.section;
    s.length = n.Number("length", 0.0);
    const auto radius = [&n](std::string_view name, double missing) {
        const auto text = n.Text(name);
        return text.starts_with("auto") ? -1.0 : text.empty() ? missing : std::max(0.0, n.Number(name, 0.0));
    };
    const bool tube = Is(n, "bodytube");
    s.foreRadius = tube ? radius("radius", -1.0) : radius("foreradius", Is(n, "nosecone") ? 0.0 : -1.0);
    s.aftRadius = tube ? s.foreRadius : radius("aftradius", -1.0);
    const auto shape = n.Text("shape");
    s.shape = shape == "ogive"       ? NoseShape::Ogive
              : shape == "ellipsoid" ? NoseShape::Ellipsoid
              : shape == "power"     ? NoseShape::PowerSeries
              : shape == "parabolic" ? NoseShape::ParabolicSeries
              : shape == "haack"     ? NoseShape::HaackSeries
                                     : NoseShape::Conical;
    s.shapeParameter = n.Number("shapeparameter", UsualShapeParameter(s.shape));
    const auto shoulder = [&n](const std::string& end) {
        Shoulder out{n.Number(end + "shoulderlength", 0.0), n.Number(end + "shoulderradius", 0.0),
                     n.Number(end + "shoulderthickness", 0.0), n.Text(end + "shouldercapped") == "true"};
        return out.length > 0.0 && out.radius > 0.0 ? out : Shoulder{};
    };
    p.front = shoulder("fore");
    p.rear = shoulder("aft");
    return p;
}

double TurnOf(const Node& n, double usual) {
    return n.Number("angleoffset").value_or(n.Number("rotation").value_or(n.Number("radialdirection", usual)));
}

double OuterRadius(const Node& n, double around) { return n.Number("outerradius").value_or(around); }

double InnerRadius(const Node& n, double around) {
    if (Is(n, "innertube") || Is(n, "tubecoupler") || Is(n, "engineblock")) {
        return std::max(0.0, OuterRadius(n, around) - n.Number("thickness", 0.0));
    }
    return n.Number("innerradius", 0.0);
}

const Node* MountOf(const Node& n) {
    const auto* mount = n.Child("motormount");
    return mount && (Is(n, "innertube") || Is(n, "bodytube")) ? mount : nullptr;
}

const Node* MotorIn(const Node& mount, const std::string& configuration) {
    for (const auto& child : mount.children) {
        if (Is(child, "motor") && (configuration.empty() || child.Attribute("configid") == configuration)) {
            return &child;
        }
    }
    return nullptr;
}

void SetOpening(const Node& settings, FeatureNode& parachute) {
    using rocketry::ParachuteOpening;
    const auto event = settings.Text("deployevent");
    const auto opening = event.empty() || event == "ejection" ? ParachuteOpening::Charge
                         : event == "altitude"                ? ParachuteOpening::Height
                                                              : ParachuteOpening::Top;
    auto& v = parachute.parameters;
    v[param::kOpensAt] = static_cast<double>(opening);
    if (opening == ParachuteOpening::Height) {
        constexpr double kUsualHeight = 200.0; // What OpenRocket takes
        v[param::kOpenHeight] = std::max(0.0, settings.Number("deployaltitude", kUsualHeight));
    }
    v[param::kOpenDelay] = std::clamp(settings.Number("deploydelay", 0.0), 0.0, 60.0);
}

double LengthBeside(const Node& n) {
    double length = 0.0;
    for (const auto* part : PartsIn(n)) {
        length += IsBody(*part) ? part->Number("length", 0.0) : 0.0;
    }
    return length;
}

void ReadConditions(const Node& root, const std::string& configuration, rocketry::FlightSetup& flight) {
    const auto* simulations = root.Child("simulations");
    const Node* conditions = nullptr;
    bool fits = false;
    for (std::size_t i = 0; simulations && i < simulations->children.size(); ++i) {
        const auto& s = simulations->children[i];
        const auto* c = s.Child("conditions");
        const bool isSame = c && !configuration.empty() && c->Text("configid") == configuration;
        if (c && (!conditions || (isSame && !fits))) {
            conditions = c;
            fits = isSame;
        }
    }
    if (!conditions) {
        return;
    }
    const Node& c = *conditions;
    flight.railLength = std::max(0.1, c.Number("launchrodlength", flight.railLength));
    flight.siteHeight = c.Number("launchaltitude", 0.0);
    flight.windSpeed = std::max(0.0, c.Number("windaverage", 0.0));
    const auto degrees = [](double value) { return std::fmod(std::fmod(value, 360.0) + 360.0, 360.0); };
    flight.windFrom = degrees(c.Number("winddirection", 0.5 * kPi) * 180.0 / kPi);
    flight.railTilt = std::abs(c.Number("launchrodangle", 0.0));
    flight.railDirection = c.Text("launchintowind") == "true" ? flight.windFrom
                                                              : degrees(c.Number("launchroddirection", 0.0));
    if (c.Number("launchrodangle", 0.0) < 0.0) {
        flight.railDirection = degrees(flight.railDirection + 180.0);
    }
}

} // namespace spark3d::document::openrocket
