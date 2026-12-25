// The panels for the mesh of a 3D scanner.
#include "desktop_test_fixture.hpp"
#include "scan_test_parts.hpp"
#include "spark3d/document/scan_regions.hpp"
#include "spark3d/scan/regions.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QTimer>

#include <cmath>
#include <numbers>

namespace {

namespace kernel = spark3d::kernel;
namespace document = spark3d::document;
using spark3d::kernel::KernelAdapter;
using spark3d::viewport::ViewportWidget;

class DesktopScanTest : public DesktopWorkspaceTest {
protected:
    void SetUp() override {
        if (!spark3d::scan::CanFindRegions()) {
            GTEST_SKIP() << "built without CGAL";
        }
        view_ = new ViewportWidget;
        workspace.AttachViewport(view_);
        view_->resize(800, 600);
    }
    std::string AddShape(const kernel::Shape& shape) {
        FeatureNode f;
        f.type = FeatureType::ImportedBody;
        f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(shape).value);
        const auto made = session.AddFeature(f);
        EXPECT_TRUE(made.ok) << made.error;
        workspace.RefreshFromDocument();
        view_->SyncDocument(session);
        view_->FitAll();
        return made.affectedBodyIds.at(0);
    }
    /// The block with the hole, moved to where a scanner may have seen it.
    std::string AddScan(bool turned = false) {
        auto shape = spark3d::test::BlockWithHole();
        if (turned) {
            shape = kernel::RotateShape(shape, {{0, 0, 0}, {0.6, 0.8, 0}}, 14.0).value;
            shape = kernel::TranslateShape(shape, {31, -12, 8}).value;
        }
        // Few triangles, so that the panel finds the regions at once
        return AddShape(kernel::MakeMeshShape(spark3d::test::Scanned(shape, 1.3, 0.02)).value);
    }
    void ClickAt(const Vec3& p) {
        const auto at = spark3d::viewport::ProjectToScreen(view_->CaptureCameraState(), view_->width(), view_->height(), p);
        ASSERT_TRUE(at);
        emit view_->PlaceClicked(at->x, at->y);
    }
    static QListWidget* List(QDialog& panel) { return panel.findChild<QListWidget*>(QStringLiteral("regions")); }
    static void Press(QDialog& panel, const char* name) {
        auto* button = panel.findChild<QPushButton*>(QLatin1String(name));
        ASSERT_NE(button, nullptr) << name;
        ASSERT_TRUE(button->isEnabled()) << name;
        button->click();
    }
    static std::string Facts(QDialog& panel) { return panel.findChild<QLabel*>(QStringLiteral("facts"))->text().toStdString(); }
    document::ScanRegions Stored(const std::string& body) const {
        return document::RegionsOf(session, body, kernel::TrianglesOf(session.GetBodyShape(body).value));
    }

    ViewportWidget* view_ = nullptr;
};

TEST_F(DesktopScanTest, FindsJoinsPaintsAndKeepsRegions) {
    const auto body = AddScan();
    ClickAndUse(QStringLiteral("findRegionsButton"), [&](QDialog& panel) {
        panel.accept();
        EXPECT_TRUE(panel.isVisibleTo(&workspace)) << "there is nothing to keep yet";
        Press(panel, "find");
        auto* list = List(panel);
        ASSERT_EQ(list->count(), 7);
        EXPECT_TRUE(view_->HasPainting());
        QStringList names;
        for (int i = 0; i < list->count(); ++i) {
            names << list->item(i)->text();
        }
        EXPECT_EQ(names.filter(QStringLiteral("Flat")).size(), 6);
        EXPECT_EQ(names.filter(QRegularExpression(QStringLiteral("^Cylinder, inside, ⌀ (15\\.9|16)"))).size(), 1)
            << names.join(u'|').toStdString();

        ClickAt({5, 5, 20});
        ASSERT_EQ(list->selectedItems().size(), 1);
        EXPECT_TRUE(list->selectedItems().front()->text().startsWith(QStringLiteral("Flat")));
        EXPECT_NE(Facts(panel).find("within"), std::string::npos) << Facts(panel);

        list->clearSelection();
        list->item(0)->setSelected(true);
        list->item(1)->setSelected(true);
        Press(panel, "join");
        EXPECT_EQ(list->count(), 6);
        Press(panel, "takeBack");
        EXPECT_EQ(list->count(), 7);

        panel.findChild<QComboBox*>(QStringLiteral("clicks"))->setCurrentIndex(1);
        list->clearSelection();
        ClickAt({8, 8, 20});
        ASSERT_EQ(list->count(), 8);
        ASSERT_EQ(list->selectedItems().size(), 1) << "the next click goes on with it";
        ClickAt({12, 8, 20});
        EXPECT_EQ(list->count(), 8);
        panel.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_FALSE(view_->HasPainting());
    EXPECT_EQ(Stored(body).kinds.size(), 8U);

    ClickAndUse(QStringLiteral("findRegionsButton"), [&](QDialog& panel) {
        EXPECT_EQ(List(panel)->count(), 8) << "they are there again";
        panel.accept();
    });
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(Stored(body).of.empty()) << "one step back, and closing without a change was none";
}

TEST_F(DesktopScanTest, CancelKeepsNothing) {
    const auto body = AddScan();
    const auto content = session.ContentId();
    ClickAndUse(QStringLiteral("findRegionsButton"), [&](QDialog& panel) {
        Press(panel, "find");
        panel.reject();
    });
    EXPECT_EQ(session.ContentId(), content);
    EXPECT_TRUE(Stored(body).of.empty());
}

TEST_F(DesktopScanTest, ASolidIsNoScan) {
    AddBox(10, 10, 10);
    Select(LastBody());
    ClickAndUse(QStringLiteral("findRegionsButton"), [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QPushButton*>(QStringLiteral("find"))->isEnabled());
        panel.reject();
    });
}

TEST_F(DesktopScanTest, PlacesAScanByItsSides) {
    const auto body = AddScan(true);
    const auto from = [](Vec3 p) { // Where a point of the block is in the scan
        const double c = std::cos(14.0 * std::numbers::pi / 180.0), s = std::sin(14.0 * std::numbers::pi / 180.0);
        const Vec3 k{0.6, 0.8, 0};
        const double along = (k.x * p.x + k.y * p.y + k.z * p.z) * (1 - c);
        return Vec3{p.x * c + (k.y * p.z - k.z * p.y) * s + k.x * along + 31, p.y * c + (k.z * p.x - k.x * p.z) * s + k.y * along - 12,
                    p.z * c + (k.x * p.y - k.y * p.x) * s + k.z * along + 8};
    };
    ClickAndUse(QStringLiteral("placeScanButton"), [&](QDialog& panel) {
        panel.accept();
        EXPECT_TRUE(panel.isVisibleTo(&workspace)) << "no flat side was clicked";
        ClickAt(from({5, 5, 20}));
        panel.findChild<QComboBox*>(QStringLiteral("side"))->setCurrentIndex(1); // Top
        ClickAt(from({30, 0, 10}));
        EXPECT_NE(Facts(panel).find("Direction: Flat"), std::string::npos) << Facts(panel);
        panel.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    ExpectAdded(FeatureType::MoveBody, 2);
    const auto box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.max.z, 0.0, 0.15);
    EXPECT_NEAR(box.min.z, -20.0, 0.15);
    EXPECT_NEAR(box.SizeX(), 60.0, 0.25);
    EXPECT_NEAR(box.SizeY(), 40.0, 0.25);
    EXPECT_NEAR(box.min.x + box.max.x, 0.0, 0.3);
    EXPECT_EQ(Stored(body).kinds.size(), 7U) << "the regions stay for the next command";
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), 1U);
    EXPECT_TRUE(Stored(body).of.empty()) << "all in one step";
}

TEST_F(DesktopScanTest, FitsExactSurfaces) {
    const auto body = AddScan();
    ClickAndUse(QStringLiteral("fitSurfacesButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("surfaces"));
        ASSERT_EQ(list->count(), 7) << "the regions are found first";
        EXPECT_TRUE(view_->HasPainting());
        const auto hole = [&]() {
            const auto found = list->findItems(QStringLiteral("Cylinder, inside, ⌀ 16 mm"), Qt::MatchStartsWith);
            return found.size() == 1 ? found.front() : nullptr;
        };
        ASSERT_NE(hole(), nullptr) << "a round size is suggested";
        list->setCurrentItem(hole());
        auto* diameter = panel.findChild<QDoubleSpinBox*>(QStringLiteral("diameter"));
        ASSERT_FALSE(diameter->isHidden());
        EXPECT_NEAR(diameter->value(), 16.0, 1.0e-9);
        EXPECT_NE(Facts(panel).find("within"), std::string::npos) << Facts(panel);

        // A size of one's own holds, and can be given up again.
        diameter->setValue(15.9);
        EXPECT_NEAR(diameter->value(), 15.9, 1.0e-9);
        EXPECT_EQ(hole(), nullptr);
        Press(panel, "asSuggested");
        ASSERT_NE(hole(), nullptr);
        EXPECT_NEAR(diameter->value(), 16.0, 1.0e-9);

        // The first click shows the region, and the second one leaves it out.
        ClickAt({5, 5, 20});
        EXPECT_TRUE(diameter->isHidden());
        EXPECT_EQ(list->currentItem()->checkState(), Qt::Checked);
        ClickAt({6, 6, 20});
        EXPECT_EQ(list->currentItem()->checkState(), Qt::Unchecked);

        panel.findChild<QDoubleSpinBox*>(QStringLiteral("extendBy"))->setValue(0.0);
        panel.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_FALSE(view_->HasPainting());
    const auto features = session.ListFeatures();
    ASSERT_EQ(features.size(), 7U) << "the scan, five sides and the hole";
    std::string hole;
    int upright = 0;
    for (std::size_t i = 1; i < features.size(); ++i) {
        ASSERT_EQ(features[i].type, FeatureType::FittedSurface);
        const auto& n = features[i].plane.normal;
        upright += std::abs(n.z) > 1.0 - 1.0e-12 ? 1 : 0;
        if (features[i].parameters.contains("diameter")) {
            hole = features[i].id;
            EXPECT_NEAR(features[i].parameters.at("diameter"), 16.0, 1.0e-9);
        }
    }
    EXPECT_EQ(upright, 2) << "the bottom and the hole";
    EXPECT_EQ(Stored(body).kinds.size(), 7U);
    EXPECT_EQ(view_->HiddenBodies(), std::vector<std::string>{body});

    // The size stays open to a change.
    ASSERT_FALSE(hole.empty());
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenPanel();
        ASSERT_NE(panel, nullptr);
        Accept(*panel, {{"diameter", 18.0}});
    });
    workspace.EditStep(hole);
    EXPECT_TRUE(Error().empty()) << Error();
    for (const auto& f : session.ListFeatures()) {
        if (f.id == hole) {
            EXPECT_NEAR(f.parameters.at("diameter"), 18.0, 1.0e-9);
            EXPECT_NEAR(f.parameters.at("flipped"), 1.0, 1.0e-9) << "what the panel does not show stays";
        }
    }
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), 1U) << "all surfaces in one step";
    EXPECT_TRUE(Stored(body).of.empty());
}

TEST_F(DesktopScanTest, MakesASolidFromTheSurfaces) {
    const auto scan = AddScan();
    ClickAndUse(QStringLiteral("scanSolidButton"), [&](QDialog& panel) {
        EXPECT_NE(Facts(panel).find("no surface yet"), std::string::npos) << Facts(panel);
        panel.accept();
        EXPECT_TRUE(panel.isVisibleTo(&workspace)) << "there are no surfaces";
        panel.reject();
    });
    ClickAndUse(QStringLiteral("fitSurfacesButton"), [&](QDialog& panel) { panel.accept(); });
    EXPECT_TRUE(Error().empty()) << Error();
    ASSERT_EQ(session.ListBodies().size(), 8U);
    const auto before = session.ListFeatures().size();
    ClickAndUse(QStringLiteral("scanSolidButton"), [&](QDialog& panel) {
        EXPECT_TRUE(view_->HasPainting());
        EXPECT_NE(Facts(panel).find("whole scan"), std::string::npos) << Facts(panel);
        panel.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_FALSE(view_->HasPainting());
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 2U) << "the scan and the solid";
    EXPECT_EQ(view_->HiddenBodies(), std::vector<std::string>{scan});
    const auto& solid = bodies.front().id == scan ? bodies.back() : bodies.front();
    const double truth = kernel::KernelAdapter::ComputeVolume(spark3d::test::BlockWithHole()).value;
    EXPECT_NEAR(session.GetBodyVolume(solid.id).value, truth, 3.0e-3 * truth);
    EXPECT_EQ(solid.faceCount, 7);

    // Its step opens and keeps what it uses.
    const auto step = session.ListFeatures().back();
    ASSERT_EQ(step.type, FeatureType::ScanSolid);
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenPanel();
        ASSERT_NE(panel, nullptr);
        Accept(*panel, {{"extendBy", 3.0}});
    });
    workspace.EditStep(step.id);
    EXPECT_TRUE(Error().empty()) << Error();
    const auto edited = session.ListFeatures().back();
    EXPECT_NEAR(edited.parameters.at("extendBy"), 3.0, 1.0e-9);
    EXPECT_EQ(edited.toolBodyId, step.toolBodyId);
    EXPECT_EQ(edited.toolBodyIds, step.toolBodyIds);
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), before) << "all in one step";
}

TEST_F(DesktopScanTest, FindFeaturesMakesANormalPartFromTheSolid) {
    if (!workspace.findChild<QToolButton*>(QStringLiteral("findFeaturesButton"))) {
        GTEST_SKIP() << "built without feature recognition";
    }
    const auto scan = AddScan();
    Select(scan);
    Click(QStringLiteral("findFeaturesButton"));
    EXPECT_NE(Error().find("is a mesh"), std::string::npos) << Error();
    workspace.Select(spark3d::viewport::SelectionInfo{});
    ClickAndUse(QStringLiteral("fitSurfacesButton"), [&](QDialog& panel) { panel.accept(); });
    ClickAndUse(QStringLiteral("scanSolidButton"), [&](QDialog& panel) { panel.accept(); });
    const auto before = session.ListFeatures().size();
    workspace.Select(spark3d::viewport::SelectionInfo{});

    // The panel comes after the search.
    bool sawPanel = false;
    std::function<void(int)> wait = [&](int tries) {
        QTimer::singleShot(10, &workspace, [&, tries]() {
            if (auto* panel = OpenPanel()) {
                sawPanel = true;
                const auto found = panel->findChild<QLabel*>(QStringLiteral("foundFeatures"))->text().toStdString();
                EXPECT_NE(found.find("Holes: 1"), std::string::npos) << found;
                const auto fit = panel->findChild<QLabel*>(QStringLiteral("comparison"))->text().toStdString();
                EXPECT_NE(fit.find("of the scan is within"), std::string::npos) << fit;
                panel->accept();
            } else if (tries > 0) {
                wait(tries - 1);
            }
        });
    };
    wait(3000);
    Click(QStringLiteral("findFeaturesButton"));
    ASSERT_TRUE(sawPanel) << Error();
    EXPECT_TRUE(Error().empty()) << Error();
    ASSERT_EQ(session.ListFeatures().size(), 5U) << "the scan, two sketches, an extrusion and a hole";
    ASSERT_EQ(session.ListBodies().size(), 2U);
    const auto hole = session.ListFeatures().back();
    ASSERT_EQ(hole.type, FeatureType::Hole);
    EXPECT_NEAR(hole.parameters.at("diameter"), 16.0, 1.0e-9);
    const double truth = kernel::KernelAdapter::ComputeVolume(spark3d::test::BlockWithHole()).value;
    EXPECT_NEAR(session.GetBodyVolume(hole.targetBodyId).value, truth, 1.0e-3);

    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), before) << "all in one step";
}

TEST_F(DesktopScanTest, MakeSolidShowsWhereASurfaceIsMissing) {
    AddScan();
    ClickAndUse(QStringLiteral("fitSurfacesButton"), [&](QDialog& panel) {
        panel.findChild<QListWidget*>(QStringLiteral("surfaces"))->item(0)->setCheckState(Qt::Unchecked);
        panel.accept();
    });
    const auto content = session.ContentId();
    ClickAndUse(QStringLiteral("scanSolidButton"), [&](QDialog& panel) {
        EXPECT_NE(Facts(panel).find("has no surface"), std::string::npos) << Facts(panel);
        panel.findChild<QCheckBox*>(QStringLiteral("fill"))->setChecked(false);
        panel.accept();
    });
    EXPECT_NE(Error().find("close"), std::string::npos) << Error();
    EXPECT_EQ(session.ContentId(), content);

    // The solid can follow the scan there.
    ClickAndUse(QStringLiteral("scanSolidButton"), [&](QDialog& panel) { panel.accept(); });
    const auto step = session.ListFeatures().back();
    ASSERT_EQ(step.type, FeatureType::ScanSolid);
    const double truth = kernel::KernelAdapter::ComputeVolume(spark3d::test::BlockWithHole()).value;
    const auto volume = session.GetBodyVolume(step.outputBodyId);
    ASSERT_TRUE(volume.ok) << volume.error;
    EXPECT_NEAR(volume.value, truth, 3.0e-3 * truth);
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenPanel();
        ASSERT_NE(panel, nullptr);
        EXPECT_NE(panel->findChild<QLabel*>(QStringLiteral("follows")), nullptr);
        panel->accept();
    });
    workspace.EditStep(step.id);
    EXPECT_EQ(session.ListFeatures().back().text, step.text);
}

TEST_F(DesktopScanTest, FitsFreeformSurfacesAndClosesThePart) {
    const auto scan = AddShape(kernel::MakeMeshShape(spark3d::test::Block(spark3d::test::Wavy, 0.02, 7, 1.6)).value);
    ClickAndUse(QStringLiteral("fitSurfacesButton"), [&](QDialog& panel) { panel.accept(); });
    EXPECT_TRUE(Error().empty()) << Error();
    const auto before = session.ListFeatures().size();
    ClickAndUse(QStringLiteral("fitFreeformButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("pieces"));
        ASSERT_EQ(list->count(), 1);
        EXPECT_EQ(list->item(0)->checkState(), Qt::Checked);
        EXPECT_NE(Facts(panel).find("1 of 1"), std::string::npos) << Facts(panel);
        EXPECT_TRUE(view_->HasPainting());
        list->setCurrentRow(0); // Tries it
        EXPECT_NE(Facts(panel).find("usually within"), std::string::npos) << Facts(panel);
        EXPECT_EQ(Facts(panel).find("not kept"), std::string::npos) << Facts(panel);
        Press(panel, "none");
        panel.accept();
        EXPECT_TRUE(panel.isVisibleTo(&workspace)) << "nothing is chosen";
        Press(panel, "all");
        panel.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_FALSE(view_->HasPainting());
    ASSERT_EQ(session.ListFeatures().size(), before + 1);
    const auto step = session.ListFeatures().back();
    ASSERT_EQ(step.type, FeatureType::FreeSurface);
    EXPECT_EQ(step.toolBodyId, scan);

    // Its limit can be changed later.
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenPanel();
        ASSERT_NE(panel, nullptr);
        Accept(*panel, {{"limit", 0.03}});
    });
    workspace.EditStep(step.id);
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_NEAR(session.ListFeatures().back().parameters.at("limit"), 0.03, 1.0e-9);
    EXPECT_EQ(session.ListFeatures().back().text, step.text);

    ClickAndUse(QStringLiteral("scanSolidButton"), [&](QDialog& panel) { panel.accept(); });
    EXPECT_TRUE(Error().empty()) << Error();
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 2U) << "the scan and the solid";
    const auto& solid = bodies.front().id == scan ? bodies.back() : bodies.front();
    double truth = 0.0;
    for (double x = 0.5; x < 100.0; x += 1.0) {
        for (double y = 0.5; y < 70.0; y += 1.0) {
            truth += spark3d::test::Wavy(x, y);
        }
    }
    EXPECT_NEAR(session.GetBodyVolume(solid.id).value, truth, 2.0e-3 * truth);
}

TEST_F(DesktopScanTest, FitSurfacesNeedsAChoice) {
    AddScan();
    const auto content = session.ContentId();
    ClickAndUse(QStringLiteral("fitSurfacesButton"), [&](QDialog& panel) {
        Press(panel, "none");
        panel.accept();
        EXPECT_TRUE(panel.isVisibleTo(&workspace)) << "nothing is chosen";
        Press(panel, "all");
        EXPECT_EQ(panel.findChild<QListWidget*>(QStringLiteral("surfaces"))->item(0)->checkState(), Qt::Checked);
        panel.reject();
    });
    EXPECT_EQ(session.ContentId(), content);
}

TEST_F(DesktopScanTest, ColorsHowFarTheModelIs) {
    const auto scan = AddScan();
    const auto model = AddShape(kernel::TranslateShape(spark3d::test::BlockWithHole(), {0, 0, -0.4}).value);
    const auto content = session.ContentId();
    ClickAndUse(QStringLiteral("scanDeviationButton"), [&](QDialog& panel) {
        EXPECT_TRUE(view_->HasPainting());
        EXPECT_EQ(view_->HiddenBodies(), std::vector<std::string>{model});
        EXPECT_NE(Facts(panel).find("at most by 0.4"), std::string::npos) << Facts(panel);
        panel.findChild<QCheckBox*>(QStringLiteral("showModel"))->setChecked(true);
        EXPECT_TRUE(view_->HiddenBodies().empty());
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("tolerance"))->setValue(1.0);
        EXPECT_NE(Facts(panel).find("100.0 %"), std::string::npos) << Facts(panel);
        panel.accept();
    });
    EXPECT_FALSE(view_->HasPainting());
    EXPECT_TRUE(view_->HiddenBodies().empty());
    EXPECT_EQ(session.ContentId(), content);
    EXPECT_FALSE(scan.empty());
}

} // namespace
