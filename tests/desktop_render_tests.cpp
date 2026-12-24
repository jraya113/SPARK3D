#include "desktop_test_fixture.hpp"

#include "render_canvas.hpp"
#include "render_page.hpp"
#include "render_settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QListWidget>
#include <QTabWidget>
#include <QTreeWidget>

namespace {

using namespace spark3d::ui::desktop;
namespace render = spark3d::render;

class DesktopRenderTest : public DesktopWorkspaceTest {
protected:
    DesktopRenderTest() {
        workspace.resize(1200, 800);
        first = AddBox(40, 40, 20);
        second = AddBox(20, 20, 20, {60, 0, 0});
        OpenTab(QStringLiteral("Render"));
    }

    void OpenTab(const QString& name) {
        auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == name) {
                ribbon->setCurrentIndex(i);
                return;
            }
        }
        FAIL() << name.toStdString();
    }

    RenderPage& Page() { return *workspace.findChild<RenderPage*>(QStringLiteral("renderPage")); }

    static bool WaitUntil(const std::function<bool()>& done) {
        QElapsedTimer timer;
        timer.start();
        while (!done() && timer.elapsed() < 30000) {
            QTest::qWait(5);
        }
        return done();
    }

    /// Saves blocks beside each other as one document, with other saved documents placed above them.
    std::string SaveFile(const char* name, int blocks, const std::vector<std::string>& placed = {}) {
        DocumentSession file;
        for (int i = 0; i < blocks; ++i) {
            FeatureNode f;
            f.type = FeatureType::Box;
            f.origin = {30.0 * i, 0, 0};
            f.parameters = {{"dx", 20}, {"dy", 20}, {"dz", 10}};
            EXPECT_TRUE(file.AddFeature(f).ok);
        }
        double height = 30.0;
        for (const auto& part : placed) {
            PutInto(file, part, {0, 0, height});
            height += 30.0;
        }
        const auto path = folder.filePath(QString::fromLatin1(name) + QStringLiteral(".spark3d")).toStdString();
        EXPECT_TRUE(spark3d::document::SaveDocument(file.ExportState(), path).ok);
        return path;
    }

    std::string PutInto(DocumentSession& into, const std::string& path, Vec3 at) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentFile = spark3d::document::ComponentFileName(path);
        f.component = library.Load(f.componentFile);
        f.plane = spark3d::document::PlaceFromAngles(at, {});
        const auto result = into.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.ok ? result.affectedBodyIds.at(0) : std::string();
    }

    std::string PlaceFile(const std::string& path, Vec3 at) {
        const auto body = PutInto(session, path, at);
        workspace.RefreshFromDocument();
        return body;
    }

    QTreeWidget& Parts() { return *Page().findChild<QTreeWidget*>(QStringLiteral("renderParts")); }

    std::string first;
    std::string second;
    spark3d::document::ComponentLibrary library;
};

void Write(const QString& file, const QByteArray& content) {
    QFile out(file);
    ASSERT_TRUE(out.open(QIODevice::WriteOnly));
    out.write(content);
}

/// A tiny photo of surroundings.
QByteArray HdrFile() {
    QByteArray file("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n");
    for (int i = 0; i < 8; ++i) {
        file += QByteArray("\x80\x80\x80\x81", 4);
    }
    return file;
}

} // namespace

TEST_F(DesktopRenderTest, ShowsAPictureOfTheModel) {
    ASSERT_TRUE(WaitUntil([this]() { return Page().PassesShown() > 0; }));
    const QImage picture = Page().Canvas().Shown();
    ASSERT_FALSE(picture.isNull());
    std::set<QRgb> colors;
    for (int x = 0; x < picture.width(); ++x) {
        colors.insert(picture.pixel(x, picture.height() / 2));
    }
    EXPECT_GT(colors.size(), 20U);

    OpenTab(QStringLiteral("3D Model"));
    EXPECT_TRUE(Page().isHidden());
}

TEST_F(DesktopRenderTest, MaterialsGoToTheSelectionAndCanBeUndone) {
    Page().ApplyMaterial("steel_polished");
    Page().Select(second, {});
    Page().ApplyMaterial("plastic_red");
    EXPECT_EQ(Page().Settings().material, "steel_polished");
    EXPECT_EQ(Page().Settings().bodyMaterials.at(second), "plastic_red");
    EXPECT_TRUE(title.ends_with("*")) << title;

    const std::string top = Face(second, {0, 0, 1});
    Page().Select(second, top);
    Page().ApplyMaterial("gold");
    EXPECT_EQ(Page().Settings().faceMaterials.at({second, top}), "gold");

    workspace.ExecuteRegistryCommand(QStringLiteral("edit.undo"));
    EXPECT_TRUE(Page().Settings().faceMaterials.empty());
    workspace.ExecuteRegistryCommand(QStringLiteral("edit.redo"));
    EXPECT_EQ(Page().Settings().faceMaterials.size(), 1U);

    // A material for the whole body replaces those of its faces.
    Page().Select(second, {});
    Page().ApplyMaterial("copper");
    EXPECT_TRUE(Page().Settings().faceMaterials.empty());
    EXPECT_EQ(session.ListBodies().size(), 2U);
}

TEST_F(DesktopRenderTest, AClickSelectsTheFaceUnderIt) {
    ASSERT_TRUE(WaitUntil([this]() { return Page().PassesShown() > 0; }));
    // Straight from above, so that the top face is in the middle.
    auto camera = Page().Canvas().Camera();
    camera.focalPoint = {20, 20, 10};
    camera.position = {20, 20, 300};
    camera.viewUp = {0, 1, 0};
    Page().Canvas().SetCamera(camera);
    Page().findChild<QCheckBox*>(QStringLiteral("renderSingleFaces"))->setChecked(true);
    emit Page().Canvas().Clicked(0.5, 0.5);
    Page().ApplyMaterial("gold");
    ASSERT_EQ(Page().Settings().faceMaterials.size(), 1U);
    EXPECT_EQ(Page().Settings().faceMaterials.begin()->first, (std::pair{first, Face(first, {0, 0, 1})}));

    emit Page().Canvas().Clicked(0.01, 0.01); // Beside the model
    Page().ApplyMaterial("copper");
    EXPECT_EQ(Page().Settings().material, "copper");
}

TEST_F(DesktopRenderTest, PartsAreSelectedInTheList) {
    auto& parts = Parts();
    ASSERT_EQ(parts.topLevelItemCount(), 3);
    EXPECT_TRUE(parts.topLevelItem(0)->isSelected()) << "all parts";

    // Each part has its own material, and the list tells which.
    parts.setCurrentItem(parts.topLevelItem(1));
    Page().ApplyMaterial("gold");
    parts.setCurrentItem(parts.topLevelItem(2));
    Page().ApplyMaterial("plastic_red");
    EXPECT_EQ(Page().Settings().bodyMaterials, (std::map<std::string, std::string>{{first, "gold"}, {second, "plastic_red"}}));
    EXPECT_TRUE(Page().Settings().material.empty());
    EXPECT_EQ(parts.topLevelItem(1)->text(1).toStdString(), render::FindMaterial("gold")->name);
    EXPECT_EQ(parts.topLevelItem(2)->text(1).toStdString(), render::FindMaterial("plastic_red")->name);

    // Several at once. They have different materials until they get one together.
    parts.topLevelItem(1)->setSelected(true);
    EXPECT_EQ(Page().Selected().size(), 2U);
    EXPECT_EQ(Page().findChild<QListWidget*>(QStringLiteral("renderMaterials"))->currentRow(), -1);
    Page().ApplyMaterial("copper");
    EXPECT_EQ(Page().Settings().bodyMaterials, (std::map<std::string, std::string>{{first, "copper"}, {second, "copper"}}));
    EXPECT_TRUE(Page().Undo());
    EXPECT_EQ(Page().Settings().bodyMaterials.at(first), "gold");

    // The first row is for everything again.
    parts.setCurrentItem(parts.topLevelItem(0));
    EXPECT_TRUE(Page().Selected().empty());
    Page().ApplyMaterial("steel_polished");
    EXPECT_TRUE(Page().Settings().bodyMaterials.empty());

    // One part can look as in the model while the others do not.
    parts.setCurrentItem(parts.topLevelItem(1));
    Page().ApplyMaterial({});
    EXPECT_EQ(Page().Settings().bodyMaterials.at(first), kModelMaterial);
    EXPECT_NE(parts.topLevelItem(1)->text(1), parts.topLevelItem(2)->text(1));
    const auto back = FromText(ToText(Page().Settings(), QString()), QString());
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(back->bodyMaterials, Page().Settings().bodyMaterials);

    // The list has the names of the browser.
    auto notes = spark3d::document::ReadBrowserNotes(session);
    notes.bodyNames[second] = "Cover";
    ASSERT_TRUE(spark3d::document::StoreBrowserNotes(session, notes).ok);
    workspace.RefreshFromDocument();
    EXPECT_EQ(parts.topLevelItem(2)->text(0), QStringLiteral("Cover"));
    EXPECT_EQ(Page().Selected().size(), 1U);
}

TEST_F(DesktopRenderTest, ClicksWithCtrlSelectSeveralParts) {
    ASSERT_TRUE(WaitUntil([this]() { return Page().PassesShown() > 0; }));
    auto& canvas = Page().Canvas();
    const auto click = [&](const Vec3& at, Qt::KeyboardModifiers keys) {
        QTest::mouseClick(&canvas, Qt::LeftButton, keys, canvas.PlaceOf(at).value().toPoint());
    };
    Page().ShowCorner();
    click({20, 20, 20}, {});
    EXPECT_EQ(Page().Selected(), (std::set<RenderTarget>{{first}}));
    click({70, 10, 20}, Qt::ControlModifier);
    EXPECT_EQ(Page().Selected(), (std::set<RenderTarget>{{first}, {second}}));
    click({20, 20, 20}, Qt::ControlModifier);
    EXPECT_EQ(Page().Selected(), (std::set<RenderTarget>{{second}}));
    Page().findChild<QCheckBox*>(QStringLiteral("renderSeveral"))->setChecked(true); // For fingers
    click({20, 20, 20}, {});
    EXPECT_EQ(Page().Selected().size(), 2U);
}

TEST_F(DesktopRenderTest, PartsInsideAPlacedAssemblyHaveTheirOwnMaterials) {
    const auto bolt = SaveFile("bolt", 1);
    const auto frame = SaveFile("frame", 2, {bolt, bolt});
    const auto machine = SaveFile("machine", 1, {frame});
    const auto whole = PlaceFile(machine, {0, 200, 0});
    const auto single = PlaceFile(bolt, {0, -200, 0});

    // machine: a block and the frame, which has two blocks and two bolts
    auto& parts = Parts();
    ASSERT_EQ(parts.topLevelItemCount(), 5);
    auto* top = parts.topLevelItem(3);
    ASSERT_EQ(top->childCount(), 2);
    auto* inner = top->child(1);
    ASSERT_EQ(inner->childCount(), 4);
    EXPECT_EQ(parts.topLevelItem(4)->childCount(), 0);

    // A material for the frame, and another one for one of its bolts
    parts.setCurrentItem(inner);
    Page().ApplyMaterial("steel_polished");
    parts.setCurrentItem(inner->child(2));
    Page().ApplyMaterial("gold");
    EXPECT_EQ(Page().Settings().partMaterials.size(), 2U);
    EXPECT_TRUE(Page().Settings().bodyMaterials.empty());
    EXPECT_EQ(inner->child(3)->text(1), inner->text(1));
    EXPECT_NE(inner->child(2)->text(1), inner->text(1));
    EXPECT_NE(top->text(1), inner->text(1));

    // A click finds the part in the assembly.
    ASSERT_TRUE(WaitUntil([this]() { return Page().PassesShown() > 0; }));
    auto& canvas = Page().Canvas();
    auto camera = canvas.Camera();
    camera.focalPoint = {40, 210, 40}; // The second block of the frame. Nothing is above it.
    camera.position = {40, 210, 400};
    camera.viewUp = {0, 1, 0};
    canvas.SetCamera(camera);
    emit canvas.Clicked(0.5, 0.5);
    EXPECT_TRUE(inner->child(1)->isSelected());
    EXPECT_EQ(Page().Selected().size(), 1U);

    // All bolts, also the one that is placed by itself
    parts.setCurrentItem(inner->child(3));
    Page().findChild<QPushButton*>(QStringLiteral("renderCopies"))->click();
    EXPECT_EQ(Page().Selected().size(), 3U);
    EXPECT_TRUE(parts.topLevelItem(4)->isSelected());
    Page().ApplyMaterial("copper");
    EXPECT_EQ(Page().Settings().bodyMaterials.at(single), "copper");
    EXPECT_EQ(inner->child(2)->text(1), inner->child(3)->text(1));

    const auto back = FromText(ToText(Page().Settings(), QString()), QString());
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(back->partMaterials, Page().Settings().partMaterials);

    // The outer part gives its material to all that is in it.
    parts.setCurrentItem(top);
    Page().ApplyMaterial("plastic_red");
    EXPECT_TRUE(Page().Settings().partMaterials.empty());
    EXPECT_EQ(Page().Settings().bodyMaterials.at(whole), "plastic_red");
    EXPECT_EQ(inner->child(2)->text(1), top->text(1));
}

TEST_F(DesktopRenderTest, EachPartIsDrawnWithItsOwnMaterial) {
    const auto pair = PlaceFile(SaveFile("pair", 2), {200, 0, 0});
    auto* row = Parts().topLevelItem(3);
    ASSERT_EQ(row->childCount(), 2);
    Parts().setCurrentItem(row->child(0));
    Page().ApplyMaterial("plastic_red");
    Parts().setCurrentItem(row->child(1));
    Page().ApplyMaterial("plastic_blue");
    ASSERT_NE(render::FindMaterial("plastic_blue"), nullptr);
    Page().Select({});
    auto& canvas = Page().Canvas();
    auto camera = canvas.Camera();
    camera.focalPoint = {225, 10, 10};
    camera.position = {225, 10, 150};
    camera.viewUp = {0, 1, 0};
    canvas.SetCamera(camera);
    ASSERT_TRUE(WaitUntil([this]() { return Page().PassesShown() > 6; }));
    const auto colorAt = [&](const Vec3& at) {
        const QPointF place = canvas.PlaceOf(at).value() - canvas.PictureRect().topLeft();
        const auto& picture = canvas.Shown();
        return picture.pixelColor(static_cast<int>(place.x() / canvas.PictureRect().width() * picture.width()),
                                  static_cast<int>(place.y() / canvas.PictureRect().height() * picture.height()));
    };
    const QColor left = colorAt({210, 10, 10});
    const QColor right = colorAt({240, 10, 10});
    EXPECT_GT(left.red(), left.blue() + 40) << left.name().toStdString();
    EXPECT_GT(right.blue(), right.red() + 40) << right.name().toStdString();
}

TEST_F(DesktopRenderTest, LampsArePlacedDraggedAndSaved) {
    ASSERT_TRUE(WaitUntil([this]() { return Page().PassesShown() > 0; }));
    Page().ShowPanel(RenderPage::Panel::Lighting);
    const auto click = [this](const char* name) { Page().findChild<QPushButton*>(QLatin1String(name))->click(); };
    click("renderAddLamp");
    click("renderAddSpot");
    ASSERT_EQ(Page().Settings().lamps.size(), 2U);
    EXPECT_EQ(Page().SelectedLamp(), 1);
    EXPECT_EQ(Page().Settings().lamps[0].beam, 0.0);
    EXPECT_EQ(Page().Settings().lamps[1].beam, 40.0);
    EXPECT_GT(Page().Settings().lamps[1].position.z, 20.0);

    // The panel changes the selected one.
    Page().findChild<QDoubleSpinBox*>(QStringLiteral("renderLampX"))->setValue(100.0);
    Page().findChild<QSlider*>(QStringLiteral("renderLampBrightness"))->setValue(10);
    EXPECT_EQ(Page().Settings().lamps[1].position.x, 100.0);
    EXPECT_EQ(Page().Settings().lamps[1].brightness, 1.0);
    EXPECT_NE(Page().Settings().lamps[0].position.x, 100.0);

    // A drag moves a lamp without turning the camera, and its target onto the model.
    auto& canvas = Page().Canvas();
    Page().SelectLamp(0);
    canvas.resize(600, 400);
    Page().ShowCorner();
    canvas.Fit({{-150, -150, 0}, {150, 150, 150}});
    const auto lamp = Page().Settings().lamps[0];
    const auto camera = canvas.Camera();
    const QPoint from = canvas.PlaceOf(lamp.position).value().toPoint();
    ASSERT_TRUE(canvas.rect().contains(from));
    QTest::mousePress(&canvas, Qt::LeftButton, {}, from);
    QTest::mouseMove(&canvas, from + QPoint(30, 10));
    QTest::mouseMove(&canvas, from + QPoint(40, 10));
    QTest::mouseRelease(&canvas, Qt::LeftButton, {}, from + QPoint(40, 10));
    const auto moved = Page().Settings().lamps[0];
    EXPECT_GT(std::abs(moved.position.x - lamp.position.x) + std::abs(moved.position.y - lamp.position.y), 1.0);
    EXPECT_EQ(moved.target.x, lamp.target.x);
    EXPECT_NEAR(canvas.PlaceOf(moved.position).value().x(), from.x() + 40, 1.5);
    EXPECT_EQ(canvas.Camera().position, camera.position);

    const auto top = canvas.PlaceOf({10, 10, 20}).value();
    const QPoint ring = canvas.PlaceOf(moved.target).value().toPoint();
    QTest::mousePress(&canvas, Qt::LeftButton, {}, ring);
    QTest::mouseMove(&canvas, top.toPoint());
    QTest::mouseMove(&canvas, top.toPoint() + QPoint(0, 1));
    QTest::mouseRelease(&canvas, Qt::LeftButton, {}, top.toPoint());
    EXPECT_NEAR(Page().Settings().lamps[0].target.z, 20.0, 1.0e-3);
    EXPECT_NEAR(Page().Settings().lamps[0].target.x, 10.0, 3.0);

    // Undo and the saved text know the lamps.
    const auto back = FromText(ToText(Page().Settings(), QString()), QString());
    ASSERT_TRUE(back.has_value());
    EXPECT_TRUE(back->lamps == Page().Settings().lamps);
    click("renderDeleteLamp");
    EXPECT_EQ(Page().Settings().lamps.size(), 1U);
    EXPECT_EQ(Page().SelectedLamp(), -1);
    EXPECT_TRUE(Page().Undo());
    EXPECT_EQ(Page().Settings().lamps.size(), 2U);
}

TEST_F(DesktopRenderTest, TheCameraTurnsAroundTheModel) {
    RenderCanvas& canvas = Page().Canvas();
    canvas.resize(300, 200);
    auto camera = canvas.Camera();
    camera.focalPoint = {0, 0, 0};
    camera.position = {0, -100, 0};
    camera.viewUp = {0, 0, 1};
    canvas.SetCamera(camera);
    canvas.OrbitBy(90, 0);
    EXPECT_NEAR(canvas.Camera().position[0], -100.0, 1e-6);
    EXPECT_NEAR(canvas.Camera().position[1], 0.0, 1e-6);
    canvas.OrbitBy(0, 200); // Never tips over
    EXPECT_GT(canvas.Camera().position[2], 99.0);
    EXPECT_LT(canvas.Camera().position[0], 0.0);
}

TEST_F(DesktopRenderTest, SavesThePictureInTheChosenSize) {
    auto settings = Page().Settings();
    settings.width = 90;
    settings.height = 60;
    settings.passes = 4;
    settings.backdrop = render::Backdrop::Transparent;
    settings.ground = render::Ground::Shadow;
    Page().Change(settings, {});
    const QString file = folder.filePath(QStringLiteral("part.png"));
    Page().SavePicture(file);
    ASSERT_TRUE(WaitUntil([this]() { return !Page().IsSaving(); }));
    const QImage saved(file);
    EXPECT_EQ(saved.size(), QSize(90, 60)) << status;
    EXPECT_LT(qAlpha(saved.pixel(1, 1)), 80);

    Page().SavePicture(folder.filePath(QStringLiteral("missing/part.png")));
    ASSERT_TRUE(WaitUntil([this]() { return !Page().IsSaving(); }));
    EXPECT_NE(status.find("not saved"), std::string::npos) << status;
}

TEST_F(DesktopRenderTest, SavingCanBeCancelled) {
    auto settings = Page().Settings();
    settings.passes = 100000;
    Page().Change(settings, {});
    const QString file = folder.filePath(QStringLiteral("part.png"));
    Page().SavePicture(file);
    EXPECT_TRUE(Page().IsSaving());
    Page().findChild<QPushButton*>(QStringLiteral("renderCancel"))->click();
    EXPECT_FALSE(Page().IsSaving());
    EXPECT_FALSE(QFile::exists(file));
}

TEST_F(DesktopRenderTest, TheDocumentKeepsTheSettings) {
    const QString photo = folder.filePath(QStringLiteral("place.hdr"));
    Write(photo, HdrFile());
    ASSERT_TRUE(Page().UsePhoto(photo));
    Page().Select(first, {});
    Page().ApplyMaterial("wood_oak");
    const RenderSettings before = Page().Settings();
    const QString file = folder.filePath(QStringLiteral("part.spark3d"));
    PickFile(file);
    workspace.ExecuteRegistryCommand(QStringLiteral("file.save"));
    ASSERT_FALSE(workspace.IsModified()) << status;

    // The file must not tell where it was on this computer.
    const auto text = spark3d::document::ReadDocumentText(file.toStdString());
    ASSERT_TRUE(text) << text.error;
    EXPECT_EQ(text.value.find(folder.path().toStdString()), std::string::npos);

    ASSERT_TRUE(workspace.OpenFile(file));
    EXPECT_EQ(Page().Settings(), before);
    EXPECT_FALSE(title.ends_with("*")) << title;
}

TEST(RenderSettingsTest, FilesInOtherFoldersAreLeftOut) {
    RenderSettings settings;
    settings.photo = QStringLiteral("/somewhere/else/place.hdr");
    settings.lighting = render::Lighting::Photo;
    settings.bodyMaterials["body_1"] = std::string(kFolderMaterial) + "/somewhere/else/Wood01";
    QStringList left;
    const auto text = ToText(settings, QStringLiteral("/models/part.spark3d"), &left);
    EXPECT_EQ(text.find("somewhere"), std::string::npos);
    EXPECT_EQ(left.size(), 2);

    const auto back = FromText(R"({"photo":"../../secret.hdr","material":"folder:/etc"})", QStringLiteral("/models/part.spark3d"));
    ASSERT_TRUE(back.has_value());
    EXPECT_TRUE(back->photo.isEmpty());
    EXPECT_TRUE(back->material.empty());
}

TEST(RenderSettingsTest, DamagedTextGivesUsableSettings) {
    const QString file = QStringLiteral("/models/part.spark3d");
    EXPECT_FALSE(FromText("no json", file).has_value());
    const auto odd = FromText(R"({"lighting":99,"width":-5,"height":1e12,"passes":0,"groundMaterial":"?","backdropTop":"x"})", file);
    ASSERT_TRUE(odd.has_value());
    EXPECT_EQ(odd->lighting, render::Lighting::SoftStudio);
    EXPECT_EQ(odd->width, 16);
    EXPECT_EQ(odd->height, 16384);
    EXPECT_EQ(odd->passes, 1);
    EXPECT_EQ(odd->groundMaterial, "paper");
    EXPECT_TRUE(odd->backdropTop.isValid());
}

TEST(RenderSettingsTest, ReadsAFolderOfMaterialPictures) {
    const QTemporaryDir folder;
    const auto save = [&](const char* name, const QColor& color) {
        QImage image(4, 4, QImage::Format_RGB32);
        image.fill(color);
        ASSERT_TRUE(image.save(folder.filePath(QLatin1String(name))));
    };
    EXPECT_FALSE(LoadMaterialFolder(folder.path()));
    save("Metal049A_1K-PNG_Color.png", Qt::red);
    save("Metal049A_1K-PNG_Roughness.png", QColor(51, 51, 51));
    save("Metal049A_1K-PNG_NormalDX.png", QColor(128, 0, 255));
    save("Metal049A_1K-PNG_Metalness.png", Qt::white);
    save("Metal049A.png", Qt::green); // A preview
    const auto material = LoadMaterialFolder(folder.path());
    ASSERT_TRUE(material) << material.error;
    ASSERT_TRUE(material.value.images.color);
    EXPECT_FLOAT_EQ(material.value.images.color->At(0, 0).x, 1.0F);
    EXPECT_FLOAT_EQ(material.value.images.color->At(0, 0).y, 0.0F);
    ASSERT_TRUE(material.value.images.roughness);
    EXPECT_NEAR(material.value.images.roughness->At(0, 0).x, 0.2F, 0.01F);
    ASSERT_TRUE(material.value.images.metalness);
    ASSERT_TRUE(material.value.images.normal);
    EXPECT_NEAR(material.value.images.normal->At(0, 0).y, 1.0F, 0.01F); // Turned to point up
}
