#include "cadir_part.hpp"
#include "desktop_test_fixture.hpp"

#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <QCheckBox>
#include <QListWidget>

#include <cmath>
#include <numbers>

namespace {

namespace kernel = spark3d::kernel;

/// Files of other programs: opening, importing, converting and exporting them.
class DesktopFilesTest : public DesktopWorkspaceTest {
protected:
    /// Writes a box of 10 x 20 x 30 as an STL file. `triangles` below 12 leaves a gap.
    QString BoxStl(int triangles = 12) {
        const int corners[12][3] = {{0, 2, 3}, {0, 3, 1}, {4, 5, 7}, {4, 7, 6}, {0, 1, 5}, {0, 5, 4},
                                    {2, 6, 7}, {2, 7, 3}, {0, 4, 6}, {0, 6, 2}, {1, 3, 7}, {1, 7, 5}};
        QByteArray text = "solid box\n";
        for (int i = 0; i < triangles; ++i) {
            text += "facet normal 0 0 0\nouter loop\n";
            for (const int c : corners[i]) {
                text += "vertex " + QByteArray::number(c & 1 ? 10 : 0) + ' ' + QByteArray::number(c & 2 ? 20 : 0) + ' ' +
                        QByteArray::number(c & 4 ? 30 : 0) + '\n';
            }
            text += "endloop\nendfacet\n";
        }
        QFile file(folder.filePath(QStringLiteral("box.stl")));
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(text + "endsolid box\n");
        return file.fileName();
    }

    /// Runs `use` on the panel or window that opens next.
    void WithDialog(const std::function<void(QDialog&)>& use, int tries = 200) {
        QTimer::singleShot(10, [this, use, tries]() {
            auto* dialog = OpenDialog();
            if ((!dialog || qobject_cast<QFileDialog*>(dialog) || qobject_cast<QMessageBox*>(dialog)) && tries > 0) {
                WithDialog(use, tries - 1);
                return;
            }
            ASSERT_NE(dialog, nullptr);
            use(*dialog);
        });
    }

    void Import(const QString& file, const std::map<QString, double>& values) {
        WithDialog([this, values](QDialog& dialog) { Accept(dialog, values); });
        ImportHere(file);
    }

    struct Part {
        const char* material;
        double density;
    };
    /// Writes orange boxes of 10 x 10 x 10 next to each other.
    QString LooksStep(const std::vector<Part>& parts) {
        spark3d::io::AssemblyDocument doc;
        double x = 0.0;
        for (const auto& part : parts) {
            spark3d::io::AssemblyNode node;
            node.name = "Block";
            node.shape = kernel::KernelAdapter::MakeBox(10.0, 10.0, 10.0, {x, 0.0, 0.0}).value;
            node.hasColor = true;
            node.color = {1.0, 0.5, 0.0, 1.0};
            node.material = part.material;
            node.density = part.density;
            doc.roots.push_back(std::move(node));
            x += 20.0;
        }
        const QString file = folder.filePath(QStringLiteral("looks.step"));
        const auto written = spark3d::io::IoPipeline::ExportStep(doc, file.toStdString());
        EXPECT_TRUE(written) << written.error;
        return file;
    }
    void ExpectOrange(const std::string& body) const {
        const auto colors = spark3d::document::ReadBrowserNotes(session).bodyColors;
        ASSERT_TRUE(colors.contains(body));
        EXPECT_NEAR(colors.at(body)[0], 1.0, 0.002);
        EXPECT_NEAR(colors.at(body)[1], 0.5, 0.002);
        EXPECT_NEAR(colors.at(body)[2], 0.0, 0.002);
    }

    bool IsMesh(const std::string& body) const { return kernel::IsMesh(session.GetBodyShape(body).value); }
};

TEST_F(DesktopFilesTest, MeshIsImportedAsASolidInOneStep) {
    AddBox(5, 5, 5, {100, 0, 0});
    Import(BoxStl(), {});
    ASSERT_EQ(session.ListBodies().size(), 2u) << Error();
    EXPECT_FALSE(IsMesh(LastBody()));
    EXPECT_NEAR(Volume(LastBody()), 6000.0, 1.0e-6);
    EXPECT_EQ(session.ListBodies().back().name, "box");

    Select(Face(LastBody(), {0, 0, 1}));
    ClickAndAccept(QStringLiteral("holeButton"), {{"extent", 1}});
    EXPECT_LT(Volume(session.ListBodies()[1].id), 6000.0) << Error();
    Run("edit.undo");
    Run("edit.undo");
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

TEST_F(DesktopFilesTest, UnitOfTheFileIsAsked) {
    PickFile(BoxStl());
    WithDialog([this](QDialog& dialog) {
        const auto* size = dialog.findChild<QLabel*>(QStringLiteral("meshSize"));
        ASSERT_NE(size, nullptr);
        const QString before = size->text();
        dialog.findChild<QComboBox*>(QStringLiteral("unit"))->setCurrentIndex(3);
        EXPECT_NE(size->text(), before);
        EXPECT_TRUE(size->text().contains(QStringLiteral("254"))) << size->text().toStdString();
        Accept(dialog);
    });
    Click(QStringLiteral("importButton"));
    ASSERT_EQ(session.ListBodies().size(), 1u) << Error();
    EXPECT_NEAR(Volume(LastBody()), 6000.0 * 25.4 * 25.4 * 25.4, 1.0);
}

TEST_F(DesktopFilesTest, MeshIsConvertedLater) {
    Import(BoxStl(), {{"result", 1}});
    ASSERT_EQ(session.ListBodies().size(), 1u) << Error();
    ASSERT_TRUE(IsMesh(LastBody()));
    EXPECT_NEAR(Volume(LastBody()), 6000.0, 1.0e-6);

    Select(session.ListFaces(LastBody()).front().id);
    Click(QStringLiteral("meshToSolidButton"));
    EXPECT_FALSE(IsMesh(LastBody())) << Error();
    EXPECT_EQ(session.ListFaces(LastBody()).size(), 6u);
    Run("edit.undo");
    EXPECT_TRUE(IsMesh(LastBody()));

    AddBox(5, 5, 5, {100, 0, 0});
    Select(Face(LastBody(), {0, 0, 1}));
    Click(QStringLiteral("meshToSolidButton"));
    EXPECT_NE(Error().find("is not a mesh"), std::string::npos) << Error();
}

TEST_F(DesktopFilesTest, AFineMeshBecomesASolidWhileAWindowWaits) {
    const auto mesh = spark3d::kernel::MeshFromShape(KernelAdapter::MakeSphere(10).value, 0.002);
    ASSERT_TRUE(mesh.ok) << mesh.error;
    ASSERT_GT(mesh.value.corners.size(), 10000u);
    spark3d::document::FeatureNode body;
    body.type = spark3d::document::FeatureType::ImportedBody;
    body.importedBrep = std::make_shared<const std::string>(
        KernelAdapter::SerializeBrep(spark3d::kernel::MakeMeshShape(mesh.value).value).value);
    ASSERT_TRUE(session.AddFeature(body).ok);
    workspace.RefreshFromDocument();
    ASSERT_TRUE(IsMesh(LastBody()));
    Select(session.ListFaces(LastBody()).front().id);
    ClickAndAccept(QStringLiteral("meshToSolidButton"), {});
    EXPECT_FALSE(IsMesh(LastBody())) << Error();
    EXPECT_EQ(session.ListFaces(LastBody()).size(), 1u);
}

TEST_F(DesktopFilesTest, MeshWithAGapStaysAMeshAndSaysWhy) {
    Import(BoxStl(11), {});
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_TRUE(IsMesh(LastBody()));
    EXPECT_NE(Error().find("gap"), std::string::npos) << Error();
}

TEST_F(DesktopFilesTest, SmallGapsAreClosedAndCounted) {
    // The triangle 0 2 3 of the box with a small triangle cut out of it
    const QByteArray sides = "f 1 3 10\nf 1 10 9\nf 3 4 11\nf 3 11 10\nf 4 1 9\nf 4 9 11\n"
                             "f 1 4 2\nf 5 6 8\nf 5 8 7\nf 1 2 6\nf 1 6 5\nf 3 7 8\nf 3 8 4\n"
                             "f 1 5 7\nf 1 7 3\nf 2 4 8\nf 2 8 6\n";
    const QByteArray corners = "v 0 0 0\nv 10 0 0\nv 0 20 0\nv 10 20 0\nv 0 0 30\nv 10 0 30\nv 0 20 30\nv 10 20 30\n"
                               "v 3 12 0\nv 3 14 0\nv 4 14 0\n";
    QFile file(folder.filePath(QStringLiteral("scan.obj")));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write(corners + sides);
    file.close();
    QString said;
    QObject::connect(&workspace, &spark3d::ui::desktop::DesktopWorkspace::StatusMessage, &workspace,
                     [&said](const QString& text) { said = text; });
    Import(file.fileName(), {});
    ASSERT_EQ(session.ListBodies().size(), 1u) << Error();
    EXPECT_FALSE(IsMesh(LastBody())) << Error();
    EXPECT_NEAR(Volume(LastBody()), 6000.0, 1.0e-6);
    EXPECT_TRUE(said.contains(QStringLiteral("Gaps closed: 1."))) << said.toStdString();

    Run("edit.undo");
    Import(file.fileName(), {{"result", 1}});
    ASSERT_TRUE(IsMesh(LastBody()));
    said.clear();
    Click(QStringLiteral("meshToSolidButton"));
    EXPECT_FALSE(IsMesh(LastBody())) << Error();
    EXPECT_TRUE(said.contains(QStringLiteral("Gaps closed: 1."))) << said.toStdString();
}

TEST_F(DesktopFilesTest, DetailedScanIsSimplifiedToASolid) {
    // A ball with more triangles than a solid may have faces
    constexpr int kAround = 180;
    constexpr int kRings = 70;
    QByteArray text = "v 0 0 10\nv 0 0 -10\n";
    for (int ring = 1; ring < kRings; ++ring) {
        for (int i = 0; i < kAround; ++i) {
            const double tilt = std::numbers::pi * ring / kRings;
            const double turn = 2.0 * std::numbers::pi * i / kAround;
            const double radius = 10.0 + 0.01 * ((7 * i + 3 * ring) % 5); // Rough, so that no two triangles are flat
            text += "v " + QByteArray::number(radius * std::sin(tilt) * std::cos(turn), 'g', 9) + ' ' +
                    QByteArray::number(radius * std::sin(tilt) * std::sin(turn), 'g', 9) + ' ' +
                    QByteArray::number(radius * std::cos(tilt), 'g', 9) + '\n';
        }
    }
    const auto corner = [](int ring, int i) {
        const int at = ring == 0 ? 1 : ring == kRings ? 2 : 3 + (ring - 1) * kAround + i % kAround;
        return QByteArray::number(at) + ' ';
    };
    for (int ring = 0; ring < kRings; ++ring) {
        for (int i = 0; i < kAround; ++i) {
            if (ring > 0) {
                text += "f " + corner(ring, i) + corner(ring + 1, i) + corner(ring, i + 1) + '\n';
            }
            if (ring < kRings - 1) {
                text += "f " + corner(ring, i + 1) + corner(ring + 1, i) + corner(ring + 1, i + 1) + '\n';
            }
        }
    }
    QFile file(folder.filePath(QStringLiteral("ball.obj")));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write(text);
    file.close();
    QString said;
    QObject::connect(&workspace, &spark3d::ui::desktop::DesktopWorkspace::StatusMessage, &workspace,
                     [&said](const QString& message) { said = message; });

    // A solid needs fewer triangles, and a mesh does not.
    WithDialog([this](QDialog& dialog) {
        const auto* simplify = dialog.findChild<QCheckBox*>(QStringLiteral("simplify"));
        const auto* size = dialog.findChild<QLabel*>(QStringLiteral("meshSize"));
        ASSERT_NE(simplify, nullptr);
        EXPECT_TRUE(simplify->isChecked());
        EXPECT_TRUE(size->text().contains(QStringLiteral("limit"))) << size->text().toStdString();
        dialog.findChild<QComboBox*>(QStringLiteral("result"))->setCurrentIndex(1);
        EXPECT_FALSE(simplify->isChecked());
        EXPECT_FALSE(size->text().contains(QStringLiteral("limit"))) << size->text().toStdString();
        Accept(dialog);
    });
    ImportHere(file.fileName());
    ASSERT_EQ(session.ListBodies().size(), 1u) << Error();
    ASSERT_TRUE(IsMesh(LastBody()));
    const double volume = Volume(LastBody());
    EXPECT_FALSE(said.contains(QStringLiteral("Simplified"))) << said.toStdString();

    ClickAndAccept(QStringLiteral("meshToSolidButton"), {{"triangles", 800}});
    ASSERT_FALSE(IsMesh(LastBody())) << Error();
    EXPECT_LE(session.ListFaces(LastBody()).size(), 800u);
    EXPECT_NEAR(Volume(LastBody()), volume, 0.02 * volume);
    EXPECT_TRUE(said.contains(QStringLiteral("Simplified from "))) << said.toStdString();
    Run("edit.undo");
    EXPECT_TRUE(IsMesh(LastBody()));
    Run("edit.undo");

    Import(file.fileName(), {{"triangles", 600}});
    ASSERT_EQ(session.ListBodies().size(), 1u) << Error();
    EXPECT_FALSE(IsMesh(LastBody())) << Error();
    EXPECT_NEAR(Volume(LastBody()), volume, 0.02 * volume);
    EXPECT_TRUE(said.contains(QStringLiteral("Simplified from "))) << said.toStdString();
}

TEST_F(DesktopFilesTest, CanceledImportChangesNothing) {
    AddBox(5, 5, 5);
    const auto cancel = [](QDialog& dialog) { dialog.reject(); };
    WithDialog(cancel);
    ImportHere(BoxStl());
    EXPECT_EQ(session.ListFeatures().size(), 1u);
    PickFile(BoxStl());
    WithDialog(cancel);
    Click(QStringLiteral("importButton"));
    EXPECT_EQ(session.ListFeatures().size(), 1u);
    EXPECT_EQ(workspace.findChildren<QToolButton*>(QStringLiteral("closeDocumentTab")).size(), 1);
    WithDialog(cancel);
    EXPECT_FALSE(workspace.OpenFile(BoxStl()));
    EXPECT_EQ(session.ListFeatures().size(), 1u);
    EXPECT_TRUE(Error().empty()) << Error();
}

TEST_F(DesktopFilesTest, MeshFileOpensAsItsOwnDocument) {
    AddBox(5, 5, 5);
    const QString stl = BoxStl();
    WithDialog([this](QDialog& dialog) { Accept(dialog); });
    ASSERT_TRUE(workspace.OpenFile(stl)) << Error();
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_NEAR(Volume(LastBody()), 6000.0, 1.0e-6);
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DesktopFilesTest, EveryFormatIsExportedAndReadAgain) {
    AddBox(10, 20, 30);
    for (const char* ending : {"step", "igs", "brep", "stl", "3mf", "obj", "ply", "glb"}) {
        SCOPED_TRACE(ending);
        const QString name = QStringLiteral("out.") + QLatin1String(ending);
        EXPECT_FALSE(Export(QStringLiteral("exportButton"), name).isEmpty());
        EXPECT_TRUE(Error().empty()) << Error();
        const std::size_t before = session.ListBodies().size();
        const std::string kind = ending;
        if (kind != "step" && kind != "igs" && kind != "brep") {
            WithDialog([this](QDialog& dialog) { Accept(dialog); });
        }
        ImportHere(folder.filePath(name));
        ASSERT_EQ(session.ListBodies().size(), before + 1) << Error();
        EXPECT_FALSE(IsMesh(LastBody())) << Error();
        EXPECT_NEAR(Volume(LastBody()), 6000.0, 0.01);
        Run("edit.undo");
    }
}

TEST_F(DesktopFilesTest, OpeningKeepsColorsAndMaterials) {
    const auto material = *spark3d::materials::Find("Aluminum 6061-T6");
    ASSERT_TRUE(workspace.OpenFile(LooksStep({{material.name.c_str(), material.density}, {material.name.c_str(), 0.0}}))) << Error();
    ASSERT_EQ(session.ListBodies().size(), 2u);
    for (const auto& body : session.ListBodies()) {
        ExpectOrange(body.id);
        EXPECT_EQ(workspace.MaterialOfBody(body.id).name, material.name);
    }
    EXPECT_TRUE(spark3d::document::BodyMaterials(session).empty()); // The document has it.
    EXPECT_FALSE(workspace.IsModified());

    // And out again.
    EXPECT_FALSE(Export(QStringLiteral("exportStepButton"), QStringLiteral("again.step")).isEmpty());
    const auto again = spark3d::io::IoPipeline::ImportStep(folder.filePath(QStringLiteral("again.step")).toStdString());
    ASSERT_TRUE(again) << again.error;
    ASSERT_EQ(again.value.roots.size(), 2u);
    EXPECT_TRUE(again.value.roots[1].hasColor);
    EXPECT_NEAR(again.value.roots[1].color.g, 0.5, 0.002);
    EXPECT_EQ(again.value.roots[1].material, material.name);
    EXPECT_NEAR(again.value.roots[1].density, material.density, 0.01);
}

TEST_F(DesktopFilesTest, OpeningKeepsSeveralAndUnknownMaterials) {
    const auto material = *spark3d::materials::Find("Aluminum 6061-T6");
    ASSERT_TRUE(workspace.OpenFile(LooksStep({{material.name.c_str(), 0.0}, {"Unobtainium", 1234.0}, {"Nothing known", 0.0}}))) << Error();
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 3u);
    EXPECT_EQ(workspace.MaterialOfBody(bodies[0].id), material);
    EXPECT_EQ(workspace.MaterialOfBody(bodies[1].id).name, "Unobtainium");
    EXPECT_NEAR(workspace.MaterialOfBody(bodies[1].id).density, 1234.0, 0.01);
    EXPECT_EQ(workspace.MaterialOfBody(bodies[2].id).name, "Generic");
    EXPECT_NE(Error().find("Nothing known"), std::string::npos) << Error();
}

TEST_F(DesktopFilesTest, AKnownMaterialWithAnotherDensityIsItsOwn) {
    const auto material = *spark3d::materials::Find("Aluminum 6061-T6");
    ASSERT_TRUE(workspace.OpenFile(LooksStep({{material.name.c_str(), 2.0 * material.density}}))) << Error();
    ASSERT_EQ(session.ListBodies().size(), 1u);
    const auto read = workspace.MaterialOfBody(LastBody());
    EXPECT_NE(read.name, material.name);
    EXPECT_NEAR(read.density, 2.0 * material.density, 0.01);
}

/// Files of SolidWorks and Inventor, read by a stand-in for cadmpeg
class NativePartTest : public DesktopFilesTest {
protected:
    NativePartTest() { workspace.SetCadmpegProgram(SPARK3D_TEST_CADMPEG); }

    /// A block of 60 x 40 x 10 in orange aluminum. `height` is what the steps say.
    QString NativeFile(const char* name, double height) {
        spark3d::tests::CadirPart part;
        const auto outline = part.Sketch(0);
        part.Rectangle(outline, 0, 0, 60, 40);
        part.Extrude("Base", outline, "new", spark3d::tests::CadirPart::Amount(height));
        return Write(name, part.Text());
    }
    QString Write(const char* name, const std::string& history) {
        spark3d::io::AssemblyNode node;
        node.name = "Block";
        node.shape = kernel::KernelAdapter::MakeBox(60, 40, 10).value;
        node.hasColor = true;
        node.color = {1.0, 0.5, 0.0, 1.0};
        node.material = "Aluminum 6061-T6";
        spark3d::io::AssemblyDocument doc;
        doc.roots.push_back(std::move(node));
        const QString step = folder.filePath(QStringLiteral("shape.step"));
        EXPECT_TRUE(spark3d::io::IoPipeline::ExportStep(doc, step.toStdString()));
        QFile shape(step);
        EXPECT_TRUE(shape.open(QIODevice::ReadOnly));
        const QString file = folder.filePath(QString::fromUtf8(name));
        QFile out(file);
        EXPECT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(shape.readAll() + "\n==== history ====\n" + QByteArray::fromStdString(history));
        return file;
    }
};

TEST_F(NativePartTest, OpensWithItsSteps) {
    ASSERT_TRUE(workspace.OpenFile(NativeFile("Winkel \u00e4.SLDPRT", 10.0))) << Error();
    EXPECT_TRUE(Error().empty()) << Error();
    ASSERT_EQ(session.ListFeatures().size(), 2u);
    EXPECT_EQ(session.ListFeatures()[1].name, "Base");
    ASSERT_EQ(session.ListBodies().size(), 1u);
    ExpectOrange(LastBody());
    EXPECT_EQ(workspace.MaterialOfBody(LastBody()).name, "Aluminum 6061-T6");
    EXPECT_FALSE(workspace.IsModified());
    ASSERT_TRUE(session.SetParameter(session.ListFeatures()[1].id, spark3d::document::param::kDistance, 20.0).ok);
    EXPECT_NEAR(Volume(LastBody()), 48000.0, 1.0e-3);
}

TEST_F(NativePartTest, KeepsTheExactShapeWhenTheStepsDoNotFit) {
    ASSERT_TRUE(workspace.OpenFile(NativeFile("other.ipt", 11.0)));
    ASSERT_EQ(session.ListFeatures().size(), 1u);
    EXPECT_EQ(session.ListFeatures()[0].name, "other");
    EXPECT_NEAR(Volume(LastBody()), 24000.0, 1.0e-3);
    ExpectOrange(LastBody());
    EXPECT_NE(Error().find("The shape is exact"), std::string::npos) << Error();
}

TEST_F(NativePartTest, StepsJoinADocumentInOneUndoStep) {
    AddBox(5, 5, 5, {100, 0, 0});
    const auto before = session.ContentId();
    ImportHere(NativeFile("part.sldprt", 10.0));
    ASSERT_EQ(session.ListBodies().size(), 2u) << Error();
    EXPECT_EQ(session.ListFeatures().size(), 3u);
    EXPECT_NEAR(Volume(LastBody()), 24000.0, 1.0e-3);
    ExpectOrange(LastBody());
    AddBox(5, 5, 5, {200, 0, 0}); // Its number is still free.
    EXPECT_EQ(session.ListBodies().size(), 3u);
    Run("edit.undo");
    Run("edit.undo");
    EXPECT_EQ(session.ContentId(), before);
}

TEST_F(NativePartTest, SaysWhyAFileDoesNotOpen) {
    QFile broken(folder.filePath(QStringLiteral("broken.sldprt")));
    ASSERT_TRUE(broken.open(QIODevice::WriteOnly));
    broken.write("nothing");
    broken.close();
    Answer(QMessageBox::Ok);
    ImportHere(broken.fileName());
    EXPECT_NE(Error().find("could not read the file"), std::string::npos) << Error();
    workspace.SetCadmpegProgram("no-such-program");
    Answer(QMessageBox::Ok);
    ImportHere(broken.fileName());
    EXPECT_NE(Error().find("Save the part as STEP"), std::string::npos) << Error();
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopFilesTest, ImportingKeepsColorsAndMaterialsInOneStep) {
    AddBox(5, 5, 5, {100, 0, 0});
    const auto own = LastBody();
    const auto steps = session.ContentId();
    ImportHere(LooksStep({{"Unobtainium", 1234.0}}));
    ASSERT_EQ(session.ListBodies().size(), 2u) << Error();
    ExpectOrange(LastBody());
    EXPECT_NEAR(workspace.MaterialOfBody(LastBody()).density, 1234.0, 0.01);
    EXPECT_EQ(workspace.MaterialOfBody(own).name, "Generic");
    Run("edit.undo");
    EXPECT_EQ(session.ContentId(), steps);
}

TEST_F(DesktopFilesTest, ExportNamesTheMeshesItLeavesOut) {
    Import(BoxStl(), {{"result", 1}});
    AddBox(5, 5, 5, {100, 0, 0});
    EXPECT_FALSE(Export(QStringLiteral("exportStepButton"), QStringLiteral("part.step")).isEmpty());
    EXPECT_NE(Error().find("without these meshes"), std::string::npos) << Error();
    EXPECT_NE(Error().find("box"), std::string::npos) << Error();
}

TEST_F(DesktopFilesTest, DrawingRefusesAMesh) {
    Import(BoxStl(11), {});
    ASSERT_TRUE(IsMesh(LastBody())) << Error();
    Click(QStringLiteral("baseViewsButton"));
    EXPECT_NE(Error().find("Convert it to a solid"), std::string::npos) << Error();
}

TEST_F(DesktopFilesTest, SimulationRefusesAMesh) {
    Import(BoxStl(11), {});
    ASSERT_TRUE(IsMesh(LastBody())) << Error();
    if (!workspace.findChild<QToolButton*>(QStringLiteral("newStudyButton"))) {
        GTEST_SKIP() << "Built without the simulation";
    }
    ClickAndAccept(QStringLiteral("newStudyButton"));
    EXPECT_NE(Error().find("Convert it to a solid"), std::string::npos) << Error();
}

} // namespace
