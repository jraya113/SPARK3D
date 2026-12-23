#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/simulation/infill_plan.hpp"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::simulation {

struct Material;

/// How the inside of a printed part is filled. The names are the ones that slicers use.
enum class InfillPattern {
    Grid,      // Lines in two directions that cross in every layer
    Lines,     // The same, but each layer only has one of the directions
    Triangles, // Lines in three directions that cross in every layer
    Cubic,     // Cubes that stand on a corner
    Gyroid,    // One wavy wall
    Honeycomb, // Six-sided tubes
};

/// The temperatures while a part is printed, in Celsius. Only warping studies use them.
struct PrintHeat {
    double sets = 60.0; // Below this, the plastic is stiff and pulls when it shrinks
    double bed = 60.0;
    double air = 25.0;  // Around the part
    double grip = 0.0;  // MPa, at which the bed lets go of the part. 0 never does
    // MPa for each mm that the part slides along the bed, because its first layers give way. 0 is
    // rigid. This value fits 18 plates of ABS that Armillotta, Bellotti and Cavallaro measured
    // (Robotics and Computer-Integrated Manufacturing 50, 2018), 12 of them within a factor of 2.
    double bedStiffness = 3.0;

    friend bool operator==(const PrintHeat&, const PrintHeat&) = default;
};

/// How a body is 3D printed from melted plastic. The values of the material hold along the layers.
struct Printing {
    bool on = false;
    kernel::Vec3 up{0.0, 0.0, 1.0}; // From the first layer to the last. Need not have the length 1
    // Of the values along the layers, how much is left between them. From 0 to 1
    double layerStiffness = 0.83;
    double layerStrength = 0.64; // When the layers are pulled apart
    double layerShear = 0.46;    // When they slide on each other
    double infill = 1.0;         // The share of the inside that is plastic. 1 is solid
    InfillPattern pattern = InfillPattern::Grid;
    double infillAngle = 45.0;  // Degrees, of the first infill line from the X axis of the print bed
    double wall = 0.8;          // mm, of solid plastic at the sides
    double topAndBottom = 0.8;  // mm, of solid plastic above and below
    InfillPlan denser;          // Regions with more infill than `infill`
    PrintHeat heat;

    [[nodiscard]] bool IsSolid() const noexcept { return infill >= 1.0; }
    friend bool operator==(const Printing& a, const Printing& b);
};

/// The X, Y and Z axis of the print bed in the model, for a part that stands on it this way. The
/// infill angle counts from the first one.
[[nodiscard]] std::array<kernel::Vec3, 3> PrintAxes(const kernel::Vec3& up);

/// Measured values of the layers of a plastic.
struct LayerPreset {
    const char* name;
    double stiffness;
    double strength;
    double shear;
    const char* source;
};
[[nodiscard]] const std::vector<LayerPreset>& LayerPresets();
/// The preset for a material with this name, or nothing when there are no measured values.
[[nodiscard]] const LayerPreset* PresetFor(std::string_view materialName);

/// Common temperatures for a material with this name, or nothing when it is no known plastic.
[[nodiscard]] const PrintHeat* HeatFor(std::string_view materialName);

[[nodiscard]] const char* TitleOf(InfillPattern pattern);
/// What it does in a few words, such as "Upward (0, 0, 1), 20 % grid infill, 0.8 mm walls".
[[nodiscard]] std::string Describe(const Printing& printing);
/// Why the values cannot be used, or nothing.
[[nodiscard]] std::string ProblemWith(const Printing& printing);

/// Stress from strain, both in the order XX, YY, ZZ, XY, YZ, ZX, with the full shear angles.
using Stiffness = std::array<std::array<double, 6>, 6>;
using Strain = std::array<double, 6>;

/// How the plastic at one place is loaded.
struct PlasticLoad {
    std::array<double, 6> stress{}; // MPa, along the axes of the model
    double use = 0.0;               // Of the strength along the layers. 1 breaks
    double layerUse = 0.0;          // Of what holds the layers together. 1 pulls them apart
    [[nodiscard]] double Worst() const noexcept { return use > layerUse ? use : layerUse; }
};

/// The printed plastic as an even material that is stiffer along the layers, and the infill as an
/// even material that is as stiff as the walls in it.
///
/// Every flat wall of the infill carries load in its own plane. The sum over the directions of the
/// walls gives the stiffness of the pattern. Bending of the walls adds a little, and the full
/// stiffness is reached at 100 %.
class PrintedPlastic {
public:
    PrintedPlastic(const Material& material, const Printing& printing);

    /// Along the axes of the model, in MPa.
    [[nodiscard]] const Stiffness& Solid() const noexcept { return solid_; }
    [[nodiscard]] const Stiffness& Infill() const noexcept { return infill_; }
    /// From the strain along the axes of the model.
    [[nodiscard]] PlasticLoad InSolid(const Strain& strain) const;
    /// In the most loaded wall of the infill.
    [[nodiscard]] PlasticLoad InInfill(const Strain& strain) const;

private:
    [[nodiscard]] Strain ToPrint(const Strain& strain) const;
    [[nodiscard]] PlasticLoad Judge(const std::array<double, 6>& stress) const; // Along the print axes

    std::array<kernel::Vec3, 3> axes_; // Of the print, the last one upward
    Stiffness solid_{};
    Stiffness infill_{};
    Stiffness solidInPrint_{};
    std::vector<Stiffness> walls_; // Stress in each wall from the strain of the infill, along the print axes
    std::array<std::array<double, 3>, 3> alongWalls_{}; // Of a pattern with two directions, in the print axes
    double strength_ = 0.0;
    double layerStrength_ = 0.0;
    double layerShear_ = 0.0;
    double share_ = 1.0;
    double young_ = 0.0;
    InfillPattern pattern_ = InfillPattern::Grid;
};

} // namespace spark3d::simulation
