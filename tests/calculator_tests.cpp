#include "spark3d/calculators/calculators.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <set>

namespace {

using namespace spark3d::calculators;

/// The output whose label starts with these words.
Output Result(const char* id, const Values& values, const std::string& label) {
    const auto* calculator = Find(id);
    EXPECT_NE(calculator, nullptr) << id;
    const auto answer = Calculate(*calculator, values);
    EXPECT_TRUE(answer) << answer.error;
    for (const auto& output : answer.value.outputs) {
        if (output.label.rfind(label, 0) == 0) {
            return output;
        }
    }
    ADD_FAILURE() << id << " has no " << label;
    return {};
}
double Number(const char* id, const Values& values, const std::string& label) { return Result(id, values, label).value; }

std::string Problem(const char* id, const Values& values) { return Calculate(*Find(id), values).error; }

TEST(CalculatorTest, EveryOneWorksWithItsUsualValuesAndEveryChoice) {
    std::set<std::string> ids;
    for (const auto& c : Calculators()) {
        EXPECT_TRUE(ids.insert(c.id).second) << c.id;
        EXPECT_FALSE(c.about.empty());
        EXPECT_FALSE(c.formulas.empty());
        const auto usual = UsualValues(c);
        ASSERT_EQ(usual.size(), c.inputs.size()) << c.id << " has a key twice";
        const auto answer = Calculate(c, usual);
        ASSERT_TRUE(answer) << c.id << ": " << answer.error;
        EXPECT_NE(ReportOf(c, usual, answer.value).find("Results"), std::string::npos);
        for (const auto& input : c.inputs) {
            EXPECT_GE(input.usual, input.least) << c.id << " " << input.key;
            EXPECT_LE(input.usual, input.most) << c.id << " " << input.key;
            for (std::size_t i = 0; i < input.choices.size(); ++i) {
                auto values = usual;
                values[input.key] = static_cast<double>(i);
                const auto other = Calculate(c, values); // A few sizes don't fit the other values, which has to be said.
                EXPECT_TRUE(other || !other.error.empty()) << c.id;
            }
        }
    }
    EXPECT_EQ(Find("nothing"), nullptr);
}

TEST(CalculatorTest, BeamFollowsTheTextbook) {
    const Values v{{"force", 1000}, {"length", 1000}, {"width", 40}, {"height", 60}, {"elasticity", 210000}};
    EXPECT_NEAR(Number("beam", v, "Largest bending"), 250.0, 1e-9);
    EXPECT_NEAR(Number("beam", v, "Bending stress"), 250000.0 / 24000.0, 1e-9);
    EXPECT_NEAR(Number("beam", v, "Deflection"), 1.0e12 / (48.0 * 210000.0 * 720000.0), 1e-9);
    auto held = v;
    held["ends"] = 1;
    EXPECT_NEAR(Number("beam", held, "Deflection"), 16.0 * Number("beam", v, "Deflection"), 1e-9);
    held["section"] = 3;
    held["wall"] = 30;
    EXPECT_NE(Problem("beam", held).find("too thick"), std::string::npos);
}

TEST(CalculatorTest, ColumnChangesFromEulerToJohnsonWithoutAStep) {
    const double E = 210000.0;
    const double yield = 235.0;
    const double change = std::sqrt(2.0 * std::numbers::pi * std::numbers::pi * E / yield) * 10.0; // Radius of gyration of a 40 mm bar
    const auto at = [&](double length) {
        return Number("column", {{"section", 1}, {"diameter", 40}, {"length", length}, {"yield", yield}, {"elasticity", E}}, "Stress when");
    };
    EXPECT_NEAR(at(change * 0.9999), 0.5 * yield, 0.1);
    EXPECT_NEAR(at(change * 1.0001), 0.5 * yield, 0.1);
    EXPECT_NEAR(at(10.0), yield, 0.1);
    EXPECT_NEAR(at(4000.0), std::numbers::pi * std::numbers::pi * E / 160000.0, 1e-6);
}

TEST(CalculatorTest, PlatesAndCylinders) {
    // A square and a long plate, from the table
    EXPECT_NEAR(Number("plate", {{"shape", 1}, {"width", 100}, {"length", 100}, {"thickness", 1}, {"pressure", 0.01}}, "Largest"), 28.74, 1e-6);
    EXPECT_NEAR(Number("plate", {{"shape", 1}, {"width", 5000}, {"length", 100}, {"thickness", 1}, {"pressure", 0.01}}, "Largest"), 75.0, 1e-6);
    EXPECT_NEAR(Number("plate", {{"edges", 1}, {"diameter", 200}, {"thickness", 5}, {"pressure", 0.1}}, "Largest"), 30.0, 1e-9);
    // A thin wall: p d / 2 t
    EXPECT_NEAR(Number("vessel", {{"diameter", 1000}, {"thickness", 1}, {"pressure", 0.1}}, "Stress around"), 50.05, 0.01);
    EXPECT_NEAR(Number("vessel", {{"diameter", 1000}, {"thickness", 1}, {"pressure", 0.1}}, "Stress along"), 24.97, 0.02);
}

TEST(CalculatorTest, ShaftWithTorsionOnly) {
    const Values v{{"diameter", 20}, {"force", 0}, {"torque", 100}};
    EXPECT_NEAR(Number("shaft", v, "Torsion"), 16.0e5 / (std::numbers::pi * 8000.0), 1e-6);
    EXPECT_NEAR(Number("shaft", v, "Combined"), std::sqrt(3.0) * Number("shaft", v, "Torsion"), 1e-6);
}

TEST(CalculatorTest, BearingLife) {
    const Values v{{"dynamic", 14}, {"static", 6.95}, {"radial", 1000}, {"speed", 1500}};
    EXPECT_NEAR(Number("bearing", v, "Life"), 2744.0, 1e-6);
    EXPECT_NEAR(Number("bearing", v, "Life in hours"), 2744.0e6 / 90000.0, 1e-3);
    auto pushed = v;
    pushed["axial"] = 0.056 * 6950.0;
    EXPECT_NEAR(Number("bearing", pushed, "Load that"), 560.0 + 1.71 * 0.056 * 6950.0, 1e-6);
    pushed["axial"] = 100; // Below the limit, it does not count.
    EXPECT_NEAR(Number("bearing", pushed, "Load that"), 1000.0, 1e-9);
    pushed["kind"] = 1;
    EXPECT_FALSE(Problem("bearing", pushed).empty());
    // The rating that the wanted hours need gives just these hours.
    auto enough = v;
    enough["dynamic"] = Number("bearing", v, "Rating C");
    EXPECT_NEAR(Number("bearing", enough, "Life in hours"), 20000.0, 1e-6);
}

TEST(CalculatorTest, FitsAndPressFits) {
    const Values v{{"diameter", 20}, {"hole", 1}, {"shaft", 0}}; // H7/g6
    EXPECT_NEAR(Number("fit", v, "Smallest clearance"), 7.0, 1e-6);
    EXPECT_NEAR(Number("fit", v, "Largest clearance"), 41.0, 1e-6);
    EXPECT_EQ(Result("fit", v, "Kind").text, "Always loose");
    // One material: p = E z (D^2 - d^2) / (2 d D^2)
    const Values steel{{"diameter", 40}, {"outer", 80}, {"least", 0.04}, {"most", 0.04}, {"elasticity", 210000}, {"shaft_elasticity", 210000}};
    EXPECT_NEAR(Number("press_fit", steel, "Smallest pressure"), 78.75, 1e-6);
}

TEST(CalculatorTest, JointsHoldWhatTheTextbookSays) {
    // Shigley's example of a screw has square threads and 26.18 N m, so a trapezoidal one needs a little more.
    const Values screw{{"force", 6400}, {"diameter", 32}, {"pitch", 4}, {"starts", 2}, {"friction", 0.08}, {"collar", 40}, {"collar_friction", 0.08}};
    EXPECT_NEAR(Number("screw", screw, "Torque to raise"), 26.4, 0.2);
    EXPECT_NEAR(Number("screw", screw, "Stress") , 23.0, 10.0);
    // 2 x 100 mm of 4 mm welds
    const Values weld{{"across", 50000}, {"throat", 4}, {"length", 108}, {"count", 2}};
    EXPECT_NEAR(Number("weld", weld, "Combined"), std::numbers::sqrt2 * 50000.0 / 800.0, 1e-6);
    EXPECT_NEAR(Number("weld", weld, "Stress that is allowed"), 360.0, 1e-6);
    // An M10 8.8 with 75 % of its proof load
    const Values bolts{{"pull", 0}};
    EXPECT_NEAR(Number("bolts", bolts, "Preload"), 25.2, 0.3);
    EXPECT_EQ(Result("bolts", {{"pull", 1.0e6}}, "Clamping").verdict, Verdict::Bad);
    EXPECT_NEAR(Number("key", {{"diameter", 30}, {"torque", 100}, {"length", 48}}, "Force on"), 6666.667, 1e-2);
}

TEST(CalculatorTest, Drives) {
    const Values gears{{"module", 2}, {"teeth", 20}, {"teeth2", 40}, {"power", 1}, {"speed", 1000}};
    EXPECT_NEAR(Number("gears", gears, "Torque, first"), 9.5493, 1e-3);
    EXPECT_NEAR(Number("gears", gears, "Force on the teeth"), 477.46, 1e-2);
    EXPECT_NEAR(Number("gears", gears, "Center"), 60.0, 1e-9);
    const Values belt{{"kind", 0}, {"diameter", 100}, {"diameter2", 100}, {"mass", 0}, {"service", 1}, {"friction", 0.3}};
    EXPECT_NEAR(Number("belt", belt, "Tension, tight") / Number("belt", belt, "Tension, slack"), std::exp(0.3 * std::numbers::pi), 1e-9);
    EXPECT_NEAR(Number("belt", belt, "Length"), 800.0 + 100.0 * std::numbers::pi, 1e-9);
    EXPECT_NEAR(Number("chain", {{"teeth", 19}, {"speed", 300}}, "Pitch"), 12.7, 1e-9);
    EXPECT_NEAR(Number("chain", {{"teeth", 19}, {"speed", 300}}, "Breaking"), 17.8, 1e-9);
    EXPECT_NEAR(Number("clutch", {}, "Torque that"), 2.0 * 0.3 * 2000.0 * 70.0 / 1000.0, 1e-9);
}

TEST(CalculatorTest, SaysWhichValueIsWrong) {
    EXPECT_NE(Problem("beam", {{"length", 0}}).find("Length"), std::string::npos);
    EXPECT_NE(Problem("beam", {{"length", std::nan("")}}).find("Length"), std::string::npos);
    EXPECT_NE(Problem("fit", {{"hole", 99}}).find("Hole"), std::string::npos);
    EXPECT_NE(Problem("press_fit", {{"outer", 10}}).find("larger than the shaft"), std::string::npos);
    EXPECT_EQ(Problem("beam", {{"line", -5}}), ""); // Not in use for one force
}

} // namespace
