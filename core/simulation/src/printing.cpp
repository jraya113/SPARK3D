#include "spark3d/simulation/printing.hpp"

#include "spark3d/simulation/study.hpp"
#include "stiffness.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::simulation {

namespace {

constexpr double kPi = std::numbers::pi;

/// The stiffness of a thin sheet of a material for stretching in its own plane: the stress across
/// the sheet is zero.
Stiffness SheetOf(const Stiffness& c, const Vec3& normal) {
    // Row k gives the stress on the sheet along axis k, from the six stresses.
    const Vec3 n = Unit(normal);
    const double across[3][6] = {{n.x, 0, 0, n.y, 0, n.z}, {0, n.y, 0, n.x, n.z, 0}, {0, 0, n.z, 0, n.y, n.x}};
    double cn[6][3]{};
    Matrix<3> ncn{};
    for (std::size_t i = 0; i < 6; ++i) {
        for (std::size_t k = 0; k < 3; ++k) {
            for (std::size_t j = 0; j < 6; ++j) {
                cn[i][k] += c[i][j] * across[k][j];
            }
        }
    }
    for (std::size_t a = 0; a < 3; ++a) {
        for (std::size_t b = 0; b < 3; ++b) {
            for (std::size_t i = 0; i < 6; ++i) {
                ncn[a][b] += across[a][i] * cn[i][b];
            }
        }
    }
    const auto inverse = InverseOf(ncn);
    Stiffness out = c;
    for (std::size_t i = 0; i < 6; ++i) {
        for (std::size_t j = 0; j < 6; ++j) {
            for (std::size_t a = 0; a < 3; ++a) {
                for (std::size_t b = 0; b < 3; ++b) {
                    out[i][j] -= cn[i][a] * inverse[a][b] * cn[j][b];
                }
            }
        }
    }
    return out;
}

/// The stiffness of the solid plastic, with the third axis across the layers.
Stiffness LayeredSolid(const Material& m, const Printing& p) {
    const double across = m.youngMPa * p.layerStiffness;
    const double shear = across / (2.0 * (1.0 + m.poisson));
    Stiffness s{}; // Strain from stress
    s[0][0] = s[1][1] = 1.0 / m.youngMPa;
    s[2][2] = 1.0 / across;
    s[0][1] = s[1][0] = -m.poisson / m.youngMPa;
    s[0][2] = s[2][0] = s[1][2] = s[2][1] = -m.poisson / m.youngMPa;
    s[3][3] = 2.0 * (1.0 + m.poisson) / m.youngMPa;
    s[4][4] = s[5][5] = 1.0 / shear;
    return InverseOf(s);
}

/// With half of the shear angles, which turn as the stress does.
Strain Halved(Strain e) {
    for (std::size_t i = 3; i < 6; ++i) {
        e[i] *= 0.5;
    }
    return e;
}

/// The directions across the walls of a pattern. All have the same share of the plastic.
std::vector<Vec3> WallsOf(InfillPattern pattern, double angle) {
    std::vector<Vec3> out;
    const auto upright = [&](int count) {
        for (int i = 0; i < count; ++i) {
            const double a = angle + kPi * (0.5 + static_cast<double>(i) / count);
            out.push_back({std::cos(a), std::sin(a), 0.0});
        }
    };
    switch (pattern) {
    case InfillPattern::Grid:
    case InfillPattern::Lines: upright(2); break;
    case InfillPattern::Triangles:
    case InfillPattern::Honeycomb: upright(3); break;
    case InfillPattern::Cubic:
        for (int i = 0; i < 3; ++i) {
            const double a = angle + 2.0 * kPi * (i + 0.75) / 3.0;
            out.push_back({std::cos(a) * std::sqrt(2.0 / 3.0), std::sin(a) * std::sqrt(2.0 / 3.0), std::sqrt(1.0 / 3.0)});
        }
        break;
    case InfillPattern::Gyroid: {
        // Its wall points everywhere, the same amount in directions that are spread evenly.
        constexpr int kCount = 60;
        for (int i = 0; i < kCount; ++i) {
            const double z = (i + 0.5) / kCount;
            const double a = angle + kPi * (3.0 - std::sqrt(5.0)) * i;
            const double r = std::sqrt(1.0 - z * z);
            out.push_back({r * std::cos(a), r * std::sin(a), z});
        }
        break;
    }
    }
    return out;
}

} // namespace

bool operator==(const Printing& a, const Printing& b) {
    return a.on == b.on && a.up.x == b.up.x && a.up.y == b.up.y && a.up.z == b.up.z && a.layerStiffness == b.layerStiffness &&
           a.layerStrength == b.layerStrength && a.layerShear == b.layerShear && a.infill == b.infill && a.pattern == b.pattern &&
           a.infillAngle == b.infillAngle && a.wall == b.wall && a.topAndBottom == b.topAndBottom && a.denser == b.denser && a.heat == b.heat;
}

std::array<Vec3, 3> PrintAxes(const Vec3& direction) {
    // The X axis of the print bed lies along that of the model, unless that one points upward.
    const Vec3 up = Unit(direction);
    const Vec3 beside = std::abs(up.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const Vec3 first = Unit(Minus(beside, Times(up, Dot(beside, up))));
    return {first, Cross(up, first), up};
}

const std::vector<LayerPreset>& LayerPresets() {
    // Where a source has no shear strength, it is the strength between the layers divided by the
    // square root of 3, as in a plastic that yields like a metal. The measured one of PLA is higher.
    static const std::vector<LayerPreset> kPresets = {
        {"PLA", 0.83, 0.64, 0.46, "Li, Xu and Fang, Thin-Walled Structures 199 (2024) 111800"},
        {"PLA+", 0.90, 0.73, 0.42, "Polymaker, data sheet of PolyLite PLA Pro, V5.6"},
        {"ABS", 0.93, 0.89, 0.51, "Polymaker, data sheet of PolyLite ABS, V5.6"},
        {"Polycarbonate", 0.95, 0.76, 0.44, "Polymaker, data sheet of PolyLite PC Transparent, V5.5"},
    };
    return kPresets;
}

const LayerPreset* PresetFor(std::string_view materialName) {
    std::string name;
    for (const char c : materialName) {
        name += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    if (name.starts_with("3D PRINTED ")) {
        name.erase(0, 11);
    }
    const auto& presets = LayerPresets();
    if (name == "PLA") {
        return &presets[0];
    }
    if (name == "PLA+" || name == "PLA PRO") {
        return &presets[1];
    }
    if (name == "ABS") {
        return &presets[2];
    }
    if (name == "POLYCARBONATE" || name == "PC") {
        return &presets[3];
    }
    return nullptr;
}

const PrintHeat* HeatFor(std::string_view materialName) {
    // The plastics are stiff below their glass transition. Nylon and polypropylene set when they
    // form crystals, far above it.
    static constexpr std::array<std::pair<std::string_view, PrintHeat>, 10> kPresets{{
        {"PLA", {60.0, 60.0, 25.0, 0.0}},
        {"PETG", {80.0, 80.0, 30.0, 0.0}},
        {"ABS", {105.0, 100.0, 45.0, 0.0}},
        {"ASA", {100.0, 100.0, 45.0, 0.0}},
        {"POLYCARBONATE", {147.0, 110.0, 50.0, 0.0}},
        {"PC", {147.0, 110.0, 50.0, 0.0}},
        {"NYLON", {170.0, 80.0, 40.0, 0.0}},
        {"PA", {170.0, 80.0, 40.0, 0.0}},
        {"HIPS", {100.0, 100.0, 45.0, 0.0}},
        {"PMMA", {105.0, 100.0, 45.0, 0.0}},
    }};
    // The first word of the name that is a plastic, such as in "PLA, tough" or "3D Printed PETG"
    std::string word;
    const auto known = [&word]() -> const PrintHeat* {
        for (const auto& [name, heat] : kPresets) {
            if (word == name) {
                return &heat;
            }
        }
        return nullptr;
    };
    for (const char c : materialName) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            word += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        } else {
            if (const auto* heat = known()) {
                return heat;
            }
            word.clear();
        }
    }
    return known();
}

const char* TitleOf(InfillPattern pattern) {
    switch (pattern) {
    case InfillPattern::Grid: return "Grid";
    case InfillPattern::Lines: return "Lines";
    case InfillPattern::Triangles: return "Triangles";
    case InfillPattern::Cubic: return "Cubic";
    case InfillPattern::Gyroid: return "Gyroid";
    case InfillPattern::Honeycomb: return "Honeycomb";
    }
    return "";
}

std::string Describe(const Printing& p) {
    std::string text = "Upward along (" + NumberText(p.up.x) + ", " + NumberText(p.up.y) + ", " + NumberText(p.up.z) + "), ";
    if (p.IsSolid()) {
        return text + "solid";
    }
    return text + NumberText(100.0 * p.infill) + " % infill (" + TitleOf(p.pattern) + "), walls of " + NumberText(p.wall) +
           " mm, top and bottom of " + NumberText(p.topAndBottom) + " mm" +
           (p.denser.IsEmpty() ? "" : ", more infill where the load is high");
}

std::string ProblemWith(const Printing& p) {
    if (!(Length(p.up) > 0.0)) {
        return "Say which way is up when the part is printed";
    }
    const auto isShare = [](double v) { return v > 0.0 && v <= 1.0; };
    if (!isShare(p.layerStiffness) || !isShare(p.layerStrength) || !isShare(p.layerShear)) {
        return "The values between the layers must be more than 0 % and at most 100 % of those along them";
    }
    if (!(p.infill >= 0.05 && p.infill <= 1.0)) {
        return "The infill must be from 5 % to 100 %. A part without infill is hollow, so model the hollow";
    }
    if (!(p.wall >= 0.0) || !(p.topAndBottom >= 0.0)) {
        return "The walls cannot be thinner than 0 mm";
    }
    return {};
}

PrintedPlastic::PrintedPlastic(const Material& material, const Printing& printing)
    : strength_(material.yieldMPa),
      layerStrength_(material.yieldMPa * printing.layerStrength),
      layerShear_(material.yieldMPa * printing.layerShear),
      share_(std::min(1.0, printing.infill)),
      young_(material.youngMPa),
      pattern_(printing.pattern) {
    axes_ = PrintAxes(printing.up);
    solidInPrint_ = LayeredSolid(material, printing);
    const double first = printing.infillAngle * kPi / 180.0;
    alongWalls_ = {{{std::cos(first), std::sin(first), 0.0}, {-std::sin(first), std::cos(first), 0.0}, {0.0, 0.0, 1.0}}};
    const auto normals = WallsOf(pattern_, first);
    Stiffness sheets{};
    for (const auto& n : normals) {
        walls_.push_back(SheetOf(solidInPrint_, n));
        for (std::size_t i = 0; i < 6; ++i) {
            for (std::size_t j = 0; j < 6; ++j) {
                sheets[i][j] += walls_.back()[i][j] / static_cast<double>(normals.size());
            }
        }
    }
    if (pattern_ == InfillPattern::Honeycomb) {
        // Its walls meet in threes, so they bend instead of stretching when the shape changes along
        // the layers.
        const double even = 0.5 * (sheets[0][0] + sheets[0][1]);
        const double change = 3.2 * share_ * share_ * sheets[3][3];
        sheets[0][0] = sheets[1][1] = even + change;
        sheets[0][1] = sheets[1][0] = even - change;
        sheets[3][3] = change;
    }
    if (pattern_ == InfillPattern::Gyroid) {
        // Its wall is curved, so it bends too. The factors are from a calculation of the real wall,
        // with 10 % to 60 % infill.
        for (auto& row : sheets) {
            for (double& value : row) {
                value *= std::min(1.0, 0.55 + 0.6 * share_);
            }
        }
    }
    if (pattern_ == InfillPattern::Lines) {
        // The lines only touch the next layer where they cross it.
        for (std::size_t i = 0; i < 6; ++i) {
            for (const std::size_t j : {std::size_t{2}, std::size_t{4}, std::size_t{5}}) {
                sheets[i][j] *= share_;
                if (i != 2 && i != 4 && i != 5) {
                    sheets[j][i] *= share_;
                }
            }
        }
        // The lines bend between the crossings when the part is sheared. The factors are from a
        // calculation of the real lines, with 5 % to 30 % infill.
        sheets[3][3] = 0.26 * share_ * share_ * young_;
        sheets[4][4] = sheets[5][5] = 0.15 * share_ * share_ * young_ * printing.layerStiffness;
    }
    const double bend = std::pow(share_, 4);
    Stiffness mixed{};
    for (std::size_t i = 0; i < 6; ++i) {
        for (std::size_t j = 0; j < 6; ++j) {
            mixed[i][j] = share_ * sheets[i][j] + bend * (solidInPrint_[i][j] - sheets[i][j]);
        }
    }
    solid_ = Turned(solidInPrint_, axes_);
    infill_ = share_ >= 1.0 ? solid_ : Turned(mixed, axes_);
}

Strain PrintedPlastic::ToPrint(const Strain& e) const {
    auto turned = InAxes(Halved(e), axes_);
    for (std::size_t i = 3; i < 6; ++i) {
        turned[i] *= 2.0;
    }
    return turned;
}

PlasticLoad PrintedPlastic::Judge(const std::array<double, 6>& s) const {
    PlasticLoad out;
    const double a = s[0] - s[1];
    const double b = s[1] - s[2];
    const double c = s[2] - s[0];
    const double mises = std::sqrt(0.5 * (a * a + b * b + c * c) + 3.0 * (s[3] * s[3] + s[4] * s[4] + s[5] * s[5]));
    if (strength_ > 0.0) {
        out.use = mises / strength_;
        // Pressing the layers together does not part them.
        out.layerUse = std::hypot(std::max(0.0, s[2]) / layerStrength_, std::hypot(s[4], s[5]) / layerShear_);
    } else {
        out.use = mises;
    }
    out.stress = FromAxes(s, axes_);
    return out;
}

PlasticLoad PrintedPlastic::InSolid(const Strain& strain) const {
    auto load = Judge(Product(solidInPrint_, ToPrint(strain)));
    if (!(strength_ > 0.0)) {
        load.use = 0.0;
    }
    return load;
}

PlasticLoad PrintedPlastic::InInfill(const Strain& strain) const {
    if (share_ >= 1.0) {
        return InSolid(strain);
    }
    Strain e = ToPrint(strain);
    if (pattern_ == InfillPattern::Honeycomb) {
        // Most of the change in shape comes from bending, with less stress than stretching gives.
        const double even = 0.5 * (e[0] + e[1]);
        const double part = std::min(1.0, 2.0 * share_);
        e[0] = even + part * (e[0] - even);
        e[1] = even + part * (e[1] - even);
        e[3] *= part;
    }
    if (pattern_ == InfillPattern::Lines) {
        e[4] *= std::min(1.0, 1.3 * share_);
        e[5] *= std::min(1.0, 1.3 * share_);
    }
    PlasticLoad worst;
    double most = -1.0;
    const auto offer = [&](const std::array<double, 6>& stress) {
        auto load = Judge(stress);
        if (load.Worst() > most) {
            most = load.Worst();
            worst = load;
        }
    };
    if (pattern_ == InfillPattern::Grid || pattern_ == InfillPattern::Lines) {
        // Two directions of walls give way to a change of the angle between them by bending. The
        // factor is from a calculation of the real walls, with 10 % to 50 % infill.
        const double bent = (pattern_ == InfillPattern::Lines ? 1.0 : 0.6) * share_ * young_ * std::abs(2.0 * Turn(Halved(e), alongWalls_)[3]);
        for (std::size_t w = 0; w < walls_.size(); ++w) {
            const auto stress = Product(walls_[w], e);
            const Vec3 along{alongWalls_[w][0], alongWalls_[w][1], 0.0};
            for (const double side : {-bent, bent}) {
                auto sum = stress;
                sum[0] += side * along.x * along.x;
                sum[1] += side * along.y * along.y;
                sum[3] += side * along.x * along.y;
                offer(sum);
            }
        }
    } else {
        for (const auto& wall : walls_) {
            offer(Product(wall, e));
        }
    }
    if (!(strength_ > 0.0)) {
        worst.use = 0.0;
    }
    return worst;
}

} // namespace spark3d::simulation
