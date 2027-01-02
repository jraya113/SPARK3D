#include "building_menu.hpp"
#include "context_actions.hpp"
#include "feature_labels.hpp"

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/icons/icon_library.hpp"

#include <gtest/gtest.h>

#include <QStringList>

#include <algorithm>
#include <string>
#include <vector>

using namespace spark3d;
using namespace spark3d::ui::tablet;
using document::FeatureType;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

/// Every kind of feature, from the first to the last
std::vector<FeatureType> AllTypes() {
    std::vector<FeatureType> out;
    for (int i = 0; i <= static_cast<int>(FeatureType::Weld); ++i) {
        out.push_back(static_cast<FeatureType>(i));
    }
    return out;
}

class ContextActionsTest : public ::testing::Test {
protected:
    void SetUp() override {
        for (const auto type : {FeatureType::Box, FeatureType::Cylinder}) {
            document::FeatureNode feature;
            feature.type = type;
            const auto added = session_.AddFeature(feature);
            ASSERT_TRUE(added.ok) << added.error;
        }
        bodies_ = session_.ListBodies();
        ASSERT_EQ(bodies_.size(), 2u);
    }

    void PickBody(std::size_t body) {
        SelectionInfo item;
        item.kind = SelectionKind::Body;
        item.bodyId = bodies_[body].id;
        items_.push_back(item);
    }

    void PickFace(std::size_t body, kernel::FaceSurfaceType type) {
        const auto faces = session_.ListFaces(bodies_[body].id);
        const auto face = std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return f.info.surfaceType == type; });
        ASSERT_NE(face, faces.end());
        SelectionInfo item;
        item.kind = SelectionKind::Face;
        item.bodyId = bodies_[body].id;
        item.subId = face->id;
        items_.push_back(item);
    }

    [[nodiscard]] QStringList Ids(const QVariantList& entries) const {
        QStringList out;
        for (const auto& entry : entries) {
            out << entry.toMap().value("id").toString();
        }
        return out;
    }

    [[nodiscard]] QVariantList Entries(bool hasHost, bool viewOnly = false, EditKind active = EditKind::None) const {
        return ContextActions({session_, items_, sketch_, datum_, active, viewOnly, hasHost});
    }
    [[nodiscard]] QStringList Offered(bool hasHost, bool viewOnly = false) const { return Ids(Entries(hasHost, viewOnly)); }

    document::DocumentSession session_;
    std::vector<document::BodySummary> bodies_;
    std::vector<SelectionInfo> items_;
    std::string sketch_;
    std::string datum_;
};

} // namespace

TEST(FeatureLabelsTest, EveryStepHasAnIconThatExists) {
    for (const auto type : AllTypes()) {
        document::FeatureNode feature;
        feature.type = type;
        EXPECT_FALSE(ui::icons::FindIcon(QLatin1String(IconOf(feature))).isEmpty()) << static_cast<int>(type) << ' ' << IconOf(feature);
    }
}

TEST(FeatureLabelsTest, IconsFollowTheKindOfTheStep) {
    document::FeatureNode feature;
    feature.type = FeatureType::Boolean;
    feature.booleanOp = kernel::BooleanOp::Cut;
    EXPECT_STREQ(IconOf(feature), "subtract");
    feature.booleanOp = kernel::BooleanOp::Common;
    EXPECT_STREQ(IconOf(feature), "intersect");
    feature.type = FeatureType::RevolveSketch;
    EXPECT_STREQ(IconOf(feature), "revolve");
}

TEST(FeatureLabelsTest, SettingsHaveReadableNames) {
    namespace param = document::param;
    EXPECT_EQ(LabelOf("headDiameter"), "Head diameter");
    EXPECT_EQ(LabelOf(param::kDx), "Length X");
    EXPECT_EQ(LabelOf(param::kTapped), "Tapped");
    EXPECT_TRUE(Switches().contains(param::kTapped));
    EXPECT_FALSE(Switches().contains(param::kDx));
    EXPECT_TRUE(IsChoice(param::kKind));
    EXPECT_FALSE(IsChoice(param::kDx));
    EXPECT_EQ(NameOf(FeatureType::PushPullFace), "Extrude");
    EXPECT_EQ(NameOf(FeatureType::Box), "Step");
}

TEST_F(ContextActionsTest, NothingSelectedOffersNothing) {
    EXPECT_TRUE(Offered(true).isEmpty());
}

TEST_F(ContextActionsTest, AFlatFaceOffersWhatFitsIt) {
    ASSERT_NO_FATAL_FAILURE(PickFace(0, kernel::FaceSurfaceType::Plane));
    EXPECT_EQ(Offered(true), (QStringList{"edit.offset", "edit.extrude", "edit.tilt_face", "edit.shell", "draftButton", "sketch.on_face",
                                          "holeButton", "tablet.delete_face", "tablet.look_at"}));
    // Without the desktop, its commands are not there.
    EXPECT_EQ(Offered(false), (QStringList{"edit.offset", "edit.extrude", "edit.tilt_face", "edit.shell", "tablet.delete_face", "tablet.look_at"}));
}

TEST_F(ContextActionsTest, ARoundFaceCanGetAThreadAndASketch) {
    ASSERT_NO_FATAL_FAILURE(PickFace(1, kernel::FaceSurfaceType::Cylinder));
    EXPECT_EQ(Offered(true), (QStringList{"edit.offset", "threadButton", "sketch.on_face", "holeButton", "tablet.delete_face"}));
    EXPECT_TRUE(CanOffset(session_, items_));
}

TEST_F(ContextActionsTest, SeveralBodiesCanBeJoined) {
    PickBody(0);
    EXPECT_TRUE(Offered(true).contains("splitBodyButton"));
    EXPECT_FALSE(Offered(true).contains("tablet.union"));
    PickBody(1);
    EXPECT_EQ(Offered(false), (QStringList{"edit.move_body", "edit.scale_body", "tablet.union", "tablet.subtract", "tablet.intersect", "tablet.isolate",
                                           "tablet.hide"}));
    EXPECT_FALSE(Offered(true).contains("splitBodyButton"));
}

TEST_F(ContextActionsTest, AViewerOnlyHidesAndIsolates) {
    PickBody(0);
    EXPECT_EQ(Offered(true, true), (QStringList{"tablet.isolate", "tablet.hide"}));
    items_.clear();
    ASSERT_NO_FATAL_FAILURE(PickFace(0, kernel::FaceSurfaceType::Plane));
    EXPECT_TRUE(Offered(true, true).isEmpty());
}

TEST_F(ContextActionsTest, ASketchComesBeforeTheSelection) {
    PickBody(0);
    sketch_ = "sketch_1";
    EXPECT_EQ(Offered(true), (QStringList{"edit.extrude_sketch", "revolveButton", "tablet.edit_sketch"}));
}

TEST_F(ContextActionsTest, TheRunningEditIsMarked) {
    PickBody(0);
    const auto entries = Entries(false, false, EditKind::ScaleBody);
    ASSERT_GE(entries.size(), 2);
    EXPECT_FALSE(entries[0].toMap().value("active").toBool());
    EXPECT_TRUE(entries[1].toMap().value("active").toBool());
}

TEST(EditOfTest, OnlyCommandsOfEditsStartOne) {
    EXPECT_EQ(EditOf("edit.fillet"), EditKind::Fillet);
    EXPECT_EQ(EditOf("edit.extrude_sketch"), EditKind::ExtrudeSketch);
    EXPECT_EQ(EditOf("tablet.hide"), EditKind::None);
    EXPECT_EQ(EditOf({}), EditKind::None);
}

TEST(BuildingMenuTest, EveryButtonHasAnIconAndAGroup) {
    const auto groups = BuildingGroups();
    ASSERT_GT(groups.size(), 3U);
    for (const char* name : {"newBuildingButton", "buildingWallButton", "buildingIssuesButton", "buildingDrawingButton", "workTogetherButton"}) {
        const auto* place = BuildingPlaceOf(name);
        ASSERT_NE(place, nullptr) << name;
        EXPECT_NE(std::ranges::find(groups, place->group), groups.end()) << name;
        EXPECT_FALSE(ui::icons::MakeIcon(QString::fromLatin1(place->icon), ui::icons::IconTheme::DesktopLight).isNull()) << name;
    }
    EXPECT_EQ(BuildingPlaceOf("openInOtherButton")->group, nullptr); // A tablet starts no other programs.
    EXPECT_EQ(BuildingPlaceOf("extrudeButton"), nullptr);
}
