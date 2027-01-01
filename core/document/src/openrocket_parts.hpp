#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/rocketry/flight_setup.hpp"
#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/openrocket_file.hpp"
#include "spark3d/rocketry/rocket_design.hpp"

#include <algorithm>
#include <cstddef>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

/// What the parts of an OpenRocket design mean, each on its own. The importer puts them together.
namespace spark3d::document::openrocket {

using rocketry::BodySection;
using rocketry::FinSet;
using rocketry::NoseShape;
using Node = rocketry::OpenRocketNode;

inline constexpr double kPi = std::numbers::pi;

[[nodiscard]] double TubeVolume(double length, double outer, double inner);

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

/// A trapezoid with the root, the height, the area and the center of another outline.
struct Trapezoid {
    double root = 0.0;
    double tip = 0.0;
    double sweep = 0.0;
    double span = 0.0;
};

[[nodiscard]] bool Is(const Node& n, std::string_view name);
[[nodiscard]] bool IsBody(const Node& n);
[[nodiscard]] bool IsFins(const Node& n);
/// Rockets beside the rocket.
[[nodiscard]] bool IsBeside(const Node& n);
[[nodiscard]] std::string NameOf(const Node& n);
[[nodiscard]] std::vector<const Node*> PartsIn(const Node& n);
/// The place in the list of rocket materials that goes with the name in the design, or -1.
[[nodiscard]] int MaterialOf(const Node& n);
[[nodiscard]] double Density(const Node& n, std::string_view material = "material");
[[nodiscard]] int Instances(const Node& n);
/// How many tubes a cluster has: "double", "3-row", "7-star".
[[nodiscard]] int TubesOf(const Node& n);
[[nodiscard]] double Volume(const BodySection& section);
[[nodiscard]] double Volume(const FinSet& fins);
[[nodiscard]] double LengthOf(const Node& n);
/// Where a part starts, from the nose tip.
[[nodiscard]] double StartOf(const Node& n, double length, double hostStart, double hostLength);
[[nodiscard]] std::vector<rocketry::FinPoint> OutlineOf(const Node& n);
[[nodiscard]] Trapezoid LikeOutline(const std::vector<rocketry::FinPoint>& outline);
[[nodiscard]] FinSet FinsOf(const Node& n);
/// The glue along the roots and the tabs that go into the body.
[[nodiscard]] double ExtraFinMass(const Node& n, int count);
/// Letters and digits in small letters, to compare names of makers and motors.
[[nodiscard]] std::string Plain(std::string_view text);
[[nodiscard]] const rocketry::Motor* FindMotor(const std::vector<rocketry::Motor>& motors, const Node& wanted);
/// "auto" takes the radius of the part before it, or else of the part behind it. The number that
/// the file writes next to "auto" can be out of date, so it only counts when all are on "auto".
void FindRadii(std::vector<Piece>& pieces);
[[nodiscard]] Piece ReadPiece(const Node& n);
[[nodiscard]] double TurnOf(const Node& n, double usual);
[[nodiscard]] double OuterRadius(const Node& n, double around);
[[nodiscard]] double InnerRadius(const Node& n, double around);
[[nodiscard]] const Node* MountOf(const Node& n);
[[nodiscard]] const Node* MotorIn(const Node& mount, const std::string& configuration);
/// When a parachute opens, from its settings in the design. Without a word about it, the charge of the motor opens it.
void SetOpening(const Node& settings, FeatureNode& parachute);
[[nodiscard]] double LengthBeside(const Node& n);
void ReadConditions(const Node& root, const std::string& configuration, rocketry::FlightSetup& flight);

} // namespace spark3d::document::openrocket
