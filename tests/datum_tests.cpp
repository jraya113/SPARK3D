#include "spark3d/document/datums.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

using namespace spark3d::document;

Datum Find(const DocumentSession& session, const std::string& id) {
    const auto all = ListDatums(session);
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& datum) { return datum.id == id; });
    EXPECT_NE(found, all.end()) << id;
    return found == all.end() ? Datum{} : *found;
}

TEST(OriginDatumTest, TheOriginHasThreePlanesThreeAxesAndAPoint) {
    const DocumentSession session;
    ASSERT_EQ(ListDatums(session).size(), 7u);
    EXPECT_EQ(Find(session, "origin/yz").place.normal.x, 1.0);
    EXPECT_EQ(Find(session, "origin/xz").place.normal.y, 1.0);
    EXPECT_EQ(Find(session, "origin/xy").place.normal.z, 1.0);
    EXPECT_EQ(Find(session, "origin/x").place.normal.x, 1.0);
    EXPECT_EQ(Find(session, "origin/z").kind, DatumKind::Axis);
    EXPECT_TRUE(Find(session, "origin/x").shown);
    EXPECT_TRUE(Find(session, "origin/center").shown);
    EXPECT_FALSE(Find(session, "origin/xz").shown);
}

TEST(OriginDatumTest, EachOneIsShownAndHiddenOnItsOwn) {
    DocumentSession session;
    ASSERT_TRUE(ShowDatums(session, {"origin/xz"}, true).ok);
    ASSERT_TRUE(ShowDatums(session, {"origin/y", "origin/center"}, false).ok);
    EXPECT_TRUE(IsDatumShown(session, "origin/xz"));
    EXPECT_FALSE(IsDatumShown(session, "origin/xy"));
    EXPECT_TRUE(IsDatumShown(session, "origin/x"));
    EXPECT_FALSE(IsDatumShown(session, "origin/y"));
    EXPECT_FALSE(IsDatumShown(session, "origin/center"));
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(IsDatumShown(session, "origin/y"));
    EXPECT_TRUE(IsDatumShown(session, "origin/center"));
    ASSERT_TRUE(ShowDatums(session, {"origin/xz"}, false).ok);
    EXPECT_TRUE(session.Record(kDatumsRecord).empty()); // As in a new document
}

TEST(OriginDatumTest, AWorkPlaneIsListedWhereItLies) {
    DocumentSession session;
    FeatureNode plane;
    plane.type = FeatureType::WorkPlane;
    plane.name = "Work Plane1";
    plane.parameters = {{param::kPlane, 1.0}, {param::kOffset, 12.0}};
    ASSERT_TRUE(session.AddFeature(plane).ok);
    const std::string id = session.ListFeatures().back().id;
    const Datum found = Find(session, id);
    EXPECT_EQ(found.kind, DatumKind::Plane);
    EXPECT_NEAR(found.place.origin.y, 12.0, 1.0e-9);
    EXPECT_TRUE(found.shown);

    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    ASSERT_TRUE(PlaceOnDatum(sketch, session, id));
    EXPECT_NEAR(session.PlaneForSketch(sketch).value.origin.y, 12.0, 1.0e-9);
    EXPECT_FALSE(PlaceOnDatum(sketch, session, "origin/x"));
}

TEST(OriginDatumTest, OriginPlanesKeepTheirNumber) {
    for (int i = 0; i < 3; ++i) {
        FeatureNode sketch;
        ASSERT_TRUE(PlaceOnDatum(sketch, DocumentSession(), OriginPlaneId(i)));
        EXPECT_EQ(sketch.parameters[param::kPlane], i);
        EXPECT_EQ(OriginPlaneOf(OriginPlaneId(i)), i);
    }
    EXPECT_EQ(OriginPlaneOf("origin/x"), -1);
    EXPECT_TRUE(OriginPlaneId(3).empty());
}

} // namespace
