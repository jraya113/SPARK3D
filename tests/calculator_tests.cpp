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
    // The published example of a 6309 with 10 kN at 3000 rpm: 169 million turns, or 940 hours
    const Values example{{"dynamic", 55.3}, {"static", 31.5}, {"radial", 10000}, {"speed", 3000}};
    EXPECT_NEAR(Number("bearing", example, "Life"), 169.0, 0.5);
    EXPECT_NEAR(Number("bearing", example, "Life in hours"), 940.0, 2.0);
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

TEST(CalculatorTest, GearTeethAgreeWithTheTableOfLewisAndTheFormulaOfHertz) {
    Values gears{{"module", 2}, {"width", 20}, {"power", 1}, {"speed", 1000}, {"service", 1}, {"quality", 0}};
    // The form factors for full teeth of 20 degrees. The formula is a little below the smaller ones.
    for (const auto& [teeth, factor] : std::vector<std::pair<double, double>>{{16, 0.296}, {20, 0.322}, {50, 0.409}, {100, 0.447}}) {
        gears["teeth"] = gears["teeth2"] = teeth;
        const double force = 1.0e6 / (std::numbers::pi * 1000.0 / 30.0 * teeth); // 1 kW at a radius in mm that is the number of teeth
        const double velocity = std::numbers::pi * 2.0 * teeth * 1000.0 / 60000.0;
        const double load = force * (6.1 + velocity) / 6.1;
        EXPECT_NEAR(Number("gears", gears, "Bending stress, first"), 0.5 * load / (20.0 * factor), 0.06 * 0.5 * load / (20.0 * factor)) << teeth;
        // Two cylinders with the radii that the flanks have at the pitch point
        const double angle = std::numbers::pi / 9.0;
        const double radius = teeth * std::sin(angle);
        const double stiffness = 206000.0 / (2.0 * (1.0 - 0.3 * 0.3));
        const double pressure = std::sqrt(load / std::cos(angle) / 20.0 * (2.0 / radius) * stiffness / std::numbers::pi);
        EXPECT_NEAR(Number("gears", gears, "Contact stress"), pressure, 0.002 * pressure) << teeth;
    }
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

namespace {

/// The tracked drone of the operator test: 453 g, wheels of 38.2 mm, and two gear motors with 84.7 N mm at 6 V.
Values TrackedDrone() {
    return {{"drive", 2}, {"mass", 0.453}, {"diameter", 38.2}, {"slope", 20}, {"acceleration", 0}, {"ground", 4}, {"rolling", 0.15}, {"length", 120}, {"track", 110},
            {"motors", 2}, {"rated", 6}, {"stall_torque", 84.7}, {"free_speed", 150}, {"stall_current", 0.8}, {"free_current", 0}, {"efficiency", 100},
            {"battery", 7.4}, {"capacity", 800}, {"setting", 80}, {"usable", 80}, {"others", 1}};
}

} // namespace

TEST(CalculatorTest, VehicleAgreesWithTheHandCalculationOfTheTrackedDrone) {
    const auto v = TrackedDrone();
    EXPECT_NEAR(Number("vehicle", v, "Torque of each motor, uphill"), 20.5, 0.05);
    EXPECT_NEAR(Number("vehicle", v, "Torque that each"), 83.6, 0.05);
    EXPECT_NEAR(Number("vehicle", v, "Safety of the torque, starting"), 4.1, 0.05);
    EXPECT_NEAR(Number("vehicle", v, "Speed, uphill"), 0.75 * 0.3048, 0.01) << "0.75 ft/s";
    EXPECT_NEAR(Number("vehicle", v, "Speed, level"), 0.9 * 0.3048, 0.03) << "1 ft/s without the rolling resistance";
    // 4.4 N across 120 mm, with tracks 110 mm apart
    const double weight = 0.453 * 9.81;
    EXPECT_NEAR(Number("vehicle", v, "Torque of each motor, turning"), 19.1 * weight * (0.075 + 0.65 * 120 / 440), 1e-6);
}

TEST(CalculatorTest, VehicleKeepsItsEnergyAndItsLimits) {
    auto v = TrackedDrone();
    // A quarter of the largest torque takes a quarter of the largest current.
    const double torque = Number("vehicle", v, "Torque of each motor, uphill");
    const double stall = Number("vehicle", v, "Torque that each");
    const double current = Number("vehicle", v, "Current of each motor, uphill");
    EXPECT_NEAR(current, 0.8 * 5.92 / 6.0 * torque / stall, 1e-9);
    EXPECT_NEAR(Number("vehicle", v, "Running time, uphill"), 60.0 * 7.4 * 0.8 * 0.8 / (2 * 5.92 * current + 1.0), 1e-6);
    EXPECT_NEAR(Number("vehicle", v, "Distance, uphill"), Number("vehicle", v, "Speed, uphill") * Number("vehicle", v, "Running time, uphill") * 0.06, 1e-9);
    // On the steepest slope, the safety is just the wanted one.
    v["mass"] = 0.8;
    v["slope"] = Number("vehicle", v, "Steepest slope for the motors");
    EXPECT_NEAR(Number("vehicle", v, "Safety of the torque, starting"), 2.0, 1e-6);
    v["grip"] = 0.5;
    v["slope"] = Number("vehicle", v, "Steepest slope for the grip");
    EXPECT_NEAR(Number("vehicle", v, "Safety of the grip"), 1.0, 1e-6);
    // Gears trade speed for torque.
    auto slow = TrackedDrone();
    slow["gears"] = 3;
    EXPECT_NEAR(Number("vehicle", slow, "Safety of the torque, starting"), 3.0 * Number("vehicle", TrackedDrone(), "Safety of the torque, starting"), 1e-6);
    EXPECT_LT(Number("vehicle", slow, "Speed, level"), 0.4 * Number("vehicle", TrackedDrone(), "Speed, level"));
}

TEST(CalculatorTest, VehicleSaysWhatDoesNotWork) {
    auto heavy = TrackedDrone();
    heavy["mass"] = 20;
    EXPECT_EQ(Result("vehicle", heavy, "Speed, uphill").text, "Does not move");
    EXPECT_EQ(Result("vehicle", heavy, "Safety of the torque, starting").verdict, Verdict::Bad);
    auto odd = TrackedDrone();
    odd["motors"] = 3;
    EXPECT_NE(Problem("vehicle", odd).find("even number"), std::string::npos);
    odd["drive"] = 0;
    EXPECT_EQ(Problem("vehicle", odd), "") << "steered wheels can have one motor or three";
    auto weak = TrackedDrone();
    weak["free_current"] = 0.5;
    weak["setting"] = 20;
    EXPECT_NE(Problem("vehicle", weak).find("voltage"), std::string::npos);
    weak["free_current"] = 1;
    EXPECT_NE(Problem("vehicle", weak).find("without a load"), std::string::npos);
}

TEST(CalculatorTest, SaysWhichValueIsWrong) {
    EXPECT_NE(Problem("beam", {{"length", 0}}).find("Length"), std::string::npos);
    EXPECT_NE(Problem("beam", {{"length", std::nan("")}}).find("Length"), std::string::npos);
    EXPECT_NE(Problem("fit", {{"hole", 99}}).find("Hole"), std::string::npos);
    EXPECT_NE(Problem("press_fit", {{"outer", 10}}).find("larger than the shaft"), std::string::npos);
    EXPECT_EQ(Problem("beam", {{"line", -5}}), ""); // Not in use for one force
}

} // namespace
