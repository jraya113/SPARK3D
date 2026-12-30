#include <gtest/gtest.h>

#include "spark3d/bim/family_editor.hpp"

using namespace spark3d::bim;

TEST(Phase2Tests, FormulaEvaluatorHandlesPrecedenceParensMinMaxAndErrors) {
    std::map<std::string, double> p = {{"Width", 2.0}, {"Height", 3.0}};
    EXPECT_NEAR(BimFamilyEditor::EvaluateFormula("Width * 1.5 + 0.5", p).value, 3.5, 1e-6);
    EXPECT_NEAR(BimFamilyEditor::EvaluateFormula("(Width + Height) * 2", p).value, 10.0, 1e-6);
    EXPECT_NEAR(BimFamilyEditor::EvaluateFormula("min(Width, Height)", p).value, 2.0, 1e-6);
    EXPECT_NEAR(BimFamilyEditor::EvaluateFormula("max(Width, Height)", p).value, 3.0, 1e-6);
    EXPECT_FALSE(BimFamilyEditor::EvaluateFormula("Width / 0", p).ok);
    EXPECT_FALSE(BimFamilyEditor::EvaluateFormula("UnknownParam + 1", p).ok);
}

TEST(Phase2Tests, MultiLayerWallAssemblyComputesThicknessRValueMassAndCost) {
    const auto a = BimFamilyEditor::BuildDefaultExteriorWallAssembly();
    EXPECT_NEAR(a.TotalThicknessM(), 0.365, 1e-4);
    EXPECT_GT(a.TotalRValue(), 2.5);
    EXPECT_GT(a.MassKgPerM2(), 400.0);
    EXPECT_GT(a.CostPerM2(), 90.0);
}

TEST(Phase2Tests, SparkFamJsonRoundTripAndLiveFlex) {
    FamilyDefinition def;
    def.familyId = "FAM_WIN_PARAM";
    def.familyName = "Parametric Storefront Window";
    def.category = IfcElementType::Window;
    def.parameters = {{"Width", 2.4}};
    def.formulas = {{"Height", "Width * 0.75"}, {"Area", "Width * Height"}};
    def.assembly = BimFamilyEditor::BuildDefaultExteriorWallAssembly();

    const std::string j = BimFamilyEditor::SerializeFamilyJson(def);
    const auto parsed = BimFamilyEditor::ParseFamilyJson(j);
    ASSERT_TRUE(parsed.ok) << parsed.error;
    EXPECT_EQ(parsed.value.familyId, "FAM_WIN_PARAM");
    EXPECT_EQ(parsed.value.assembly.layers.size(), 4u);

    const auto flexed = BimFamilyEditor::FlexParameters(parsed.value);
    ASSERT_TRUE(flexed.ok) << flexed.error;
    EXPECT_NEAR(flexed.value.at("Height"), 1.8, 1e-6);
    EXPECT_NEAR(flexed.value.at("Area"), 4.32, 1e-6);
}
