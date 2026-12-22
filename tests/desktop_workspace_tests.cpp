#include "desktop_test_fixture.hpp"

#include <QSettings>

namespace {

TEST_F(DesktopWorkspaceTest, StressFieldIsDisabledWhileThereAreNoSolverResults) {
    const auto* button = workspace.findChild<QToolButton*>(QStringLiteral("stressFieldButton"));
    ASSERT_NE(button, nullptr);
    EXPECT_FALSE(button->isEnabled());
    EXPECT_FALSE(button->toolTip().isEmpty());
}

TEST_F(DesktopWorkspaceTest, RevolveUsesTheAngleTheUserTypes) {
    ClickAndAccept(QStringLiteral("revolveButton"), {{"width", 10.0}, {"height", 20.0}, {"angle", 90.0}});
    ExpectAdded(FeatureType::RevolveRect, 1);
    EXPECT_NEAR(Volume(LastBody()), kPi * 100.0 * 20.0 / 4.0, 1.0e-3);
}

TEST_F(DesktopWorkspaceTest, LoftUsesTheRadiiTheUserTypes) {
    ClickAndAccept(
        QStringLiteral("loftButton"), {{"radiusBottom", 30.0}, {"radiusTop", 15.0}, {"height", 40.0}});
    ExpectAdded(FeatureType::LoftCircles, 1);
    const double expected = kPi * 40.0 / 3.0 * (30.0 * 30.0 + 30.0 * 15.0 + 15.0 * 15.0);
    EXPECT_NEAR(Volume(LastBody()), expected, expected * 1.0e-3);
}

TEST_F(DesktopWorkspaceTest, CommandsThatMakeBodiesPlaceThemSideBySide) {
    Click(QStringLiteral("boxButton"));
    ExpectAdded(FeatureType::Box, 1);
    Click(QStringLiteral("cylinderButton"));
    ExpectAdded(FeatureType::Cylinder, 2);
    ClickAndAccept(QStringLiteral("sweepButton"), {{"radius", 4}, {"length", 50}, {"rise", 10}});
    ExpectAdded(FeatureType::Sweep, 3);
    ClickAndAccept(QStringLiteral("loftButton"), {{"radiusBottom", 60}});
    ExpectAdded(FeatureType::LoftCircles, 4);
    ClickAndAccept(QStringLiteral("loftSurfaceButton"), {{"radiusTop", 25}});
    ExpectAdded(FeatureType::LoftSurface, 5);
    ClickAndAccept(QStringLiteral("sheetFaceButton"), {{"width", 50}});
    ExpectAdded(FeatureType::SheetMetalFace, 6);
    ClickAndAccept(QStringLiteral("fastenerButton"), {{"type", 2}, {"diameter", 10}});
    ExpectAdded(FeatureType::Fastener, 7);
    ClickAndAccept(QStringLiteral("placeButton"), {{"kind", 1}});
    ExpectAdded(FeatureType::Cylinder, 8);

    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 8u);
    for (std::size_t i = 1; i < bodies.size(); ++i) {
        EXPECT_GT(bodies[i].bounds.min.x, bodies[i - 1].bounds.max.x) << bodies[i].name;
    }
}

TEST_F(DesktopWorkspaceTest, HoleDrillsTheSelectedFace) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("holeButton"), {{"diameter", 8}, {"extent", 1}, {"offsetU", 5}});
    ExpectAdded(FeatureType::Hole, 2);
    EXPECT_NEAR(Volume(box), 32000.0 - kPi * 16.0 * 20.0, 1.0e-3);
}

TEST_F(DesktopWorkspaceTest, FirstFaceOfABodyCanBeUsed) {
    const auto box = AddBox(40, 40, 20);
    const auto first = session.ListFaces(box).front();
    ASSERT_EQ(first.currentIndex, 0);
    Select(first.id);
    ClickAndAccept(QStringLiteral("draftButton"), {{"angle", 5}});
    ExpectAdded(FeatureType::Draft, 2);
    EXPECT_EQ(session.ListFeatures().back().targetFaceId, first.id);
    EXPECT_GT(std::abs(Volume(box) - 32000.0), 1.0);

    Select(session.ListFaces(box).front().id);
    ClickAndAccept(QStringLiteral("extendButton"));
    ExpectAdded(FeatureType::ExtendSurface, 3);
    ClickAndAccept(QStringLiteral("thickenButton"));
    ExpectAdded(FeatureType::ThickenFace, 4);
}

TEST_F(DesktopWorkspaceTest, RibAndThreadUseTheSelectedFace) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("ribButton"), {{"length", 20}, {"thickness", 2}, {"depth", 5}});
    ExpectAdded(FeatureType::Rib, 2);
    EXPECT_NEAR(Volume(box), 32200.0, 1.0e-3);

    Click(QStringLiteral("cylinderButton"));
    Select(RoundFace(LastBody()));
    ClickAndAccept(QStringLiteral("threadButton"), {{"pitch", 2}, {"length", 30}});
    ExpectAdded(FeatureType::Thread, 4);
    EXPECT_NE(status.find("smooth"), std::string::npos); // It says that the solid is unchanged.
}

TEST_F(DesktopWorkspaceTest, PatternsAndMirrorChangeTheSelectedBody) {
    AddBox(10, 10, 10);
    const auto second = AddBox(10, 10, 10, {100, 0, 0});
    Select(second);
    ClickAndAccept(QStringLiteral("rectangularPatternButton"),
                   {{"countX", 2}, {"spacingX", 20}, {"countY", 3}, {"spacingY", 20}});
    ExpectAdded(FeatureType::PatternRectangular, 3);
    EXPECT_NEAR(Volume(second), 6000.0, 1.0e-3);

    ClickAndAccept(QStringLiteral("workPlaneButton"), {{"base", 2}, {"offset", 20}});
    ExpectAdded(FeatureType::WorkPlane, 4);
    ClickAndAccept(QStringLiteral("mirrorButton"), {{"plane", 3}}); // The new work plane
    ExpectAdded(FeatureType::Mirror, 5);
    EXPECT_NEAR(session.GetBodyBoundingBox(second).value.max.z, 40.0, 1.0e-3);

    ClickAndAccept(QStringLiteral("workAxisButton"), {{"base", 2}, {"x", 300}});
    ExpectAdded(FeatureType::WorkAxis, 6);
    ClickAndAccept(QStringLiteral("circularPatternButton"), {{"count", 2}, {"axis", 3}});
    ExpectAdded(FeatureType::PatternCircular, 7);
    EXPECT_NEAR(session.GetBodyBoundingBox(second).value.max.x, 500.0, 1.0e-3);

    ClickAndAccept(QStringLiteral("workPointButton"), {{"x", 1}});
    ExpectAdded(FeatureType::WorkPoint, 8);
    EXPECT_NEAR(Volume("body_1"), 1000.0, 1.0e-3);
}

TEST_F(DesktopWorkspaceTest, ConstraintsAndJointsMoveABody) {
    const auto a = AddBox(40, 40, 20);
    const auto b = AddBox(10, 10, 10, {100, 0, 50});
    Select(Face(a, up));
    ClickAndAccept(QStringLiteral("constrainButton"), {{"offset", 3}});
    ExpectAdded(FeatureType::Mate, 3);
    EXPECT_NEAR(session.GetBodyBoundingBox(b).value.min.z, 23.0, 1.0e-6);

    ASSERT_TRUE(session.Undo().ok);
    ClickAndAccept(QStringLiteral("jointButton"));
    ExpectAdded(FeatureType::Joint, 3);
    const auto box = session.GetBodyBoundingBox(b).value;
    EXPECT_NEAR(0.5 * (box.min.x + box.max.x), 20.0, 1.0e-6);
}

TEST_F(DesktopWorkspaceTest, SheetMetalBendsAreAddedToTheSheet) {
    ClickAndAccept(QStringLiteral("sheetFaceButton"), {{"width", 50}, {"length", 100}});
    const auto sheet = LastBody();
    Select(EdgeAt(sheet, {100, 25, 2}));
    Select(EdgeAt(sheet, {50, 0, 2}), true);
    ClickAndAccept(QStringLiteral("sheetFlangeButton"), {{"length", 30}});
    ExpectAdded(FeatureType::SheetMetalFlange, 2);
    EXPECT_NEAR(session.GetBodyBoundingBox(sheet).value.max.z, 30.0, 1.0e-3);
    EXPECT_DOUBLE_EQ(session.ListFeatures().back().parameters.at("bendRadius"), 2.0);

    Select(sheet);
    ClickAndUse(QStringLiteral("flatPatternButton"), [&](QDialog& window) {
        const auto* table = window.findChild<QTableWidget*>(QStringLiteral("bendTable"));
        ASSERT_NE(table, nullptr);
        ASSERT_EQ(table->rowCount(), 2);
        EXPECT_EQ(table->item(0, 0)->text().toStdString(), "Flange1");
        EXPECT_FALSE(window.grab().isNull());
        window.reject();
    });
    EXPECT_TRUE(Export(QStringLiteral("flatPatternDxfButton"), QStringLiteral("flat.dxf")).contains("BEND_UP"));

    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();
    Select(EdgeAt(sheet, {100, 25, 2}));
    ClickAndAccept(QStringLiteral("sheetHemButton"), {{"kind", 3}, {"length", 20}});
    ExpectAdded(FeatureType::SheetMetalHem, 2);
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

TEST_F(DesktopWorkspaceTest, SurfaceCommandsWorkOnSurfaces) {
    const auto box = AddBox(40, 30, 20);
    for (const auto& face : session.ListFaces(box)) {
        Select(face.id);
        Click(QStringLiteral("patchButton"));
    }
    ExpectAdded(FeatureType::BoundaryPatch, 7);
    Click(QStringLiteral("stitchButton"));
    ExpectAdded(FeatureType::StitchSurfaces, 8);
    EXPECT_NE(status.find("into a solid"), std::string::npos) << status;
    EXPECT_EQ(session.ListBodies().size(), 2u);

    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("extendButton"), {{"distance", 10}});
    Select(LastBody());
    ClickAndAccept(QStringLiteral("trimButton"), {{"tool", 0}});
    // The box only touches the surface from below, so either result must be honest.
    EXPECT_EQ(session.ListFeatures().size() == 10u, Error().empty());
}

TEST_F(DesktopWorkspaceTest, CommandsAskForWhatTheyNeedAndChangeNothing) {
    const char* const names[] = {
        "extrudeButton", "holeButton", "filletButton", "chamferButton", "shellButton",
        "deleteFaceButton", "draftButton", "threadButton", "ribButton", "rectangularPatternButton",
        "circularPatternButton", "mirrorButton", "sheetFlangeButton", "sheetHemButton", "patchButton",
        "extendButton", "trimButton", "stitchButton", "thickenButton"};
    AddBox(10, 10, 10);
    AddBox(10, 10, 10, {50, 0, 0}); // With two bodies, a command must not pick one by itself.
    for (const char* name : names) {
        bool asked = false;
        QTimer::singleShot(0, [&]() {
            if (auto* panel = OpenDialog()) {
                asked = !panel->findChild<QPushButton*>(QStringLiteral("okButton"))->isEnabled();
                panel->reject();
            }
        });
        Click(QString::fromLatin1(name));
        QApplication::processEvents();
        EXPECT_TRUE(asked || Error().find("irst") != std::string::npos) << name << ": " << Error();
        EXPECT_EQ(session.ListFeatures().size(), 2u) << name;
    }
}

TEST_F(DesktopWorkspaceTest, UnfinishedCommandsNeverReportSuccess) {
    Run("model.not_there_yet");
    EXPECT_NE(status.find("not available"), std::string::npos) << status;
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopWorkspaceTest, ARefusedCommandShowsTheReason) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("holeButton"), {{"offsetU", 500}});
    EXPECT_NE(Error().find("does not touch"), std::string::npos) << Error();
    EXPECT_EQ(status, Error());
    EXPECT_EQ(session.ListFeatures().size(), 1u);
    Click(QStringLiteral("undoButton"));
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopWorkspaceTest, StlHoldsEveryBody) {
    AddBox(10, 10, 10);
    AddBox(10, 10, 10, {50, 0, 0});
    const QByteArray stl = Export(QStringLiteral("exportStlButton"), QStringLiteral("part.stl"));
    // Binary STL: 80 bytes of header, then the number of triangles. A box has 12.
    ASSERT_EQ(stl.size(), 84 + 24 * 50);
    EXPECT_EQ(qFromLittleEndian<quint32>(stl.constData() + 80), 24u);
}

TEST_F(DesktopWorkspaceTest, FlatPatternFollowsTheSelectedSheet) {
    AddBox(10, 10, 10);
    ClickAndAccept(QStringLiteral("sheetFaceButton"), {{"width", 70}, {"length", 90}});
    Select(LastBody());
    const QByteArray plain = Export(QStringLiteral("flatPatternDxfButton"), QStringLiteral("a.dxf"));
    EXPECT_NE(status.find("90.00 × 70.00"), std::string::npos) << status;

    Select(EdgeAt(LastBody(), {90, 35, 2}));
    ClickAndAccept(QStringLiteral("sheetFlangeButton"), {{"length", 30}});
    Select(LastBody());
    const QByteArray bent = Export(QStringLiteral("flatPatternDxfButton"), QStringLiteral("b.dxf"));
    // The flat 90 mm, the bend allowance pi / 2 * (R + K * T) = 4.52, and the rest of the flange,
    // 30 - (R + T) = 26, with R = T = 2.
    EXPECT_NE(status.find("120.52 × 70.00"), std::string::npos) << status;
    EXPECT_GT(bent.size(), plain.size());
}

TEST_F(DesktopWorkspaceTest, FlatPatternIsRefusedWhenItWouldBeWrong) {
    ClickAndAccept(QStringLiteral("sheetFaceButton"));
    Select(Face(LastBody(), up));
    ClickAndAccept(QStringLiteral("ribButton"));
    Select(LastBody());
    Click(QStringLiteral("flatPatternDxfButton"));
    EXPECT_NE(Error().find("not a sheet of the same thickness"), std::string::npos) << Error();
}

TEST_F(DesktopWorkspaceTest, WorkInstructionsStateTheChosenMaterial) {
    AddBox(10, 10, 10);
    auto* material = workspace.findChild<QComboBox*>(QStringLiteral("materialChoice"));
    ASSERT_NE(material, nullptr);
    material->setCurrentText(QStringLiteral("Polycarbonate"));
    const QByteArray html = Export(QStringLiteral("exportHtmlButton"), QStringLiteral("bracket.html"));
    EXPECT_TRUE(html.contains("Polycarbonate"));
    EXPECT_FALSE(html.contains("Aluminum"));
    EXPECT_TRUE(html.contains("bracket"));
}

TEST_F(DesktopWorkspaceTest, DrawingAndPdfAreWritten) {
    AddBox(2000, 10, 10); // Larger than the sheet
    EXPECT_TRUE(Export(QStringLiteral("exportDrawingButton"), QStringLiteral("d.pdf")).startsWith("%PDF"));
    EXPECT_TRUE(Export(QStringLiteral("exportPdfButton"), QStringLiteral("w.pdf")).startsWith("%PDF"));
}

TEST_F(DesktopWorkspaceTest, ExportsNeedABody) {
    for (const char* name : {"exportStlButton", "exportDrawingButton", "exportDrawingDxfButton", "baseViewsButton", "exportHtmlButton", "exportPdfButton",
                             "mbomButton", "storyboardButton"}) {
        status.clear();
        Click(QString::fromLatin1(name));
        EXPECT_NE(status.find("Add a body first"), std::string::npos) << name << ": " << status;
    }
}

TEST_F(DesktopWorkspaceTest, CancellingTheStoryboardMakesNone) {
    for (int i = 0; i < 6; ++i) {
        AddBox(10, 10, 10, {i * 20.0, 0, 0});
    }
    QTimer::singleShot(0, [&]() {
        auto* progress = workspace.findChild<QProgressDialog*>(QStringLiteral("sequenceProgress"));
        ASSERT_NE(progress, nullptr);
        progress->findChild<QPushButton*>()->click();
    });
    Click(QStringLiteral("storyboardButton"));
    EXPECT_NE(status.find("Cancelled"), std::string::npos) << status;
}

TEST_F(DesktopWorkspaceTest, SavedDocumentCanBeReopened) {
    const auto box = AddBox(40, 40, 20);
    auto* material = workspace.findChild<QComboBox*>(QStringLiteral("materialChoice"));
    material->setCurrentText(QStringLiteral("Polycarbonate"));
    EXPECT_TRUE(workspace.IsModified());
    const QString path = folder.filePath(QStringLiteral("bracket.spark3d"));
    PickFile(folder.filePath(QStringLiteral("bracket"))); // The dialog adds the extension.
    Run("file.save");
    ASSERT_TRUE(QFileInfo::exists(path)) << status;
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(title, "bracket");

    AddBox(10, 10, 10);
    EXPECT_EQ(title, "bracket *");
    Run("edit.undo");
    EXPECT_EQ(title, "bracket"); // Back at the saved content
    AddBox(10, 10, 10);
    Run("file.save"); // Asks for no name this time
    EXPECT_FALSE(workspace.IsModified()) << status;

    Run("file.new");
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_EQ(material->currentText(), QStringLiteral("Generic"));
    PickFile(path);
    Run("file.open");
    EXPECT_EQ(session.ListBodies().size(), 2u) << status;
    EXPECT_NEAR(Volume(box), 32000.0, 1.0e-6);
    EXPECT_EQ(material->currentText(), QStringLiteral("Polycarbonate"));
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_FALSE(session.CanUndo());
}

TEST_F(DesktopWorkspaceTest, UnsavedChangesAreNotLostWithoutAsking) {
    AddBox(10, 10, 10);
    Answer(QMessageBox::Cancel);
    Run("file.new");
    EXPECT_EQ(session.ListBodies().size(), 1u);

    // Save, but then cancel the file dialog: the document has to stay.
    Answer(QMessageBox::Save, []() {
        QTimer::singleShot(0, []() { qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject(); });
    });
    Run("file.new");
    EXPECT_EQ(session.ListBodies().size(), 1u);

    Answer(QMessageBox::Discard);
    Run("file.new");
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_TRUE(workspace.ConfirmDiscard()); // Nothing to ask about
}

TEST_F(DesktopWorkspaceTest, FailedOpenKeepsTheDocument) {
    AddBox(10, 10, 10);
    for (const char* name : {"broken.spark3d", "broken.step", "notes.txt"}) {
        const QString path = folder.filePath(QString::fromLatin1(name));
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write("not a model");
        file.close();
        Answer(QMessageBox::Ok);
        EXPECT_FALSE(workspace.OpenFile(path)) << name;
        EXPECT_NE(Error().find("was not opened"), std::string::npos) << Error();
        EXPECT_EQ(session.ListBodies().size(), 1u);
    }
}

TEST_F(DesktopWorkspaceTest, StepFileIsImportedAndSavedAsItsOwnDocument) {
    AddBox(40, 40, 20);
    AddBox(10, 10, 10, {100, 0, 0});
    const QString step = folder.filePath(QStringLiteral("two.step"));
    PickFile(step);
    workspace.findChild<QAction*>(QStringLiteral("exportStepAction"))->trigger();
    ASSERT_TRUE(QFileInfo::exists(step)) << status;

    ASSERT_TRUE(workspace.OpenFile(step)) << status;
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 2u);
    EXPECT_NEAR(bodies[0].volume + bodies[1].volume, 33000.0, 1.0e-3);
    EXPECT_NEAR(std::max(bodies[0].bounds.max.x, bodies[1].bounds.max.x), 110.0, 1.0e-3);
    Select(Face(bodies[0].id, up));
    ClickAndAccept(QStringLiteral("holeButton"), {{"extent", 1}});
    EXPECT_EQ(session.ListFeatures().size(), 3u) << Error();

    const QString path = folder.filePath(QStringLiteral("two.spark3d"));
    PickFile(path); // Save must not write over the STEP file.
    Run("file.save");
    ASSERT_TRUE(QFileInfo::exists(path)) << status;
    EXPECT_TRUE(workspace.OpenFile(path)) << status;
    EXPECT_EQ(session.ListBodies().size(), 2u);
}

TEST_F(DesktopWorkspaceTest, RegistryShortcutsRunTheirCommands) {
    workspace.show();
    workspace.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&workspace));
    AddBox(40, 40, 20);
    QTest::keyClick(&workspace, Qt::Key_Z, Qt::ControlModifier);
    EXPECT_TRUE(session.ListBodies().empty()) << status;
    QTest::keyClick(&workspace, Qt::Key_Y, Qt::ControlModifier);
    EXPECT_EQ(session.ListBodies().size(), 1u) << status;
    QString opened;
    QTimer::singleShot(0, [&]() {
        if (auto* panel = OpenDialog()) {
            opened = panel->windowTitle();
            QTest::keyClick(panel, Qt::Key_Escape);
        }
    });
    QTest::keyClick(&workspace, Qt::Key_F);
    QApplication::processEvents();
    EXPECT_EQ(opened, QStringLiteral("Fillet")) << status;

    // A key may mean one thing in a sketch and another in the model, as in other CAD programs.
    std::map<QString, QString> model;
    std::map<QString, QString> sketch;
    for (const auto* action : workspace.actions()) {
        const bool inSketch = action->objectName().startsWith(QStringLiteral("sketch.")) && !action->isEnabled();
        for (const auto& shortcut : action->shortcuts()) {
            const QString key = shortcut.toString();
            EXPECT_TRUE((inSketch ? sketch : model).emplace(key, action->objectName()).second)
                << key.toStdString() << " is used twice";
        }
    }
    EXPECT_GT(model.size(), 20u);
    EXPECT_FALSE(workspace.findChild<QAction*>(QStringLiteral("sketch.finish"))->isEnabled());
}

TEST_F(DesktopWorkspaceTest, MeshWritesAFileAndReportsItsSize) {
    auto* button = workspace.findChild<QToolButton*>(QStringLiteral("meshButton"));
    ASSERT_NE(button, nullptr);
    if (!button->isEnabled()) {
        GTEST_SKIP() << "built without Gmsh";
    }
    AddBox(20, 20, 20);
    const QString file = folder.filePath(QStringLiteral("part.inp"));
    QTimer::singleShot(0, [&]() {
        auto* settings = OpenDialog();
        ASSERT_NE(settings, nullptr);
        settings->findChild<QDoubleSpinBox*>(QStringLiteral("size"))->setValue(10.0);
        QTimer::singleShot(0, [&]() {
            auto* save = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(save, nullptr);
            save->selectFile(file);
            static_cast<QDialog*>(save)->accept();
        });
        settings->accept();
    });
    Click(QStringLiteral("meshButton"));
    EXPECT_TRUE(QFileInfo(file).size() > 0) << status;
    EXPECT_NE(status.find("nodes"), std::string::npos) << status;
}

} // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    const QTemporaryDir settings; // The tests must not touch the settings of the person who runs them.
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
