#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/file_contents.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/program_end.hpp"
#include "spark3d/ui/phone/model_loader.hpp"
#include "spark3d/ui/phone/model_shelf.hpp"
#include "spark3d/ui/phone/phone_model.hpp"
#include "spark3d/ui/phone/phone_window.hpp"
#include "spark3d/ui/phone/sheet_view.hpp"
#include "spark3d/ui/sheets/drawing_reader.hpp"
#include "spark3d/ui/tablet/context_release.hpp"
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QQuickItem>
#include <QQuickVTKItem.h>
#include <QQuickWidget>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QWindow>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace spark3d;
using document::DocumentState;
using document::FeatureNode;
using document::FeatureType;
using ui::phone::ModelShelf;
using ui::phone::PhoneWindow;

namespace {

bool HasOpenGl() {
    QOffscreenSurface surface;
    surface.create();
    QOpenGLContext context;
    return context.create() && context.makeCurrent(&surface);
}

bool WaitFor(const std::function<bool()>& done, int timeoutMs = 20000) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

std::filesystem::path ToPath(const QString& file) {
    return std::filesystem::path(file.toStdU16String());
}

FeatureNode Box(double size) {
    FeatureNode box;
    box.id = "box";
    box.name = "Box";
    box.type = FeatureType::Box;
    box.outputBodyId = "body_1";
    box.parameters = {{document::param::kDx, size}, {document::param::kDy, size}, {document::param::kDz, size}};
    return box;
}

FeatureNode Placed(const std::string& file, int number) {
    FeatureNode part;
    part.id = "part" + std::to_string(number);
    part.name = file + ":" + std::to_string(number);
    part.type = FeatureType::Component;
    part.outputBodyId = "body_" + std::to_string(10 + number);
    part.componentFile = file;
    part.plane.origin = {50.0 * number, 0.0, 0.0};
    return part;
}

/// Writes the JSON itself, because SaveDocument names part files by where they are now.
QString Write(const QString& file, std::vector<FeatureNode> features, std::map<std::string, std::string> properties = {}) {
    DocumentState state;
    state.properties = std::move(properties);
    state.features = std::move(features);
    state.nextFeatureNum = state.nextBodyNum = 100;
    const auto text = document::SerializeDocument(state);
    EXPECT_TRUE(text) << text.error;
    QDir().mkpath(QFileInfo(file).path());
    QFile out(file);
    EXPECT_TRUE(out.open(QIODevice::WriteOnly));
    out.write(QByteArray::fromStdString(text.value));
    return file;
}

/// A drawing with a base view of every model on the first sheet, and an enlarged one on the second.
std::string DrawingOf(const std::vector<int>& models) {
    auto drawing = drawing::NewDrawing();
    drawing.sheets.push_back(drawing.sheets.front());
    drawing.sheets[0].id = 1;
    drawing.sheets[0].name = "Overview";
    drawing.sheets[1].id = 2;
    drawing.sheets[1].name = "Close look";
    int id = 10;
    for (auto& sheet : drawing.sheets) {
        for (const int model : models) {
            drawing::View view;
            view.id = ++id;
            view.frame = drawing::FrameOf(drawing::StandardView::Isometric);
            view.pictorial = true;
            view.at = {100.0 + 120.0 * static_cast<double>(sheet.views.size()), 170.0};
            view.scale = &sheet == &drawing.sheets.front() ? 1.0 : 2.0;
            view.source = model;
            sheet.views.push_back(view);
        }
    }
    drawing.nextId = 100;
    return drawing::Serialize(drawing);
}

/// A drawing in a file of its own.
QString WriteDrawing(const QString& file, const std::vector<QString>& models) {
    document::SheetFile sheets;
    std::vector<int> ids;
    for (const auto& model : models) {
        ids.push_back(static_cast<int>(ids.size()) + 1);
        sheets.models[ids.back()] = model.toStdString();
    }
    sheets.properties["drawing"] = DrawingOf(ids);
    QDir().mkpath(QFileInfo(file).path());
    const auto saved = document::SaveSheetFile(sheets, ToPath(file));
    EXPECT_TRUE(saved) << saved.error;
    return file;
}

class PhoneFilesTest : public ::testing::Test {
protected:
    [[nodiscard]] QString At(const QString& name) const { return folder_.filePath(name); }

    QTemporaryDir folder_;
    ModelShelf shelf_{folder_.filePath("shelf")};
};

} // namespace

TEST_F(PhoneFilesTest, KeepsACopyOfWhatWasOpened) {
    const QString file = Write(At("files/bracket.spark3d"), {Box(20.0)});
    const auto entry = shelf_.Add(file);
    ASSERT_TRUE(entry) << entry.error;
    ASSERT_TRUE(QFile::remove(file));

    const auto entries = ModelShelf(folder_.filePath("shelf")).Entries();
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries.front().file, "bracket.spark3d");
    const auto model = ui::phone::LoadModel(entries.front().path);
    ASSERT_TRUE(model) << model.error;
    ASSERT_EQ(model.value.bodies.size(), 1U);
    EXPECT_TRUE(model.value.bodies.front().display) << "The triangles must be ready before the view gets the body.";

    shelf_.Remove(entry.value.id);
    EXPECT_TRUE(shelf_.Entries().empty());
}

// Android numbers a name that is taken behind the ending.
TEST_F(PhoneFilesTest, OpensANumberedCopy) {
    const QString copy = At("mail.stl (1)");
    QFile file(copy);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("solid");
    file.close();
    const auto entry = shelf_.Add(copy);
    ASSERT_TRUE(entry) << entry.error;
    EXPECT_EQ(entry.value.file, QStringLiteral("mail (1).stl"));
}

#ifdef Q_OS_LINUX
TEST_F(PhoneFilesTest, CopiesAFileThatDoesNotTellItsSize) {
    // Like a file from another app on Android
    ASSERT_TRUE(QFile::link("/proc/version", At("mail.stl")));
    ASSERT_EQ(QFileInfo(At("mail.stl")).size(), 0);
    const auto entry = shelf_.Add(At("mail.stl"));
    ASSERT_TRUE(entry) << entry.error;
    EXPECT_GT(std::filesystem::file_size(entry.value.path), 0U);
}
#endif

TEST_F(PhoneFilesTest, TheShelfStaysShort) {
    const QString first = Write(At("files/0.spark3d"), {Box(20.0)});
    ASSERT_TRUE(shelf_.Add(first));
    ASSERT_TRUE(shelf_.Add(first));
    EXPECT_EQ(shelf_.Entries().size(), 1U) << "The same file must not be there twice.";
    for (int i = 1; i <= ModelShelf::kMost; ++i) {
        QTest::qSleep(2); // The order is by time.
        ASSERT_TRUE(shelf_.Add(Write(At(QStringLiteral("files/%1.spark3d").arg(i)), {Box(20.0)})));
    }
    const auto entries = shelf_.Entries();
    ASSERT_EQ(entries.size(), static_cast<std::size_t>(ModelShelf::kMost));
    EXPECT_EQ(entries.front().file, QStringLiteral("%1.spark3d").arg(ModelShelf::kMost));
    EXPECT_NE(entries.back().file, "0.spark3d");
}

TEST_F(PhoneFilesTest, RefusesOtherFilesAndLeavesNothingBehind) {
    QDir().mkpath(At("files"));
    QFile text(At("files/notes.txt"));
    ASSERT_TRUE(text.open(QIODevice::WriteOnly));
    EXPECT_FALSE(shelf_.Add(text.fileName()));
    EXPECT_FALSE(shelf_.Add(At("files/gone.step")));
    EXPECT_TRUE(QDir(At("shelf")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
}

TEST_F(PhoneFilesTest, FindsThePartsOfAnAssemblyAndTheirParts) {
    // The assembly names one part above its own folder, and that part is an assembly itself.
    Write(At("project/shared/pin.spark3d"), {Box(5.0)});
    Write(At("project/parts/hinge.spark3d"), {Placed("../shared/pin.spark3d", 1), Box(10.0)});
    Write(At("project/other/arm.spark3d"), {Box(99.0)}); // Has the right name, but is in the wrong folder.
    Write(At("project/arms/arm.spark3d"), {Box(30.0)});
    const auto entry = shelf_.Add(Write(At("project/main/door.spark3d"),
                                        {Placed("../parts/hinge.spark3d", 1), Placed("../arms/arm.spark3d", 2)}));
    ASSERT_TRUE(entry) << entry.error;
    EXPECT_EQ(ui::phone::MissingParts(entry.value.path).size(), 2U);

    EXPECT_EQ(shelf_.AddParts(entry.value, ModelShelf::DocumentsIn(At("project"))), 3);
    EXPECT_TRUE(ui::phone::MissingParts(entry.value.path).empty());
    const auto model = ui::phone::LoadModel(entry.value.path);
    ASSERT_TRUE(model) << model.error;
    const auto bodies = model.value.session.ListBodies();
    ASSERT_EQ(bodies.size(), 2U);
    EXPECT_NEAR(bodies[1].bounds.SizeX(), 30.0, 1e-6);
}

TEST_F(PhoneFilesTest, FindsPartsThatWereRenamed) {
    // SPARK3D on a computer gave the part its new ending after the assembly was saved.
    Write(At("project/pin.SPARK"), {Box(5.0)});
    const auto entry = shelf_.Add(Write(At("project/door.SPARKS"), {Placed("pin.spark3d", 1)}));
    ASSERT_TRUE(entry) << entry.error;
    EXPECT_EQ(shelf_.AddParts(entry.value, ModelShelf::DocumentsIn(At("project"))), 1);
    EXPECT_TRUE(ui::phone::MissingParts(entry.value.path).empty());
    const auto model = ui::phone::LoadModel(entry.value.path);
    ASSERT_TRUE(model) << model.error;
    EXPECT_EQ(model.value.session.ListBodies().size(), 1U);
}

TEST_F(PhoneFilesTest, OneFileHasAllItsParts) {
    Write(At("project/pin.SPARK"), {Box(5.0)});
    const auto door = Write(At("project/door.SPARK"), {Placed("pin.SPARK", 1)});
    const auto packed = document::PackLinks(door.toStdString());
    ASSERT_TRUE(packed) << packed.error;
    const auto entry = shelf_.Add(door);
    ASSERT_TRUE(entry) << entry.error;
    EXPECT_TRUE(ui::phone::MissingParts(entry.value.path).empty());
    const auto model = ui::phone::LoadModel(entry.value.path);
    ASSERT_TRUE(model) << model.error;
    EXPECT_EQ(model.value.session.ListBodies().size(), 1U);
}

TEST_F(PhoneFilesTest, AnAssemblyWithCopiesNeedsNoOtherFiles) {
    Write(At("project/pin.SPARK"), {Box(5.0)});
    const auto pin = document::LoadDocument(ToPath(At("project/pin.SPARK")));
    ASSERT_TRUE(document::SaveDocument(pin.value, ToPath(At("project/pin.SPARK")))); // Files that are only text get no copies.
    const auto door = Write(At("project/door.SPARK"), {Placed("pin.SPARK", 1)});
    document::ComponentLibrary library;
    const auto state = document::LoadDocument(ToPath(door), &library);
    ASSERT_TRUE(state) << state.error;
    document::DocumentSession session;
    ASSERT_TRUE(session.LoadState(state.value).ok);
    ASSERT_TRUE(document::SaveDocument(session.ExportState(), ToPath(door), document::LinkedCopies::Keep));
    const auto entry = shelf_.Add(door);
    ASSERT_TRUE(entry) << entry.error;
    EXPECT_EQ(ui::phone::PartFiles(entry.value.path).size(), 1U);
    EXPECT_TRUE(ui::phone::MissingParts(entry.value.path).empty());
    const auto model = ui::phone::LoadModel(entry.value.path);
    ASSERT_TRUE(model) << model.error;
    EXPECT_EQ(model.value.session.ListBodies().size(), 1U);
}

TEST_F(PhoneFilesTest, NeverWritesOutsideTheEntry) {
    Write(At("project/evil.spark3d"), {Box(5.0)});
    const auto entry = shelf_.Add(Write(At("project/main.spark3d"),
                                        {Placed("../../../../../../../../../evil.spark3d", 1), Box(5.0)}));
    ASSERT_TRUE(entry) << entry.error;
    EXPECT_EQ(shelf_.AddParts(entry.value, ModelShelf::DocumentsIn(At("project"))), 0);
}

TEST_F(PhoneFilesTest, OpensFilesOfOtherPrograms) {
    const auto box = kernel::KernelAdapter::MakeBox(10.0, 20.0, 30.0);
    ASSERT_TRUE(box);
    io::AssemblyDocument doc;
    io::AssemblyNode part;
    part.name = "Block";
    part.shape = box.value;
    part.color = {0.9, 0.1, 0.2, 1.0};
    part.hasColor = true;
    doc.roots = {part};
    for (const char* name : {"block.step", "block.stl", "block.3mf", "block.obj"}) {
        const QString file = At(QLatin1String(name));
        const auto written = io::WriteModelFile(doc, ToPath(file));
        ASSERT_TRUE(written) << name << ": " << written.error;
        const auto model = ui::phone::LoadModel(ToPath(file));
        ASSERT_TRUE(model) << name << ": " << model.error;
        const auto bodies = model.value.session.ListBodies();
        ASSERT_EQ(bodies.size(), 1U) << name;
        EXPECT_NEAR(bodies.front().bounds.SizeZ(), 30.0, 1e-3) << name;
        if (QLatin1String(name) == QLatin1String("block.step")) {
            ASSERT_EQ(model.value.looks.size(), 1U);
            EXPECT_EQ(model.value.looks.front().bodyId, bodies.front().id);
            ASSERT_TRUE(model.value.looks.front().color);
            EXPECT_NEAR(model.value.looks.front().color->at(0), 0.9, 0.01);
            EXPECT_NEAR(model.value.looks.front().color->at(1), 0.1, 0.01);
        }
    }
}

namespace {

class PhoneWindowTest : public PhoneFilesTest {
protected:
    void SetUp() override {
        if (!HasOpenGl()) {
            GTEST_SKIP() << "needs an OpenGL context";
        }
        window_ = std::make_unique<PhoneWindow>(At("shelf"));
        ASSERT_NE(window_->Viewport(), nullptr);
        window_->show();
        view_ = window_->findChild<QQuickWidget*>();
        ASSERT_TRUE(QTest::qWaitForWindowExposed(window_.get()));
    }

    void OpenExample() {
        window_->Model()->openExample();
        ASSERT_TRUE(WaitFor([this]() { return !window_->Model()->Busy(); }));
        ASSERT_TRUE(window_->Model()->Opened()) << window_->Model()->Error().toStdString();
        Draw();
    }

    void Draw() {
        QTest::qWait(60);
        view_->grabFramebuffer();
        QTest::qWait(60);
    }

    /// Set SPARK3D_SHOTS to a folder to see what the tests see.
    void Shot(const QString& name) {
        if (const QString to = qEnvironmentVariable("SPARK3D_SHOTS"); !to.isEmpty()) {
            window_->screen()->grabWindow(window_->winId()).save(to + QLatin1Char('/') + name + QStringLiteral(".png"));
        }
    }

    void SetSize(int width, int height) {
        window_->resize(width, height);
        Draw();
    }

    [[nodiscard]] QQuickItem* Find(const QString& name) const { return view_->rootObject()->findChild<QQuickItem*>(name); }

    /// Tools come from a Repeater, whose items are not children in the sense of findChild.
    [[nodiscard]] QQuickItem* Tool(const QString& id) const {
        for (auto* item : Find("toolbar")->childItems()) {
            if (item->objectName() == "tool-" + id) {
                return item;
            }
        }
        return nullptr;
    }

    void Click(const QPointF& at) {
        QTest::mouseClick(window_->windowHandle(), Qt::LeftButton, {}, view_->mapTo(window_.get(), at.toPoint()));
        Draw();
    }
    void Click(const QQuickItem* item) { Click(item->mapToScene({item->width() / 2, item->height() / 2})); }

    /// True once the picture has more than the background. A busy computer can need a while for that.
    [[nodiscard]] bool ShowsModel() {
        return WaitFor([this]() { return HasModelInPicture(); });
    }

    [[nodiscard]] bool HasModelInPicture() {
        const QImage image = view_->grabFramebuffer();
        const QRectF area = window_->Viewport()->mapRectToScene(window_->Viewport()->boundingRect());
        int darkest = 255;
        int lightest = 0;
        for (double x = 0.3; x < 0.7; x += 0.01) {
            const int gray = qGray(image.pixel(static_cast<int>(area.x() + x * area.width()), static_cast<int>(area.center().y())));
            darkest = std::min(darkest, gray);
            lightest = std::max(lightest, gray);
        }
        return lightest - darkest > 30;
    }

    std::unique_ptr<PhoneWindow> window_;
    QQuickWidget* view_ = nullptr;
};

} // namespace

TEST_F(PhoneWindowTest, StartScreenShowsTheLogo) {
    Draw();
    Shot("start");
    const auto* logo = Find("logo");
    ASSERT_NE(logo, nullptr);
    EXPECT_GT(logo->implicitWidth(), 3 * logo->implicitHeight());
    EXPECT_NEAR(logo->width() / logo->height(), logo->implicitWidth() / logo->implicitHeight(), 0.1);

    // Android left a logo empty that had to shrink much: its picture had far more pixels than the
    // screen gives it. The sizes here are without the scale of the screen, so they must agree too.
    EXPECT_NEAR(logo->implicitHeight(), logo->height(), 3.0);
    EXPECT_FALSE(logo->property("mipmap").toBool());

    const QImage picture = view_->grabFramebuffer();
    const qreal scale = qreal(picture.width()) / view_->width();
    const QRectF place = logo->mapRectToScene(QRectF(0, 0, logo->width(), logo->height()));
    const QRect pixels = QRectF(place.topLeft() * scale, place.size() * scale).toRect().intersected(picture.rect());
    int gold = 0;
    int blue = 0;
    for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
        for (int x = pixels.left(); x <= pixels.right(); ++x) {
            const QColor color = picture.pixelColor(x, y);
            gold += color.red() > 200 && color.green() > 130 && color.blue() < 120 ? 1 : 0;
            blue += color.blue() > 130 && color.red() < 90 ? 1 : 0;
        }
    }
    const int all = pixels.width() * pixels.height();
    EXPECT_GT(gold, all / 50);
    EXPECT_GT(blue, all / 50);
}

TEST_F(PhoneWindowTest, FitsEveryScreen) {
    OpenExample();
    struct Screen {
        const char* name;
        int width;
        int height;
        bool pane;
    };
    const std::vector<Screen> screens{
        {"small phone", 320, 568, false}, {"phone", 412, 892, false}, {"phone on its side", 892, 380, false},
        {"small phone on its side", 568, 320, false}, {"folded foldable", 344, 832, false}, {"cover of a flip phone", 360, 380, false},
        {"open foldable", 673, 841, true}, {"open foldable on its side", 841, 673, true}};
    for (const auto& [name, width, height, pane] : screens) {
        SCOPED_TRACE(name);
        SetSize(width, height);
        Shot(QLatin1String(name));
        EXPECT_EQ(Find("partsPane")->isVisible(), pane);
        EXPECT_TRUE(ShowsModel());
        const QRectF screen(0, 0, width, height);
        const auto tools = Find("toolbar")->childItems();
        int shown = 0;
        QRectF last;
        for (const auto* tool : tools) {
            if (!tool->objectName().startsWith("tool-")) {
                continue;
            }
            ++shown;
            const QRectF place = tool->mapRectToScene(tool->boundingRect());
            EXPECT_TRUE(screen.contains(place.adjusted(0.01, 0.01, -0.01, -0.01))) << tool->objectName().toStdString();
            EXPECT_GE(std::min(place.width(), place.height()), 44.0) << tool->objectName().toStdString();
            EXPECT_FALSE(place.adjusted(1, 1, -1, -1).intersects(last)) << tool->objectName().toStdString();
            last = place;
        }
        EXPECT_EQ(shown, pane ? 6 : 7);
        for (const char* sheet : {"views", "look"}) {
            Click(Tool(sheet));
            Shot(QLatin1String(name) + QLatin1Char(' ') + QLatin1String(sheet));
            const auto* panel = Find("sheet");
            EXPECT_TRUE(panel->isVisible());
            EXPECT_TRUE(screen.contains(panel->mapRectToScene(panel->boundingRect()))) << sheet;
            Click(Tool(sheet));
            EXPECT_FALSE(panel->isVisible());
        }
    }
}

TEST_F(PhoneWindowTest, ATapShowsAPartAndNothingChangesIt) {
    OpenExample();
    const auto before = window_->Session().ListFeatures().size();
    const auto* view = window_->Viewport();
    Click(view->mapToScene({view->width() / 2, view->height() / 2}));
    ASSERT_TRUE(WaitFor([this]() { return window_->Bridge()->SelectionKindString() == "body"; }));
    Draw();
    EXPECT_TRUE(Find("partCard")->isVisible());
    Shot("part");
    EXPECT_FALSE(window_->Bridge()->SelectionLabel().isEmpty());
    EXPECT_EQ(window_->Bridge()->HandleCount(), 0) << "Nothing can be dragged.";
    QStringList actions;
    for (const auto& action : window_->Bridge()->Actions()) {
        actions << action.toMap().value("id").toString();
    }
    EXPECT_EQ(actions, (QStringList{"tablet.isolate", "tablet.hide"}));

    window_->Bridge()->run("tablet.hide");
    EXPECT_TRUE(window_->Bridge()->HasHidden());
    EXPECT_EQ(window_->Bridge()->SelectionKindString(), "none");
    window_->Bridge()->undo();
    EXPECT_EQ(window_->Session().ListFeatures().size(), before);
}

TEST_F(PhoneWindowTest, AHobbyPartWeighsWhatItsMakerSays) {
    window_->OpenUrl(QUrl::fromLocalFile(Write(At("servo.spark3d"), {Placed("library:hobby-servo-hitec?size=HS-422", 1)})));
    ASSERT_TRUE(WaitFor([this]() { return !window_->Model()->Busy(); }));
    ASSERT_TRUE(window_->Model()->Opened()) << window_->Model()->Error().toStdString();
    const auto bodies = window_->Session().ListBodies();
    ASSERT_EQ(bodies.size(), 1U);
    QString weight;
    for (const auto& fact : window_->Model()->facts(QString::fromStdString(bodies.front().id))) {
        if (fact.toMap().value("label").toString() == "Weight") {
            weight = fact.toMap().value("value").toString();
        }
    }
    EXPECT_EQ(weight, "45.5 g");
}

TEST_F(PhoneWindowTest, MetalIsBrightInEveryLight) {
    OpenExample();
    window_->Bridge()->applyAppearance(QStringLiteral("anodized_aluminum"));
    for (const char* light : {"", "studio", "warm", "lab"}) { // First without choosing one
        if (*light) {
            window_->Bridge()->applyLighting(QLatin1String(light));
        }
        Draw();
        Shot(QStringLiteral("metal ") + QLatin1String(light));
        const QImage image = view_->grabFramebuffer();
        int dark = 0;
        for (int y = image.height() / 4; y < image.height() * 3 / 4; ++y) {
            for (int x = 0; x < image.width(); ++x) {
                dark += qGray(image.pixel(x, y)) < 60 ? 1 : 0;
            }
        }
        EXPECT_LT(dark, image.width() * image.height() / 40) << "Only edges are this dark. Light: " << light;
    }
}

TEST_F(PhoneWindowTest, SectionAndExplodedViewTakeTurns) {
    OpenExample();
    Click(Tool("explode"));
    EXPECT_GT(window_->Bridge()->Spread(), 0.0);
    Shot("explode");
    EXPECT_TRUE(Find("explodePanel")->isVisible());
    Click(Tool("section"));
    EXPECT_DOUBLE_EQ(window_->Bridge()->Spread(), 0.0);
    Shot("section");
    EXPECT_TRUE(Find("sectionPanel")->isVisible());

    const auto* slider = Find("sectionSlider");
    Click(slider->mapToScene({slider->width() - 2, slider->height() / 2}));
    const auto section = window_->Bridge()->SectionState();
    EXPECT_NEAR(section.value("offset").toDouble(), section.value("high").toDouble(), 1e-6);
    EXPECT_LT(section.value("low").toDouble(), section.value("high").toDouble());
}

TEST_F(PhoneWindowTest, TheBackButtonLeavesTheAppWhileAFileOpens) {
    window_->Model()->openExample();
    ASSERT_TRUE(window_->Model()->Busy());
    EXPECT_FALSE(window_->GoBack()) << "Android puts the app into the background";
    EXPECT_TRUE(window_->isVisible());
    ASSERT_TRUE(WaitFor([this]() { return !window_->Model()->Busy(); }));
    EXPECT_TRUE(window_->Model()->Opened());
    EXPECT_TRUE(window_->GoBack());
    EXPECT_FALSE(window_->Model()->Opened());
    EXPECT_TRUE(window_->isVisible());
    EXPECT_TRUE(window_->GoBack());
    EXPECT_FALSE(window_->isVisible());
}

TEST_F(PhoneWindowTest, NoContextStaysCurrentWithoutASurface) {
    const ui::tablet::ContextRelease release(*qApp);
    OpenExample();
    QOffscreenSurface surface;
    surface.create();
    QOpenGLContext context;
    ASSERT_TRUE(context.create());

    ASSERT_TRUE(context.makeCurrent(&surface));
    emit qApp->applicationStateChanged(Qt::ApplicationInactive); // Another window lies over the app.
    EXPECT_EQ(QOpenGLContext::currentContext(), &context);
    emit qApp->applicationStateChanged(Qt::ApplicationSuspended);
    EXPECT_EQ(QOpenGLContext::currentContext(), nullptr);

    auto other = std::make_unique<QWindow>();
    other->create();
    ASSERT_TRUE(context.makeCurrent(&surface));
    other.reset();
    EXPECT_EQ(QOpenGLContext::currentContext(), nullptr);

    // The file that brings the app back is drawn at once.
    OpenExample();
    EXPECT_TRUE(ShowsModel());
}

TEST_F(PhoneWindowTest, TheBackButtonGoesBackStepByStep) {
    OpenExample();
    Click(Tool("measure"));
    Click(Tool("parts"));
    Shot("parts");
    ASSERT_TRUE(Find("sheet")->isVisible());
    const auto back = [this]() {
        QTest::keyClick(window_->windowHandle(), Qt::Key_Escape);
        Draw();
    };
    back();
    EXPECT_FALSE(Find("sheet")->isVisible());
    EXPECT_TRUE(window_->Bridge()->MeasureState().value("on").toBool());
    back();
    EXPECT_FALSE(window_->Bridge()->MeasureState().value("on").toBool());
    EXPECT_TRUE(window_->Model()->Opened());
    back();
    EXPECT_FALSE(window_->Model()->Opened());
    Shot("start");
    EXPECT_TRUE(Find("startScreen")->isVisible());
}

TEST_F(PhoneWindowTest, TheBackButtonReturnsToTheAppThatOpenedTheFile) {
    window_->OpenUrl(QUrl::fromLocalFile(Write(At("sent.SPARK"), {Box(30.0)})));
    ASSERT_TRUE(WaitFor([this]() { return window_->Model()->Opened() && !window_->Model()->Busy(); }));
    EXPECT_FALSE(window_->GoBack()) << "Android puts the app into the background";
    EXPECT_FALSE(window_->Model()->Opened());
    EXPECT_TRUE(window_->isVisible());

    OpenExample(); // The user's own choice
    EXPECT_TRUE(window_->GoBack());
    EXPECT_FALSE(window_->Model()->Opened());
}

TEST_F(PhoneWindowTest, OpensAFileThatArrivesOnAnotherThread) {
    // As on Android, where the system's own thread hands over a file from another app
    const auto file = QUrl::fromLocalFile(Write(At("arm.spark3d"), {Box(30.0)}));
    std::thread([this, file]() { window_->OpenUrl(file); }).join();
    EXPECT_FALSE(window_->Model()->Busy()); // Nothing happens before the window's own thread turns to it.
    ASSERT_TRUE(WaitFor([this]() { return window_->Model()->Opened(); })) << window_->Model()->Error().toStdString();
    EXPECT_EQ(window_->Model()->Title(), "arm");
}

TEST_F(PhoneWindowTest, ShowsTheColorsOfAFileUntilAFinishCoversThem) {
    const auto box = kernel::KernelAdapter::MakeBox(30.0, 30.0, 30.0);
    ASSERT_TRUE(box);
    io::AssemblyNode part;
    part.name = "Block";
    part.shape = box.value;
    part.color = {0.9, 0.1, 0.1, 1.0};
    part.hasColor = true;
    io::AssemblyDocument doc;
    doc.roots = {part};
    const QString file = At("red.step");
    ASSERT_TRUE(io::WriteModelFile(doc, ToPath(file)));
    window_->Model()->Open({file});
    ASSERT_TRUE(WaitFor([this]() { return window_->Model()->Opened(); })) << window_->Model()->Error().toStdString();
    const auto isRed = [this]() {
        const QImage image = view_->grabFramebuffer();
        const QRgb face = image.pixel(image.width() / 3, image.height() / 2); // The middle is an edge.
        return qRed(face) > qGreen(face) + 60;
    };
    Draw();
    Shot("red");
    EXPECT_TRUE(WaitFor(isRed));
    auto* bridge = window_->Bridge();
    ASSERT_NE(bridge, nullptr);
    bridge->applyAppearance(QStringLiteral("steel_machined"));
    EXPECT_TRUE(WaitFor([&]() { return !isRed(); }));
    bridge->applyAppearance(QStringLiteral("default"));
    EXPECT_TRUE(WaitFor(isRed));
}

TEST_F(PhoneWindowTest, OpensAnAssemblyWithItsPartsAndAnotherOneAfterIt) {
    const QString arm = Write(At("p/arm.spark3d"), {Box(30.0)});
    const QString door = Write(At("p/door.spark3d"), {Placed("arm.spark3d", 1), Box(10.0)});
    window_->OpenUrl(QUrl::fromLocalFile(door));
    ASSERT_TRUE(WaitFor([this]() { return !window_->Model()->Busy(); }));
    ASSERT_TRUE(window_->Model()->Opened()) << window_->Model()->Error().toStdString();
    EXPECT_EQ(window_->Model()->Missing(), QStringList{"arm.spark3d"});
    Draw();
    Shot("missing");
    EXPECT_TRUE(Find("missingNote")->isVisible());
    window_->Model()->FindPartsIn(At("p"));
    ASSERT_TRUE(WaitFor([this]() { return !window_->Model()->Busy(); }));
    EXPECT_TRUE(window_->Model()->Missing().isEmpty());
    EXPECT_EQ(window_->Session().ListBodies().size(), 2U);

    // Both at once, in the wrong order
    window_->Model()->Open({arm, door});
    ASSERT_TRUE(WaitFor([this]() { return !window_->Model()->Busy(); }));
    EXPECT_EQ(window_->Model()->Title(), "door");
    EXPECT_TRUE(window_->Model()->Missing().isEmpty());
    EXPECT_EQ(window_->Model()->Recents().size(), 1);

    window_->Model()->Open({At("p/none.step")});
    ASSERT_TRUE(WaitFor([this]() { return !window_->Model()->Busy(); }));
    EXPECT_FALSE(window_->Model()->Error().isEmpty());
    EXPECT_EQ(window_->Model()->Title(), "door") << "A file that does not open leaves the last one on show.";
}

TEST_F(PhoneWindowTest, ADrawingShowsItsSheetsAndCannotChange) {
    const QString arm = Write(At("p/arm.spark3d"), {Box(30.0)});
    const QString press = WriteDrawing(At("p/press.spark3ddraw"), {arm});
    auto* model = window_->Model();
    model->Open({press, arm});
    ASSERT_TRUE(WaitFor([&]() { return !model->Busy(); }));
    ASSERT_TRUE(model->ShowsSheet()) << model->Error().toStdString();
    EXPECT_EQ(model->Title(), "press");
    EXPECT_TRUE(model->Missing().isEmpty());
    EXPECT_EQ(model->Sheets(), (QStringList{"Overview", "Close look"}));
    EXPECT_FALSE(model->Sheet()->strokes.empty());
    const auto* sheet = qobject_cast<ui::phone::SheetView*>(Find("sheetView"));
    ASSERT_NE(sheet, nullptr);
    struct Screen {
        const char* name;
        int width;
        int height;
    };
    for (const auto& [name, width, height] : std::vector<Screen>{{"small phone", 320, 568}, {"phone", 412, 892}, {"phone on its side", 892, 380},
             {"small phone on its side", 568, 320}, {"folded foldable", 344, 832}, {"cover of a flip phone", 360, 380},
             {"open foldable", 673, 841}, {"open foldable on its side", 841, 673}}) {
        SCOPED_TRACE(name);
        SetSize(width, height);
        Shot(QStringLiteral("drawing ") + QLatin1String(name));
        EXPECT_FALSE(Find("toolbar")->isVisible());
        EXPECT_FALSE(Find("drawingButton")->isVisible()) << "There is no model behind it.";
        EXPECT_TRUE(QRectF(0, 0, sheet->width(), sheet->height()).contains(sheet->Paper()));
        QRectF last;
        for (const char* button : {"sheetFit", "sheetName", "sheetPrevious", "sheetNext"}) {
            const auto* item = Find(button);
            const QRectF place = item->mapRectToScene(item->boundingRect());
            EXPECT_TRUE(QRectF(0, 0, width, height).contains(place)) << button;
            EXPECT_GT(place.width(), 40.0) << button;
            EXPECT_FALSE(place.adjusted(1, 1, -1, -1).intersects(last)) << button;
            last = place;
        }
    }

    // The paper is white with dark lines on it.
    const QImage image = view_->grabFramebuffer();
    const QRectF paper = sheet->mapRectToScene(sheet->Paper());
    int dark = 0;
    for (int x = static_cast<int>(paper.left()) + 1; x < static_cast<int>(paper.right()); ++x) {
        for (int y = static_cast<int>(paper.top()) + 1; y < static_cast<int>(paper.bottom()); ++y) {
            dark += qGray(image.pixel(x, y)) < 128 ? 1 : 0;
        }
    }
    EXPECT_GT(dark, 100);

    Click(Find("sheetNext"));
    ASSERT_TRUE(WaitFor([&]() { return model->SheetIndex() == 1; }));
    Draw();
    Shot("drawing second sheet");
    Click(Find("sheetNext"));
    EXPECT_FALSE(model->Busy()) << "There is no third sheet.";
    Click(Find("sheetPrevious"));
    ASSERT_TRUE(WaitFor([&]() { return model->SheetIndex() == 0; }));

    QTest::keyClick(window_->windowHandle(), Qt::Key_Escape);
    Draw();
    EXPECT_FALSE(model->Opened());
    EXPECT_TRUE(Find("startScreen")->isVisible());
    ASSERT_EQ(model->Recents().size(), 1);
    EXPECT_EQ(model->Recents().front().toMap().value("kind").toString(), "Drawing");
    Shot("start with a drawing");
}

TEST_F(PhoneWindowTest, FingersMoveAndEnlargeASheet) {
    window_->Model()->Open({WriteDrawing(At("p/press.spark3ddraw"), {Write(At("p/arm.spark3d"), {Box(30.0)})})});
    ASSERT_TRUE(WaitFor([this]() { return window_->Model()->ShowsSheet(); }));
    Draw();
    auto* sheet = qobject_cast<ui::phone::SheetView*>(Find("sheetView"));
    const QRectF whole = sheet->Paper();
    sheet->enlarge(4.0, 100.0, 300.0);
    const QRectF large = sheet->Paper();
    EXPECT_NEAR(large.width(), 4.0 * whole.width(), 1e-6);
    EXPECT_NEAR((100.0 - large.x()) / large.width(), (100.0 - whole.x()) / whole.width(), 1e-6) << "The place under the fingers stays.";
    Draw();
    Shot("drawing enlarged");
    sheet->move(-20.0, 0.0);
    EXPECT_NEAR(sheet->Paper().x(), large.x() - 20.0, 1e-6);
    sheet->move(1e6, 1e6);
    EXPECT_LT(sheet->Paper().x(), 0.5 * sheet->width()) << "It never leaves the screen.";
    sheet->enlarge(1e-3, 0.0, 0.0);
    EXPECT_NEAR(sheet->Paper().center().x(), whole.center().x(), 1e-6);
    EXPECT_DOUBLE_EQ(sheet->Zoom(), 1.0);

    const auto at = view_->mapTo(window_.get(), sheet->mapToScene({200.0, 300.0}).toPoint());
    QTest::mouseDClick(window_->windowHandle(), Qt::LeftButton, {}, at);
    Draw();
    EXPECT_GT(sheet->Zoom(), 2.0);
    QTest::qWait(QApplication::doubleClickInterval() + 50);
    const double x = sheet->Paper().x();
    QTest::mousePress(window_->windowHandle(), Qt::LeftButton, {}, at);
    QTest::mouseMove(window_->windowHandle(), at - QPoint(40, 0));
    QTest::mouseRelease(window_->windowHandle(), Qt::LeftButton, {}, at - QPoint(40, 0));
    Draw();
    EXPECT_NEAR(sheet->Paper().x(), x - 40.0, 1.0);
}

TEST_F(PhoneWindowTest, ADrawingWaitsForItsParts) {
    const QString press = WriteDrawing(At("p/press.spark3ddraw"), {Write(At("p/arm.spark3d"), {Box(30.0)})});
    auto* model = window_->Model();
    model->Open({press});
    ASSERT_TRUE(WaitFor([&]() { return !model->Busy(); }));
    ASSERT_TRUE(model->ShowsSheet()) << model->Error().toStdString();
    EXPECT_EQ(model->Missing(), QStringList{"arm.spark3d"});
    const auto before = model->Sheet()->strokes.size();
    Draw();
    Shot("drawing without its part");
    EXPECT_TRUE(Find("missingSheetNote")->isVisible());
    model->FindPartsIn(At("p"));
    ASSERT_TRUE(WaitFor([&]() { return !model->Busy(); }));
    EXPECT_TRUE(model->Missing().isEmpty());
    ASSERT_TRUE(model->ShowsSheet());
    EXPECT_GT(model->Sheet()->strokes.size(), before);
    Draw();
    EXPECT_FALSE(Find("missingSheetNote")->isVisible());
}

TEST_F(PhoneWindowTest, ADrawingInsideAPartIsOneTapAway) {
    auto* model = window_->Model();
    OpenExample();
    EXPECT_FALSE(Find("drawingButton")->isVisible());
    model->Open({Write(At("p/arm.spark3d"), {Box(30.0)}, {{"drawing", DrawingOf({0})}})});
    ASSERT_TRUE(WaitFor([&]() { return !model->Busy(); }));
    Draw();
    EXPECT_TRUE(model->HasDrawing());
    EXPECT_FALSE(model->ShowsSheet()) << "The model comes first.";
    for (const int width : {320, 412, 892}) {
        SetSize(width, width > 500 ? 380 : 800);
        Shot(QStringLiteral("part with a drawing %1").arg(width));
        EXPECT_TRUE(Find("drawingButton")->isVisible());
        EXPECT_GT(Find("drawingButton")->x(), 90.0);
    }
    Click(Find("drawingButton"));
    ASSERT_TRUE(WaitFor([&]() { return model->ShowsSheet(); })) << model->Error().toStdString();
    EXPECT_FALSE(model->Sheet()->strokes.empty());
    Draw();
    Shot("drawing inside a part");
    QTest::keyClick(window_->windowHandle(), Qt::Key_Escape);
    Draw();
    EXPECT_FALSE(model->ShowsSheet());
    EXPECT_TRUE(model->Opened());
    EXPECT_TRUE(ShowsModel());
}

TEST_F(PhoneWindowTest, TheAppCanAddAVault) {
    EXPECT_FALSE(Find("openVault")->isVisible());
    QFile page(At("Vault.qml"));
    ASSERT_TRUE(page.open(QIODevice::WriteOnly));
    page.write("import QtQuick\n"
               "Rectangle {\n"
               "    objectName: \"thePage\"\n"
               "    property string found: vault.objectName\n"
               "    property int steps: 1\n"
               "    signal closed()\n"
               "    function goBack() { return steps-- > 0 }\n"
               "}\n");
    page.close();
    QObject vault;
    vault.setObjectName("a vault");
    window_->SetVault(&vault, QUrl::fromLocalFile(page.fileName()));
    Draw();
    Shot("start with a vault");
    ASSERT_TRUE(Find("openVault")->isVisible());
    const auto shown = [this]() { return Find("vaultPage")->childItems().value(0); };
    Click(Find("openVault"));
    ASSERT_NE(shown(), nullptr);
    EXPECT_EQ(shown()->property("found").toString(), "a vault");
    EXPECT_DOUBLE_EQ(shown()->width(), window_->width());

    const auto back = [this]() {
        QTest::keyClick(window_->windowHandle(), Qt::Key_Escape);
        Draw();
    };
    back();
    EXPECT_NE(shown(), nullptr) << "The page went back itself.";
    back();
    EXPECT_EQ(shown(), nullptr);

    Click(Find("openVault"));
    ASSERT_TRUE(QMetaObject::invokeMethod(shown(), "closed"));
    Draw();
    EXPECT_EQ(shown(), nullptr);

    Click(Find("openVault"));
    window_->Model()->Open({Write(At("p/arm.spark3d"), {Box(30.0)})});
    ASSERT_TRUE(WaitFor([this]() { return window_->Model()->Opened(); }));
    window_->Model()->close();
    Draw();
    EXPECT_EQ(shown(), nullptr) << "A file that opens ends the page.";
    window_->SetVault(nullptr, {});
    Draw();
    EXPECT_FALSE(Find("openVault")->isVisible());
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    if (GTEST_FLAG_GET(list_tests)) {
        return RUN_ALL_TESTS(); // CTest lists the tests at build time, where there may be no display
    }
#if defined(__linux__)
    if (!qEnvironmentVariableIsSet("DISPLAY") && !qEnvironmentVariableIsSet("WAYLAND_DISPLAY") &&
        !qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
#endif
    QQuickVTKItem::setGraphicsApi();
    QApplication app(argc, argv);
    return spark3d::kernel::EndProgram(RUN_ALL_TESTS());
}
