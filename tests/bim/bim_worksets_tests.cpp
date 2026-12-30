#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/worksets.hpp"

#include <gtest/gtest.h>

namespace spark3d::bim {
namespace {

TEST(BimWorksetsTest, EnforcesCheckoutOwnershipAndRelinquish) {
    BimWorksetManager wm;
    EXPECT_EQ(wm.Worksets().size(), 4u);

    EXPECT_TRUE(wm.CheckoutWorkset("WS_STRUCT", "alice"));
    EXPECT_FALSE(wm.CheckoutWorkset("WS_STRUCT", "bob"));   // Locked by alice
    EXPECT_FALSE(wm.RelinquishWorkset("WS_STRUCT", "bob")); // Bob cannot relinquish alice's workset
    EXPECT_TRUE(wm.RelinquishWorkset("WS_STRUCT", "alice"));
    EXPECT_TRUE(wm.CheckoutWorkset("WS_STRUCT", "bob"));    // Now available
    wm.RelinquishAll("bob");
    EXPECT_TRUE(wm.CheckoutWorkset("WS_STRUCT", "alice"));

    EXPECT_TRUE(wm.SetWorksetVisible("WS_MEP", false));
    EXPECT_FALSE(wm.IsWorksetVisible("WS_MEP"));
}

TEST(BimWorksetsTest, SavesLoadsAndRemovesDesignOptions) {
    BimWorksetManager wm;
    const IfcDocument office = BimViewerSession::BuildDemoOfficeBuilding();
    const IfcDocument house = BimViewerSession::BuildGableHouseTemplate();

    wm.SaveDesignOption("Option A - Office", office);
    wm.SaveDesignOption("Option B - House", house);
    EXPECT_EQ(wm.DesignOptionNames().size(), 2u);
    EXPECT_EQ(wm.ActiveDesignOption(), "Option B - House");

    const auto loaded = wm.LoadDesignOption("Option A - Office");
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->Elements().size(), office.Elements().size());

    EXPECT_TRUE(wm.RemoveDesignOption("Option B - House"));
    EXPECT_FALSE(wm.LoadDesignOption("Option B - House").has_value());
}

} // namespace
} // namespace spark3d::bim
