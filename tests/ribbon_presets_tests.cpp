#include "spark3d/ui/shell/ribbon_presets.hpp"

#include <gtest/gtest.h>

using namespace spark3d::ui::shell;

TEST(RibbonPresetsTest, GeneralAndExpertShowEverything) {
    for (const auto& place : NamedPlaces()) {
        EXPECT_TRUE(ShowsPlace(Trade::General, Level::Expert, place)) << place;
    }
    EXPECT_EQ(TradeFrom("from a later version"), Trade::General);
    EXPECT_EQ(LevelFrom(""), Level::Expert);
}

TEST(RibbonPresetsTest, KeptNamesComeBack) {
    for (std::size_t i = 0; i < Trades().size(); ++i) {
        EXPECT_EQ(TradeFrom(Trades()[i].id), static_cast<Trade>(i));
    }
    for (std::size_t i = 0; i < Levels().size(); ++i) {
        EXPECT_EQ(LevelFrom(Levels()[i].id), static_cast<Level>(i));
    }
    EXPECT_STREQ(Trades()[static_cast<std::size_t>(Trade::Printing)].label, "3D Printing");
    EXPECT_STREQ(Levels()[static_cast<std::size_t>(Level::Simple)].label, "Simple");
}

TEST(RibbonPresetsTest, ATradeLeavesOutWholeTabsAndPanels) {
    EXPECT_FALSE(ShowsPlace(Trade::Printing, Level::Expert, "Sheet Metal"));
    EXPECT_FALSE(ShowsPlace(Trade::Printing, Level::Expert, "Sheet Metal/Create/sheetFaceButton"));
    EXPECT_FALSE(ShowsPlace(Trade::Mechanical, Level::Expert, "3D Model/Freeform"));
    EXPECT_FALSE(ShowsPlace(Trade::Mechanical, Level::Expert, "3D Model/Freeform/formButton"));
    EXPECT_TRUE(ShowsPlace(Trade::Mechanical, Level::Expert, "3D Model/Create"));
    EXPECT_TRUE(ShowsPlace(Trade::Mechanical, Level::Expert, "3D Model"));
}

TEST(RibbonPresetsTest, EveryLevelShowsWhatTheOneBeforeItShows) {
    for (std::size_t trade = 0; trade < Trades().size(); ++trade) {
        for (const auto& place : NamedPlaces()) {
            const auto t = static_cast<Trade>(trade);
            if (ShowsPlace(t, Level::Simple, place)) {
                EXPECT_TRUE(ShowsPlace(t, Level::Advanced, place)) << place;
            }
            if (ShowsPlace(t, Level::Advanced, place)) {
                EXPECT_TRUE(ShowsPlace(t, Level::Expert, place)) << place;
            }
        }
    }
}

TEST(RibbonPresetsTest, SimpleKeepsTheWayToAModel) {
    for (std::size_t trade = 0; trade < Trades().size(); ++trade) {
        const auto t = static_cast<Trade>(trade);
        for (const char* place : {"3D Model", "3D Model/Create/extrudeButton", "Sketch/Create/lineButton", "Sketch/Exit", "Assemble/Component/placeButton",
                                  "View", "View/Options", "Tools", "Spark Vault"}) {
            EXPECT_TRUE(ShowsPlace(t, Level::Simple, place)) << place;
        }
        EXPECT_TRUE(ShowsPlace(t, Level::Simple, FirstPartTab(t)));
        EXPECT_FALSE(ShowsPlace(t, Level::Simple, "3D Model/Create/loftButton"));
    }
    // The tab that the trade is about is there, but not for the others.
    EXPECT_TRUE(ShowsPlace(Trade::SheetMetal, Level::Simple, "Sheet Metal/Modify/sheetRipButton"));
    EXPECT_FALSE(ShowsPlace(Trade::General, Level::Simple, "Sheet Metal"));
    EXPECT_TRUE(ShowsPlace(Trade::Printing, Level::Simple, "3D Model/3D Printing/teardropButton"));
    EXPECT_FALSE(ShowsPlace(Trade::General, Level::Simple, "3D Model/3D Printing"));
    EXPECT_FALSE(ShowsPlace(Trade::Mechanical, Level::Expert, "3D Model/3D Printing"));
}

TEST(RibbonPresetsTest, BuildingBeginsWithItsTab) {
    EXPECT_EQ(TradeFrom("building"), Trade::Building);
    EXPECT_EQ(FirstPartTab(Trade::Building), "Building");
    for (const char* place : {"Building", "Render", "Drawing", "Spark Vault"}) {
        EXPECT_TRUE(ShowsPlace(Trade::Building, Level::Expert, place)) << place;
    }
    EXPECT_FALSE(ShowsPlace(Trade::Building, Level::Expert, "Sheet Metal"));
}
