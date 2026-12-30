#include <gtest/gtest.h>

#include "spark3d/bim/content_catalog.hpp"
#include "spark3d/bim/mep_routing.hpp"
#include "spark3d/bim/scene_model.hpp"

using namespace spark3d::bim;

TEST(Phase13Tests, BuiltInFamilyCatalogHas18EntriesAndFlexesCleanly) {
    const auto all = BuiltInFamilyCatalog::AllFamilies();
    EXPECT_GE(all.size(), 50u);
    EXPECT_GE(BuiltInFamilyCatalog::ByCategory(IfcElementType::Door).size(), 3u);
    EXPECT_GE(BuiltInFamilyCatalog::ByCategory(IfcElementType::Window).size(), 3u);

    const auto ada = BuiltInFamilyCatalog::FindById("DOOR_ADA_915");
    ASSERT_TRUE(ada.has_value());
    const auto flexed = BimFamilyEditor::FlexParameters(*ada);
    ASSERT_TRUE(flexed.ok) << flexed.error;
    ASSERT_TRUE(flexed.value.contains("Area"));
    EXPECT_NEAR(flexed.value.at("Area"), 0.915 * 2.135, 1e-4);
}

TEST(Phase13Tests, MepRouterTeeAndReducerFittings) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto tee = MepRouter::AddTeeFitting(
        doc, "TEE_1", "LVL_1", IfcElementType::Duct, {4.0, 4.0, 2.8}, 0.35, 0.25);
    ASSERT_TRUE(tee.ok) << tee.error;
    const auto red = MepRouter::AddReducerFitting(
        doc, "RED_1", "LVL_1", IfcElementType::Duct, {5.5, 4.0, 2.8}, 0.35, 0.20, 0.45);
    ASSERT_TRUE(red.ok) << red.error;

    const auto teeEl = doc.FindElement("TEE_1");
    ASSERT_TRUE(teeEl.has_value());
    EXPECT_EQ(teeEl->properties.at("FittingKind"), "Tee");
    const auto redEl = doc.FindElement("RED_1");
    ASSERT_TRUE(redEl.has_value());
    EXPECT_EQ(redEl->properties.at("FittingKind"), "Reducer");
}
