// What Changed, and the checks of the files of a change order in the Spark Vault tab.
#include "desktop_pdm_fixture.hpp"

#include "file_preview.hpp"
#include "model_versions.hpp"
#include "pdm_model_compare.hpp"
#include "release_checks.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/sketch_data.hpp"

#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QTabWidget>

#include <algorithm>
#include <fstream>

namespace {

namespace document = spark3d::document;
using spark3d::ui::desktop::CheckForRelease;
using spark3d::ui::desktop::kBestPage;
using spark3d::ui::desktop::ModelVersions;
using spark3d::ui::desktop::PdmTurnedPicture;
using spark3d::ui::desktop::PreviewOf;
using spark3d::ui::desktop::ReleaseFinding;

/// How many pixels are more green, or more red, than anything gray.
int Colored(const QImage& picture, bool green) {
    int count = 0;
    for (int y = 0; y < picture.height(); ++y) {
        for (int x = 0; x < picture.width(); ++x) {
            const QRgb pixel = picture.pixel(x, y);
            const int more = green ? qGreen(pixel) - std::max(qRed(pixel), qBlue(pixel)) : qRed(pixel) - std::max(qGreen(pixel), qBlue(pixel));
            count += qAlpha(pixel) == 255 && more > 30 ? 1 : 0;
        }
    }
    return count;
}

bool Goes() { return true; }

class DesktopPdmChangesTest : public DesktopPdmTest {
protected:
    static void Shoot(QWidget& dialog, const char* name) {
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".png"));
        }
    }
    static QPushButton* ButtonIn(QDialog& dialog, const char* name) { return dialog.findChild<QPushButton*>(QString::fromLatin1(name)); }
    std::filesystem::path Save(const char* name, const std::string& material = {}) {
        auto state = session.ExportState();
        if (!material.empty()) {
            state.properties["material"] = material;
        }
        EXPECT_TRUE(document::SaveDocument(state, PathIn(name)));
        return PathIn(name);
    }
    static std::string TextOf(const std::vector<ReleaseFinding>& found) {
        std::string all;
        for (const auto& one : found) {
            all += (one.isError ? "E " : "W ") + one.text.toStdString() + "\n";
        }
        return all;
    }
    /// A part with a second version that is longer and has a hole less.
    pdm::Id AddChangedPart() {
        AddBox(40, 20, 10);
        NextNewFile(QStringLiteral("part.SPARK"), QStringLiteral("First"), true);
        Click("pdmAddDocumentButton");
        Settle();
        AddBox(10, 10, 10, {60, 0, 0});
        Run("file.save");
        SelectFile(QStringLiteral("part.SPARK"));
        NextCheckIn(QStringLiteral("One more block"), false);
        Click("pdmCheckInButton");
        Settle();
        const auto file = vault->FilesAt({"part.SPARK"}).at(0);
        EXPECT_EQ(file.version, 2) << Error();
        return file.id;
    }
};

TEST_F(DesktopPdmChangesTest, VersionsAreComparedInColor) {
    AddBox(40, 20, 10);
    AddBox(10, 10, 10, {0, 40, 0});
    const auto before = Save("before.SPARK");
    ASSERT_TRUE(session.LoadState({}).ok);
    AddBox(48, 20, 10); // Only longer
    AddBox(10, 10, 10, {60, 0, 0});
    const auto after = Save("after.SPARK");
    QString problem;
    const auto changes = ModelVersions::Read({before}, {after}, problem);
    ASSERT_TRUE(changes) << problem.toStdString();
    EXPECT_FALSE(changes->AreSame());
    EXPECT_EQ(changes->Bodies().size(), 2) << changes->Bodies().join(QLatin1Char('\n')).toStdString();
    const auto all = changes->Picture(200, {});
    EXPECT_GT(Colored(all, true), 100);
    EXPECT_GT(Colored(all, false), 100);
    const auto one = changes->Picture(200, {}, ModelVersions::Show::Changes, 0);
    EXPECT_GT(Colored(one, true), 100);
    EXPECT_EQ(Colored(one, false), 0) << "only one body";
    for (const auto show : {ModelVersions::Show::Before, ModelVersions::Show::After}) {
        EXPECT_EQ(Colored(changes->Picture(200, {}, show), true), 0);
    }
    EXPECT_NE(changes->Picture(100, {}), changes->Picture(100, {-45.0F, 80.0F}));

    const auto same = ModelVersions::Read({after}, {after}, problem);
    ASSERT_TRUE(same);
    EXPECT_TRUE(same->AreSame()) << same->Summary().toStdString();
    EXPECT_FALSE(ModelVersions::Read({before}, {after}, problem, []() { return false; }));
    EXPECT_TRUE(problem.isEmpty());
    EXPECT_FALSE(ModelVersions::Read({before}, {PathIn("none.SPARK")}, problem));
    EXPECT_FALSE(problem.isEmpty());
}

TEST_F(DesktopPdmChangesTest, ShowsWhatIsNewInAVersion) {
    Connect();
    AddChangedPart();
    SelectFile(QStringLiteral("part.SPARK"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmModelCompareDialog"));
        auto* picture = dialog.findChild<PdmTurnedPicture*>();
        auto* bodies = dialog.findChild<QListWidget*>(QStringLiteral("pdmModelBodies"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return !picture->Picture().isNull(); }, 30000));
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("pdmModelBefore"))->currentData().toInt(), 1);
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("pdmModelAfter"))->currentData().toInt(), 2);
        EXPECT_EQ(bodies->count(), 1);
        EXPECT_GT(dialog.findChild<QListWidget*>(QStringLiteral("pdmModelValues"))->count(), 0);
        EXPECT_GT(Colored(picture->Picture(), true), 100);
        Shoot(dialog, "pdm-what-changed");

        const float turn = picture->Look().turn;
        const QPoint middle = picture->rect().center();
        QTest::mousePress(picture, Qt::LeftButton, {}, middle);
        QMouseEvent move(QEvent::MouseMove, QPointF(middle + QPoint(60, 20)), picture->mapToGlobal(QPointF(middle + QPoint(60, 20))), Qt::NoButton, Qt::LeftButton, {});
        QApplication::sendEvent(picture, &move);
        QTest::mouseRelease(picture, Qt::LeftButton, {}, middle + QPoint(60, 20));
        EXPECT_NE(picture->Look().turn, turn);
        ButtonIn(dialog, "pdmModelShowAll")->click();
        EXPECT_EQ(picture->Look().turn, turn);

        dialog.findChild<QComboBox*>(QStringLiteral("pdmModelShow"))->setCurrentIndex(1);
        ASSERT_TRUE(QTest::qWaitFor([&]() { return Colored(picture->Picture(), true) == 0; }, 20000)) << "the version before has no colors";
        dialog.findChild<QComboBox*>(QStringLiteral("pdmModelAfter"))->setCurrentIndex(1);
        ASSERT_TRUE(QTest::qWaitFor([&]() { return dialog.findChild<QLabel*>(QStringLiteral("pdmModelSummary"))->text().contains(QStringLiteral("the same")); }, 30000));
        dialog.reject();
    });
    Click("pdmWhatChangedButton");
    Settle();
}

TEST_F(DesktopPdmChangesTest, TheLatestVersionShowsThePartsAsTheyAreNow) {
    Connect();
    const auto place = std::filesystem::path(Copy("").toStdU16String());
    std::filesystem::create_directories(place);
    const auto saveBolt = [&](double height) {
        document::DocumentSession part;
        document::FeatureNode box;
        box.type = document::FeatureType::Box;
        box.parameters = {{"dx", 10}, {"dy", 10}, {"dz", height}};
        EXPECT_TRUE(part.AddFeature(box).ok);
        EXPECT_TRUE(document::SaveDocument(part.ExportState(), place / "bolt.SPARK"));
    };
    saveBolt(20);
    document::ComponentLibrary library;
    document::FeatureNode placed;
    placed.type = document::FeatureType::Component;
    placed.name = "Bolt";
    placed.componentFile = document::ComponentFileName(place / "bolt.SPARK");
    placed.component = library.Load(placed.componentFile);
    ASSERT_TRUE(session.AddFeature(placed).ok);
    NextNewFile(QStringLiteral("frame"), QStringLiteral("First"), true);
    Click("pdmAddDocumentButton");
    Settle();
    AddBox(10, 10, 10, {60, 0, 0});
    Run("file.save");
    SelectFile(QStringLiteral("frame.SPARK"));
    NextCheckIn(QStringLiteral("One more block"), false);
    Click("pdmCheckInButton");
    Settle();
    ASSERT_EQ(vault->FilesAt({"frame.SPARK"}).at(0).version, 2) << Error();
    // The part gets a version of its own, and the assembly does not.
    SelectFile(QStringLiteral("bolt.SPARK"));
    if (vault->FilesAt({"bolt.SPARK"}).at(0).checkedOutBy.empty()) {
        Click("pdmCheckOutButton");
        Settle();
    }
    saveBolt(50);
    SelectFile(QStringLiteral("bolt.SPARK"));
    NextCheckIn(QStringLiteral("Longer"), false);
    Click("pdmCheckInButton");
    Settle();
    ASSERT_EQ(vault->FilesAt({"bolt.SPARK"}).at(0).version, 2) << Error();

    SelectFile(QStringLiteral("frame.SPARK"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmModelCompareDialog"));
        const auto* picture = dialog.findChild<PdmTurnedPicture*>();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return !picture->Picture().isNull(); }, 30000));
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("pdmModelAfter"))->currentData().toInt(), 2);
        EXPECT_EQ(dialog.findChild<QListWidget*>(QStringLiteral("pdmModelBodies"))->count(), 2) << "the new block and the longer bolt";
        dialog.reject();
    });
    Click("pdmWhatChangedButton");
    Settle();
}

TEST_F(DesktopPdmChangesTest, ChecksFindWhatIsMissing) {
    AddBox(40, 20, 10);
    const auto plain = Save("plain.SPARK");
    auto found = CheckForRelease(plain, document::UsualChecks(), Goes);
    EXPECT_EQ(found.size(), 1U) << TextOf(found);
    EXPECT_NE(TextOf(found).find("material"), std::string::npos) << TextOf(found);
    const auto good = Save("good.SPARK", "Aluminum 6061-T6");
    EXPECT_TRUE(CheckForRelease(good, document::UsualChecks(), Goes).empty()) << TextOf(CheckForRelease(good, document::UsualChecks(), Goes));

    document::FeatureNode open;
    open.id = "sketch";
    open.name = "Loose";
    open.type = document::FeatureType::Sketch;
    document::SketchData lines;
    lines.points = {{1, {0.0, 0.0}, false}, {2, {10.0, 0.0}, false}};
    document::SketchCurve line;
    line.id = 3;
    line.points = {1, 2};
    lines.curves.push_back(line);
    lines.nextId = 4;
    open.sketch = std::make_shared<document::SketchData>(lines);
    const auto added = session.AddFeature(open);
    ASSERT_TRUE(added.ok) << added.error;
    found = CheckForRelease(Save("open.SPARK", "Aluminum 6061-T6"), document::UsualChecks(), Goes);
    ASSERT_EQ(found.size(), 1U) << TextOf(found);
    EXPECT_TRUE(found[0].text.contains(QStringLiteral("Loose"))) << TextOf(found);
    EXPECT_FALSE(found[0].isError);

    std::ofstream(PathIn("broken.SPARK")) << "no model";
    EXPECT_FALSE(CheckForRelease(PathIn("broken.SPARK"), document::UsualChecks(), Goes).empty());
    std::ofstream(PathIn("notes.txt")) << "text";
    EXPECT_TRUE(CheckForRelease(PathIn("notes.txt"), document::UsualChecks(), Goes).empty());
}

TEST_F(DesktopPdmChangesTest, ChecksFindPartsThatOverlap) {
    AddBox(40, 20, 10);
    const auto part = Save("block.SPARK", "Aluminum 6061-T6");
    ASSERT_TRUE(session.LoadState({}).ok);
    document::ComponentLibrary library;
    for (const double x : {0.0, 30.0, 100.0}) {
        document::FeatureNode placed;
        placed.type = document::FeatureType::Component;
        placed.name = "Block";
        placed.componentFile = document::ComponentFileName(part);
        placed.component = library.Load(placed.componentFile);
        placed.plane = document::PlaceFromAngles({x, 0.0, 0.0}, {});
        ASSERT_TRUE(session.AddFeature(placed).ok);
    }
    const auto found = CheckForRelease(Save("both.SPARK"), document::UsualChecks(), Goes);
    ASSERT_EQ(found.size(), 1U) << TextOf(found);
    EXPECT_TRUE(found[0].isError);
    EXPECT_TRUE(found[0].text.contains(QStringLiteral("overlap"))) << TextOf(found);
}

/// An assembly that brought a copy of its part along. The part itself is another one by now.
TEST_F(DesktopPdmChangesTest, OldCopiesInAnAssemblyDoNotCount) {
    const auto version = [this](const char* name, double height, bool withAssembly) {
        const auto place = PathIn(name);
        std::filesystem::create_directories(place);
        EXPECT_TRUE(session.LoadState({}).ok);
        AddBox(40, 20, withAssembly ? 10 : height);
        auto state = session.ExportState();
        state.properties["material"] = "Aluminum 6061-T6";
        EXPECT_TRUE(document::SaveDocument(state, place / "block.SPARK"));
        if (withAssembly) {
            EXPECT_TRUE(session.LoadState({}).ok);
            document::ComponentLibrary library;
            document::FeatureNode placed;
            placed.type = document::FeatureType::Component;
            placed.name = "Block";
            placed.componentFile = document::ComponentFileName(place / "block.SPARK");
            placed.component = library.Load(placed.componentFile);
            EXPECT_TRUE(session.AddFeature(placed).ok);
            EXPECT_TRUE(document::SaveDocument(session.ExportState(), place / "frame.SPARK", document::LinkedCopies::Keep));
        }
        return place;
    };
    const auto before = version("before", 10, true);
    const auto after = version("after", 10, true);
    static_cast<void>(version("after", 30, false));

    QString problem;
    const auto changes = ModelVersions::Read({before / "frame.SPARK", before}, {after / "frame.SPARK", after}, problem);
    ASSERT_TRUE(changes) << problem.toStdString();
    EXPECT_FALSE(changes->AreSame()) << "its part grew";
    const auto kept = ModelVersions::Read({before / "frame.SPARK"}, {after / "frame.SPARK"}, problem);
    ASSERT_TRUE(kept);
    EXPECT_TRUE(kept->AreSame()) << "without the folder, the kept copy counts";
    EXPECT_NE(PreviewOf(after / "frame.SPARK", 100, problem, kBestPage, after), PreviewOf(after / "frame.SPARK", 100, problem));

    std::filesystem::remove(after / "block.SPARK");
    const auto broken = ModelVersions::Read({before / "frame.SPARK", before}, {after / "frame.SPARK", after}, problem);
    ASSERT_TRUE(broken) << problem.toStdString();
    EXPECT_TRUE(broken->Summary().contains(QStringLiteral("may not be whole"))) << broken->Summary().toStdString();
    const auto found = CheckForRelease(after / "frame.SPARK", document::UsualChecks(), Goes, after);
    EXPECT_TRUE(std::ranges::any_of(found, &ReleaseFinding::isError)) << TextOf(found);
    EXPECT_TRUE(CheckForRelease(before / "frame.SPARK", document::UsualChecks(), Goes, before).empty());
}

TEST_F(DesktopPdmChangesTest, AChangeOrderChecksItsFiles) {
    Connect();
    const auto part = AddChangedPart();
    const auto order = vault->AddOrder({"ada", pdm::Role::Administrator}, "Longer", {});
    vault->AddToOrder({"ada", pdm::Role::Administrator}, order, {part}, pdm::OrderAction::Release);
    Next<QDialog>([this](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmOrdersDialog"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return ButtonIn(dialog, "pdmOrderToReview")->isEnabled(); }, 20000));
        const auto send = [&](const QString& says) {
            Next<QInputDialog>([says](QInputDialog& question) {
                EXPECT_TRUE(question.labelText().contains(says)) << question.labelText().toStdString();
                question.reject();
            });
            ButtonIn(dialog, "pdmOrderToReview")->click();
        };
        send(QStringLiteral("not been checked"));
        auto* tabs = dialog.findChild<QTabWidget*>(QStringLiteral("pdmOrderTabs"));
        tabs->setCurrentIndex(3);
        auto* found = dialog.findChild<QTableWidget*>(QStringLiteral("pdmOrderChecks"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return ButtonIn(dialog, "pdmOrderCheckAgain")->isEnabled(); }, 30000));
        ASSERT_EQ(found->rowCount(), 2) << "two bodies without a material";
        EXPECT_EQ(found->item(0, 0)->text(), QStringLiteral("part.SPARK"));
        Shoot(dialog, "pdm-order-checks");
        send(QStringLiteral("warnings: 2"));

        tabs->setCurrentIndex(0);
        auto* changed = ButtonIn(dialog, "pdmOrderChanged");
        EXPECT_FALSE(changed->isEnabled());
        dialog.findChild<QTableWidget*>(QStringLiteral("pdmOrderFiles"))->selectRow(0);
        ASSERT_TRUE(changed->isEnabled());
        Next<QDialog>([](QDialog& compare) {
            ASSERT_EQ(compare.objectName(), QStringLiteral("pdmModelCompareDialog"));
            compare.reject(); // While it reads the vault
        });
        changed->click();
        dialog.reject();
    });
    Click("pdmOrdersButton");
    Settle();
}

} // namespace
