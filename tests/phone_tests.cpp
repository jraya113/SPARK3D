#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/ui/phone/model_loader.hpp"
#include "spark3d/ui/phone/model_shelf.hpp"
#include "spark3d/ui/phone/phone_model.hpp"
#include "spark3d/ui/phone/phone_window.hpp"
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include <gtest/gtest.h>

#include <QApplication>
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

#include <algorithm>
#include <filesystem>
#include <functional>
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
QString Write(const QString& file, std::vector<FeatureNode> features) {
    DocumentState state;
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

TEST_F(PhoneWindowTest, OpensAFileThatArrivesOnAnotherThread) {
    // As on Android, where the system's own thread hands over a file from another app
    const auto file = QUrl::fromLocalFile(Write(At("arm.spark3d"), {Box(30.0)}));
    std::thread([this, file]() { window_->OpenUrl(file); }).join();
    EXPECT_FALSE(window_->Model()->Busy()); // Nothing happens before the window's own thread turns to it.
    ASSERT_TRUE(WaitFor([this]() { return window_->Model()->Opened(); })) << window_->Model()->Error().toStdString();
    EXPECT_EQ(window_->Model()->Title(), "arm");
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
    return RUN_ALL_TESTS();
}
