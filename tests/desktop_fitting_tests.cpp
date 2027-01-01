// Fill Holes and Suggest Constraints: the panels that look for what fits.
#include "desktop_test_fixture.hpp"

#include "spark3d/document/component.hpp"

#include <QListWidget>

#include <memory>
#include <vector>

namespace {

using spark3d::kernel::BooleanOp;
using spark3d::kernel::Shape;
namespace param = spark3d::document::param;

class DesktopFittingTest : public DesktopWorkspaceTest {
protected:
    /// Runs a command and hands the panel that it opens to `use`, which has to close it.
    void RunAndUse(const char* command, const std::function<void(QDialog&)>& use) {
        refusal.clear();
        bool sawPanel = false;
        QTimer::singleShot(0, &workspace, [&]() {
            if (auto* panel = OpenPanel()) {
                sawPanel = true;
                use(*panel);
            }
        });
        Run(command);
        EXPECT_TRUE(sawPanel) << command << ": " << status;
    }
    static QString Facts(const QDialog& panel) { return panel.findChild<QLabel*>(QStringLiteral("facts"))->text(); }
    static QComboBox& Choice(const QDialog& panel, const char* name) { return *panel.findChild<QComboBox*>(QString::fromLatin1(name)); }

    /// A plate of 80 x 40 with holes of `hole` at these places along X.
    static Shape Plate(double height, double hole, const std::vector<double>& at) {
        Shape out = KernelAdapter::MakeBox(80, 40, height).value;
        for (const double x : at) {
            const auto rod = KernelAdapter::MakeCylinder(0.5 * hole, height + 2, {{x, 20, -1}, {0, 0, 1}}).value;
            out = KernelAdapter::Boolean(out, rod, BooleanOp::Cut).value;
        }
        return out;
    }
    std::string Place(const char* name, const Shape& shape, const spark3d::kernel::Plane3& place) {
        auto part = std::make_shared<spark3d::document::ComponentPart>();
        part->name = name;
        part->file = std::string("/") + name + ".SPARK";
        part->shape = shape;
        part->bounds = KernelAdapter::ComputeBoundingBox(shape).value;
        FeatureNode f;
        f.type = FeatureType::Component;
        f.name = name;
        f.componentFile = part->file;
        f.component = part;
        f.plane = place;
        if (session.ListFeatures().empty()) {
            f.parameters[param::kGrounded] = 1.0;
        }
        const auto added = session.AddFeature(f);
        EXPECT_TRUE(added.ok) << added.error;
        workspace.RefreshFromDocument();
        return added.ok ? added.affectedBodyIds.at(0) : std::string();
    }
    /// Two plates on each other, with two holes of 9 mm through both
    void PlacePlates() {
        lower = Place("base", Plate(10, 9, {15, 60}), {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}});
        upper = Place("lid", Plate(8, 9, {15, 60}), {{0, 0, 10}, {0, 0, 1}, {1, 0, 0}});
    }
    int Freedom(const std::string& body) const {
        const auto features = session.ListFeatures();
        return session.GetAssemblyState().freedom.at(spark3d::document::ComponentOfBody(features, body).component->id);
    }

    std::string lower;
    std::string upper;
};

TEST_F(DesktopFittingTest, FillHolesSaysWhatFitsAndPutsItIn) {
    PlacePlates();
    RunAndUse("design.fill_holes", [&](QDialog& panel) {
        EXPECT_EQ(Choice(panel, "where").count(), 1) << "nothing is selected";
        EXPECT_EQ(Facts(panel), QStringLiteral("2 x M8"));
        Choice(panel, "sizes").setCurrentIndex(2); // Inch
        EXPECT_FALSE(Facts(panel).contains(QStringLiteral("M8"))) << Facts(panel).toStdString();
        Accept(panel, {{"sizes", 1}});
    });
    EXPECT_EQ(refusal, "");
    EXPECT_EQ(status, "Added 2 screws.");
    ExpectAdded(FeatureType::BoltedJoint, 3);
    EXPECT_GT(session.ListBodies().size(), 2U);

    // The same holes are not filled twice.
    RunAndUse("design.fill_holes", [&](QDialog& panel) {
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("Filled already: 2"))) << Facts(panel).toStdString();
        Accept(panel);
    });
    EXPECT_EQ(refusal, "There is no hole to fill.");
    EXPECT_EQ(session.ListFeatures().size(), 3U);
}

TEST_F(DesktopFittingTest, FillHolesLooksOnlyAtTheSelectedParts) {
    PlacePlates();
    const auto apart = AddBox(10, 10, 10, {200, 0, 0});
    Select(apart);
    RunAndUse("design.fill_holes", [&](QDialog& panel) {
        EXPECT_EQ(Choice(panel, "where").currentIndex(), 1) << "through the selected parts";
        EXPECT_TRUE(Facts(panel).startsWith(QStringLiteral("No hole goes through"))) << Facts(panel).toStdString();
        Choice(panel, "where").setCurrentIndex(0);
        EXPECT_EQ(Facts(panel), QStringLiteral("2 x M8"));
        panel.reject();
    });
    EXPECT_EQ(session.ListFeatures().size(), 3U);
}

TEST_F(DesktopFittingTest, SuggestedConstraintsHoldAPartWhereItLies) {
    PlacePlates();
    ASSERT_EQ(Freedom(upper), 6);
    RunAndUse("asm.suggest", [&](QDialog& panel) {
        const auto* list = panel.findChild<QListWidget*>(QStringLiteral("suggestions"));
        ASSERT_NE(list, nullptr);
        EXPECT_EQ(list->count(), 3) << "two holes and the faces between the plates";
        EXPECT_EQ(list->findItems(QStringLiteral("Same axis"), Qt::MatchStartsWith).size(), 2);
        EXPECT_FALSE(Choice(panel, "where").isEnabled()) << "no part is picked";
        Accept(panel);
    });
    EXPECT_EQ(refusal, "");
    EXPECT_EQ(session.ListFeatures().size(), 5U);
    EXPECT_EQ(Freedom(upper), 0);
    Run("edit.undo");
    EXPECT_EQ(session.ListFeatures().size(), 2U) << "one step for undo";
}

TEST_F(DesktopFittingTest, OnlyCheckedConstraintsAreAdded) {
    PlacePlates();
    RunAndUse("asm.suggest", [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("suggestions"));
        for (int i = 1; i < list->count(); ++i) {
            list->item(i)->setCheckState(Qt::Unchecked);
        }
        Accept(panel);
    });
    EXPECT_EQ(status, "Added one constraint.");
    EXPECT_EQ(session.ListFeatures().size(), 3U);
}

TEST_F(DesktopFittingTest, APartGoesToThePlaceWhereItFits) {
    lower = Place("base", Plate(10, 9, {15, 60}), {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}});
    upper = Place("lid", Plate(5, 9, {15, 60}), {{150, 90, 40}, {0, 1, 0}, {0, 0, 1}});
    Select(upper);
    RunAndUse("asm.suggest", [&](QDialog& panel) {
        auto& where = Choice(panel, "where");
        EXPECT_TRUE(Facts(panel).startsWith(QStringLiteral("Nothing touches"))) << Facts(panel).toStdString();
        ASSERT_GT(where.count(), 1);
        where.setCurrentIndex(1);
        EXPECT_EQ(Facts(panel), QStringLiteral("2 holes or pins line up."));
        Accept(panel);
    });
    EXPECT_EQ(refusal, "");
    EXPECT_EQ(Freedom(upper), 0);
    const auto box = session.GetBodyBoundingBox(upper).value;
    EXPECT_NEAR(box.SizeZ(), 5.0, 1e-3) << "flat on the base";
}

TEST_F(DesktopFittingTest, SuggestConstraintsNeedsTwoParts) {
    Place("base", Plate(10, 9, {15}), {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}});
    Run("asm.suggest");
    EXPECT_EQ(OpenPanel(), nullptr);
    EXPECT_EQ(Error(), "Place at least 2 parts first.");
}

} // namespace
