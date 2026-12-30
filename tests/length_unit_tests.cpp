#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/parameter_notes.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <map>
#include <string>
#include <utility>

using namespace spark3d::document;

namespace {

/// "count" is the only name that is no length.
ValueKind KindOf(std::string_view name) { return name == "count" ? ValueKind::Number : ValueKind::Length; }

/// What a formula gives when width is 40, height is 30 and count is 4.
double Value(const std::string& formula) {
    DocumentSession session;
    EXPECT_TRUE(session.SetGlobalParameter("width", "40").ok);
    EXPECT_TRUE(session.SetGlobalParameter("height", "30").ok);
    EXPECT_TRUE(session.SetGlobalParameter("count", "4").ok);
    const auto result = session.SetGlobalParameter("typed", formula);
    EXPECT_TRUE(result.ok) << formula << ": " << result.error;
    for (const auto& p : session.ListGlobalParameters()) {
        if (p.name == "typed") {
            return p.value;
        }
    }
    return std::numeric_limits<double>::quiet_NaN();
}

/// The length in millimeters, or not a number.
double Typed(const std::string& text, LengthUnit unit) {
    const auto parsed = ParseLength(text, unit, KindOf);
    return parsed ? Value(parsed->formula) : std::numeric_limits<double>::quiet_NaN();
}

} // namespace

TEST(LengthUnitTest, NumbersWithoutAUnitAreInTheUnitOfTheDocument) {
    EXPECT_NEAR(Typed("2", LengthUnit::Millimeter), 2.0, 1e-9);
    EXPECT_NEAR(Typed("2", LengthUnit::Inch), 50.8, 1e-9);
    EXPECT_NEAR(Typed("1/2", LengthUnit::Inch), 12.7, 1e-9);
    EXPECT_NEAR(Typed("1 1/2", LengthUnit::Inch), 38.1, 1e-9);
    EXPECT_NEAR(Typed("-3/8", LengthUnit::Inch), -9.525, 1e-9);
    EXPECT_NEAR(Typed("(1 + 2) * 2", LengthUnit::Inch), 152.4, 1e-9);
}

TEST(LengthUnitTest, AnyUnitCanBeTyped) {
    for (const auto unit : {LengthUnit::Millimeter, LengthUnit::Inch}) {
        EXPECT_NEAR(Typed("10 mm", unit), 10.0, 1e-9);
        EXPECT_NEAR(Typed("10mm", unit), 10.0, 1e-9);
        EXPECT_NEAR(Typed("3 cm", unit), 30.0, 1e-9);
        EXPECT_NEAR(Typed("1/2 in", unit), 12.7, 1e-9);
        EXPECT_NEAR(Typed("1 1/2\"", unit), 38.1, 1e-9);
        EXPECT_NEAR(Typed("2 ft", unit), 609.6, 1e-9);
        EXPECT_NEAR(Typed("1 in + 5 mm", unit), 30.4, 1e-9);
        EXPECT_NEAR(Typed("2 ft + 1/2 in", unit), 622.3, 1e-9);
    }
}

TEST(LengthUnitTest, FormulasWithParametersStayInMillimeters) {
    for (const auto unit : {LengthUnit::Millimeter, LengthUnit::Inch}) {
        EXPECT_NEAR(Typed("width / 2", unit), 20.0, 1e-9);
        EXPECT_NEAR(Typed("width + 1/4 in", unit), 46.35, 1e-9);
        EXPECT_NEAR(Typed("width + 3 mm", unit), 43.0, 1e-9);
        EXPECT_TRUE(ParseLength("width / 2", unit)->isLinked);
        EXPECT_FALSE(ParseLength("sqrt(4)", unit)->isLinked);
    }
}

TEST(LengthUnitTest, NumbersInAFormulaAreInTheUnitOfTheDocumentWhereALengthHasToBe) {
    const struct {
        const char* text;
        double value;
    } cases[] = {
        {"width + 1", 65.4},
        {"width - 1/2", 27.3},
        {"width / 2 + 1", 45.4},
        {"(width + 1) * 2", 130.8},
        {"2 * (width - 2 * 1)", -21.6},
        {"max(width, 2)", 50.8},
        {"sqrt(width ^ 2 + 1)", std::sqrt(1600.0 + 25.4 * 25.4)},
        {"width * height / (height + 1)", 1200.0 / 55.4},
        {"count * 0.5", 50.8},
        {"(count - 1) * 0.5", 38.1},
        {"(count - 1) * width", 120.0},
        {"width / height", 40.0 / 30.0 * 25.4},
        {"width * sin(pi / 2) + 1", 65.4},
        {"width + 1 mm", 41.0},
        {"width + 1 in + 1", 90.8},
        {"-width + 2", 10.8},
    };
    for (const auto& each : cases) {
        EXPECT_NEAR(Typed(each.text, LengthUnit::Inch), each.value, 1e-9) << each.text;
    }
    EXPECT_NEAR(Typed("width + 1", LengthUnit::Millimeter), 41.0, 1e-9);
    EXPECT_NEAR(Typed("(count - 1) * 0.5", LengthUnit::Millimeter), 1.5, 1e-9);
    // Something it does not know, such as a comparison, stays as it was typed.
    EXPECT_EQ(ParseLength("if(width > 2, 3, 4)", LengthUnit::Inch)->formula, "if(width > 2, 3, 4)");
}

TEST(LengthUnitTest, AFormulaIsShownInTheUnitAndMeansTheSame) {
    const auto shown = [](const char* formula, LengthUnit unit) { return ShownFormula(formula, unit, KindOf).value_or("a number"); };
    EXPECT_EQ(shown("width + 25.4", LengthUnit::Inch), "width + 1 in");
    EXPECT_EQ(shown("width + 5", LengthUnit::Inch), "width + 5 mm");
    EXPECT_EQ(shown("width / 2", LengthUnit::Inch), "width / 2");
    EXPECT_EQ(shown("width", LengthUnit::Inch), "width");
    EXPECT_EQ(shown("25.4", LengthUnit::Inch), "a number");
    EXPECT_EQ(shown("width + 5", LengthUnit::Millimeter), "width + 5");
    EXPECT_EQ(shown("count * 10", LengthUnit::Inch), "(count * 10) mm");
    for (const auto unit : {LengthUnit::Millimeter, LengthUnit::Inch}) {
        const auto typed = ParseLength("width + 1/8 in", unit, KindOf);
        EXPECT_EQ(shown(typed->formula.c_str(), unit), "width + 1/8 in");
    }
    for (const char* formula : {"width + 5", "width - 25.4 * 2", "(width + 3) * 2", "width / 2 + (1/8*25.4)", "count * 10", "(count - 1) * 10", "((count - 1)*25.4)",
                                "sqrt(width^2 + height^2) - 1/3", "min(width, 5, height)", "width / height", "sqrt(width * height + 100)", "-(width + 1)", "width + 1e-3",
                                "if(width > 2, 3, 4)", "width - (5 + 2) * 25.4",
                                "sqrt(height * 2 / max(100, width))", "sqrt(height * 2 / max(25.4, width)) * 25.4", "(width + 5) / (height - 1/8)", "count * min(width + 3, 100) / width",
                                "sqrt((width + 5) * count / height) + 7", "max(sqrt(width / (height + 1)), 3)", "sqrt(width * height + width / (height + 10))"}) {
        std::string stored = formula;
        for (int round = 0; round < 3; ++round) { // Opening a panel and closing it must never change anything.
            const auto unit = round == 1 ? LengthUnit::Millimeter : LengthUnit::Inch;
            const auto text = ShownFormula(stored, unit, KindOf);
            ASSERT_TRUE(text) << formula;
            const auto next = ParseLength(*text, unit, KindOf);
            ASSERT_TRUE(next) << *text;
            EXPECT_NEAR(Value(next->formula), Value(formula), 1e-9) << formula << " shown as " << *text;
            EXPECT_EQ(ShownFormula(next->formula, unit, KindOf), text) << formula;
            stored = next->formula;
        }
    }
}

TEST(LengthUnitTest, SizesTellWhatAParameterIs) {
    DocumentSession session;
    for (const auto& [name, formula] : {std::pair{"width", "40"}, {"half", "width / 2"}, {"copies", "4"}, {"slope", "30"}, {"rest", "1"}, {"marked", "2"}}) {
        ASSERT_TRUE(session.SetGlobalParameter(name, formula).ok) << name;
    }
    FeatureNode box;
    box.type = FeatureType::Box;
    box.parameters = {{param::kDx, 20.0}, {param::kDy, 10.0}, {param::kDz, 5.0}};
    box.formulas = {{param::kDx, "half"}, {param::kDy, "copies * 2.5"}};
    const auto added = session.AddFeature(box);
    ASSERT_TRUE(added.ok) << added.error;
    FeatureNode ring;
    ring.type = FeatureType::PatternCircular;
    ring.targetBodyId = session.ListBodies().front().id;
    ring.parameters = {{param::kCount, 4.0}, {param::kAngleDeg, 30.0}};
    ring.formulas = {{param::kCount, "copies"}, {param::kAngleDeg, "slope"}};
    const auto turned = session.AddFeature(ring);
    ASSERT_TRUE(turned.ok) << turned.error;
    ASSERT_TRUE(StoreParameterNotes(session, {{"marked", {.kind = ValueKind::Number}}}).ok);
    EXPECT_EQ(KindsOfParameters(session), (std::map<std::string, ValueKind>{{"copies", ValueKind::Number},
                                                                            {"half", ValueKind::Length},
                                                                            {"marked", ValueKind::Number},
                                                                            {"rest", ValueKind::Length},
                                                                            {"slope", ValueKind::Angle},
                                                                            {"width", ValueKind::Length}}));
}

TEST(LengthUnitTest, EndlessFormulasAreLeftAlone) {
    // As in a damaged file. Nothing may run out of memory for calls.
    std::string powers = "width";
    std::string signs = "width";
    for (int i = 0; i < 200'000; ++i) {
        powers += "^2";
        signs += "^-2";
    }
    const std::string brackets = std::string(200'000, '(') + "width" + std::string(200'000, ')');
    for (const auto& formula : {powers, signs, brackets}) {
        EXPECT_EQ(ShownFormula(formula, LengthUnit::Inch, KindOf), formula);
        const auto typed = ParseLength(formula, LengthUnit::Inch, KindOf);
        ASSERT_TRUE(typed);
        EXPECT_EQ(typed->formula, formula);
    }
}

TEST(LengthUnitTest, UnitsTellWhichParametersAreCounts) {
    const auto kinds = [](const char* formula, const std::map<std::string, std::string>& parameters) {
        DocumentSession session;
        for (const auto& [name, expression] : parameters) {
            EXPECT_TRUE(session.SetGlobalParameter(name, expression).ok) << name;
        }
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{param::kDx, 20.0}, {param::kDy, 10.0}, {param::kDz, 5.0}};
        box.formulas = {{param::kDx, formula}};
        const auto added = session.AddFeature(box);
        EXPECT_TRUE(added.ok) << added.error;
        std::string counts;
        for (const auto& [name, kind] : KindsOfParameters(session)) {
            counts += kind == ValueKind::Number ? name + " " : "";
        }
        return counts;
    };
    EXPECT_EQ(kinds("width / count", {{"width", "40"}, {"count", "4"}}), "count ");
    EXPECT_EQ(kinds("Width / Count + 5", {{"width", "40"}, {"count", "4"}}), "count ");
    EXPECT_EQ(kinds("width / count", {{"width", "40"}, {"copies", "2"}, {"count", "copies * 2"}}), "copies count ") << "goes on to what the count is made of";
    EXPECT_EQ(kinds("width / windows", {{"pitch", "10"}, {"width", "40"}, {"windows", "width / pitch"}}), "windows ");
    EXPECT_EQ(kinds("width * sqrt(count)", {{"width", "40"}, {"count", "4"}}), "count ");
    EXPECT_EQ(kinds("width + gap", {{"width", "40"}, {"gap", "4"}}), "");
    EXPECT_EQ(kinds("width * 2 + 5", {{"width", "40"}}), "");
    EXPECT_EQ(kinds("first * second", {{"first", "4"}, {"second", "4"}}), "") << "it could be either";
    EXPECT_EQ(kinds("width * height / depth", {{"width", "4"}, {"height", "4"}, {"depth", "4"}}), "");
}

TEST(LengthUnitTest, SixtyFourthsAreShownExactly) {
    EXPECT_EQ(DecimalsFor(25.4 / 64.0, LengthUnit::Inch), 6);
    EXPECT_EQ(DecimalsFor(10.0, LengthUnit::Inch), 4);
    EXPECT_EQ(DecimalsFor(10.0, LengthUnit::Millimeter), 3);
}

TEST(LengthUnitTest, TheDocumentKeepsItsUnit) {
    DocumentSession session;
    EXPECT_EQ(UnitOf(session), LengthUnit::Millimeter);
    const auto before = session.ContentId();
    ASSERT_TRUE(SetUnit(session, LengthUnit::Inch).ok);
    EXPECT_NE(session.ContentId(), before);

    DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(session.ExportState()).ok);
    EXPECT_EQ(UnitOf(opened), LengthUnit::Inch);

    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(UnitOf(session), LengthUnit::Millimeter);
}
