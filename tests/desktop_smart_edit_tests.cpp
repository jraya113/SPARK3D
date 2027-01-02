// Direct, and Find Sizes.
#include "desktop_test_fixture.hpp"

#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/face_edits.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <QListWidget>
#include <QLocale>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <utility>

namespace {

using spark3d::document::FaceEdit;
namespace param = spark3d::document::param;

class DesktopSmartEditTest : public DesktopWorkspaceTest {
protected:
    static QString Facts(const QDialog& panel) { return panel.findChild<QLabel*>(QStringLiteral("facts"))->text(); }
    double Volume(const std::string& body) const { return session.GetBodyVolume(body).value; }
    static double Kind(FaceEdit edit) { return static_cast<double>(edit); }
    /// A block with two holes of 10 mm.
    std::string BlockWithHoles() {
        const auto body = AddBox(60, 40, 20);
        for (const double x : {15.0, 45.0}) {
            FeatureNode rod;
            rod.type = FeatureType::Cylinder;
            rod.origin = {x, 20, -5};
            rod.parameters = {{"radius", 5}, {"height", 30}};
            const auto added = session.AddFeature(rod);
            FeatureNode cut;
            cut.type = FeatureType::CombineBodies;
            cut.targetBodyId = body;
            cut.toolBodyIds = {added.affectedBodyIds.at(0)};
            cut.booleanOp = spark3d::kernel::BooleanOp::Cut;
            EXPECT_TRUE(session.AddFeature(cut).ok);
        }
        workspace.RefreshFromDocument();
        return body;
    }
};

TEST_F(DesktopSmartEditTest, DirectOffsetsAFlatFace) {
    const auto body = AddBox(60, 40, 20);
    Select(Face(body, {0, 0, 1}));
    ClickAndUse(QStringLiteral("directEditButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("kind"))->currentIndex(), static_cast<int>(FaceEdit::Offset));
        Accept(panel, {{"offset", 4}});
    });
    ExpectAdded(FeatureType::EditFaces, 2);
    EXPECT_NEAR(Volume(body), 60 * 40 * 24, 1e-3);
}

TEST_F(DesktopSmartEditTest, DirectChangesTheDiameterOfAllEqualHoles) {
    const auto body = BlockWithHoles();
    Select(RoundFace(body));
    ClickAndUse(QStringLiteral("directEditButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("kind"))->currentIndex(), static_cast<int>(FaceEdit::Diameter));
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("diameter"))->value(), 10.0, 1e-6) << "what it is now";
        EXPECT_TRUE(Facts(panel).isEmpty());
        panel.findChild<QCheckBox*>(QStringLiteral("followSize"))->setChecked(true);
        EXPECT_TRUE(Facts(panel).startsWith(QStringLiteral("1 more face"))) << Facts(panel).toStdString();
        Accept(panel, {{"diameter", 12}});
    });
    ExpectAdded(FeatureType::EditFaces, 6);
    EXPECT_NEAR(Volume(body), 48000 - 2 * 36 * 20 * kPi, 1.0);
}

TEST_F(DesktopSmartEditTest, DirectAlignsWithAnotherFaceAndOpensAgain) {
    const auto body = AddBox(60, 40, 20);
    const auto other = AddBox(10, 10, 27);
    Select(Face(body, {0, 0, 1}));
    ClickAndUse(QStringLiteral("directEditButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("kind"))->setCurrentIndex(static_cast<int>(FaceEdit::Align));
        panel.findChild<QToolButton*>(QStringLiteral("alignFace"))->click();
        Select(Face(other, {0, 0, 1}));
        Accept(panel);
    });
    ExpectAdded(FeatureType::EditFaces, 3);
    EXPECT_NEAR(Volume(body), 60 * 40 * 27, 1e-3);
    EXPECT_EQ(session.ListFeatures().back().toolBodyId, other);
    ClickAndUse(QStringLiteral("directEditButton"), [&](QDialog& panel) {
        // A Turn keeps the face of its axis, and nothing of the Align.
        panel.findChild<QToolButton*>(QStringLiteral("faces"))->click();
        Select(Face(body, {0, 0, 1}));
        Accept(panel, {{"kind", Kind(FaceEdit::Turn)}, {"axis", 1}, {"angle", 3}});
    });
    ExpectAdded(FeatureType::EditFaces, 4);
    EXPECT_TRUE(session.ListFeatures().back().toolBodyId.empty());
}

TEST_F(DesktopSmartEditTest, RatesOfTheCostAreInInchesAndKeptInMetric) {
    AddBox(25.4, 25.4, 25.4);
    ASSERT_TRUE(spark3d::document::SetUnit(session, spark3d::document::LengthUnit::Inch).ok);
    double before = 0.0;
    ClickAndUse(QStringLiteral("costButton"), [&](QDialog& panel) {
        auto* removal = panel.findChild<QDoubleSpinBox*>(QStringLiteral("removal"));
        before = removal->value();
        removal->setValue(2.0);
        Accept(panel);
    });
    ASSERT_TRUE(spark3d::document::SetUnit(session, spark3d::document::LengthUnit::Millimeter).ok);
    ClickAndUse(QStringLiteral("costButton"), [&](QDialog& panel) {
        auto* removal = panel.findChild<QDoubleSpinBox*>(QStringLiteral("removal"));
        EXPECT_NEAR(removal->value(), 2.0 * 16.387064, 0.01);
        removal->setValue(before * 16.387064);
        Accept(panel);
    });
}

TEST_F(DesktopSmartEditTest, SizesAreFoundInInches) {
    const auto body = AddBox(25.4, 25.4, 25.4);
    ASSERT_TRUE(spark3d::document::SetUnit(session, spark3d::document::LengthUnit::Inch).ok);
    bool isDone = false;
    ClickAndUse(QStringLiteral("parametersButton"), [&](QDialog& parameters) {
        QTimer::singleShot(0, &parameters, [&]() {
            auto* window = workspace.findChild<QDialog*>(QStringLiteral("goalDialog"));
            ASSERT_NE(window, nullptr);
            auto* sizes = window->findChild<QTableWidget*>(QStringLiteral("goalSizes"));
            EXPECT_EQ(sizes->item(2, 1)->text(), QStringLiteral("1"));
            sizes->item(2, 0)->setCheckState(Qt::Checked);
            window->findChild<QComboBox*>(QStringLiteral("goalMeasure0"))->setCurrentIndex(1);
            auto* value = window->findChild<QDoubleSpinBox*>(QStringLiteral("goalValue0"));
            EXPECT_NEAR(value->value(), 1.0, 1e-6);
            value->setValue(1.5);
            window->findChild<QPushButton*>(QStringLiteral("findSizes"))->click();
            EXPECT_NEAR(sizes->item(2, 4)->text().toDouble(), 1.5, 0.001);
            window->findChild<QPushButton*>(QStringLiteral("useSizes"))->click();
            isDone = true;
        });
        parameters.findChild<QPushButton*>(QStringLiteral("findSizesButton"))->click();
        parameters.accept();
    });
    EXPECT_TRUE(isDone);
    EXPECT_NEAR(Volume(body), 1.5 * 25.4 * 25.4 * 25.4, 20);
}

TEST_F(DesktopSmartEditTest, SizesAreFoundForAVolume) {
    const auto body = AddBox(60, 40, 20);
    bool isDone = false;
    ClickAndUse(QStringLiteral("parametersButton"), [&](QDialog& parameters) {
        QTimer::singleShot(0, &parameters, [&]() {
            auto* window = workspace.findChild<QDialog*>(QStringLiteral("goalDialog"));
            ASSERT_NE(window, nullptr);
            auto* sizes = window->findChild<QTableWidget*>(QStringLiteral("goalSizes"));
            ASSERT_EQ(sizes->rowCount(), 3);
            sizes->item(2, 0)->setCheckState(Qt::Checked);
            window->findChild<QComboBox*>(QStringLiteral("goalMeasure0"))->setCurrentIndex(1);
            auto* value = window->findChild<QDoubleSpinBox*>(QStringLiteral("goalValue0"));
            EXPECT_NEAR(value->value(), 48000, 0.1) << "starts with what the model has";
            value->setValue(60000);
            window->findChild<QPushButton*>(QStringLiteral("findSizes"))->click();
            EXPECT_NEAR(sizes->item(2, 4)->text().toDouble(), 25, 0.01) << window->findChild<QLabel*>(QStringLiteral("goalNote"))->text().toStdString();
            window->findChild<QPushButton*>(QStringLiteral("useSizes"))->click();
            isDone = true;
        });
        parameters.findChild<QPushButton*>(QStringLiteral("findSizesButton"))->click();
        parameters.accept();
    });
    EXPECT_TRUE(isDone);
    EXPECT_NEAR(Volume(body), 60000, 20);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(body), 48000, 1e-3);
}

TEST_F(DesktopSmartEditTest, VersionsAreComparedWithAFile) {
    const auto body = AddBox(60, 40, 20);
    const QString file = folder.filePath(QStringLiteral("older.SPARK"));
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), file.toStdString()));
    auto block = session.ListFeatures().front();
    block.parameters["dz"] = 25;
    ASSERT_TRUE(session.UpdateFeature(block).ok);
    workspace.RefreshFromDocument();
    bool isDone = false;
    PickFile(file);
    QTimer wait; // The panel opens after the file dialog has closed.
    QObject::connect(&wait, &QTimer::timeout, &workspace, [&]() {
        if (!OpenPanel()) {
            return;
        }
        wait.stop();
        auto& panel = *OpenPanel();
        const auto summary = [&panel]() { return panel.findChild<QLabel*>(QStringLiteral("summary"))->text(); };
        EXPECT_TRUE(summary().contains(QLocale().toString(12000))) << summary().toStdString();
        auto* values = panel.findChild<QListWidget*>(QStringLiteral("values"));
        EXPECT_EQ(values->count(), 1);
        EXPECT_TRUE(values->item(0)->text().contains(QStringLiteral("20 \u2192 25"))) << values->item(0)->text().toStdString();
        panel.findChild<QComboBox*>(QStringLiteral("which"))->setCurrentIndex(1);
        EXPECT_TRUE(values->item(0)->text().contains(QStringLiteral("25 \u2192 20"))) << values->item(0)->text().toStdString();
        isDone = true;
        panel.reject();
    });
    wait.start(10);
    Click(QStringLiteral("compareVersionsButton"));
    EXPECT_TRUE(isDone);
    EXPECT_NEAR(Volume(body), 60000, 1e-3) << "nothing changes";
}

TEST_F(DesktopSmartEditTest, TheCostKeepsThePricesOfTheShop) {
    Select(AddBox(60, 40, 20));
    QString first;
    ClickAndUse(QStringLiteral("costButton"), [&](QDialog& panel) {
        const auto cost = [&panel]() { return panel.findChild<QLabel*>(QStringLiteral("cost"))->text(); };
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("way"))->currentIndex(), 0);
        first = cost();
        EXPECT_FALSE(first.isEmpty());
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("hour"))->setValue(123);
        EXPECT_NE(cost(), first);
        panel.reject();
    });
    ClickAndUse(QStringLiteral("costButton"), [&](QDialog& panel) {
        EXPECT_DOUBLE_EQ(panel.findChild<QDoubleSpinBox*>(QStringLiteral("hour"))->value(), 123);
        panel.reject();
    });
}

TEST_F(DesktopSmartEditTest, ModelRulesAreEditedAndKept) {
    BlockWithHoles();
    ClickAndUse(QStringLiteral("modelRulesButton"), [&](QDialog& panel) {
        auto* findings = panel.findChild<QListWidget*>(QStringLiteral("findings"));
        const int before = findings->count();
        bool isDone = false;
        QTimer::singleShot(0, &panel, [&]() {
            auto* window = workspace.findChild<QDialog*>(QStringLiteral("rulesOfModel"));
            ASSERT_NE(window, nullptr);
            auto* rules = window->findChild<QTableWidget*>(QStringLiteral("modelRules"));
            window->findChild<QComboBox*>(QStringLiteral("newRule"))->setCurrentIndex(4);
            window->findChild<QPushButton*>(QStringLiteral("addRule"))->click();
            window->findChild<QPushButton*>(QStringLiteral("keepRules"))->click();
            EXPECT_FALSE(window->findChild<QLabel*>(QStringLiteral("rulesNote"))->text().isEmpty()) << "a rule needs its limit";
            rules->item(rules->rowCount() - 1, 1)->setText(QStringLiteral("8 12"));
            window->findChild<QPushButton*>(QStringLiteral("keepRules"))->click();
            isDone = true;
        });
        panel.findChild<QPushButton*>(QStringLiteral("editRules"))->click();
        EXPECT_TRUE(isDone);
        EXPECT_EQ(findings->count(), before + 2) << "two holes of 10 mm";
        findings->setCurrentRow(findings->count() - 1);
        panel.reject();
    });
    ClickAndUse(QStringLiteral("modelRulesButton"), [&](QDialog& panel) {
        EXPECT_GE(panel.findChild<QListWidget*>(QStringLiteral("findings"))->count(), 2) << "the rules stay";
        panel.reject();
    });
}

TEST_F(DesktopSmartEditTest, OverhangsOfferTheBestSide) {
    Select(AddBox(60, 40, 20));
    ClickAndUse(QStringLiteral("overhangButton"), [&](QDialog& panel) {
        EXPECT_GT(panel.findChild<QComboBox*>(QStringLiteral("up"))->count(), 6);
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("Needs support: 0.0 %"))) << Facts(panel).toStdString();
        panel.reject();
    });
}

#ifndef Q_OS_WIN
TEST_F(DesktopSmartEditTest, APartGoesToTheProgramOfThePrinter) {
    Select(AddBox(60, 40, 20));
    const QString program = folder.filePath(QStringLiteral("test-slicer"));
    const QString seen = folder.filePath(QStringLiteral("seen"));
    QFile script(program);
    ASSERT_TRUE(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\ncp \"$1\" '" + seen.toUtf8() + ".part' && mv '" + seen.toUtf8() + ".part' '" + seen.toUtf8() + "' && rm -r \"$(dirname \"$1\")\"\n");
    script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    script.close();
    // Folders of earlier parts go after a week.
    const auto old = std::filesystem::temp_directory_path() / "SPARK3D-print-test-old";
    const auto recent = std::filesystem::temp_directory_path() / "SPARK3D-print-test-recent";
    for (const auto& [place, days] : {std::pair{old, 8}, std::pair{recent, 6}}) {
        std::filesystem::create_directories(place);
        std::ofstream(place / "part.3mf") << "x";
        std::filesystem::last_write_time(place, std::filesystem::file_time_type::clock::now() - std::chrono::hours(24 * days));
    }
    ClickAndUse(QStringLiteral("sendToPrinterButton"), [&](QDialog& panel) {
        auto* choice = panel.findChild<QComboBox*>(QStringLiteral("program"));
        choice->setCurrentIndex(choice->count() - 1);
        PickFile(program);
        Accept(panel);
    });
    EXPECT_NE(status.find("test-slicer"), std::string::npos) << status;
    EXPECT_FALSE(std::filesystem::exists(old));
    EXPECT_TRUE(std::filesystem::exists(recent));
    std::filesystem::remove_all(recent);
    for (int i = 0; i < 200 && !QFile::exists(seen); ++i) {
        QTest::qWait(25);
    }
    QFile sent(seen);
    ASSERT_TRUE(sent.open(QIODevice::ReadOnly));
    EXPECT_EQ(sent.read(2), QByteArray("PK"));
    ClickAndUse(QStringLiteral("sendToPrinterButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("program"))->currentText(), QStringLiteral("test-slicer")) << "the choice stays";
        panel.reject();
    });
}
#endif

TEST_F(DesktopSmartEditTest, SuggestedTolerancesAreAdded) {
    BlockWithHoles();
    std::size_t left = 0;
    ClickAndUse(QStringLiteral("suggestTolerancesButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("suggestions"));
        ASSERT_GE(list->count(), 5);
        left = static_cast<std::size_t>(list->count()) - 1;
        list->item(list->count() - 1)->setCheckState(Qt::Unchecked);
        Accept(panel);
    });
    const auto set = spark3d::mbd::Parse(session.Record(spark3d::mbd::kAnnotationsRecord));
    ASSERT_TRUE(set) << set.error;
    EXPECT_EQ(set.value.items.size(), left) << "The one without its check mark is left out";
}

} // namespace
