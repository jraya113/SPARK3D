#include "spark3d/document/document_session.hpp"
#include "spark3d/document/length_unit.hpp"

#include <gtest/gtest.h>

#include <limits>
#include <string>

using namespace spark3d::document;

namespace {

/// The length in millimeters, or not a number.
double Typed(const std::string& text, LengthUnit unit) {
    const auto parsed = ParseLength(text, unit);
    if (!parsed) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    DocumentSession session;
    EXPECT_TRUE(session.SetGlobalParameter("width", "40").ok);
    const auto result = session.SetGlobalParameter("typed", parsed->formula);
    EXPECT_TRUE(result.ok) << text << " as " << parsed->formula << ": " << result.error;
    for (const auto& p : session.ListGlobalParameters()) {
        if (p.name == "typed") {
            return p.value;
        }
    }
    return std::numeric_limits<double>::quiet_NaN();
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
