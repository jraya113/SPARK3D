#include "spark3d/document/openrocket_import.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/materials.hpp"
#include "spark3d/rocketry/openrocket_file.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <numbers>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::document {

namespace {

using rocketry::BodySection;
using rocketry::FinSet;
using rocketry::NoseShape;
using Node = rocketry::OpenRocketNode;

constexpr double kPi = std::numbers::pi;
constexpr double kMm = 1000.0;   // Millimeters in a meter
constexpr double kGrams = 1000.0; // In a kilogram
constexpr double kShoulderPlay = 0.05e-3; // See rocket_features.cpp
constexpr double kSmallestEnd = 0.5e-3;   // Radius of a tail that ends in a point
constexpr double kUsualDrag = 0.8;        // What OpenRocket takes for a parachute on "auto"

bool Is(const Node& n, std::string_view name) { return n.name == name; }

bool IsBody(const Node& n) { return Is(n, "nosecone") || Is(n, "bodytube") || Is(n, "transition"); }

bool IsFins(const Node& n) { return Is(n, "trapezoidfinset") || Is(n, "ellipticalfinset") || Is(n, "freeformfinset"); }

/// Rockets beside the rocket.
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

/// The place in the list of rocket materials that goes with the name in the design, or -1.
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

double Density(const Node& n, std::string_view material = "material") {
    const auto* m = n.Child(material);
    return m ? std::max(0.0, m->AttributeNumber("density", 0.0)) : 0.0;
}

int Instances(const Node& n) {
    return std::clamp(static_cast<int>(n.Number("instancecount", 1.0)), 1, 100);
}

constexpr int kMostMotors = 7;

/// How many tubes a cluster has: "double", "3-row", "7-star".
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

struct Shoulder {
    double length = 0.0;
    double radius = 0.0;
    double wall = 0.0;
    bool capped = false;

    [[nodiscard]] double Volume() const {
        const double inner = std::max(0.0, radius - wall);
        return TubeVolume(length, radius, inner) + (capped ? TubeVolume(std::min(wall, length), inner, 0.0) : 0.0);
    }
};

/// A nose, a tube or a transition with its place from the nose tip. All in meters.
struct Piece {
    const Node* node = nullptr;
    std::size_t stage = 0;
    double start = 0.0;
    BodySection section;
    Shoulder front;
    Shoulder rear;
    std::string bodyId;

    [[nodiscard]] double End() const { return start + section.length; }
    [[nodiscard]] double Inner() const { return std::max(0.0, section.aftRadius - section.wallThickness); }
};

/// Anything inside or on a piece.
struct Item {
    const Node* node = nullptr;
    const Node* parent = nullptr;
    std::size_t piece = 0;
    double start = 0.0;
    double length = 0.0;
    double around = 0.0; ///< Inner radius of what it sits in.
    double mass = 0.0;
    int sets = 1; ///< How many equal sets of one fin this one stands for.
    bool used = false;
};

/// Side boosters or pods.
struct Beside {
    const Node* node = nullptr;
    std::size_t piece = 0; ///< That carries them.
    double factor = 1.0;   ///< For their weights
};

struct Stage {
    const Node* node = nullptr;
    const Node* mount = nullptr;
    const Node* motor = nullptr; ///< Of the usual configuration.
    Item* tube = nullptr;        ///< Nothing when the motor sits in the body itself.
};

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

/// Where a part starts, from the nose tip.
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

/// A trapezoid with the root, the height, the area and the center of another outline.
struct Trapezoid {
    double root = 0.0;
    double tip = 0.0;
    double sweep = 0.0;
    double span = 0.0;
};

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

/// The glue along the roots and the tabs that go into the body.
double ExtraFinMass(const Node& n, int count) {
    const double fillet = n.Number("filletradius", 0.0);
    const double corner = 2.0 * fillet * fillet * (1.0 - kPi / 4.0) * LengthOf(n); // On both sides
    const double tab = n.Number("tabheight", 0.0) * n.Number("tablength", 0.0) * n.Number("thickness", 0.0);
    return count * (corner * Density(n, "filletmaterial") + tab * Density(n));
}

/// Letters and digits in small letters, to compare names of makers and motors.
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

class Importer {
public:
    Importer(const Node& root, const std::vector<rocketry::Motor>& motors)
        : root_(root), rocket_(*root.Child("rocket")), motors_(motors) {}

    kernel::Result<ImportedRocket> Run() {
        using Out = kernel::Result<ImportedRocket>;
        out_.name = rocket_.Text("name");
        if (auto error = ReadBody(); !error.empty()) {
            return Out::Failure(std::move(error));
        }
        FindMotors();
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            if (auto error = AddPiece(i); !error.empty()) {
                return Out::Failure(NameOf(*pieces_[i].node) + ": " + error);
            }
        }
        for (auto& stage : stages_) {
            if (stage.tube) {
                AddMount(stage);
            }
        }
        JoinSingleFins();
        for (auto& item : items_) {
            if (!item.used) {
                AddItem(item);
            }
        }
        for (const auto& beside : besides_) {
            AddBeside(beside);
        }
        ReadFlight();
        out_.state.properties["rocketFlight"] = rocketry::WriteFlightSetup(out_.flight);
        return Out::Success(std::move(out_));
    }

private:
    void Note(const std::string& text) {
        if (noted_.insert(text).second) {
            out_.notes.push_back(text);
        }
    }

    // --- Reading ----------------------------------------------------------------------------

    std::string ReadBody() {
        double at = 0.0;
        auto& stages = fileStages_;
        if (carrier_) {
            stages.push_back(beside_.node);
        } else {
            std::ranges::copy_if(PartsIn(rocket_), std::back_inserter(stages), [](const auto* s) { return Is(*s, "stage"); });
        }
        for (std::size_t i = 0; i < stages.size(); ++i) {
            const auto* s = stages[i];
            for (const auto* n : PartsIn(*s)) {
                if (!IsBody(*n) || n->Number("length", 0.0) <= 0.0) {
                    continue;
                }
                Piece p = ReadPiece(*n);
                p.stage = i;
                p.start = at;
                at = p.End();
                pieces_.push_back(std::move(p));
            }
        }
        FindRadii();
        const bool hasNose =
            !pieces_.empty() && Is(*pieces_.front().node, "nosecone") && pieces_.front().section.aftRadius > 0.0;
        if (!hasNose && !carrier_) {
            return "The rocket does not start with a nose cone";
        }
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            const auto& p = pieces_[i];
            const double factor = FactorOf(*p.node, FactorOf(*stages[p.stage], beside_.factor, 0.0), p.Inner());
            pieceMass_.push_back(OwnMass(*p.node, p.Inner()) * factor);
            Collect(*p.node, i, p.start, p.section.length, p.Inner(), factor);
        }
        return hasNose ? std::string() : "It does not start with a nose cone";
    }

    /// "auto" takes the radius of the part before it, or else of the part behind it. The number that
    /// the file writes next to "auto" can be out of date, so it only counts when all are on "auto".
    void FindRadii() {
        const auto fill = [](double& radius, double other) { radius = radius < 0.0 ? other : radius; };
        const auto both = [&fill](Piece& p) { // A tube has one radius.
            if (Is(*p.node, "bodytube")) {
                fill(p.section.foreRadius, p.section.aftRadius);
                fill(p.section.aftRadius, p.section.foreRadius);
            }
        };
        for (std::size_t i = 1; i < pieces_.size(); ++i) {
            fill(pieces_[i].section.foreRadius, pieces_[i - 1].section.aftRadius);
            both(pieces_[i]);
        }
        for (std::size_t i = pieces_.size(); i-- > 1;) {
            fill(pieces_[i - 1].section.aftRadius, pieces_[i].section.foreRadius);
            both(pieces_[i - 1]);
        }
        for (auto& p : pieces_) {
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

    static Piece ReadPiece(const Node& n) {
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

    /// Finds everything in and on a part, down to the parts in its parts.
    void Collect(const Node& host, std::size_t piece, double start, double length, double inner, double factor) {
        for (const auto* n : PartsIn(host)) {
            if (IsBeside(*n)) {
                besides_.push_back({n, piece, factor});
                continue;
            }
            Item item;
            item.node = n;
            item.parent = &host;
            item.piece = piece;
            item.length = LengthOf(*n);
            item.start = StartOf(*n, item.length, start, length);
            item.around = Around(*n, host, inner);
            const double own = FactorOf(*n, factor, item.around);
            item.mass = OwnMass(*n, item.around) * own;
            items_.push_back(item);
            Collect(*n, piece, item.start, item.length, InnerRadius(*n, inner), own);
        }
    }

    static double OuterRadius(const Node& n, double around) { return n.Number("outerradius").value_or(around); }

    static double InnerRadius(const Node& n, double around) {
        if (Is(n, "innertube") || Is(n, "tubecoupler") || Is(n, "engineblock")) {
            return std::max(0.0, OuterRadius(n, around) - n.Number("thickness", 0.0));
        }
        return n.Number("innerradius", 0.0);
    }

    /// The hole of a centering ring on "auto" is as wide as the tubes that go through it.
    [[nodiscard]] double RingHole(const Node& ring) const {
        if (const auto given = ring.Number("innerradius")) {
            return *given;
        }
        double hole = 0.0;
        const auto look = [&](const auto& self, const Node& n) -> bool {
            const auto parts = PartsIn(n);
            const bool here = std::any_of(parts.begin(), parts.end(), [&](const auto* c) { return c == &ring; });
            for (const auto* c : parts) {
                if (here && Is(*c, "innertube") && TubesOf(*c) == 1) {
                    hole = std::max(hole, c->Number("outerradius", 0.0));
                }
                if (!here && self(self, *c)) {
                    return true;
                }
            }
            return here;
        };
        look(look, rocket_);
        return hole;
    }

    /// The weight of a part alone, in kilograms, as OpenRocket calculates it or as it was measured.
    [[nodiscard]] double OwnMass(const Node& n, double around) const {
        const auto measured = WeighsAll(n) ? std::nullopt : n.Number("overridemass");
        return std::max(0.0, measured.value_or(CalculatedMass(n, around)));
    }

    [[nodiscard]] double CalculatedMass(const Node& n, double around) const {
        const double density = Density(n);
        if (IsBody(n)) {
            const Piece* p = PieceOf(n);
            return p ? density * (Volume(p->section) + p->front.Volume() + p->rear.Volume()) : 0.0;
        }
        if (IsFins(n)) {
            const auto fins = FinsOf(n);
            return fins.outline.size() < 3 ? 0.0 : density * Volume(fins) + ExtraFinMass(n, fins.count);
        }
        const double length = LengthOf(n);
        if (Is(n, "masscomponent")) {
            return n.Number("mass", 0.0);
        }
        if (Is(n, "parachute")) {
            const double d = n.Number("diameter", 0.0);
            return 0.25 * kPi * d * d * density +
                   n.Number("linecount", 0.0) * n.Number("linelength", 0.0) * Density(n, "linematerial");
        }
        if (Is(n, "streamer")) {
            return n.Number("striplength", 0.0) * n.Number("stripwidth", 0.0) * density;
        }
        if (Is(n, "shockcord")) {
            return n.Number("cordlength", 0.0) * density;
        }
        if (Is(n, "launchlug") || Is(n, "tubefinset")) {
            const int count = Is(n, "launchlug") ? Instances(n) : static_cast<int>(n.Number("fincount", 0.0));
            double outer = n.Number("radius", 0.0);
            if (Is(n, "tubefinset") && outer <= 0.0 && count > 2) { // On "auto", the tubes touch each other.
                const double share = std::sin(kPi / count);
                outer = around * share / (1.0 - share);
            }
            return count * density * TubeVolume(length, outer, outer - n.Number("thickness", 0.0));
        }
        if (Is(n, "railbutton")) {
            const double outer = 0.5 * n.Number("outerdiameter", 0.0);
            const double inner = 0.5 * n.Number("innerdiameter", 0.0);
            const double wide = n.Number("baseheight", 0.0) + n.Number("flangeheight", 0.0);
            const double narrow = std::max(0.0, n.Number("height", 0.0) - wide);
            return Instances(n) * (density * (TubeVolume(wide, outer, 0.0) + TubeVolume(narrow, inner, 0.0)) +
                                   n.Number("screwmass", 0.0) + n.Number("nutmass", 0.0));
        }
        const double outer = OuterRadius(n, around);
        if (Is(n, "centeringring") || Is(n, "bulkhead")) {
            return Instances(n) * density * TubeVolume(length, outer, Is(n, "bulkhead") ? 0.0 : RingHole(n));
        }
        if (Is(n, "innertube") || Is(n, "tubecoupler") || Is(n, "engineblock")) {
            return TubesOf(n) * density * TubeVolume(length, outer, InnerRadius(n, around));
        }
        return 0.0;
    }

    [[nodiscard]] double MassWithParts(const Node& n, double around) const {
        return WeighsAll(n) ? n.Number("overridemass", 0.0) : Sum(n, around);
    }

    [[nodiscard]] double Sum(const Node& n, double around) const {
        const Piece* piece = PieceOf(n);
        const double inner = piece ? piece->Inner() : InnerRadius(n, around);
        double sum = OwnMass(n, around);
        for (const auto* c : PartsIn(n)) {
            sum += IsBeside(*c) ? 0.0 : MassWithParts(*c, Around(*c, n, inner));
        }
        return sum;
    }

    /// The piece that a nose, a tube or a transition has become.
    [[nodiscard]] const Piece* PieceOf(const Node& n) const {
        const auto it = std::find_if(pieces_.begin(), pieces_.end(), [&n](const auto& p) { return p.node == &n; });
        return it == pieces_.end() ? nullptr : &*it;
    }

    /// What a part sits on or in. Tubes as fins need the outer radius of their host.
    [[nodiscard]] double Around(const Node& n, const Node& host, double inner) const {
        const Piece* piece = Is(n, "tubefinset") ? PieceOf(host) : nullptr;
        return piece ? piece->section.aftRadius : inner;
    }

    static bool WeighsAll(const Node& n) {
        return n.Number("overridemass") && !PartsIn(n).empty() &&
               (n.Text("overridesubcomponentsmass") == "true" || n.Text("overridesubcomponents") == "true");
    }

    /// What to multiply the weights of a part and its parts with, so that they add up to a weight
    /// that was measured for all of them together.
    [[nodiscard]] double FactorOf(const Node& n, double above, double around) const {
        if (!WeighsAll(n)) {
            return above;
        }
        const double sum = Sum(n, around);
        return sum > 0.0 ? above * n.Number("overridemass", 0.0) / sum : above;
    }

    // --- Writing ----------------------------------------------------------------------------

    static FeatureNode Part(FeatureType type, const std::string& name, const std::string& joins) {
        FeatureNode f;
        f.type = type;
        f.name = name;
        f.toolBodyId = joins;
        return f;
    }

    /// Adds a part if it fits, and otherwise says why not.
    std::string Add(FeatureNode f, std::string* bodyId = nullptr) {
        auto& state = out_.state;
        f.id = "feat_" + std::to_string(state.nextFeatureNum);
        if (f.type != FeatureType::RocketLoad) {
            f.outputBodyId = "body_" + std::to_string(state.nextBodyNum);
        }
        if (auto problem = RocketPartProblem(state.features, f); !problem.empty()) {
            return problem;
        }
        ++state.nextFeatureNum;
        state.nextBodyNum += f.outputBodyId.empty() ? 0 : 1;
        if (bodyId) {
            *bodyId = f.outputBodyId;
        }
        state.features.push_back(std::move(f));
        return {};
    }

    /// The density where it gives the right weight, so that the weight follows when the part is
    /// changed. Otherwise the weight itself.
    static void SetWeight(FeatureNode& f, double density, double volume, double mass) {
        if (density > 0.0 && std::abs(density * volume - mass) <= 0.005 * mass) {
            f.parameters[param::kDensity] = density;
        } else {
            f.parameters[param::kMass] = std::max(1.0e-6, kGrams * mass);
        }
    }

    std::string AddPiece(std::size_t index) {
        Piece& p = pieces_[index];
        BodySection& s = p.section;
        const Node& n = *p.node;
        NoteTypedValues(n);
        const bool nose = index == 0;
        const bool tube = Is(n, "bodytube");
        const bool solid = s.wallThickness >= std::max(s.foreRadius, s.aftRadius);
        auto f = Part(nose ? FeatureType::RocketNose : tube ? FeatureType::RocketTube : FeatureType::RocketTransition,
                      NameOf(n), nose ? std::string() : pieces_[index - 1].bodyId);
        auto& v = f.parameters;
        v[param::kLength] = kMm * s.length;
        v[param::kThickness] = solid ? 0.0 : kMm * s.wallThickness;
        if (nose) {
            if (carrier_) {
                SetPlace(f);
            } else {
                f.origin = {0.0, 0.0, kMm * Tail()}; // The rocket stands on the ground.
            }
            v[param::kDiameter] = 2.0 * kMm * s.aftRadius;
        } else {
            if (s.foreRadius <= 0.0) {
                s.foreRadius = kSmallestEnd;
            }
            v[param::kDiameter] = 2.0 * kMm * s.foreRadius;
        }
        double volume = Volume(s);
        if (!tube) {
            if (!nose && s.aftRadius <= 0.0) {
                s.aftRadius = kSmallestEnd;
            }
            v[param::kKind] = static_cast<double>(s.shape);
            v[param::kShapeParameter] =
                std::clamp(s.shapeParameter, s.shape == NoseShape::PowerSeries ? 0.1 : 0.0,
                           s.shape == NoseShape::HaackSeries ? 1.0 / 3.0 : 1.0);
            const auto wall = [](const Shoulder& shoulder, double radius) {
                return std::max(0.0, radius - shoulder.radius - kShoulderPlay);
            };
            const double fit = p.rear.length > 0.0    ? wall(p.rear, s.aftRadius)
                               : p.front.length > 0.0 ? wall(p.front, s.foreRadius)
                                                      : 0.5e-3;
            v[param::kFitWall] = kMm * fit;
            v[param::kShoulderLength] = kMm * (nose ? p.rear.length : p.front.length);
            if (!nose) {
                v[param::kDiameterEnd] = 2.0 * kMm * s.aftRadius;
                v[param::kShoulderLength2] = kMm * p.rear.length;
            }
            for (const auto& [shoulder, radius] : {std::pair{p.front, s.foreRadius}, std::pair{p.rear, s.aftRadius}}) {
                const double outer = radius - fit - kShoulderPlay;
                volume += TubeVolume(shoulder.length, outer, solid ? 0.0 : std::max(0.0, outer - s.wallThickness));
            }
        }
        if (const int material = MaterialOf(n); material >= 0) {
            v[param::kMaterial] = material; // Its strength counts too.
        }
        SetWeight(f, Density(n), volume, pieceMass_[index]);
        if (index > 0 && p.stage > pieces_[index - 1].stage) {
            v[param::kNewStage] = 1.0;
        }
        auto problem = Add(f, &p.bodyId);
        if (!problem.empty() && !tube) { // The shoulders do not fit. Their weight stays.
            f.parameters[param::kShoulderLength] = 0.0;
            if (!nose) {
                f.parameters[param::kShoulderLength2] = 0.0;
            }
            f.parameters.erase(param::kDensity);
            f.parameters[param::kMass] = std::max(1.0e-6, kGrams * pieceMass_[index]);
            problem = Add(f, &p.bodyId);
            if (problem.empty()) {
                Note(NameOf(n) + " has no shoulder here, because the shoulder of the design does not fit.");
            }
        }
        return problem;
    }

    /// Where the last body ends, also of those beside the rocket.
    [[nodiscard]] double Tail() const {
        double tail = pieces_.back().End();
        for (const auto& beside : besides_) {
            const double length = LengthBeside(*beside.node);
            const Piece& carrier = pieces_[beside.piece];
            tail = std::max(tail, StartOf(*beside.node, length, carrier.start, carrier.section.length) + length);
        }
        return tail;
    }

    static double LengthBeside(const Node& n) {
        double length = 0.0;
        for (const auto* part : PartsIn(n)) {
            length += IsBody(*part) ? part->Number("length", 0.0) : 0.0;
        }
        return length;
    }

    /// Puts the nose of side boosters or pods beside the tube that carries them.
    void SetPlace(FeatureNode& f) {
        const Node& n = *beside_.node;
        const double length = pieces_.back().End();
        const double start = StartOf(n, length, carrier_->start, carrier_->section.length);
        const auto* across = n.Child("radiusoffset");
        const std::string method = across ? across->Attribute("method") : std::string();
        double widest = 0.0;
        for (const auto& p : pieces_) {
            widest = std::max({widest, p.section.foreRadius, p.section.aftRadius});
        }
        const double by = n.Number("radiusoffset", 0.0);
        const double distance = method == "free"      ? by
                                : method == "surface" ? carrier_->section.aftRadius + widest
                                                      : carrier_->section.aftRadius + widest + by;
        const double gap = distance - carrier_->section.aftRadius - pieces_.front().section.aftRadius;
        if (gap < -1.0e-5) {
            Note(NameOf(n) + " reaches into the tube that carries it in the design. Here it touches it.");
        }
        f.toolBodyId = carrier_->bodyId;
        f.name = NameOf(n); // The nose stands for the whole group, as that of a rocket does.
        auto& v = f.parameters;
        v[param::kCount] = Instances(n);
        v[param::kOffset] = kMm * (start - carrier_->start);
        v[param::kGap] = kMm * std::max(0.0, gap);
        v[param::kTurnDeg] = TurnOf(n, 0.0);
        const bool never = Configured(n, "separationconfiguration").Text("separationevent") == "never";
        v[param::kStaysOn] = Is(n, "podset") || never ? 1.0 : 0.0;
    }

    /// Reads side boosters or pods like a small rocket of their own.
    void AddBeside(const Beside& beside) {
        const Node& n = *beside.node;
        const Piece& carrier = pieces_[beside.piece];
        if (carrier_ || !Is(*carrier.node, "bodytube")) {
            Note("Left out: " + NameOf(n) + ". Side boosters and pods only fit on a tube of the rocket itself.");
            return;
        }
        Importer side(root_, motors_);
        side.beside_ = beside;
        side.carrier_ = &carrier;
        side.configuration_ = configuration_;
        side.noted_ = noted_;
        side.out_ = out_;
        if (const auto problem = side.RunBeside(); !problem.empty()) {
            // Nothing of it was kept, so its weight goes into the tube.
            Note(NameOf(n) + " counts with its weight only. " + problem + ".");
            Item all;
            all.node = &n;
            all.length = LengthBeside(n);
            all.start = StartOf(n, all.length, carrier.start, carrier.section.length);
            for (const double mass : side.pieceMass_) {
                all.mass += Instances(n) * mass;
            }
            for (const auto& item : side.items_) {
                all.mass += Instances(n) * item.mass;
            }
            AddLoad(all);
            return;
        }
        out_ = std::move(side.out_);
        noted_ = std::move(side.noted_);
    }

    std::string RunBeside() {
        if (auto error = ReadBody(); !error.empty()) {
            return error;
        }
        const std::string usual = configuration_;
        FindMotors();
        configuration_ = usual;
        stages_.front().motor = stages_.front().mount ? MotorIn(*stages_.front().mount, usual) : nullptr;
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            if (auto error = AddPiece(i); !error.empty()) {
                return error;
            }
        }
        if (stages_.front().tube) {
            AddMount(stages_.front());
        }
        JoinSingleFins();
        for (auto& item : items_) {
            if (!item.used) {
                AddItem(item);
            }
        }
        for (const auto& beside : besides_) {
            AddBeside(beside);
        }
        ReadSideFlight();
        return {};
    }

    /// The motor of side boosters, and when they drop off.
    void ReadSideFlight() {
        const Node& n = *beside_.node;
        out_.flight.sides.emplace_back();
        auto& side = out_.flight.sides.back();
        const Node* motor = stages_.front().motor;
        if (!motor) {
            return;
        }
        if (const auto* found = FindMotor(motors_, *motor)) {
            side.motor = *found;
        } else {
            NoteMissing(*motor);
        }
        const Node& lights = Configured(*stages_.front().mount, "ignitionconfiguration");
        const auto event = lights.Text("ignitionevent");
        side.lightDelay = std::clamp(lights.Number("ignitiondelay", 0.0), 0.0, 60.0);
        const Node& drops = Configured(n, "separationconfiguration");
        const auto leaves = drops.Text("separationevent");
        side.dropDelay = std::clamp(drops.Number("separationdelay", 0.0), 0.0, 60.0);
        const bool drop = Is(n, "parallelstage") || Is(n, "booster");
        if (leaves == "ejection") {
            side.dropDelay += motor->Number("delay").value_or(0.0);
        } else if (drop && leaves != "burnout" && leaves != "never") {
            Note(NameOf(n) + " drops off after its burnout here, not when the design says. Check the delays in Rocket Flight.");
        }
        if (event != "automatic" && event != "launch" && !event.empty()) {
            Note("The motors of " + NameOf(n) + " light together with the stage that carries them here. Check the delay in Rocket Flight.");
        }
    }

    void NoteMissing(const Node& motor) {
        Note("The motor " + motor.Text("manufacturer") + " " + motor.Text("designation") +
             " is not in the list of ready motors. Choose another one or its file in Rocket Flight.");
    }

    /// Something that counts with its weight only.
    void AddLoad(const Item& item, RocketLoadKind kind = RocketLoadKind::Other) {
        if (item.mass <= 1.0e-9 && kind != RocketLoadKind::Parachute) {
            return;
        }
        const double middle = item.start + 0.5 * item.length;
        std::size_t at = 0;
        while (at + 1 < pieces_.size() && middle > pieces_[at].End()) {
            ++at;
        }
        const Piece& host = pieces_[at];
        const double from = std::clamp(item.start, host.start, host.End());
        const double to = std::clamp(item.start + item.length, from, host.End());
        auto f = Part(FeatureType::RocketLoad, NameOf(*item.node), host.bodyId);
        auto& v = f.parameters;
        v[param::kKind] = static_cast<double>(kind);
        v[param::kMass] = std::max(1.0e-6, kGrams * item.mass);
        v[param::kLength] = kMm * (to - from);
        v[param::kOffset] = kMm * (from - host.start);
        if (kind == RocketLoadKind::Parachute) {
            v[param::kCanopy] = kMm * item.node->Number("diameter", 0.0);
            const double drag = item.node->Number("cd", kUsualDrag);
            v[param::kDragCoefficient] = drag > 0.0 ? drag : kUsualDrag;
        }
        if (const auto problem = Add(std::move(f)); !problem.empty()) {
            Note("Left out: " + NameOf(*item.node) + ". " + problem + ".");
        }
    }

    void NoteTypedValues(const Node& n) {
        if (n.Number("overridecg") || n.Number("overridecd")) {
            Note("The center of gravity and the drag are calculated, not taken from the values typed in OpenRocket.");
        }
        if (const auto finish = n.Text("finish"); !finish.empty() && finish != "normal") {
            Note("The surface counts as regular paint, not as smooth or rough as in the design. This changes the drag.");
        }
    }

    static double TurnOf(const Node& n, double usual) {
        return n.Number("angleoffset").value_or(n.Number("rotation").value_or(n.Number("radialdirection", usual)));
    }

    /// Some designs draw each fin as its own set. Equal ones evenly around a tube become one set,
    /// because three fins make a rocket stable and a single one does not.
    void JoinSingleFins() {
        for (std::size_t i = 0; i < items_.size(); ++i) {
            Item& first = items_[i];
            if (first.used || !IsFins(*first.node) || FinsOf(*first.node).count != 1) {
                continue;
            }
            const auto same = [&first](const Item& other) {
                const auto a = FinsOf(*first.node);
                const auto b = FinsOf(*other.node);
                return !other.used && other.piece == first.piece && other.node->name == first.node->name && b.count == 1 &&
                       std::abs(other.start - first.start) < 1.0e-4 && std::abs(other.mass - first.mass) < 0.01 * first.mass &&
                       std::abs(a.thickness - b.thickness) < 1.0e-5 && a.crossSection == b.crossSection &&
                       std::equal(a.outline.begin(), a.outline.end(), b.outline.begin(), b.outline.end(),
                                  [](const auto& p, const auto& q) { return std::hypot(p.x - q.x, p.y - q.y) < 1.0e-4; });
            };
            std::vector<Item*> set{&first};
            for (std::size_t j = i + 1; j < items_.size(); ++j) {
                if (IsFins(*items_[j].node) && same(items_[j])) {
                    set.push_back(&items_[j]);
                }
            }
            if (set.size() < 2) {
                continue;
            }
            const double step = 360.0 / static_cast<double>(set.size());
            std::set<int> places;
            for (const auto* item : set) {
                const double steps = (TurnOf(*item->node, 0.0) - TurnOf(*first.node, 0.0)) / step;
                if (std::abs(steps - std::round(steps)) * step < 1.0) {
                    const int count = static_cast<int>(set.size());
                    places.insert((static_cast<int>(std::lround(steps)) % count + count) % count);
                }
            }
            if (places.size() != set.size()) {
                continue;
            }
            for (auto* item : set) {
                item->used = item != &first;
            }
            first.sets = static_cast<int>(set.size());
            first.mass *= first.sets;
        }
    }

    void AddItem(const Item& item) {
        const Node& n = *item.node;
        NoteTypedValues(n);
        if (IsFins(n)) {
            AddFins(item);
        } else if (Is(n, "launchlug")) {
            AddLugs(item);
        } else if (Is(n, "parachute") && n.Number("diameter", 0.0) > 0.0) {
            AddLoad(item, RocketLoadKind::Parachute);
        } else {
            if (Is(n, "tubefinset")) {
                Note(NameOf(n) + " counts with its weight only. SPARK3D has no fins made of tubes, so the rocket is less stable here.");
            } else if (Is(n, "streamer")) {
                Note(NameOf(n) + " counts with its weight only. It does not slow the rocket down here.");
            } else if (Is(n, "railbutton")) {
                Note(NameOf(n) + " counts with its weight only.");
            }
            AddLoad(item);
        }
    }

    void AddFins(const Item& item) {
        const Node& n = *item.node;
        const Piece& host = pieces_[item.piece];
        auto f = Part(FeatureType::RocketFins, NameOf(n), host.bodyId);
        auto& v = f.parameters;
        auto fins = FinsOf(n);
        fins.count *= item.sets;
        Trapezoid t{n.Number("rootchord", 0.0), n.Number("tipchord", 0.0), n.Number("sweeplength", 0.0), n.Number("height", 0.0)};
        const bool elliptical = Is(n, "ellipticalfinset");
        const bool freeForm = Is(n, "freeformfinset");
        const bool keepsOutline = freeForm && rocketry::OutlineProblem(fins.outline).empty();
        if (keepsOutline) {
            for (const auto& p : fins.outline) {
                f.polygon.push_back({kMm * p.x, kMm * p.y});
            }
            t.root = fins.RootChord();
            t.span = fins.Span();
        } else if (freeForm) {
            t = LikeOutline(fins.outline);
            fins.outline = rocketry::TrapezoidalFin(t.root, t.tip, t.sweep, t.span);
        }
        v[param::kKind] = static_cast<double>(elliptical     ? FinOutline::Elliptical
                                                 : keepsOutline ? FinOutline::Free
                                                                : FinOutline::Trapezoid);
        v[param::kCount] = fins.count;
        if (!keepsOutline) {
            v[param::kRootChord] = kMm * t.root;
            v[param::kSpan] = kMm * t.span;
        }
        if (!elliptical && !keepsOutline) {
            v[param::kTipChord] = kMm * t.tip;
            v[param::kSweep] = kMm * t.sweep;
        }
        v[param::kThickness] = kMm * fins.thickness;
        v[param::kEdge] = static_cast<double>(fins.crossSection);
        v[param::kTurnDeg] = TurnOf(n, 0.0);
        const double offset = host.End() - item.start - t.root;
        const double fitting = std::clamp(offset, 0.0, std::max(0.0, host.section.length - t.root));
        v[param::kOffset] = kMm * fitting;
        if (const int material = MaterialOf(n); material >= 0) {
            f.parameters[param::kMaterial] = material; // Its stiffness counts too.
        }
        SetWeight(f, Density(n), t.span > 0.0 ? Volume(fins) : 0.0, item.mass);
        if (const auto problem = Add(std::move(f)); !problem.empty()) {
            Note(NameOf(n) + " counts with its weight only. " + problem + ".");
            AddLoad(item);
            return;
        }
        if (freeForm && !keepsOutline) {
            Note(NameOf(n) + " has an outline that can't be used here. It became a trapezoid with the same root, height, area and center.");
        }
        if (std::abs(offset - fitting) > 1.0e-4) {
            Note(NameOf(n) + " reaches past its tube in the design. Here it ends with the tube.");
        }
        if (std::abs(n.Number("cant", 0.0)) > 1.0e-6) {
            Note(NameOf(n) + " stands at an angle in the design. Here it is straight, so the rocket does not spin.");
        }
    }

    void AddLugs(const Item& item) {
        const Node& n = *item.node;
        const Piece& host = pieces_[item.piece];
        const int count = Instances(n);
        const double outer = n.Number("radius", 0.0);
        const double inner = outer - n.Number("thickness", 0.0);
        for (int i = 0; i < count; ++i) {
            Item one = item;
            one.start += i * n.Number("instanceseparation", 0.0);
            one.mass /= count;
            auto f = Part(FeatureType::RocketLug, NameOf(n), host.bodyId);
            auto& v = f.parameters;
            v[param::kLength] = kMm * one.length;
            v[param::kInnerDiameter] = 2.0 * kMm * inner;
            v[param::kThickness] = kMm * (outer - inner);
            v[param::kTurnDeg] = TurnOf(n, 60.0);
            v[param::kOffset] = kMm * std::clamp(host.End() - one.start - one.length, 0.0,
                                                 std::max(0.0, host.section.length - one.length));
            SetWeight(f, Density(n), TubeVolume(one.length, outer, inner), one.mass);
            if (const auto problem = Add(std::move(f)); !problem.empty()) {
                Note(NameOf(n) + " counts with its weight only. " + problem + ".");
                AddLoad(one);
            }
        }
    }

    static const Node* MountOf(const Node& n) {
        const auto* mount = n.Child("motormount");
        return mount && (Is(n, "innertube") || Is(n, "bodytube")) ? mount : nullptr;
    }

    [[nodiscard]] static const Node* MotorIn(const Node& mount, const std::string& configuration) {
        for (const auto& child : mount.children) {
            if (Is(child, "motor") && (configuration.empty() || child.Attribute("configid") == configuration)) {
                return &child;
            }
        }
        return nullptr;
    }

    [[nodiscard]] std::string UsualConfiguration() const {
        for (const auto& child : rocket_.children) {
            if (Is(child, "motorconfiguration") && child.Attribute("default") == "true") {
                return child.Attribute("configid");
            }
        }
        return {};
    }

    /// The settings for the usual configuration, or those for all of them.
    [[nodiscard]] const Node& Configured(const Node& n, std::string_view name) const {
        for (const auto& child : n.children) {
            if (Is(child, name) && child.Attribute("configid") == configuration_) {
                return child;
            }
        }
        return n;
    }

    /// Finds the motor mount of each stage. A stage only drops off when it has a motor and leaves
    /// one behind, so any other joins its neighbor.
    void FindMotors() {
        std::vector<Stage> found(fileStages_.size());
        std::vector<int> motors(found.size());
        const auto take = [&](const Node& n, std::size_t stage, Item* tube) {
            const Node* mount = MountOf(n);
            if (!mount) {
                return;
            }
            auto& best = found[stage];
            const bool hasMotor = MotorIn(*mount, {}) != nullptr;
            motors[stage] += hasMotor ? 1 : 0;
            if (!best.mount || (hasMotor && !MotorIn(*best.mount, {})) || (!best.tube && tube && hasMotor)) {
                best.mount = mount;
                best.tube = tube;
            }
        };
        for (auto& p : pieces_) {
            take(*p.node, p.stage, nullptr);
        }
        for (auto& item : items_) {
            take(*item.node, pieces_[item.piece].stage, &item);
        }
        configuration_ = UsualConfiguration();
        const auto isUsed = [&](const Stage& s) { return s.mount && MotorIn(*s.mount, configuration_); };
        if (configuration_.empty() || std::ranges::none_of(found, isUsed)) {
            for (const auto& s : found) {
                const Node* any = s.mount ? MotorIn(*s.mount, {}) : nullptr;
                if (any) {
                    configuration_ = any->Attribute("configid");
                    break;
                }
            }
        }

        std::vector<std::size_t> place(found.size());
        bool merged = false;
        for (std::size_t i = 0; i < found.size(); ++i) {
            found[i].node = fileStages_[i];
            const bool hasMotor = found[i].mount && MotorIn(*found[i].mount, {});
            if (stages_.empty() || (hasMotor && stages_.back().mount && MotorIn(*stages_.back().mount, {}))) {
                stages_.push_back(found[i]);
            } else {
                merged = true;
                if (found[i].mount && (hasMotor || !stages_.back().mount)) {
                    stages_.back() = found[i];
                }
            }
            place[i] = stages_.size() - 1;
            if (motors[i] > 1) {
                Note("Only one motor tube, or one group of equal ones, counts in each stage.");
                otherMotors_ = true;
            }
        }
        if (merged) {
            Note("A stage without a motor stays with the stage next to it.");
        }
        for (auto& p : pieces_) {
            p.stage = place[p.stage];
        }
        for (auto& stage : stages_) {
            stage.motor = stage.mount ? MotorIn(*stage.mount, configuration_) : nullptr;
        }
    }

    /// When a stage drops off and lights the next one, as far as it follows its burnout.
    void ReadStaging(std::size_t index) {
        const Stage& stage = stages_[index];
        auto& booster = out_.flight.BoosterOf(static_cast<int>(index));
        const double charge = stage.motor ? stage.motor->Number("delay").value_or(0.0) : 0.0;
        bool isClear = true;

        const Node& lights = Configured(*stages_[index - 1].mount, "ignitionconfiguration");
        const auto event = lights.Text("ignitionevent");
        double light = lights.Number("ignitiondelay", 0.0);
        if (event == "automatic" || event == "ejectioncharge" || event.empty()) {
            light += charge;
        } else if (event != "burnout") {
            isClear = false;
        }
        const Node& drops = Configured(*stage.node, "separationconfiguration");
        const auto leaves = drops.Text("separationevent");
        double drop = drops.Number("separationdelay", 0.0);
        if (leaves == "upperignition" || leaves.empty()) {
            drop += light;
        } else if (leaves == "ejection") {
            drop += charge;
        } else if (leaves != "burnout") {
            drop = light;
            isClear = false;
        }
        booster.dropDelay = std::clamp(drop, 0.0, std::max(0.0, light));
        booster.lightDelay = std::max(0.0, light - booster.dropDelay);
        if (!isClear || drop > light + 1.0e-6) {
            Note(NameOf(*stage.node) + " drops off after its burnout here, not when the design says. Check the delays in Rocket Flight.");
        }
    }

    void AddMount(Stage& stage) {
        Item& tube = *stage.tube;
        const Piece& host = pieces_[tube.piece];
        const Node& n = *tube.node;
        if (!Is(*host.node, "bodytube")) {
            return;
        }
        const double outer = std::min(OuterRadius(n, tube.around), host.Inner());
        const double inner = outer - n.Number("thickness", 0.0);
        const int tubes = TubesOf(n) <= kMostMotors ? TubesOf(n) : 1;
        const double from = std::max(tube.start, host.start);
        const double to = std::min(tube.start + tube.length, host.End());

        std::vector<Item*> rings;
        int count = 0;
        double thickness = 0.0;
        double mass = tube.mass;
        for (auto& item : items_) {
            const double middle = item.start + 0.5 * item.length;
            if (Is(*item.node, "centeringring") && item.parent == host.node && middle > from && middle < to &&
                std::abs(RingHole(*item.node) - outer) < 0.5e-3) {
                rings.push_back(&item);
                count += Instances(*item.node);
                thickness += Instances(*item.node) * item.length;
                mass += item.mass;
            }
        }
        if (count > 12 || thickness > to - from || host.Inner() - outer < kShoulderPlay || thickness <= 0.0) {
            rings.clear();
            count = 0;
            mass = tube.mass;
        }
        auto f = Part(FeatureType::RocketMotorMount, NameOf(n), host.bodyId);
        auto& v = f.parameters;
        v[param::kLength] = kMm * tube.length;
        v[param::kInnerDiameter] = 2.0 * kMm * inner;
        v[param::kThickness] = kMm * (outer - inner);
        v[param::kOffset] = kMm * (host.End() - tube.start - tube.length);
        v[param::kOverhang] = kMm * stage.mount->Number("overhang", 0.0);
        v[param::kCount] = count;
        if (tubes > 1) {
            v[param::kMotorTubes] = tubes;
        }
        if (count > 0) {
            v[param::kRingThickness] = kMm * thickness / count;
        }
        v[param::kMass] = std::max(1.0e-6, kGrams * mass);
        auto problem = Add(f);
        bool isSingle = tubes < TubesOf(n);
        if (!problem.empty() && tubes > 1) {
            f.parameters.erase(param::kMotorTubes);
            problem = Add(f);
            isSingle = true;
        }
        if (!problem.empty()) {
            Note(NameOf(n) + " counts with its weight only. " + problem + ".");
            return;
        }
        tube.used = true;
        for (auto* ring : rings) {
            ring->used = true;
        }
        if (isSingle) {
            otherMotors_ = true;
            Note(NameOf(n) + " is a group of motor tubes that does not fit here. It is one tube with one motor and the weight of all tubes.");
        } else if (tubes > 1 && !n.Text("clusterconfiguration").ends_with("ring") && tubes != 2 && tubes != 7) {
            Note(NameOf(n) + " has its motor tubes in a ring here.");
        }
    }

    void ReadFlight() {
        auto& flight = out_.flight;
        const bool hasAny = std::ranges::any_of(stages_, [](const auto& s) { return s.motor != nullptr; });
        for (std::size_t i = 0; i < stages_.size(); ++i) {
            const Node* motor = stages_[i].motor;
            if (i > 0) {
                ReadStaging(i);
            }
            if (!motor) {
                if (hasAny) {
                    Note(NameOf(*stages_[i].node) + " has no motor in the usual configuration. Choose one in Rocket Flight.");
                }
                continue;
            }
            if (const auto* found = FindMotor(motors_, *motor)) {
                (i == 0 ? flight.motor : flight.BoosterOf(static_cast<int>(i)).motor) = *found;
            } else {
                NoteMissing(*motor);
            }
        }
        std::optional<double> delay = stages_.front().motor ? stages_.front().motor->Number("delay") : std::nullopt;
        if (otherMotors_) { // Another motor may be the one that opens the parachute.
            delay.reset();
        }
        for (const auto& item : items_) {
            if (!Is(*item.node, "parachute") || pieces_[item.piece].stage > 0) {
                continue;
            }
            const auto event = Configured(*item.node, "deploymentconfiguration").Text("deployevent");
            if (event != "ejection") {
                delay.reset();
            }
            if (event != "ejection" && event != "apogee" && !event.empty()) {
                Note(NameOf(*item.node) + " opens at the highest point here, not when the design says.");
            }
        }
        flight.ejectionDelay = delay;

        const auto* simulations = root_.Child("simulations");
        const Node* conditions = nullptr;
        for (std::size_t i = 0; simulations && i < simulations->children.size(); ++i) {
            const auto& s = simulations->children[i];
            const auto* c = s.Child("conditions");
            const bool fits = c && !configuration_.empty() && c->Text("configid") == configuration_;
            if (c && (!conditions || (fits && !conditionsFit_))) {
                conditions = c;
                conditionsFit_ = fits;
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

    const Node& root_;
    const Node& rocket_;
    const std::vector<rocketry::Motor>& motors_;
    ImportedRocket out_;
    std::vector<Piece> pieces_;
    std::vector<double> pieceMass_;
    std::vector<Item> items_;
    std::set<std::string> noted_;
    std::vector<const Node*> fileStages_;
    std::vector<Stage> stages_; // Those that drop off one after the other, from the nose
    std::string configuration_;
    std::vector<Beside> besides_;
    Beside beside_; // For an importer that reads side boosters
    const Piece* carrier_ = nullptr;
    bool conditionsFit_ = false;
    bool otherMotors_ = false; // Some do not count.
};

} // namespace

kernel::Result<ImportedRocket> ImportOpenRocket(std::string_view bytes, const std::vector<rocketry::Motor>& motors) {
    const auto file = rocketry::ReadOpenRocketFile(bytes);
    if (!file.error.empty()) {
        return kernel::Result<ImportedRocket>::Failure(file.error);
    }
    return Importer(file.root, motors).Run();
}

} // namespace spark3d::document
