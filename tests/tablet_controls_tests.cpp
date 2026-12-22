#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/tablet/live_edit.hpp"
#include "spark3d/ui/tablet/tablet_workspace.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QDialog>
#include <QFileDialog>
#include <QLineEdit>
#include <QLocale>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QTest>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>

using namespace spark3d;
using ui::desktop::DesktopWorkspace;
using ui::tablet::EditKind;
using ui::tablet::LiveEdit;
using ui::tablet::TabletBridge;
using ui::tablet::TabletWorkspace;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

constexpr double kBlock = 100.0 * 60.0 * 40.0;

QStringList g_messages;

void RecordMessage(QtMsgType, const QMessageLogContext&, const QString& message) {
    g_messages.append(message);
}

void AddBlock(document::DocumentSession& session) {
    document::FeatureNode box;
    box.id = "seed";
    box.type = document::FeatureType::Box;
    box.outputBodyId = "body_1";
    box.parameters = {{"dx", 100.0}, {"dy", 60.0}, {"dz", 40.0}};
    EXPECT_TRUE(session.AddFeature(box).ok);
}

std::string TopFace(const document::DocumentSession& session) {
    for (const auto& face : session.ListFaces("body_1")) {
        if (face.info.normal.z > 0.9) {
            return face.id;
        }
    }
    return {};
}

/// The tablet workspace with the desktop workspace behind it, as the shell connects them. The
/// overlay is drawn in software and clicked at the place where each control is shown.
class TabletControlsTest : public ::testing::Test {
protected:
    TabletControlsTest() {
        AddBlock(session_);
        desktop_ = std::make_unique<DesktopWorkspace>(session_);
        workspace_ = std::make_unique<TabletWorkspace>(session_);
        desktop_->SetPanelHost(workspace_.get());
        viewport_ = new viewport::ViewportWidget;
        viewport_->SyncDocument(session_);
        desktop_->AttachViewport(viewport_);
        workspace_->Bridge()->SetHost(desktop_.get());
        workspace_->AttachViewport(viewport_);
        const auto sync = [this]() {
            ++mutations_;
            viewport_->SyncDocument(session_);
            workspace_->SyncDocument();
            desktop_->RefreshFromDocument();
        };
        QObject::connect(workspace_.get(), &TabletWorkspace::DocumentMutated, workspace_.get(), sync);
        QObject::connect(desktop_.get(), &DesktopWorkspace::DocumentMutated, workspace_.get(), sync);
        QObject::connect(desktop_.get(), &DesktopWorkspace::SketchStateChanged,
                         Bridge(), &TabletBridge::UpdateSketch);
        QObject::connect(desktop_.get(), &DesktopWorkspace::StatusMessage, Bridge(), &TabletBridge::ShowToast);
        QObject::connect(desktop_.get(), &DesktopWorkspace::DocumentTitleChanged,
                         Bridge(), &TabletBridge::UpdateTitle);
        workspace_->resize(1000, 750);
        // The shared viewport needs OpenGL, which these tests do without.
        viewport_->hide();
        workspace_->show();
        overlay_ = workspace_->findChild<QQuickWidget*>();
        QApplication::processEvents();
    }

    TabletBridge* Bridge() const { return workspace_->Bridge(); }

    void Select(SelectionKind kind, const std::string& subId) {
        SelectionInfo sel;
        sel.kind = kind;
        sel.bodyId = "body_1";
        sel.subId = subId;
        viewport_->SetSelection(sel);
        QTest::qWait(50);
    }

    void SelectTopFace() { Select(SelectionKind::Face, TopFace(session_)); }
    void SelectEdge() { Select(SelectionKind::Edge, session_.ListEdges("body_1").front().id); }

    static QQuickItem* FindText(QQuickItem* parent, const QString& text) {
        for (QQuickItem* child : parent->childItems()) {
            if (!child->isVisible()) {
                continue;
            }
            if (child->property("text").toString() == text) {
                return child;
            }
            if (QQuickItem* found = FindText(child, text)) {
                return found;
            }
        }
        return nullptr;
    }

    bool Shows(const QString& text) const {
        return FindText(overlay_->quickWindow()->contentItem(), text) != nullptr;
    }

    void ClickAt(QPointF at) {
        QTest::mouseClick(overlay_, Qt::LeftButton, Qt::NoModifier, at.toPoint());
        QTest::qWait(50); // Commands run after the click that asked for them.
    }

    void Click(const QString& text) {
        QQuickItem* item = FindText(overlay_->quickWindow()->contentItem(), text);
        ASSERT_NE(item, nullptr) << "no control says " << text.toStdString();
        ClickAt(item->mapToScene(QPointF(item->width() / 2, item->height() / 2)));
    }

    void Drag(QPointF from, QPointF to) {
        QTest::mousePress(overlay_, Qt::LeftButton, Qt::NoModifier, from.toPoint());
        for (int step = 1; step <= 10; ++step) {
            QTest::mouseMove(overlay_, (from + (to - from) * step / 10.0).toPoint());
            QTest::qWait(5);
        }
        QTest::mouseRelease(overlay_, Qt::LeftButton, Qt::NoModifier, to.toPoint());
        QTest::qWait(50);
    }

    /// Drags the arrow by this many pixels in the direction it points.
    void DragArrow(double pixels) {
        const auto handle = Bridge()->Handle();
        ASSERT_TRUE(handle.value("visible").toBool());
        const double angle = handle.value("angle").toDouble() * std::numbers::pi / 180.0;
        const QPointF along(std::cos(angle), std::sin(angle));
        const QPointF grip = QPointF(handle.value("x").toDouble(), handle.value("y").toDouble()) + 40.0 * along;
        Drag(grip, grip + pixels * along);
    }

    static QStringList Labels(const QVariantList& entries) {
        QStringList out;
        for (const auto& entry : entries) {
            out << entry.toMap().value("label").toString();
        }
        return out;
    }

    std::string Toast() const { return Bridge()->ToastMessage().toStdString(); }
    double Volume() const { return session_.GetBodyVolume("body_1").value; }

    document::DocumentSession session_;
    std::unique_ptr<DesktopWorkspace> desktop_;
    std::unique_ptr<TabletWorkspace> workspace_;
    viewport::ViewportWidget* viewport_ = nullptr; // Owned by workspace_
    QQuickWidget* overlay_ = nullptr;
    int mutations_ = 0;
};

TEST(LiveEditTest, KeepsOneUndoStepForManyValues) {
    document::DocumentSession session;
    AddBlock(session);
    LiveEdit edit(session);
    ASSERT_EQ(edit.Start(EditKind::Extrude, {"body_1", TopFace(session), {}}), "");
    const int before = session.OcafUndoCount();
    for (const double value : {1.0, 4.0, -3.0, 10.0}) {
        EXPECT_EQ(edit.SetValue(value), "");
        EXPECT_NEAR(session.GetBodyVolume("body_1").value, 6000.0 * (40.0 + value), 1.0);
    }
    EXPECT_TRUE(edit.Finish());
    EXPECT_EQ(session.OcafUndoCount(), before + 1);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, kBlock, 1.0);
}

TEST(LiveEditTest, CancelAndZeroLeaveTheDocumentAsItWas) {
    document::DocumentSession session;
    AddBlock(session);
    const auto content = session.ContentId();
    LiveEdit edit(session);
    edit.Start(EditKind::Shell, {"body_1", TopFace(session), {}});
    EXPECT_EQ(edit.SetValue(3.0), "");
    EXPECT_NE(session.ContentId(), content);
    edit.Cancel();
    EXPECT_EQ(session.ContentId(), content);

    edit.Start(EditKind::Extrude, {"body_1", TopFace(session), {}});
    edit.SetValue(5.0);
    edit.SetValue(0.0);
    EXPECT_FALSE(edit.Finish());
    EXPECT_EQ(session.ContentId(), content);
}

TEST(LiveEditTest, RefusedValueKeepsTheLastOneThatWorked) {
    document::DocumentSession session;
    AddBlock(session);
    LiveEdit edit(session);
    edit.Start(EditKind::Fillet, {"body_1", session.ListEdges("body_1").front().id, {}});
    ASSERT_EQ(edit.SetValue(5.0), "");
    const double rounded = session.GetBodyVolume("body_1").value;
    EXPECT_NE(edit.SetValue(500.0), "");
    EXPECT_EQ(edit.Value(), 5.0);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, rounded, 1.0e-6);
}

TEST(LiveEditTest, DoesNotUndoWhatSomeoneElseDid) {
    document::DocumentSession session;
    AddBlock(session);
    LiveEdit edit(session);
    edit.Start(EditKind::Extrude, {"body_1", TopFace(session), {}});
    edit.SetValue(5.0);
    document::FeatureNode other;
    other.type = document::FeatureType::Sphere;
    other.origin = {300.0, 0.0, 0.0};
    other.parameters = {{"radius", 5.0}};
    ASSERT_TRUE(session.AddFeature(other).ok);
    edit.Cancel();
    EXPECT_EQ(session.ListBodies().size(), 2u);
}

TEST_F(TabletControlsTest, AddMenuCreatesBodiesNextToEachOther) {
    for (const char* shape : {"Box", "Cylinder", "Sphere"}) {
        Click("Add");
        Click(shape);
    }
    const auto bodies = session_.ListBodies();
    ASSERT_EQ(bodies.size(), 4u);
    EXPECT_EQ(mutations_, 3);
    for (std::size_t i = 1; i < bodies.size(); ++i) {
        EXPECT_GT(bodies[i].bounds.min.x, bodies[i - 1].bounds.max.x) << bodies[i].name;
        EXPECT_NEAR(bodies[i].bounds.SizeZ(), 40.0, 0.1) << bodies[i].name;
        EXPECT_NEAR(bodies[i].bounds.min.z, 0.0, 0.1) << bodies[i].name;
    }
}

TEST_F(TabletControlsTest, EveryCommandAndStepHasADrawing) {
    const auto commands = Bridge()->search({});
    EXPECT_GT(commands.size(), 40);
    // Buttons of the desktop's window, and those that the tablet has its own controls for
    for (const char* name : {"Dark", "Reverse Zoom", "SpaceMouse", "Wireframe", "Zoom All"}) {
        EXPECT_TRUE(Bridge()->search(name).isEmpty()) << name;
    }
    for (const auto& entry : commands) {
        const auto command = entry.toMap();
        EXPECT_FALSE(ui::icons::FindIcon(command.value("icon").toString()).isEmpty())
            << command.value("label").toString().toStdString();
    }
    for (int type = 0; type <= static_cast<int>(document::FeatureType::RevolveSketch); ++type) {
        document::FeatureNode step;
        step.type = static_cast<document::FeatureType>(type);
        const QString icon = TabletBridge::IconFor(step);
        EXPECT_NE(icon, "feature") << type;
        EXPECT_FALSE(ui::icons::FindIcon(icon).isEmpty()) << icon.toStdString();
    }
}

TEST_F(TabletControlsTest, MenuFollowsTheSelection) {
    EXPECT_FALSE(Shows("Offset Face"));
    SelectTopFace();
    EXPECT_TRUE(Shows("Offset Face"));
    EXPECT_TRUE(Shows("Shell"));
    EXPECT_FALSE(Shows("Fillet"));
    SelectEdge();
    EXPECT_TRUE(Shows("Fillet"));
    EXPECT_FALSE(Shows("Shell"));
    Select(SelectionKind::Body, {});
    EXPECT_TRUE(Shows("Isolate"));
}

TEST_F(TabletControlsTest, ArrowDragPreviewsAndTappingElsewhereKeepsIt) {
    SelectTopFace();
    DragArrow(60.0);
    const double value = Bridge()->EditValue();
    EXPECT_GT(value, 1.0);
    EXPECT_NEAR(Volume(), 6000.0 * (40.0 + value), 1.0) << Toast();
    EXPECT_EQ(mutations_, 0);

    Click("Items"); // Not the model, so the value stays open
    EXPECT_EQ(Bridge()->EditValue(), value);
    ClickAt({500.0, 740.0});
    EXPECT_EQ(mutations_, 1);
    EXPECT_NEAR(Volume(), 6000.0 * (40.0 + value), 1.0);
    ASSERT_TRUE(session_.Undo().ok);
    EXPECT_NEAR(Volume(), kBlock, 1.0);
}

TEST_F(TabletControlsTest, UndoTakesBackAnOpenValue) {
    SelectTopFace();
    Click("Extrude");
    Bridge()->setEditValue(7.0);
    EXPECT_NEAR(Volume(), 6000.0 * 47.0, 1.0);
    Click("Undo");
    EXPECT_NEAR(Volume(), kBlock, 1.0);
    EXPECT_EQ(session_.ListFeatures().size(), 1u);
}

TEST_F(TabletControlsTest, ShellHollowsTheBody) {
    SelectTopFace();
    Click("Shell");
    Bridge()->setEditValue(2.0);
    EXPECT_NEAR(Volume(), kBlock - 96.0 * 56.0 * 38.0, 1.0) << Toast();
}

TEST_F(TabletControlsTest, KeypadAcceptsFractionsOfAMillimeter) {
    SelectTopFace();
    Click("0 mm");
    for (const char* key : {"2", ".", "2", "5"}) {
        Click(key);
    }
    Click("Done");
    EXPECT_NEAR(Volume() - kBlock, 2.25 * 6000.0, 0.5) << Toast();
    Bridge()->setEditValue(-3.0);
    EXPECT_NEAR(Volume() - kBlock, -3.0 * 6000.0, 0.5) << Toast();
}

TEST_F(TabletControlsTest, ValueWithoutSelectionSaysWhatToDo) {
    Bridge()->setEditValue(5.0);
    EXPECT_EQ(Toast(), "Tap a face or edge first.");
    EXPECT_EQ(mutations_, 0);
}

TEST_F(TabletControlsTest, EveryDesktopCommandIsReachable) {
    const QStringList found = Labels(Bridge()->search({}));
    for (const char* label : {"Sweep", "Loft", "Rib", "Work Plane", "Mirror", "Component", "Bill of Materials", "Flange", "Stitch"}) {
        EXPECT_TRUE(found.contains(label)) << label;
    }
    for (const auto& command : desktop_->Commands()) {
        EXPECT_NE(command.label, "");
    }
    EXPECT_EQ(Labels(Bridge()->search("swee")), QStringList{"Sweep"});
}

TEST_F(TabletControlsTest, MenuRunsADesktopCommand) {
    bool sawDialog = false;
    QTimer::singleShot(150, [&]() {
        // The panel of the command lies over the tablet interface, not over the hidden desktop.
        if (auto* panel = workspace_->findChild<QDialog*>("commandPanel")) {
            sawDialog = panel->isVisible();
            panel->accept();
        }
    });
    Click("Tools");
    Click("Sweep");
    EXPECT_TRUE(sawDialog);
    EXPECT_EQ(session_.ListBodies().size(), 2u) << Toast();
}

TEST_F(TabletControlsTest, DrawsASketchAndExtrudesIt) {
    Click("Sketch");
    Click("Top plane (XY)");
    ASSERT_TRUE(Bridge()->Sketch().value("open").toBool());
    EXPECT_FALSE(Shows("Items"));
    Click("Rect");
    EXPECT_EQ(Bridge()->Sketch().value("tool").toString(), "sketch.rect");
    Drag({400.0, 300.0}, {600.0, 450.0});
    Click("Done");
    ASSERT_FALSE(Bridge()->Sketch().value("open").toBool()) << Toast();
    ASSERT_EQ(Bridge()->SelectionKindString(), "sketch");

    Bridge()->setEditValue(12.0);
    const auto bodies = session_.ListBodies();
    ASSERT_EQ(bodies.size(), 2u) << Toast();
    EXPECT_NEAR(bodies.back().bounds.SizeZ(), 12.0, 0.01);
    EXPECT_NEAR(bodies.back().bounds.SizeX() / bodies.back().bounds.SizeY(), 200.0 / 150.0, 0.05);
}

TEST_F(TabletControlsTest, SketchOnAFaceCutsIntoTheBody) {
    SelectTopFace();
    Click("Sketch");
    Click("Face or work plane");
    ASSERT_TRUE(Bridge()->Sketch().value("open").toBool()) << Toast();
    Click("Circle");
    Drag({500.0, 375.0}, {540.0, 375.0});
    Click("Done");
    ASSERT_EQ(Bridge()->SelectionKindString(), "sketch") << Toast();
    Bridge()->setEditValue(-10.0);
    EXPECT_LT(Volume(), kBlock - 10.0) << Toast();
    EXPECT_EQ(session_.ListBodies().size(), 1u);
}

TEST_F(TabletControlsTest, SecondFingerStopsDrawing) {
    Bridge()->run("sketch:2");
    Bridge()->run("sketch.line");
    QTest::qWait(50);
    Bridge()->drawStart(300.0, 300.0);
    Bridge()->drawMove(400.0, 300.0);
    Bridge()->drawCancel(400.0, 300.0);
    EXPECT_EQ(Bridge()->Sketch().value("status").toString(), "");
    Bridge()->drawStart(300.0, 300.0);
    Bridge()->drawMove(400.0, 300.0);
    Bridge()->drawEnd(400.0, 300.0);
    EXPECT_NE(Bridge()->Sketch().value("status").toString(), "");
}

TEST_F(TabletControlsTest, SavesFromTheFileMenu) {
    QTemporaryDir folder;
    const QString file = folder.filePath("tablet.spark3d");
    QTimer::singleShot(400, [&]() {
        if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            // selectFile leaves the name alone while its field has the focus
            dialog->findChild<QLineEdit*>()->setText(file);
            static_cast<QDialog*>(dialog)->accept();
        }
    });
    Bridge()->UpdateTitle("Part1 *");
    Click("Part1 *");
    Click("Save");
    EXPECT_TRUE(QFile::exists(file)) << Toast();
    EXPECT_EQ(Bridge()->Title(), "tablet");
}

TEST_F(TabletControlsTest, HidesAndIsolatesBodies) {
    Click("Add");
    Click("Box");
    const QString second = QString::fromStdString(session_.ListBodies().back().id);
    Bridge()->isolate(second);
    ASSERT_EQ(Bridge()->Items().size(), 2);
    EXPECT_FALSE(Bridge()->Items().front().toMap().value("shown").toBool());
    EXPECT_TRUE(Bridge()->Items().back().toMap().value("shown").toBool());
    QTest::qWait(50);
    Click("Show all");
    EXPECT_TRUE(Bridge()->Items().front().toMap().value("shown").toBool());
}

TEST_F(TabletControlsTest, HistoryChangesAnEarlierStep) {
    Click("History");
    Click(Bridge()->History().front().toMap().value("name").toString());
    ASSERT_TRUE(Shows("Dz"));
    Bridge()->setFeatureParameter("seed", "dz", 50.0);
    EXPECT_NEAR(Volume(), 6000.0 * 50.0, 1.0) << Toast();
}

TEST_F(TabletControlsTest, MaterialAndLightAreButtons) {
    Click("Visualize");
    Click("Warm");
    EXPECT_EQ(Toast(), "Lighting: warm");
    Bridge()->applyAppearance("glass");
    EXPECT_EQ(desktop_->Appearance(), "glass");
    EXPECT_TRUE(desktop_->IsModified());
}

TEST_F(TabletControlsTest, ShowsNoQmlErrors) {
    g_messages.clear();
    const QtMessageHandler previous = qInstallMessageHandler(RecordMessage);
    for (const char* panel : {"Items", "History", "Visualize", "Search", "More", "Tools"}) {
        Click(panel);
    }
    SelectTopFace();
    Bridge()->run("sketch:2");
    QTest::qWait(50);
    workspace_.reset();
    qInstallMessageHandler(previous);
    EXPECT_TRUE(g_messages.filter("qrc:").isEmpty()) << g_messages.join('\n').toStdString();
}

} // namespace

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    if (GTEST_FLAG_GET(list_tests)) {
        return RUN_ALL_TESTS();
    }
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    QApplication app(argc, argv);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    return RUN_ALL_TESTS();
}
