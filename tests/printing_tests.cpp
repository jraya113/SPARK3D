// The infill is compared with a calculation of the real walls, and printed parts with formulas.
#include "spark3d/simulation/printing.hpp"
#include "spark3d/simulation/study.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::simulation;

Material TestPlastic() {
    Material m;
    m.name = "Test plastic";
    m.youngMPa = 1000.0;
    m.poisson = 0.35;
    m.densityKgM3 = 1200.0;
    m.yieldMPa = 50.0;
    return m;
}

/// As stiff between the layers as along them.
Printing Even(double infill, InfillPattern pattern) {
    Printing p;
    p.on = true;
    p.layerStiffness = p.layerStrength = p.layerShear = 1.0;
    p.infill = infill;
    p.pattern = pattern;
    p.infillAngle = 0.0;
    return p;
}

/// Solves c x = b, for the strain that a stress causes.
Strain StrainFrom(Stiffness c, Strain b) {
    for (std::size_t i = 0; i < 6; ++i) {
        for (std::size_t r = 0; r < 6; ++r) {
            if (r != i) {
                const double f = c[r][i] / c[i][i];
                for (std::size_t k = 0; k < 6; ++k) {
                    c[r][k] -= f * c[i][k];
                }
                b[r] -= f * b[i];
            }
        }
    }
    for (std::size_t i = 0; i < 6; ++i) {
        b[i] /= c[i][i];
    }
    return b;
}

/// The stiffness against one of the six stresses alone.
double Modulus(const Stiffness& c, std::size_t which) {
    Strain b{};
    b[which] = 1.0;
    return 1.0 / StrainFrom(c, b)[which];
}

TEST(PrintingTest, SolidPlasticIsWeakerAcrossTheLayers) {
    Printing p;
    p.on = true;
    const PrintedPlastic plastic(TestPlastic(), p);
    EXPECT_NEAR(Modulus(plastic.Solid(), 0), 1000.0, 1.0e-6);
    EXPECT_NEAR(Modulus(plastic.Solid(), 1), 1000.0, 1.0e-6);
    EXPECT_NEAR(Modulus(plastic.Solid(), 2), 830.0, 1.0e-6);
    // Turned onto its side, the weak direction is X.
    p.up = {2.0, 0.0, 0.0};
    const PrintedPlastic turned(TestPlastic(), p);
    EXPECT_NEAR(Modulus(turned.Solid(), 0), 830.0, 1.0e-6);
    EXPECT_NEAR(Modulus(turned.Solid(), 2), 1000.0, 1.0e-6);
}

TEST(PrintingTest, LayersBreakApartBeforeThePlasticDoes) {
    Printing p;
    p.on = true;
    const PrintedPlastic plastic(TestPlastic(), p);
    const auto pull = [&](std::size_t which, double stress) {
        Strain s{};
        s[which] = stress;
        return plastic.InSolid(StrainFrom(plastic.Solid(), s));
    };
    const auto along = pull(0, 25.0);
    EXPECT_NEAR(along.use, 0.5, 1.0e-9);
    EXPECT_NEAR(along.layerUse, 0.0, 1.0e-9);
    EXPECT_NEAR(along.stress[0], 25.0, 1.0e-9);
    const auto across = pull(2, 32.0);
    EXPECT_NEAR(across.layerUse, 1.0, 1.0e-9);
    EXPECT_NEAR(across.use, 0.64, 1.0e-9);
    EXPECT_NEAR(pull(2, -32.0).layerUse, 0.0, 1.0e-9); // Pressed together
    EXPECT_NEAR(pull(5, 23.0).layerUse, 1.0, 1.0e-9);
    EXPECT_NEAR(pull(3, 23.0).layerUse, 0.0, 1.0e-9); // Along the layers
}

struct Cell {
    InfillPattern pattern;
    double infill;
    double along;      // Stiffness along the first infill line, as a share of the plastic
    double upward;     // Stiffness from layer to layer
    double shear;      // Between the layers
    double stressAlong;  // Highest stress in the plastic for a stress of 1 along the first line
    double stressUpward; // And for one from layer to layer
};

// From a calculation of one repeating piece of each pattern, divided into about 100,000 cubes. The
// highest stress leaves out the 5 % of the plastic with the most, which are the sharp corners.
const std::vector<Cell> kCells = {
    {InfillPattern::Grid, 0.154, 0.0863, 0.1536, 0.0304, 11.6, 6.5},
    {InfillPattern::Grid, 0.360, 0.2180, 0.3600, 0.0786, 4.7, 2.8},
    {InfillPattern::Triangles, 0.145, 0.0520, 0.1446, 0.0267, 18.0, 6.9},
    {InfillPattern::Triangles, 0.284, 0.1102, 0.2841, 0.0555, 8.4, 3.5},
    {InfillPattern::Honeycomb, 0.179, 0.0107, 0.1787, 0.0332, 40.1, 5.6},
    {InfillPattern::Honeycomb, 0.364, 0.0827, 0.3640, 0.0786, 8.4, 2.7},
    {InfillPattern::Cubic, 0.143, 0.0594, 0.0499, 0.0293, 18.7, 14.3},
    {InfillPattern::Cubic, 0.271, 0.1228, 0.1062, 0.0608, 9.3, 7.3},
    {InfillPattern::Cubic, 0.488, 0.2633, 0.2351, 0.1237, 4.5, 3.9},
    {InfillPattern::Gyroid, 0.097, 0.0291, 0.0291, 0.0116, 30.3, 30.3},
    {InfillPattern::Gyroid, 0.196, 0.0668, 0.0668, 0.0281, 13.8, 13.8},
    {InfillPattern::Gyroid, 0.391, 0.1675, 0.1675, 0.0733, 6.1, 6.1},
    {InfillPattern::Lines, 0.200, 0.1090, 0.0448, 0.0018, 10.0, 22.8},
    {InfillPattern::Lines, 0.300, 0.1711, 0.1003, 0.0075, 6.7, 11.0},
};

TEST(PrintingTest, InfillIsAsStiffAndStrongAsItsRealWalls) {
    for (const auto& cell : kCells) {
        SCOPED_TRACE(std::string(TitleOf(cell.pattern)) + " " + std::to_string(cell.infill));
        const PrintedPlastic plastic(TestPlastic(), Even(cell.infill, cell.pattern));
        const auto& c = plastic.Infill();
        const auto near = [](double value, double expected, double share) { EXPECT_NEAR(value / expected, 1.0, share); };
        near(Modulus(c, 0) / 1000.0, cell.along, 0.2);
        near(Modulus(c, 2) / 1000.0, cell.upward, 0.2);
        near(Modulus(c, 4) / 1000.0, cell.shear, 0.25);
        for (const auto& [which, expected] : {std::pair{std::size_t{0}, cell.stressAlong}, std::pair{std::size_t{2}, cell.stressUpward}}) {
            Strain s{};
            s[which] = 1.0;
            near(50.0 * plastic.InInfill(StrainFrom(c, s)).use, expected, 0.35);
        }
    }
}

TEST(PrintingTest, MoreInfillIsStifferAndFullInfillIsSolid) {
    for (const auto pattern : {InfillPattern::Grid, InfillPattern::Lines, InfillPattern::Triangles, InfillPattern::Cubic, InfillPattern::Gyroid,
                               InfillPattern::Honeycomb}) {
        SCOPED_TRACE(TitleOf(pattern));
        double before[6]{};
        for (const double infill : {0.05, 0.1, 0.2, 0.4, 0.6, 0.8, 0.999}) {
            const PrintedPlastic plastic(TestPlastic(), Even(infill, pattern));
            for (std::size_t i = 0; i < 6; ++i) {
                const double now = Modulus(plastic.Infill(), i);
                EXPECT_GT(now, before[i]) << infill << " " << i;
                before[i] = now;
            }
        }
        EXPECT_NEAR(before[0], 1000.0, 10.0);
        EXPECT_NEAR(before[2], 1000.0, 10.0);
    }
}

/// The volume inside a surface, and whether every edge joins two triangles that turn the same way.
std::pair<double, bool> VolumeOf(const ClosedSurface& surface) {
    double volume = 0.0;
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> edges;
    for (const auto& t : surface.triangles) {
        const auto& a = surface.points[t[0]];
        const auto& b = surface.points[t[1]];
        const auto& c = surface.points[t[2]];
        volume += (a.x * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) + a.z * (b.x * c.y - b.y * c.x)) / 6.0;
        for (std::size_t i = 0; i < 3; ++i) {
            ++edges[{t[i], t[(i + 1) % 3]}];
        }
    }
    const bool closed = std::all_of(edges.begin(), edges.end(), [&edges](const auto& e) {
        const auto back = edges.find({e.first.second, e.first.first});
        return back != edges.end() && back->second == e.second;
    });
    return {volume, closed};
}

TEST(InfillPlanTest, LoadedPlacesGetMoreInfillInsideClosedSurfaces) {
    auto plan = EmptyPlan({{0.0, 0.0, 0.0}, {60.0, 20.0, 10.0}}, 0.15, 0.7);
    ASSERT_FALSE(plan.IsEmpty());
    EXPECT_TRUE(SurfaceOf(plan, 1).triangles.empty());
    // A line of elements that store more and more
    std::vector<InfillLoad> loads;
    for (int x = 1; x < 60; x += 2) {
        for (int y = 1; y < 20; y += 2) {
            for (int z = 1; z < 10; z += 2) {
                loads.push_back({{1.0 * x, 1.0 * y, 1.0 * z}, 1.5, 0.15, 8.0, 1.0e-6 * x * x * x * x});
            }
        }
    }
    Reinforce(plan, loads, 0.15, 0.3);
    double mean = 0.0;
    for (const auto& load : loads) {
        mean += plan.DensityAt(load.at, 0.15) / static_cast<double>(loads.size());
    }
    EXPECT_NEAR(mean, 0.3, 0.03);
    EXPECT_NEAR(plan.DensityAt({3.0, 10.0, 5.0}, 0.15), 0.15, 1.0e-9);
    EXPECT_NEAR(plan.DensityAt({58.0, 10.0, 5.0}, 0.15), 0.7, 1.0e-9);
    EXPECT_NEAR(plan.DensityAt({500.0, 10.0, 5.0}, 0.15), 0.15, 1.0e-9);
    for (std::size_t level = 1; level <= plan.densities.size(); ++level) {
        SCOPED_TRACE(level);
        const auto [volume, closed] = VolumeOf(SurfaceOf(plan, level));
        EXPECT_TRUE(closed);
        // The same space as DensityAt has
        double counted = 0.0;
        constexpr double kStep = 0.37;
        for (double x = -5.0; x < 65.0; x += kStep) {
            for (double y = -5.0; y < 25.0; y += kStep) {
                for (double z = -5.0; z < 15.0; z += kStep) {
                    counted += plan.DensityAt({x, y, z}, 0.15) >= plan.densities[level - 1] ? kStep * kStep * kStep : 0.0;
                }
            }
        }
        EXPECT_NEAR(volume, counted, 0.03 * counted);
    }
}

TEST(InfillPlanTest, LevelsSurviveTheDocument) {
    auto plan = EmptyPlan({{0.0, 0.0, 0.0}, {30.0, 20.0, 10.0}}, 0.2, 0.7);
    Reinforce(plan, {{{10.0, 10.0, 5.0}, 4.0, 0.2, 10.0, 1.0}}, 0.2, 0.5);
    auto read = plan;
    read.levels.clear();
    ASSERT_TRUE(LevelsFromText(read, LevelsToText(plan)));
    EXPECT_TRUE(read == plan);
    for (const char* text : {"", "5x1", "x", "999999999999999999999x1", "7x99", "1x0 1x0"}) {
        EXPECT_FALSE(LevelsFromText(read, text)) << text;
    }
}

TEST(PrintingTest, RefusesValuesThatCannotBe) {
    Printing p;
    p.on = true;
    EXPECT_EQ(ProblemWith(p), "");
    p.up = {0.0, 0.0, 0.0};
    EXPECT_NE(ProblemWith(p), "");
    p = {};
    p.infill = 0.0;
    EXPECT_NE(ProblemWith(p), "");
    p = {};
    p.layerStrength = 1.2;
    EXPECT_NE(ProblemWith(p), "");
}

TEST(PrintingTest, FindsTheMeasuredValuesOfAPlastic) {
    ASSERT_NE(PresetFor("PLA"), nullptr);
    EXPECT_STREQ(PresetFor("3D Printed PLA")->name, "PLA");
    EXPECT_STREQ(PresetFor("Polycarbonate")->name, "Polycarbonate");
    EXPECT_EQ(PresetFor("PLASTIC"), nullptr);
    EXPECT_EQ(PresetFor("3D Printed PETG"), nullptr);
    for (const auto& preset : LayerPresets()) {
        Printing p;
        p.layerStiffness = preset.stiffness;
        p.layerStrength = preset.strength;
        p.layerShear = preset.shear;
        EXPECT_EQ(ProblemWith(p), "") << preset.name;
    }
}

TEST(PrintHeatTest, KnowsCommonPlastics) {
    ASSERT_NE(HeatFor("3D Printed ABS"), nullptr);
    EXPECT_DOUBLE_EQ(HeatFor("3D Printed ABS")->sets, 105.0);
    ASSERT_NE(HeatFor("PLA+, tough"), nullptr);
    EXPECT_DOUBLE_EQ(HeatFor("pla")->sets, 60.0);
    EXPECT_EQ(HeatFor("Steel, Mild"), nullptr);
    EXPECT_EQ(HeatFor(""), nullptr);
}

TEST(PrintHeatTest, AWarpingStudyNeedsAPrintedPlasticAndKeepsItsTemperatures) {
    StudyBook book;
    Study s;
    s.id = 1;
    s.kind = StudyKind::Warping;
    s.bodyId = "Body1";
    s.material.youngMPa = 2000.0;
    EXPECT_NE(MissingInput(s).find("3D Printing"), std::string::npos);
    s.printing.on = true;
    EXPECT_NE(MissingInput(s).find("expansion"), std::string::npos);
    s.material.expansionPerK = 7.0e-5;
    EXPECT_EQ(MissingInput(s), "");
    s.printing.heat = {100.0, 90.0, 40.0, 1.5};
    book.studies = {s};
    book.active = 1;
    book.nextId = 2;
    const auto read = Parse(Serialize(book));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value, book);
    s.printing.heat.air = 100.0;
    EXPECT_NE(MissingInput(s).find("higher temperature"), std::string::npos);
    EXPECT_FALSE(Accepts(StudyKind::Warping, SupportKind::Fixed));
}

} // namespace
