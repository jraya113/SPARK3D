// The same fastener in many places at once: Content Center and Bolted Joint.
#include "desktop_test_fixture.hpp"

#include "spark3d/generators/library.hpp"

#include <QAbstractButton>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace param = spark3d::document::param;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::FaceSurfaceType;

class DesktopFastenerPlacesTest : public DesktopWorkspaceTest {
protected:
    /// Two plates on each other, with three holes of 9 mm through both
    void SetUp() override {
        lower = AddBox(100, 40, 10);
        upper = AddBox(100, 40, 8, {0, 0, 10});
        for (const double x : {20.0, 50.0, 80.0}) {
            Drill(lower, x, -1, 12);
            Drill(upper, x, 9, 10);
        }
        steps = session.ListFeatures().size();
    }
    void Drill(const std::string& body, double x, double from, double height, double radius = 4.5) {
        FeatureNode rod;
        rod.type = FeatureType::Cylinder;
        rod.origin = {x, 20, from};
        rod.parameters = {{"height", height}, {"radius", radius}};
        const auto made = session.AddFeature(rod);
        ASSERT_TRUE(made.ok) << made.error;
        FeatureNode cut;
        cut.type = FeatureType::CombineBodies;
        cut.targetBodyId = body;
        cut.toolBodyIds = {made.affectedBodyIds.at(0)};
        cut.booleanOp = BooleanOp::Cut;
        const auto drilled = session.AddFeature(cut);
        ASSERT_TRUE(drilled.ok) << drilled.error;
        workspace.RefreshFromDocument();
    }
    std::string Rim(const std::string& body, double x, double z) const {
        for (const auto& edge : session.ListEdges(body)) {
            if (edge.info.radius > 0.0 && std::abs(edge.info.center.x - x) < 1e-3 && std::abs(edge.info.center.z - z) < 1e-3) {
                return edge.id;
            }
        }
        return {};
    }
    std::string Wall(const std::string& body, double x) const {
        for (const auto& face : session.ListFaces(body)) {
            if (face.info.surfaceType == FaceSurfaceType::Cylinder && std::abs(face.info.centroid.x - x) < 1e-3) {
                return face.id;
            }
        }
        return {};
    }
    /// Opens the Content Center with a part chosen, in metric sizes.
    void PlaceStandard(const char* id, const std::function<void(QDialog&)>& use) {
        refusal.clear();
        ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
            const auto choose = [&](const char* name, const QVariant& data) {
                auto* choice = panel.findChild<QComboBox*>(QString::fromLatin1(name));
                choice->setCurrentIndex(choice->findData(data));
            };
            panel.findChild<QComboBox*>(QStringLiteral("units"))->setCurrentIndex(0);
            choose("group", static_cast<int>(spark3d::generators::FindLibraryFamily(id)->group));
            choose("family", QString::fromLatin1(id));
            use(panel);
        });
    }
    static std::string Chosen(QDialog& panel, const char* name) {
        return panel.findChild<QComboBox*>(QString::fromLatin1(name))->currentData().toString().toStdString();
    }
    static QAbstractButton* EqualHoles(QDialog& panel) { return panel.findChild<QAbstractButton*>(QStringLiteral("equalHoles")); }
    /// Opens Bolted Joint for holes that are there.
    void JoinInHoles(const std::function<void(QDialog&)>& use) {
        refusal.clear();
        ClickAndUse(QStringLiteral("boltedJointButton"), [&](QDialog& panel) {
            auto* place = panel.findChild<QComboBox*>(QStringLiteral("place"));
            place->setCurrentIndex(place->count() - 1);
            use(panel);
        });
    }
    std::vector<FeatureNode> Added(FeatureType type) const {
        std::vector<FeatureNode> out;
        const auto all = session.ListFeatures();
        std::copy_if(all.begin() + static_cast<std::ptrdiff_t>(steps), all.end(), std::back_inserter(out), [type](const auto& f) { return f.type == type; });
        return out;
    }
    /// Where the added parts are along X, from left to right
    std::vector<double> Places() const {
        std::vector<double> out;
        for (const auto& part : Added(FeatureType::Component)) {
            const auto box = session.GetBodyBoundingBox(part.outputBodyId).value;
            out.push_back(std::round(0.5 * (box.min.x + box.max.x)));
        }
        std::ranges::sort(out);
        return out;
    }

    std::string lower;
    std::string upper;
    std::size_t steps = 0;
};

TEST_F(DesktopFastenerPlacesTest, OneScrewGoesIntoEverySelectedHole) {
    PlaceStandard("iso-4017", [&](QDialog& panel) {
        Select(Rim(upper, 20, 18));
        Select(Rim(upper, 50, 18), true);
        Select(Rim(upper, 80, 18), true);
        EXPECT_EQ(Chosen(panel, "size"), "M8");
        Accept(panel);
    });
    EXPECT_EQ(refusal, "");
    EXPECT_EQ(Places(), (std::vector<double>{20, 50, 80}));
    EXPECT_EQ(Added(FeatureType::Constraint).size(), 3U) << "each is held in its hole";
    EXPECT_TRUE(status.starts_with("Placed 3 x ")) << status;

    // Their names differ, and one Undo takes all away.
    const auto parts = Added(FeatureType::Component);
    EXPECT_NE(parts.at(0).name, parts.at(1).name);
    EXPECT_NE(parts.at(1).name, parts.at(2).name);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), steps);
}

TEST_F(DesktopFastenerPlacesTest, EqualHolesAreFoundFromOne) {
    Select(Rim(lower, 50, 0));
    PlaceStandard("iso-4032", [&](QDialog& panel) {
        ASSERT_NE(EqualHoles(panel), nullptr);
        EXPECT_TRUE(EqualHoles(panel)->isVisibleTo(&panel));
        EqualHoles(panel)->click();
        EqualHoles(panel)->click(); // Adds nothing twice
        Accept(panel);
    });
    EXPECT_EQ(Places(), (std::vector<double>{20, 50, 80}));
    for (const auto& nut : Added(FeatureType::Component)) {
        EXPECT_NEAR(session.GetBodyBoundingBox(nut.outputBodyId).value.max.z, 0.0, 1e-3) << "under the plate";
    }
}

TEST_F(DesktopFastenerPlacesTest, HolesThatWereSelectedBeforeAreAllTaken) {
    Select(Rim(upper, 20, 18));
    Select(Rim(upper, 80, 18), true);
    PlaceStandard("iso-7089", [&](QDialog& panel) { Accept(panel); });
    EXPECT_EQ(Places(), (std::vector<double>{20, 80}));
}

TEST_F(DesktopFastenerPlacesTest, ASizeThatWasChosenStaysWhenMoreHolesAreSelected) {
    PlaceStandard("iso-4017", [&](QDialog& panel) {
        Select(Rim(upper, 20, 18));
        auto* size = panel.findChild<QComboBox*>(QStringLiteral("size"));
        size->setCurrentIndex(size->findData(QStringLiteral("M6")));
        Select(Rim(upper, 50, 18), true);
        EXPECT_EQ(Chosen(panel, "size"), "M6");
        panel.reject();
    });
    EXPECT_EQ(session.ListFeatures().size(), steps);
}

TEST_F(DesktopFastenerPlacesTest, TheHintSaysWhenPlacesNeedOtherLengths) {
    const auto thick = AddBox(40, 40, 60, {200, 0, 0});
    Drill(thick, 220, -1, 62);
    steps = session.ListFeatures().size();
    PlaceStandard("iso-4017", [&](QDialog& panel) {
        const auto hint = [&]() {
            const auto* message = panel.findChild<QLabel*>(QStringLiteral("panelMessage"));
            return message ? message->text() : QString();
        };
        Select(Rim(upper, 20, 18));
        const double one = panel.findChild<QComboBox*>(QStringLiteral("length"))->currentData().toDouble();
        EXPECT_EQ(hint(), QString());
        Select(Rim(thick, 220, 60), true);
        EXPECT_GT(panel.findChild<QComboBox*>(QStringLiteral("length"))->currentData().toDouble(), one);
        EXPECT_NE(hint(), QString());
        Accept(panel);
    });
    EXPECT_EQ(Places(), (std::vector<double>{20, 220}));
}

TEST_F(DesktopFastenerPlacesTest, TurnedOverAllGoInFromTheOtherSide) {
    PlaceStandard("iso-4017", [&](QDialog& panel) {
        Select(Rim(upper, 20, 18));
        Select(Rim(upper, 50, 18), true);
        Accept(panel, {{"turnOver", 1}});
    });
    const auto parts = Added(FeatureType::Component);
    ASSERT_EQ(parts.size(), 2U);
    for (const auto& screw : parts) {
        EXPECT_GT(session.GetBodyBoundingBox(screw.outputBodyId).value.max.z, 25.0) << "the shank points up";
    }
}

TEST_F(DesktopFastenerPlacesTest, AnEditedPartKeepsToOnePlace) {
    PlaceStandard("iso-4017", [&](QDialog& panel) {
        Select(Rim(upper, 20, 18));
        Select(Rim(upper, 50, 18), true);
        Accept(panel);
    });
    const auto first = Added(FeatureType::Component).at(0);
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        EXPECT_EQ(EqualHoles(*panel), nullptr);
        Accept(*panel);
    });
    workspace.EditStep(first.id);
    EXPECT_EQ(Places(), (std::vector<double>{20, 50}));
}

TEST_F(DesktopFastenerPlacesTest, ABoltedJointFillsHolesThatAreThere) {
    JoinInHoles([&](QDialog& panel) {
        Select(Rim(upper, 20, 18));
        ASSERT_NE(EqualHoles(panel), nullptr);
        EXPECT_TRUE(EqualHoles(panel)->isVisibleTo(&panel));
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("size"))->currentText(), "M8");
        EqualHoles(panel)->click();
        Accept(panel);
    });
    EXPECT_EQ(refusal, "");
    const auto joints = Added(FeatureType::BoltedJoint);
    ASSERT_EQ(joints.size(), 1U);
    EXPECT_EQ(joints.at(0).targetFaceIds.size(), 3U);
    EXPECT_EQ(joints.at(0).toolBodyIds, std::vector<std::string>{lower});
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), steps);
}

TEST_F(DesktopFastenerPlacesTest, TheWallsOfSelectedHolesStartTheJointThere) {
    Select(Wall(upper, 20));
    Select(Wall(upper, 80), true);
    refusal.clear();
    ClickAndUse(QStringLiteral("boltedJointButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QComboBox*>(QStringLiteral("place"))->currentData().toBool());
        Accept(panel);
    });
    EXPECT_EQ(refusal, "");
    const auto joints = Added(FeatureType::BoltedJoint);
    ASSERT_EQ(joints.size(), 1U);
    EXPECT_EQ(joints.at(0).targetFaceIds.size(), 2U);
}

TEST_F(DesktopFastenerPlacesTest, HolesOnTwoBodiesAreTwoJointsAndOneStep) {
    const auto other = AddBox(40, 40, 15, {200, 0, 0});
    Drill(other, 220, -1, 17);
    steps = session.ListFeatures().size();
    JoinInHoles([&](QDialog& panel) {
        Select(Rim(upper, 20, 18));
        Select(Rim(other, 220, 15), true);
        Accept(panel);
    });
    EXPECT_EQ(refusal, "");
    const auto joints = Added(FeatureType::BoltedJoint);
    ASSERT_EQ(joints.size(), 2U);
    EXPECT_NE(joints.at(0).name, joints.at(1).name);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), steps);
}

TEST_F(DesktopFastenerPlacesTest, HolesAreAddedToAJointLater) {
    JoinInHoles([&](QDialog& panel) {
        Select(Rim(upper, 20, 18));
        Accept(panel);
    });
    ASSERT_EQ(Added(FeatureType::BoltedJoint).size(), 1U) << refusal;
    const auto joint = Added(FeatureType::BoltedJoint).at(0);
    const auto edit = [&](const std::function<void(QDialog&)>& use) {
        refusal.clear();
        QTimer::singleShot(0, [&]() {
            auto* panel = OpenDialog();
            ASSERT_NE(panel, nullptr);
            use(*panel);
        });
        workspace.EditStep(joint.id);
    };
    edit([&](QDialog& panel) { Accept(panel); });
    EXPECT_EQ(refusal, "");
    edit([&](QDialog& panel) {
        Select(Wall(upper, 50), true);
        Accept(panel);
    });
    EXPECT_EQ(refusal, "");
    EXPECT_EQ(session.GetFeature(joint.id)->targetFaceIds.size(), 2U);

    // The panel holds the walls. A click on the edge of such a hole takes it out.
    edit([&](QDialog& panel) {
        Select(Rim(upper, 50, 18), true);
        Accept(panel);
    });
    EXPECT_EQ(refusal, "");
    EXPECT_EQ(session.GetFeature(joint.id)->targetFaceIds.size(), 1U);
}

TEST_F(DesktopFastenerPlacesTest, WithoutAHoleThePanelStaysOpen) {
    JoinInHoles([&](QDialog& panel) {
        panel.accept();
        EXPECT_NE(panel.result(), QDialog::Accepted);
        EXPECT_TRUE(panel.isVisibleTo(&workspace));
        panel.reject();
    });
    EXPECT_EQ(session.ListFeatures().size(), steps);
}

} // namespace
