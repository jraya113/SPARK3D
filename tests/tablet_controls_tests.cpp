#include "building_controller.hpp"
#include "drawing_canvas.hpp"
#include "openrocket_test_design.hpp"
#include "render_canvas.hpp"
#include "render_page.hpp"
#include "sketch_canvas.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/program_end.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/tablet/live_edit.hpp"
#include "spark3d/ui/tablet/tablet_workspace.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QJSValue>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPointingDevice>
#include <QPushButton>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSet>
#include <QStringList>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QtTest/QTest>

#include <set>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include <vtkGenericOpenGLRenderWindow.h>

using namespace spark3d;
using ui::desktop::DesktopWorkspace;
using ui::tablet::EditKind;
using ui::tablet::EditTarget;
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
        QObject::connect(desktop_.get(), &DesktopWorkspace::PanelStateChanged, Bridge(), &TabletBridge::UpdatePanel);
        QObject::connect(desktop_.get(), &DesktopWorkspace::SheetStateChanged,
                         Bridge(), &TabletBridge::UpdateSheet);
        QObject::connect(desktop_.get(), &DesktopWorkspace::SheetRedrawn,
                         Bridge(), &TabletBridge::PageRedrawn);
        QObject::connect(desktop_.get(), &DesktopWorkspace::RenderChanged,
                         Bridge(), &TabletBridge::UpdateRender);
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
        // A menu that just opened gets its places only with its first frame. On a busy computer that can take longer than
        // the wait after a click, and this click would miss its entry.
        overlay_->grabFramebuffer();
        QQuickItem* item = FindText(overlay_->quickWindow()->contentItem(), text);
        ASSERT_NE(item, nullptr) << "no control says " << text.toStdString();
        for (auto* parent = item->parentItem(); parent != nullptr; parent = parent->parentItem()) {
            if (parent->inherits("QQuickFlickable")) { // Long menus scroll.
                const double below = item->mapToItem(parent, QPointF(0, item->height())).y() + 20.0 - parent->height();
                if (below > 0.0) {
                    parent->setProperty("contentY", parent->property("contentY").toDouble() + below);
                }
                break;
            }
        }
        ClickAt(item->mapToScene(QPointF(item->width() / 2, item->height() / 2)));
    }

    /// Opens the sheet with the paper that the window offers.
    void StartDrawing() {
        QTimer::singleShot(200, [this]() {
            auto* ask = workspace_->findChild<QDialog*>("newDocumentDialog");
            ASSERT_NE(ask, nullptr);
            EXPECT_TRUE(ask->isVisible());
            ask->accept();
        });
        Click("Drawing");
        QTest::qWait(250);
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

    QVariantMap Handle(int index = 0) const { return Bridge()->Handles().value(index).toMap(); }

    /// Drags an arrow by this many pixels in the direction it points.
    void DragArrow(double pixels, int index = 0) {
        const auto handle = Handle(index);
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

    static SelectionInfo Item(SelectionKind kind, const std::string& body, const std::string& subId = {}) {
        SelectionInfo item;
        item.kind = kind;
        item.bodyId = body;
        item.subId = subId;
        return item;
    }

    /// What a tap on this part of the model does. The offscreen window has no 3D picture to tap on.
    void Pick(SelectionKind kind, const std::string& body, const std::string& subId = {}, bool twice = false) {
        Bridge()->Picked(Item(kind, body, subId), -1000.0, -1000.0, twice);
        QTest::qWait(20);
    }
    void PickNothing() { Pick(SelectionKind::None, {}); }

    std::string AddBox(double x, double size) {
        document::FeatureNode box;
        box.type = document::FeatureType::Box;
        box.name = "Cube";
        box.origin = {x, 0.0, 0.0};
        box.parameters = {{"dx", size}, {"dy", size}, {"dz", size}};
        const auto result = session_.AddFeature(box);
        EXPECT_TRUE(result.ok) << result.error;
        emit workspace_->DocumentMutated();
        return result.affectedBodyIds.front();
    }

    std::string FaceTo(double x, double y, double z) const {
        for (const auto& face : session_.ListFaces("body_1")) {
            const auto& n = face.info.normal;
            if (n.x * x + n.y * y + n.z * z > 0.9) {
                return face.id;
            }
        }
        return {};
    }

    /// Hands the command panel that opens next to `use`, which has to close it.
    void WhenPanelOpens(const std::function<void(QDialog&)>& use) {
        auto* poll = new QTimer(workspace_.get());
        QObject::connect(poll, &QTimer::timeout, workspace_.get(), [this, poll, use, shown = 0, waited = 0]() mutable {
            const auto panels = workspace_->findChildren<QDialog*>("commandPanel");
            const auto panel = std::ranges::find_if(panels, [](const QDialog* each) { return each->isVisible(); });
            if (panel == panels.end()) {
                shown = 0;
                if (++waited > 1200) {
                    poll->stop();
                    ADD_FAILURE() << "no panel opened. " << Toast();
                }
                return;
            }
            if (++shown < 3) { // Its place and the page around it settle first.
                return;
            }
            poll->stop();
            use(**panel);
        });
        poll->start(50);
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
    ASSERT_EQ(edit.Start(EditKind::Extrude, {"body_1", {TopFace(session)}}), "");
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
    edit.Start(EditKind::Shell, {"body_1", {TopFace(session)}});
    EXPECT_EQ(edit.SetValue(3.0), "");
    EXPECT_NE(session.ContentId(), content);
    edit.Cancel();
    EXPECT_EQ(session.ContentId(), content);

    edit.Start(EditKind::Extrude, {"body_1", {TopFace(session)}});
    edit.SetValue(5.0);
    edit.SetValue(0.0);
    EXPECT_FALSE(edit.Finish());
    EXPECT_EQ(session.ContentId(), content);
}

TEST(LiveEditTest, RefusedValueKeepsTheLastOneThatWorked) {
    document::DocumentSession session;
    AddBlock(session);
    LiveEdit edit(session);
    edit.Start(EditKind::Fillet, {"body_1", {session.ListEdges("body_1").front().id}});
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
    edit.Start(EditKind::Extrude, {"body_1", {TopFace(session)}});
    edit.SetValue(5.0);
    document::FeatureNode other;
    other.type = document::FeatureType::Sphere;
    other.origin = {300.0, 0.0, 0.0};
    other.parameters = {{"radius", 5.0}};
    ASSERT_TRUE(session.AddFeature(other).ok);
    edit.Cancel();
    EXPECT_EQ(session.ListBodies().size(), 2u);
}

TEST(LiveEditTest, MovesAndTurnsABodyInPlace) {
    document::DocumentSession session;
    AddBlock(session);
    LiveEdit edit(session);
    EditTarget body;
    body.bodyIds = {"body_1"};
    ASSERT_EQ(edit.Start(EditKind::MoveBody, body), "");
    ASSERT_EQ(edit.Handles().size(), 6u);
    const int before = session.OcafUndoCount();
    EXPECT_EQ(edit.SetValue(15.0, 0), "");
    EXPECT_EQ(edit.SetValue(90.0, 5), ""); // Around Z, through the middle
    EXPECT_EQ(edit.SetValue(-10.0, 2), "");
    const auto box = session.GetBodyBoundingBox("body_1").value;
    EXPECT_NEAR(box.min.x, 15.0 + 50.0 - 30.0, 1.0e-4);
    EXPECT_NEAR(box.max.y, 30.0 + 50.0, 1.0e-4);
    EXPECT_NEAR(box.min.z, -10.0, 1.0e-4);
    EXPECT_EQ(session.ListFeatures().size(), 2u) << "one step in the history";

    // A second turn comes after the first, around the axis that the arrows show.
    EXPECT_EQ(edit.SetValue(90.0, 3), "");
    const auto turned = session.GetBodyBoundingBox("body_1").value;
    EXPECT_NEAR(turned.SizeX(), 60.0, 1.0e-4);
    EXPECT_NEAR(turned.SizeY(), 40.0, 1.0e-4);
    EXPECT_NEAR(turned.SizeZ(), 100.0, 1.0e-4);
    EXPECT_NEAR(0.5 * (turned.min.z + turned.max.z), 10.0, 1.0e-4);
    EXPECT_TRUE(edit.Finish());
    EXPECT_EQ(session.OcafUndoCount(), before + 1);
}

TEST(LiveEditTest, WorksOnSeveralItemsAtOnce) {
    document::DocumentSession session;
    AddBlock(session);
    LiveEdit edit(session);
    std::vector<std::string> ends;
    for (const auto& face : session.ListFaces("body_1")) {
        if (std::abs(face.info.normal.x) > 0.9) {
            ends.push_back(face.id);
        }
    }
    ASSERT_EQ(ends.size(), 2u);
    ASSERT_EQ(edit.Start(EditKind::OffsetFace, {"body_1", ends}), "");
    EXPECT_EQ(edit.SetValue(5.0), "");
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 110.0 * 60.0 * 40.0, 1.0);
    edit.Cancel();
    ASSERT_EQ(edit.Start(EditKind::Shell, {"body_1", ends}), "");
    EXPECT_EQ(edit.SetValue(2.0), "");
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, kBlock - 100.0 * 56.0 * 36.0, 1.0);
    edit.Cancel();
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, kBlock, 1.0e-3);
}

TEST(LiveEditTest, ScalesFromTheMiddleAndTiltsFaces) {
    document::DocumentSession session;
    AddBlock(session);
    LiveEdit edit(session);
    EditTarget body;
    body.bodyIds = {"body_1"};
    ASSERT_EQ(edit.Start(EditKind::ScaleBody, body), "");
    EXPECT_EQ(edit.Value(), 1.0);
    EXPECT_EQ(edit.SetValue(2.0), "");
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 8.0 * kBlock, 1.0);
    EXPECT_NEAR(session.GetBodyBoundingBox("body_1").value.min.x, -50.0, 1.0e-4);
    EXPECT_EQ(edit.SetValue(1.0), "");
    EXPECT_FALSE(edit.Finish()) << "a factor of 1 changes nothing";

    ASSERT_EQ(edit.Start(EditKind::TiltFace, {"body_1", {TopFace(session)}}), "");
    ASSERT_EQ(edit.Handles().size(), 2u);
    const std::size_t alongY = std::abs(edit.Handles()[1].direction.y) > 0.9 ? 1 : 0;
    ASSERT_GT(std::abs(edit.Handles()[alongY].direction.y), 0.9);
    EXPECT_EQ(edit.SetValue(10.0, alongY), "");
    // It turns about its middle, so as much goes up as comes down.
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, kBlock, 1.0);
    const auto box = session.GetBodyBoundingBox("body_1").value;
    EXPECT_NEAR(box.max.z, 40.0 + 50.0 * std::tan(10.0 * std::numbers::pi / 180.0), 1.0e-3);
    const auto sign = edit.Handles()[alongY].direction.y;
    for (const auto& face : session.ListFaces("body_1")) {
        if (face.info.normal.z > 0.9) {
            EXPECT_NEAR(face.info.normal.x * sign, std::sin(10.0 * std::numbers::pi / 180.0), 1.0e-6);
        }
    }
    EXPECT_EQ(edit.SetValue(5.0, 1 - alongY), "") << "both ways at once";
    EXPECT_TRUE(session.ValidateAll());
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, kBlock, 1.0);
    EXPECT_TRUE(edit.Finish());

    ASSERT_EQ(edit.Start(EditKind::MoveBody, body), "");
    EXPECT_EQ(edit.SetValue(20.0, 5), "");
    EXPECT_EQ(edit.SetValue(7.0, 0), "");
    EXPECT_TRUE(edit.Finish());
    const auto text = document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    document::DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(document::ParseDocument(text.value).value).ok);
    const auto was = session.GetBodyBoundingBox("body_1").value;
    const auto is = opened.GetBodyBoundingBox("body_1").value;
    EXPECT_NEAR(is.min.x, was.min.x, 1.0e-6) << "the file keeps where a body was turned and a face tilted";
    EXPECT_NEAR(is.min.y, was.min.y, 1.0e-6);
    EXPECT_NEAR(is.max.y, was.max.y, 1.0e-6);
    EXPECT_NEAR(is.max.z, was.max.z, 1.0e-6);
}

/// A finger that moves over a long menu scrolls it. The model behind the menu must not take that finger.
TEST_F(TabletControlsTest, AFingerScrollsALongMenu) {
    Click("More");
    QQuickItem* list = nullptr;
    const std::function<void(QQuickItem*)> look = [&](QQuickItem* item) {
        if (!item->isVisible()) {
            return;
        }
        if (item->inherits("QQuickFlickable") && item->property("contentHeight").toDouble() > item->height() + 200.0) {
            list = item;
        }
        std::ranges::for_each(item->childItems(), look);
    };
    look(overlay_->quickWindow()->contentItem());
    ASSERT_NE(list, nullptr) << "no long list is open";

    auto* screen = QTest::createTouchDevice();
    const auto camera = workspace_->findChild<viewport::ViewportWidget*>()->CaptureCameraState();
    const QPoint at = overlay_->mapTo(workspace_.get(), list->mapToScene(QPointF(list->width() / 2.0, list->height() - 40.0)).toPoint());
    QTest::touchEvent(workspace_->windowHandle(), screen).press(0, at);
    for (int step = 1; step <= 10; ++step) {
        QTest::qWait(20);
        QTest::touchEvent(workspace_->windowHandle(), screen).move(0, at - QPoint(0, 15 * step));
    }
    QTest::touchEvent(workspace_->windowHandle(), screen).release(0, at - QPoint(0, 150));
    QTest::qWait(300);
    EXPECT_TRUE(list->isVisible()) << "the menu stays open";
    EXPECT_GT(list->property("contentY").toDouble(), 60.0) << "the list moved";
    EXPECT_EQ(workspace_->findChild<viewport::ViewportWidget*>()->CaptureCameraState().position, camera.position) << "the view stays";
}

TEST_F(TabletControlsTest, TapsCollectFacesOfOneBody) {
    Pick(SelectionKind::Face, "body_1", FaceTo(1, 0, 0));
    Pick(SelectionKind::Face, "body_1", FaceTo(-1, 0, 0));
    EXPECT_TRUE(Shows("2 faces"));
    EXPECT_EQ(viewport_->SelectedItems().size(), 2u);
    Bridge()->setEditValue(5.0);
    EXPECT_NEAR(Volume(), 110.0 * 60.0 * 40.0, 1.0) << Toast();
    Bridge()->cancelEdit();

    Pick(SelectionKind::Face, "body_1", FaceTo(1, 0, 0));
    Pick(SelectionKind::Face, "body_1", FaceTo(1, 0, 0));
    EXPECT_EQ(Bridge()->SelectionKindString(), "none") << "a second tap takes it out again";
    Pick(SelectionKind::Face, "body_1", FaceTo(1, 0, 0));
    Pick(SelectionKind::Edge, "body_1", session_.ListEdges("body_1").front().id);
    EXPECT_TRUE(Shows("Edge"));
    EXPECT_TRUE(Shows("Fillet"));
    PickNothing();
    EXPECT_EQ(Bridge()->SelectionKindString(), "none");
}

TEST_F(TabletControlsTest, DeleteFaceSaysWhyAFaceHasToStay) {
    Pick(SelectionKind::Face, "body_1", FaceTo(1, 0, 0));
    Bridge()->run(QStringLiteral("tablet.delete_face"));
    EXPECT_NE(Toast().find("cannot close"), std::string::npos) << Toast();
    EXPECT_EQ(session_.ListFeatures().size(), 1u);
    EXPECT_NEAR(Volume(), kBlock, 1.0);
}

TEST_F(TabletControlsTest, PanelsDoNotCoverTheValueOfAnArrow) {
    viewport_->SetStandardView(viewport::StandardView::Front);
    Pick(SelectionKind::Face, "body_1", FaceTo(-1, 0, 0)); // Its arrow points to the left
    Bridge()->setEditValue(15.0);
    // The hidden 3D view may have no size, and then it can't pan. So move the camera itself.
    const auto start = viewport_->CaptureCameraState();
    const auto moveCamera = [&](double x) {
        auto camera = start;
        camera.position[0] += x;
        camera.focalPoint[0] += x;
        viewport_->RestoreCameraState(camera);
        QTest::qWait(20);
        return Handle().value("x").toDouble();
    };
    const double before = moveCamera(0.0);
    const double perMm = (moveCamera(10.0) - before) / 10.0;
    ASSERT_LT(perMm, 0.0);
    moveCamera((310.0 - before) / perMm);
    ASSERT_NEAR(Handle().value("x").toDouble(), 310.0, 5.0);
    const auto left = [this](const char* text) {
        const auto* item = FindText(overlay_->quickWindow()->contentItem(), text);
        return item ? item->mapToScene(QPointF()).x() : 0.0;
    };
    const double panel = left("Offset Face");
    ASSERT_GT(panel, 0.0);
    EXPECT_GT(left("15 mm"), panel + 184.0);
}

TEST_F(TabletControlsTest, SeveralEdgesGetOneFillet) {
    for (const auto& edge : session_.ListEdges("body_1")) {
        if (std::abs(edge.info.midpoint.z - 20.0) < 1.0) {
            Pick(SelectionKind::Edge, "body_1", edge.id);
        }
    }
    EXPECT_TRUE(Shows("4 edges"));
    Bridge()->setEditValue(5.0);
    EXPECT_NEAR(Volume(), kBlock - (4.0 - std::numbers::pi) * 25.0 * 40.0, 1.0) << Toast();
    EXPECT_EQ(session_.ListFeatures().size(), 2u);
}

TEST_F(TabletControlsTest, JoinsAndCutsBodies) {
    const std::string tool = AddBox(90.0, 30.0);
    Pick(SelectionKind::Body, "body_1", {}, true);
    EXPECT_FALSE(Shows("Union"));
    Pick(SelectionKind::Body, tool);
    EXPECT_TRUE(Shows("2 bodies"));
    Click("Subtract");
    ASSERT_EQ(session_.ListBodies().size(), 1u) << Toast();
    EXPECT_NEAR(Volume(), kBlock - 10.0 * 30.0 * 30.0, 1.0);
    EXPECT_EQ(Bridge()->SelectionKindString(), "body");
    Click("Undo");
    ASSERT_EQ(session_.ListBodies().size(), 2u);
    Bridge()->finishEdit();
    Pick(SelectionKind::Body, "body_1");
    Pick(SelectionKind::Body, tool);
    Click("Union");
    EXPECT_NEAR(Volume(), kBlock + 20.0 * 30.0 * 30.0, 1.0) << Toast();
}

TEST_F(TabletControlsTest, ArrowsMoveAndKnobsTurnABody) {
    viewport_->SetStandardView(viewport::StandardView::Isometric);
    Pick(SelectionKind::Body, "body_1", {}, true);
    ASSERT_EQ(Bridge()->HandleCount(), 6);
    for (int i = 0; i < 6; ++i) {
        EXPECT_TRUE(Handle(i).value("visible").toBool()) << i;
    }
    DragArrow(50.0, 2);
    const auto up = session_.GetBodyBoundingBox("body_1").value;
    EXPECT_GT(up.min.z, 1.0) << Toast();
    EXPECT_NEAR(up.min.x, 0.0, 1.0e-6);
    EXPECT_TRUE(Handle(2).value("labeled").toBool());

    // Seen from above, dragging a knob counter-clockwise turns the body the same way.
    viewport_->SetStandardView(viewport::StandardView::Top);
    QTest::qWait(20);
    const auto knob = Handle(5);
    ASSERT_TRUE(knob.value("visible").toBool());
    const QPointF at(knob.value("x").toDouble(), knob.value("y").toDouble());
    const QPointF center(500.0, 375.0);
    ASSERT_GT(std::hypot(at.x() - center.x(), at.y() - center.y()), 50.0);
    const QPointF r = at - center;
    const double quarter = 30.0 * std::numbers::pi / 180.0;
    Drag(at, center + QPointF(r.x() * std::cos(quarter) + r.y() * std::sin(quarter),
                              -r.x() * std::sin(quarter) + r.y() * std::cos(quarter)));
    EXPECT_NEAR(Bridge()->EditValue(), 30.0, 3.0) << Toast();
    Bridge()->finishEdit();
    EXPECT_EQ(session_.ListFeatures().size(), 2u);
}

TEST_F(TabletControlsTest, TapOnAnArrowTypesItsValue) {
    Pick(SelectionKind::Body, "body_1", {}, true);
    const auto handle = Handle(0);
    const double angle = handle.value("angle").toDouble() * std::numbers::pi / 180.0;
    ClickAt(QPointF(handle.value("x").toDouble(), handle.value("y").toDouble()) + 50.0 * QPointF(std::cos(angle), std::sin(angle)));
    ASSERT_TRUE(Shows("Move along X"));
    Click("7");
    Click("Done");
    EXPECT_NEAR(session_.GetBodyBoundingBox("body_1").value.min.x, 7.0, 1.0e-4) << Toast();
}

TEST_F(TabletControlsTest, TimeToShowTheFirstTapDoesNotPartADoubleTap) {
    const int interval = QGuiApplication::styleHints()->mouseDoubleClickInterval();
    const auto slow = QObject::connect(Bridge(), &TabletBridge::SelectionUpdated, Bridge(), [&]() { QThread::msleep(static_cast<unsigned long>(interval) + 100); });
    Bridge()->tap(500.0, 740.0);
    Bridge()->Picked(Item(SelectionKind::Face, "body_1", FaceTo(1, 0, 0)), 500.0, 740.0, false);
    ASSERT_EQ(Bridge()->SelectionKindString(), "face");
    EXPECT_TRUE(Bridge()->secondTap(500.0, 740.0));
    QObject::disconnect(slow);

    // The time that the person takes counts.
    Bridge()->tap(500.0, 740.0);
    QTest::qWait(interval + 100);
    EXPECT_FALSE(Bridge()->secondTap(500.0, 740.0));
}

TEST_F(TabletControlsTest, MeasuresOneAndTwoItems) {
    Click("Measure");
    Pick(SelectionKind::Face, "body_1", FaceTo(1, 0, 0));
    EXPECT_TRUE(Shows(viewport::NumberText(2400.0) + " mm²"));
    EXPECT_FALSE(Bridge()->EditActive());
    Pick(SelectionKind::Face, "body_1", FaceTo(-1, 0, 0));
    EXPECT_TRUE(Shows("Distance"));
    EXPECT_TRUE(Shows("100 mm"));
    EXPECT_TRUE(Bridge()->MeasureLine().value("visible").toBool());
    Pick(SelectionKind::Edge, "body_1", session_.ListEdges("body_1").front().id);
    EXPECT_EQ(viewport_->SelectedItems().size(), 2u) << "the oldest item makes room";
    Pick(SelectionKind::Body, "body_1", {}, true);
    EXPECT_EQ(viewport_->SelectedItems().back().kind, SelectionKind::Body);
    Click("Measure");
    EXPECT_FALSE(Bridge()->MeasureState().value("on").toBool());
    EXPECT_EQ(Bridge()->SelectionKindString(), "none");
}

TEST_F(TabletControlsTest, SectionCutsThePictureOnly) {
    const auto content = session_.ContentId();
    Click("Section");
    ASSERT_TRUE(viewport_->Section());
    EXPECT_NEAR(viewport_->Section()->origin.y, 30.0, 1.0e-6);
    Click("Top");
    EXPECT_NEAR(viewport_->Section()->origin.z, 20.0, 1.0e-6);
    EXPECT_GT(viewport_->Section()->normal.z, 0.9);
    Click("Flip");
    EXPECT_LT(viewport_->Section()->normal.z, -0.9);
    DragArrow(30.0);
    EXPECT_GT(viewport_->Section()->origin.z, 21.0);
    Bridge()->setHandleValue(0, 12.5);
    EXPECT_NEAR(viewport_->Section()->origin.z, 12.5, 1.0e-6);
    Click("On face");
    EXPECT_EQ(Toast(), "Select a flat face first.");
    Pick(SelectionKind::Face, "body_1", FaceTo(1, 0, 0));
    Click("On face");
    EXPECT_NEAR(viewport_->Section()->origin.x, 75.0, 1.0e-6);
    EXPECT_EQ(session_.ContentId(), content);
    workspace_->ReleaseViewport();
    EXPECT_FALSE(viewport_->Section()) << "the desktop shows the whole model";
}

TEST_F(TabletControlsTest, TapInsideASketchSelectsIt) {
    Bridge()->run("sketch:2");
    Bridge()->run("sketch.rect");
    QTest::qWait(50);
    Drag({400.0, 300.0}, {600.0, 450.0});
    Click("Done");
    const auto handle = Handle();
    Bridge()->finishEdit();
    ASSERT_EQ(Bridge()->SelectionKindString(), "none");
    // The arrow stood in the middle of the sketch.
    Bridge()->Picked({}, handle.value("x").toDouble(), handle.value("y").toDouble(), false);
    EXPECT_EQ(Bridge()->SelectionKindString(), "sketch");
    Bridge()->Picked({}, -500.0, -500.0, false);
    EXPECT_EQ(Bridge()->SelectionKindString(), "none");
}

TEST_F(TabletControlsTest, HistoryEditsSuppressesMovesAndDeletesSteps) {
    const std::string second = AddBox(200.0, 10.0);
    const std::string step = session_.ListFeatures().back().id;
    Click("History");
    Click(Bridge()->History().back().toMap().value("name").toString());
    Click("Suppress");
    EXPECT_EQ(session_.ListBodies().size(), 1u);
    Click("Bring back");
    EXPECT_EQ(session_.ListBodies().size(), 2u);
    Click("Earlier");
    EXPECT_EQ(session_.ListFeatures().front().id, step) << Toast();
    Click("End here");
    EXPECT_TRUE(session_.ListFeatures().back().rolledBack);
    Click("To the end");
    EXPECT_FALSE(session_.ListFeatures().back().rolledBack);

    WhenPanelOpens([&](QDialog& panel) {
        EXPECT_TRUE(Bridge()->PanelOpen());
        EXPECT_TRUE(Bridge()->Handles().isEmpty());
        panel.findChild<QDoubleSpinBox*>("dx")->setValue(25.0);
        panel.accept();
    });
    Click("Edit");
    QTest::qWait(200);
    EXPECT_FALSE(Bridge()->PanelOpen());
    EXPECT_NEAR(session_.GetBodyVolume(second).value, 2500.0, 1.0e-6) << Toast();
    Click("Delete");
    EXPECT_EQ(session_.ListFeatures().size(), 1u) << Toast();
}

TEST_F(TabletControlsTest, OpenPanelTakesTheTaps) {
    std::vector<std::string> edges;
    for (const auto& edge : session_.ListEdges("body_1")) {
        edges.push_back(edge.id);
    }
    int picked = 0;
    WhenPanelOpens([&](QDialog& panel) {
        // The same feature as with the arrow, but from the desktop's command
        Pick(SelectionKind::Edge, "body_1", edges[0]);
        Pick(SelectionKind::Edge, "body_1", edges[1]);
        picked = static_cast<int>(viewport_->SelectedItems().size());
        EXPECT_TRUE(Bridge()->Handles().isEmpty());
        EXPECT_TRUE(Bridge()->Actions().isEmpty());
        panel.accept();
    });
    Bridge()->run("filletButton");
    QTest::qWait(400);
    EXPECT_EQ(picked, 2);
    ASSERT_EQ(session_.ListFeatures().size(), 2u) << Toast();
    EXPECT_EQ(session_.ListFeatures().back().targetEdgeIds.size(), 2u);
}

TEST_F(TabletControlsTest, ANetPointIsMovedByItsArrowAndThePanelScrolls) {
    viewport::CameraState camera; // From the front and a little from above, so that the arrow points up
    camera.position = {50, -1000, 300};
    camera.focalPoint = {50, 30, 40};
    camera.viewUp = {0, 0, 1};
    camera.parallelProjection = true;
    camera.parallelScale = 100;
    viewport_->RestoreCameraState(camera);
    SelectTopFace();
    const auto arrows = [this]() { return overlay_->rootContext()->contextProperty("formArrows").value<QObject*>(); };
    ASSERT_NE(arrows(), nullptr);
    WhenPanelOpens([&](QDialog& panel) {
        EXPECT_EQ(arrows()->property("count").toInt(), 0);
        auto* points = panel.findChild<QListWidget*>("points");
        const auto found = points->findItems("Row 3, column 3", Qt::MatchStartsWith);
        ASSERT_EQ(found.size(), 1);
        found.front()->setSelected(true);
        ASSERT_EQ(arrows()->property("count").toInt(), 1);
        const auto arrow = arrows()->property("list").toList().front().toMap();
        ASSERT_TRUE(arrow.value("visible").toBool());
        EXPECT_NEAR(arrow.value("angle").toDouble(), -90.0, 1.0);
        const QPointF grip(arrow.value("x").toDouble(), arrow.value("y").toDouble() - 40.0);
        Drag(grip, grip - QPointF(0, 60));
        const auto* outward = panel.findChild<QDoubleSpinBox*>("outward");
        EXPECT_GT(outward->value(), 10.0) << "60 pixels are at least 16 mm";
        EXPECT_LT(outward->value(), 25.0);
        EXPECT_NEAR(outward->value(), std::round(outward->value() * 2.0) / 2.0, 1.0e-6);

        // The list lies in the area that scrolls, and scrolls itself.
        const auto chosen = [points]() { return points->selectedItems().isEmpty() ? QString() : points->selectedItems().front()->text(); };
        points->scrollToTop();
        const QPoint second = points->visualItemRect(points->item(1)).center();
        const auto dragUp = [](QWidget* on, const QPoint& start) {
            QTest::mousePress(on, Qt::LeftButton, {}, start);
            for (int step = 1; step <= 10; ++step) {
                QTest::qWait(15);
                QTest::mouseMove(on, start - QPoint(0, 8 * step));
            }
            QTest::mouseRelease(on, Qt::LeftButton, {}, start - QPoint(0, 80));
            QTest::qWait(300);
        };
        dragUp(points->viewport(), QPoint(40, points->viewport()->height() - 10));
        EXPECT_GT(points->verticalScrollBar()->value(), 30);
        EXPECT_TRUE(chosen().startsWith("Row 3, column 3")) << "a swipe chooses nothing";
        QTest::qWait(1500); // A tap on a list that still glides only stops it.
        points->scrollToTop();
        workspace_->move(-300, 0); // Qt finds the widget of a tap only on the screen, which is 800 pixels wide here.
        QTest::mouseClick(points->viewport(), Qt::LeftButton, {}, second);
        EXPECT_TRUE(QTest::qWaitFor([&]() { return points->selectedItems().size() == 1 && points->item(1)->isSelected(); }));
        points->clearSelection();
        points->findItems("Row 3, column 3", Qt::MatchStartsWith).front()->setSelected(true);

        workspace_->resize(1000, 420);
        QTest::qWait(300);
        auto* area = panel.findChild<QScrollArea*>("panelScroll");
        ASSERT_GT(area->verticalScrollBar()->maximum(), 60);
        area->verticalScrollBar()->setValue(0);
        dragUp(area->viewport(), QPoint(12, area->viewport()->height() - 15));
        EXPECT_GT(area->verticalScrollBar()->value(), 30);
        panel.accept();
    });
    Bridge()->run("controlPointsButton");
    QTest::qWait(1500);
    ASSERT_EQ(session_.ListFeatures().size(), 2U) << Toast();
    ASSERT_EQ(session_.ListFeatures().back().pointMoves.size(), 1U);
    EXPECT_GT(session_.ListFeatures().back().pointMoves.front().offset.z, 10.0);
    EXPECT_EQ(arrows()->property("count").toInt(), 0) << "they go with the panel";
}

TEST_F(TabletControlsTest, TheMainMenuEndsAboveTheBarOfTheView) {
    const auto item = [this](const char* name) { return overlay_->rootObject()->findChild<QQuickItem*>(QString::fromLatin1(name)); };
    const auto place = [&](const QQuickItem* of) { return of->mapRectToScene(of->boundingRect()); };
    for (const int height : {600, 645, 750, 900}) { // 645 is a foldable of 2208 x 1840 pixels on its side.
        workspace_->resize(841, height);
        QTest::qWait(50);
        const auto menu = place(item("mainMenu"));
        EXPECT_LE(menu.bottom(), place(item("viewBar")).top()) << height;
        if (height > 600) { // Lower ones scroll.
            const auto redo = place(FindText(overlay_->quickWindow()->contentItem(), "Redo"));
            EXPECT_LE(redo.bottom(), menu.bottom()) << height;
        }
    }
}

TEST_F(TabletControlsTest, WallsAreDrawnAndSelectedByTaps) {
    using Building = spark3d::ui::desktop::BuildingController;
    WhenPanelOpens([](QDialog& panel) { panel.accept(); });
    Bridge()->run("newBuildingButton");
    QTest::qWait(400);
    viewport::CameraState camera; // From above, so that a pixel is about 13 mm
    camera.position = {5000, 4000, 50000};
    camera.focalPoint = {5000, 4000, 0};
    camera.viewUp = {0, 1, 0};
    camera.parallelProjection = true;
    camera.parallelScale = 5000;
    viewport_->RestoreCameraState(camera);
    const auto tap = [this](double x, double y) {
        const auto at = viewport_->PixelOf({x, y, 0.0}).value_or(QPointF());
        Bridge()->tap(at.x(), at.y());
        QApplication::processEvents();
    };
    int guides = 0;
    QObject::connect(viewport_, &viewport::ViewportWidget::GuidesShown, workspace_.get(), [&](const auto& shown) { guides += shown.chosenLines.empty() ? 0 : 1; });
    std::size_t drawn = 0;
    QObject::connect(viewport_, &viewport::ViewportWidget::ColoredPartsShown, workspace_.get(), [&](const auto& shown) { drawn = shown.parts ? shown.parts->size() : 0U; });
    WhenPanelOpens([&](QDialog& panel) {
        const auto labels = panel.findChildren<QLabel*>();
        EXPECT_TRUE(std::any_of(labels.begin(), labels.end(), [](const auto* label) { return label->text().contains("Two quick taps"); }));
        EXPECT_FALSE(std::any_of(labels.begin(), labels.end(), [](const auto* label) { return label->text().contains("Backspace"); }));
        tap(2000, 3000);
        tap(8000, 3000);
        tap(8000, 6000);
        panel.accept();
    });
    Bridge()->run("buildingWallButton");
    QTest::qWait(600);
    auto* building = Building::Of(*desktop_);
    ASSERT_NE(building->Building(), nullptr) << Toast();
    EXPECT_EQ(building->Building()->Elements().size(), 2U) << Toast();
    EXPECT_GT(guides, 0) << "for the view of Android, which draws them itself";
    building->Select({});
    tap(5000, 3000);
    const auto first = building->SelectedPart();
    EXPECT_FALSE(first.empty());
    // The view on Android is hidden, so nothing else tells the pictures of the shared one about a turned tablet.
    workspace_->resize(750, 1000);
    QApplication::processEvents();
    viewport_->RestoreCameraState(camera);
    ASSERT_EQ(viewport_->size(), QSize(750, 1000));
    Bridge()->tap(375 + 300, 500 - 50); // 8 m, 4.5 m with 10 mm for a pixel, as the other view shows it
    QApplication::processEvents();
    EXPECT_FALSE(building->SelectedPart().empty());
    EXPECT_NE(building->SelectedPart(), first);
    EXPECT_EQ(drawn, 2U);
    Bridge()->undo();
    EXPECT_EQ(drawn, 0U) << "the picture follows Undo";
    Bridge()->redo();
    EXPECT_EQ(drawn, 2U);
}

TEST_F(TabletControlsTest, ABuildingIsCutOpen) {
    std::optional<kernel::Plane3> shown; // What the view of Android gets, which draws the building itself
    QObject::connect(viewport_, &viewport::ViewportWidget::SectionShown, workspace_.get(), [&](const auto& plane) { shown = plane; });
    const auto plan = [this]() {
        Bridge()->run("buildingPlanButton");
        QTest::qWait(100);
    };
    session_.Reset(); // Only the building is there to cut.
    WhenPanelOpens([](QDialog& panel) { panel.accept(); });
    Bridge()->run("newBuildingButton");
    QTest::qWait(400);
    Bridge()->toggleSection();
    EXPECT_EQ(Toast(), "Add a body first.") << "nothing is drawn yet";
    EXPECT_FALSE(shown);

    viewport::CameraState camera; // From above
    camera.position = {5000, 4000, 50000};
    camera.focalPoint = {5000, 4000, 0};
    camera.viewUp = {0, 1, 0};
    camera.parallelProjection = true;
    camera.parallelScale = 5000;
    viewport_->RestoreCameraState(camera);
    WhenPanelOpens([this](QDialog& panel) {
        for (const double x : {2000.0, 8000.0}) {
            const auto at = viewport_->PixelOf({x, 3000.0, 0.0}).value_or(QPointF());
            Bridge()->tap(at.x(), at.y());
            QApplication::processEvents();
        }
        panel.accept();
    });
    Bridge()->run("buildingWallButton");
    QTest::qWait(600);
    ASSERT_TRUE(viewport_->ColoredPartsBox());

    plan();
    ASSERT_TRUE(shown);
    EXPECT_NEAR(shown->origin.z, 1200.0, 1.0e-6);
    plan();
    EXPECT_FALSE(shown);

    Bridge()->toggleSection();
    ASSERT_TRUE(shown);
    EXPECT_NEAR(shown->origin.y, 3000.0, 150.0);
    Bridge()->setSectionBase("side");
    EXPECT_NEAR(shown->origin.x, 5000.0, 50.0);
    EXPECT_NEAR(Bridge()->SectionState().value("low").toDouble(), 2000.0, 150.0);
    EXPECT_NEAR(Bridge()->SectionState().value("high").toDouble(), 8000.0, 150.0);
    plan(); // The plan, and then the cut from before
    EXPECT_NEAR(shown->origin.z, 1200.0, 1.0e-6);
    plan();
    EXPECT_NEAR(shown->origin.x, 5000.0, 50.0);
    Bridge()->toggleSection();
    EXPECT_FALSE(shown);
}

TEST_F(TabletControlsTest, PointsOfA3DSketchAreTapped) {
    viewport::CameraState camera; // From above, so that a pixel is about 0.4 mm
    camera.position = {50, 30, 1000};
    camera.focalPoint = {50, 30, 0};
    camera.viewUp = {0, 1, 0};
    camera.parallelProjection = true;
    camera.parallelScale = 150;
    viewport_->RestoreCameraState(camera);
    const auto tap = [this](double x, double y, double z) {
        const auto at = viewport_->PixelOf({x, y, z}).value_or(QPointF());
        Bridge()->tap(at.x(), at.y());
        QApplication::processEvents();
    };
    std::size_t dots = 0;
    QObject::connect(viewport_, &viewport::ViewportWidget::GuidesShown, workspace_.get(), [&](const auto& shown) { dots = std::max(dots, shown.points.size() + shown.chosenPoints.size()); });
    WhenPanelOpens([&](QDialog& panel) {
        const auto* plane = panel.findChild<QComboBox*>("clickPlane");
        ASSERT_NE(plane, nullptr);
        EXPECT_FALSE(plane->isHidden());
        tap(50, 30, 40); // On the top of the block
        tap(100, 60, 40); // Its corner
        tap(130, 60, 40); // Beside it
        panel.accept();
    });
    Bridge()->run("sketch3dButton");
    QTest::qWait(600);
    const auto features = session_.ListFeatures();
    ASSERT_EQ(features.size(), 2U) << Toast();
    ASSERT_NE(features.back().space, nullptr);
    const auto& points = features.back().space->points;
    ASSERT_EQ(points.size(), 3U);
    EXPECT_NEAR(points[0].at.z, 40.0, 0.01);
    EXPECT_TRUE(points[1].anchor);
    EXPECT_NEAR(points[1].at.x, 100.0, 0.01);
    EXPECT_NEAR(points[2].at.x, 130.0, 2.0);
    EXPECT_GE(dots, 3U) << "for the view of Android, which draws them itself";
}

TEST_F(TabletControlsTest, TheClosedSearchBoxLetsGoOfTheKeyboard) {
    const auto wantsKeyboard = [this]() {
        const auto* item = overlay_->quickWindow()->activeFocusItem();
        return item && item->flags().testFlag(QQuickItem::ItemAcceptsInputMethod);
    };
    overlay_->setFocus();
    Click("Search");
    EXPECT_TRUE(wantsKeyboard());
    Click("Search");
    EXPECT_FALSE(wantsKeyboard()) << "the next tap would open it";
}

TEST_F(TabletControlsTest, TheSearchFollowsAWordThatTheKeyboardHoldsBack) {
    overlay_->setFocus();
    Click("Search");
    auto* field = overlay_->quickWindow()->activeFocusItem();
    ASSERT_TRUE(field);
    ASSERT_EQ(field->objectName(), "commandSearch");
    EXPECT_TRUE(field->inputMethodQuery(Qt::ImHints).toInt() & Qt::ImhNoPredictiveText);
    const QQuickItem* list = field->parentItem();
    while (list && !list->property("groups").isValid()) {
        list = list->parentItem();
    }
    ASSERT_TRUE(list);
    const auto shown = [list]() {
        auto groups = list->property("groups");
        if (groups.canConvert<QJSValue>()) {
            groups = groups.value<QJSValue>().toVariant();
        }
        return Labels(groups.toList().value(0).toMap().value("commands").toList());
    };
    const auto all = shown().size();
    EXPECT_GT(all, 40);
    QInputMethodEvent unfinished(QStringLiteral("spher"), {});
    QCoreApplication::sendEvent(field, &unfinished);
    EXPECT_TRUE(field->property("text").toString().isEmpty());
    EXPECT_TRUE(shown().contains("Sphere"));
    EXPECT_LT(shown().size(), all / 2);
    QInputMethodEvent nothing(QString(), {});
    QCoreApplication::sendEvent(field, &nothing);
    EXPECT_EQ(shown().size(), all);
}

TEST_F(TabletControlsTest, AddMenuCreatesBodiesNextToEachOther) {
    for (const char* shape : {"Box", "Cylinder", "Sphere"}) {
        Click("Add");
        WhenPanelOpens([](QDialog& panel) { panel.accept(); });
        Click(shape);
        QTest::qWait(200);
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
        EXPECT_FALSE(Labels(commands).contains(name)) << name;
    }
    for (const auto& entry : commands) {
        const auto command = entry.toMap();
        EXPECT_FALSE(ui::icons::FindIcon(command.value("icon").toString()).isEmpty())
            << command.value("label").toString().toStdString();
    }
    for (int type = 0; type <= static_cast<int>(document::FeatureType::ReverseNormal); ++type) {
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
        EXPECT_EQ(command.label.find("\u25BE"), std::string::npos) << command.name << ": Android's font lacks this sign";
        EXPECT_NE(command.label, "");
    }
    EXPECT_EQ(Labels(Bridge()->search("swee")), QStringList{"Sweep"});
    ASSERT_FALSE(Bridge()->search("sweap").isEmpty());
    EXPECT_EQ(Labels(Bridge()->search("sweap")).front(), "Sweep"); // In spite of the slip
}

TEST_F(TabletControlsTest, MenuRunsADesktopCommand) {
    bool sawDialog = false;
    // The panel of the command lies over the tablet interface, not over the hidden desktop.
    WhenPanelOpens([&](QDialog& panel) {
        sawDialog = true;
        panel.accept();
    });
    Click("Tools");
    Click("Sweep");
    EXPECT_TRUE(sawDialog);
    EXPECT_EQ(session_.ListBodies().size(), 2u) << Toast();
}

TEST_F(TabletControlsTest, EveryDesktopCommandHasAPlaceAndOnlyOne) {
    // A new button of the ribbon needs an entry in kPlaces of command_menu.cpp.
    QStringList seen;
    for (const char* menu : {"File", "Sketch", "Insert", "Construct", "Transform", "Tools", "More"}) {
        for (const auto& group : Bridge()->menu(QString::fromLatin1(menu))) {
            for (const auto& each : group.toMap().value("commands").toList()) {
                const auto command = each.toMap();
                const QString label = command.value("label").toString();
                EXPECT_NE(command.value("icon").toString(), "feature") << command.value("id").toString().toStdString() << " (" << label.toStdString() << ") has no place";
                EXPECT_FALSE(seen.contains(label)) << command.value("id").toString().toStdString() << " repeats " << label.toStdString();
                seen << label;
            }
        }
    }
    EXPECT_GT(seen.size(), 80);
}

TEST_F(TabletControlsTest, OpensAnOpenRocketDesignAndFliesIt) {
    QTemporaryDir folder;
    const auto write = [&folder](const QString& name, const QByteArray& text) {
        QFile file(folder.filePath(name));
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(text);
        return file.fileName();
    };
    const auto pick = [](const QString& path) {
        QTimer::singleShot(0, [path]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            dialog->selectFile(path);
            if (auto* name = dialog->findChild<QLineEdit*>(QStringLiteral("fileNameEdit"))) {
                name->setText(path); // selectFile does nothing once this field has the keyboard.
            }
            static_cast<QDialog*>(dialog)->accept();
        });
    };
    ASSERT_TRUE(desktop_->OpenFile(write("design.ork", QByteArray::fromStdString(std::string(test::kOpenRocketDesign)))));
    delete desktop_->findChild<QMessageBox*>("rocketDifferences");
    QTest::qWait(50);

    const auto shown = [this](const char* name) {
        const auto* label = workspace_->findChild<QLabel*>(QLatin1String(name));
        return label ? label->text() : QString();
    };
    const QString motor = write("one.eng", "; made for this test\nT10 18 70 3-5-7 0.012 0.024 Test\n 0.1 14\n 0.5 6\n 1.8 5\n 1.9 0\n");
    bool closed = false;
    for (int opening = 0; opening < 2; ++opening) { // The panel gives its content back each time.
        closed = false;
        QTimer watch; // A busy computer can take long to show the panel.
        QObject::connect(&watch, &QTimer::timeout, workspace_.get(), [&]() {
            auto* panel = workspace_->findChild<QDialog*>("commandPanel");
            if (!panel || !panel->isVisible()) {
                return;
            }
            watch.stop();
            const auto* height = panel->findChild<QLabel*>("rocketHeight");
            ASSERT_NE(height, nullptr);
            EXPECT_TRUE(height->isVisibleTo(panel));
            if (opening == 0) {
                pick(motor);
                panel->findChild<QPushButton*>("readMotorButton")->click();
            }
            EXPECT_GT(shown("rocketHeight").section(' ', 0, 0).toDouble(), 5.0) << shown("rocketNotes").toStdString();
            const auto* remove = panel->findChild<QPushButton*>("removeMotorButton");
            const auto* scroll = panel->findChild<QScrollArea*>("panelScroll");
            EXPECT_LE(remove->mapTo(scroll, QPoint(remove->width(), 0)).x(), scroll->viewport()->width()); // Not cut off
            for (const char* name : {"finStrengthButton", "rocketAirflowButton", "playRocketButton", "cancelButton"}) {
                EXPECT_FALSE(panel->findChild<QPushButton*>(name)->isVisibleTo(panel)) << name;
            }
            auto* fly = panel->findChild<QPushButton*>("flyRocketButton");
            if (fly->isVisibleTo(panel)) { // Not in a build without the flight engine
                fly->click();
                EXPECT_TRUE(shown("rocketFlown").contains("Highest point")) << shown("rocketFlown").toStdString();
                EXPECT_FALSE(panel->findChild<QPushButton*>("playRocketButton")->isVisibleTo(panel));
            }
            closed = true;
            panel->accept();
        });
        Click("More");
        EXPECT_TRUE(Shows("Rocket Flight"));
        Click("More"); // Closes it again; the entry may lie below the edge of the list.
        watch.start(50);
        Bridge()->run("rocketFlightButton");
        EXPECT_TRUE(QTest::qWaitFor([&]() { return closed; }, 30000));
        QTest::qWait(250); // Until the panel has given its content back
    }
    EXPECT_NE(desktop_->findChild<QLabel*>("rocketHeight"), nullptr);
    EXPECT_FALSE(desktop_->findChild<QPushButton*>("finStrengthButton")->isHidden());
    EXPECT_TRUE(desktop_->IsModified()); // The motor belongs to the document.
}

TEST_F(TabletControlsTest, FindsTheFeaturesOfAnImport) {
    ASSERT_TRUE(session_.Undo().ok);
    kernel::HoleSpec hole;
    hole.axis = {{20, 20, 10}, {0, 0, -1}};
    hole.diameter = 8.0;
    hole.throughAll = true;
    const auto plate = kernel::KernelAdapter::MakeHole(kernel::KernelAdapter::MakeBox(60, 40, 10).value, hole);
    document::FeatureNode part;
    part.type = document::FeatureType::ImportedBody;
    part.name = "Plate";
    part.importedBrep = std::make_shared<const std::string>(kernel::KernelAdapter::SerializeBrep(plate.value).value);
    ASSERT_TRUE(session_.AddFeature(part).ok);
    emit workspace_->DocumentMutated();

    bool sawProgress = false;
    bool sawResult = false;
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, workspace_.get(), [&]() {
        // Both lie over the tablet interface, not over the hidden desktop.
        if (auto* progress = workspace_->findChild<QProgressDialog*>("findFeaturesProgress");
            progress && progress->isVisible()) {
            sawProgress = true;
            const auto* cancel = progress->findChild<QPushButton*>();
            EXPECT_GE(cancel->height(), 44);
            EXPECT_TRUE(progress->rect().contains(cancel->geometry()));
        }
        if (auto* panel = workspace_->findChild<QDialog*>("commandPanel"); panel && panel->isVisible()) {
            watch.stop();
            sawResult = panel->findChild<QLabel*>("comparison")->text().contains("matches the original");
            panel->accept();
        }
    });
    watch.start(1);
    Click("Tools");
    Click("Find Features");
    EXPECT_TRUE(QTest::qWaitFor([&]() { return session_.ListFeatures().size() > 1; }, 30000)) << Toast();
    watch.stop();
    EXPECT_TRUE(sawProgress);
    EXPECT_TRUE(sawResult);
    EXPECT_EQ(session_.ListFeatures().back().type, document::FeatureType::Hole);
    EXPECT_EQ(Toast(), "Replaced the import with 4 features.");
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

TEST_F(TabletControlsTest, SketchTurnsTheViewAndCanBeTurned) {
    const auto side = [this]() { return viewport::DirectionToCamera(viewport_->CaptureCameraState()); };
    const auto before = side();
    SelectTopFace();
    Click("Sketch");
    Click("Face or work plane");
    ASSERT_TRUE(Bridge()->Sketch().value("open").toBool()) << Toast();
    viewport_->FinishTurn();
    EXPECT_NEAR(side().z, 1.0, 1.0e-6);
    Bridge()->orbit(60.0, -40.0);
    EXPECT_LT(side().z, 0.99);
    Click("Look at");
    viewport_->FinishTurn();
    EXPECT_NEAR(side().z, 1.0, 1.0e-6);
    Click("Done");
    viewport_->FinishTurn();
    EXPECT_NEAR(side().z, before.z, 1.0e-6);
}


TEST_F(TabletControlsTest, SketchLeavesRoomForThePanelOfACommand) {
    Click("Sketch");
    Click("Top plane (XY)");
    Click("Rect");
    Drag({300.0, 150.0}, {950.0, 700.0});
    Bridge()->run("sketch.select");
    QTest::qWait(50);
    EXPECT_TRUE(Shows("Horizontal"));
    EXPECT_FALSE(Bridge()->PageCovered());
    Bridge()->tap(625.0, 700.0);
    ASSERT_TRUE(Bridge()->Sketch().value("hasSelection").toBool());
    bool seen = false;
    WhenPanelOpens([&](QDialog& panel) {
        QTest::qWait(150); // The page is drawn again.
        seen = true;
        EXPECT_TRUE(Bridge()->PageCovered());
        EXPECT_FALSE(Shows("Horizontal")) << "it lies over the panel";
        const QImage page = overlay_->grabFramebuffer();
        const QRect place = panel.geometry();
        int drawn = 0;
        for (int y = place.top() + 2; y < place.bottom() - 2; ++y) {
            for (int x = place.left() + 2; x < place.right() - 2; ++x) {
                drawn += qAlpha(page.pixel(x, y)) > 0 ? 1 : 0;
            }
        }
        EXPECT_EQ(drawn, 0);
        panel.reject();
    });
    Bridge()->run("sketch.dimension");
    QTest::qWait(600);
    EXPECT_TRUE(seen);
    EXPECT_FALSE(Bridge()->PageCovered());
    EXPECT_TRUE(Shows("Horizontal"));
}

TEST_F(TabletControlsTest, TappingADimensionPutsItsNameIntoThePanel) {
    Click("Sketch");
    Click("Top plane (XY)");
    Click("Rect");
    Drag({300.0, 200.0}, {650.0, 600.0});
    Bridge()->run("sketch.select");
    QTest::qWait(50);
    auto* canvas = desktop_->findChild<ui::desktop::SketchCanvas*>("sketchCanvas");
    ASSERT_NE(canvas, nullptr);
    const auto sizes = [&]() {
        std::vector<document::SketchConstraint> out;
        std::ranges::copy_if(canvas->Editor().Data().constraints, std::back_inserter(out), [](const auto& c) { return document::IsDimension(c.kind); });
        return out;
    };
    const auto placeOf = [&](const document::SketchConstraint& size) {
        const auto& data = canvas->Editor().Data();
        const auto a = document::FindPoint(data, size.points[0])->at;
        const auto b = document::FindPoint(data, size.points[1])->at;
        const QPointF from = canvas->ToScreen(a);
        const QPointF to = canvas->ToScreen(b);
        const QPointF way = (to - from) / std::hypot(to.x() - from.x(), to.y() - from.y());
        return 0.5 * (from + to) + 22.0 * QPointF(way.y(), -way.x()); // Where a size stands until it is moved
    };

    Bridge()->tap(475.0, 600.0);
    WhenPanelOpens([](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>("value")->setValue(40.0);
        panel.accept();
    });
    Bridge()->run("sketch.dimension");
    QTest::qWait(300);
    ASSERT_EQ(sizes().size(), 1u) << Toast();
    const auto first = sizes().front();
    const QString name = QString("d%1").arg(first.id);

    // A new size takes the name. The finger may land a little beside the text.
    const auto& data = canvas->Editor().Data();
    const auto upright = std::ranges::find_if(data.curves, [&](const auto& curve) {
        const auto ends = document::GeometryOf(data, curve).points;
        return std::abs(ends[0].u - ends[1].u) < 1.0e-6;
    });
    ASSERT_NE(upright, data.curves.end());
    const auto ends = document::GeometryOf(data, *upright).points;
    const QPointF side = 0.5 * (canvas->ToScreen(ends[0]) + canvas->ToScreen(ends[1]));
    Bridge()->tap(side.x(), side.y());
    ASSERT_TRUE(Bridge()->Sketch().value("hasSelection").toBool());
    WhenPanelOpens([&](QDialog& panel) {
        const QPointF at = placeOf(first) + QPointF(0.0, 15.0);
        Bridge()->tap(at.x(), at.y());
        Bridge()->doubleTap(at.x(), at.y()); // It neither opens another panel nor takes the name again.
        auto* line = panel.findChild<QDoubleSpinBox*>("value")->findChild<QLineEdit*>();
        EXPECT_TRUE(line->text().startsWith(name)) << line->text().toStdString();
        EXPECT_FALSE(line->text().contains(name + name)) << line->text().toStdString();
        for (const char* key : {"key/", "key2"}) {
            QTest::mouseClick(panel.findChild<QPushButton*>(key), Qt::LeftButton);
        }
        panel.accept();
    });
    Bridge()->run("sketch.dimension");
    QTest::qWait(300);
    ASSERT_EQ(sizes().size(), 2u) << Toast();
    const auto second = sizes().back();
    EXPECT_EQ(second.formula, name.toStdString() + "/2");
    EXPECT_NEAR(second.value, 20.0, 1.0e-6);

    // One that is there already goes on behind an operator.
    WhenPanelOpens([&](QDialog& panel) {
        auto* line = panel.findChild<QDoubleSpinBox*>("value")->findChild<QLineEdit*>();
        QTest::keyClicks(line, "3*");
        Bridge()->tap(placeOf(first).x(), placeOf(first).y());
        EXPECT_TRUE(line->text().startsWith("3*" + name)) << line->text().toStdString();
        panel.accept();
    });
    const QPointF at = placeOf(second);
    QTimer::singleShot(0, workspace_.get(), [this, at]() { Bridge()->doubleTap(at.x(), at.y()); });
    QTest::qWait(300);
    EXPECT_NEAR(sizes().back().value, 120.0, 1.0e-6) << Toast();
    EXPECT_EQ(sizes().size(), 2u);
}

TEST_F(TabletControlsTest, TheFirstKeyCountsAfterADoubleTapOnADimension) {
    Click("Sketch");
    Click("Top plane (XY)");
    Click("Rect");
    Drag({300.0, 200.0}, {650.0, 600.0});
    Bridge()->run("sketch.select");
    QTest::qWait(50);
    Bridge()->tap(475.0, 600.0);
    WhenPanelOpens([](QDialog& panel) { panel.accept(); });
    Bridge()->run("sketch.dimension");
    QTest::qWait(300);
    const auto* canvas = desktop_->findChild<ui::desktop::SketchCanvas*>("sketchCanvas");
    ASSERT_NE(canvas, nullptr);
    const auto& data = canvas->Editor().Data();
    const auto size = std::ranges::find_if(data.constraints, [](const auto& c) { return document::IsDimension(c.kind); });
    ASSERT_NE(size, data.constraints.end()) << Toast();
    const int id = size->id;
    const QPointF from = canvas->ToScreen(document::FindPoint(data, size->points[0])->at);
    const QPointF to = canvas->ToScreen(document::FindPoint(data, size->points[1])->at);
    const QPointF way = (to - from) / std::hypot(to.x() - from.x(), to.y() - from.y());
    const QPointF label = 0.5 * (from + to) + 22.0 * QPointF(way.y(), -way.x());

    // Touches as the driver of the screen sends them, so that the panel opens while the second tap ends.
    auto* screen = QTest::createTouchDevice();
    const auto touch = [&](const QPoint& at) {
        QTest::touchEvent(workspace_->windowHandle(), screen).press(0, at);
        QTest::touchEvent(workspace_->windowHandle(), screen).release(0, at);
    };
    WhenPanelOpens([&](QDialog& panel) {
        for (const char* key : {"key4", "key5"}) {
            const auto* button = panel.findChild<QPushButton*>(key);
            ASSERT_NE(button, nullptr);
            touch(button->mapTo(workspace_.get(), button->rect().center()));
            QTest::qWait(50);
        }
        const auto* line = panel.findChild<QDoubleSpinBox*>("value")->findChild<QLineEdit*>();
        EXPECT_TRUE(line->text().startsWith("45")) << line->text().toStdString();
        panel.accept();
    });
    touch(label.toPoint());
    touch(label.toPoint());
    QTest::qWait(500);
    const auto& all = canvas->Editor().Data().constraints;
    const auto now = std::ranges::find_if(all, [id](const auto& c) { return c.id == id; });
    ASSERT_NE(now, all.end());
    EXPECT_NEAR(now->value, 45.0, 1.0e-6) << Toast();
}

TEST_F(TabletControlsTest, APanelStaysInFrontWhenTheKeyboardTakesRoom) {
    bool seen = false;
    WhenPanelOpens([&](QDialog& panel) {
        seen = true;
        const auto isInFront = [&]() { return workspace_->children().indexOf(&panel) > workspace_->children().indexOf(overlay_); };
        EXPECT_TRUE(isInFront());
        workspace_->resize(1000, 420);
        QTest::qWait(50);
        EXPECT_TRUE(isInFront()) << "with the keyboard";
        EXPECT_LE(panel.geometry().bottom(), workspace_->height());
        workspace_->resize(1000, 750);
        QTest::qWait(50);
        EXPECT_TRUE(isInFront()) << "after it has closed";
        panel.reject();
    });
    desktop_->EditStep("seed");
    QTest::qWait(300);
    EXPECT_TRUE(seen);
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
    const QString file = folder.filePath("tablet.SPARK");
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
    WhenPanelOpens([](QDialog& panel) { panel.accept(); });
    Click("Box");
    QTest::qWait(200);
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
    ASSERT_TRUE(Shows("Length Z"));
    Bridge()->setFeatureParameter("seed", "dz", 50.0);
    EXPECT_NEAR(Volume(), 6000.0 * 50.0, 1.0) << Toast();
}

TEST_F(TabletControlsTest, AClosedKeypadLeavesTheKeysAlone) {
    Bridge()->setFeatureParameter("seed", "dz", 40.0);
    Click("History");
    Click(Bridge()->History().front().toMap().value("name").toString());
    Click("40 mm");
    QTest::keyClicks(overlay_, "50");
    QTest::keyClick(overlay_, Qt::Key_Return);
    ASSERT_NEAR(Volume(), 6000.0 * 50.0, 1.0) << Toast();
    QTest::keyClicks(overlay_, "30");
    QTest::keyClick(overlay_, Qt::Key_Return);
    EXPECT_NEAR(Volume(), 6000.0 * 50.0, 1.0) << "the keys went into the closed keypad";

    Click("50 mm");
    Click("History"); // Closes the panel, and the keypad with it
    EXPECT_FALSE(overlay_->rootObject()->findChild<QQuickItem*>("keypad")->isVisible());
}

TEST_F(TabletControlsTest, APanelThatFollowsAnotherIsNotCovered) {
    Click("History");
    ASSERT_TRUE(Shows("Items"));
    bool sawSecond = false;
    WhenPanelOpens([&](QDialog& first) {
        EXPECT_FALSE(Shows("Items"));
        const QString title = first.windowTitle();
        WhenPanelOpens([&, title](QDialog& second) {
            sawSecond = second.windowTitle() != title;
            EXPECT_TRUE(Bridge()->PanelOpen());
            EXPECT_FALSE(Shows("Items")) << "History lies over the panel";
            second.reject();
        });
        desktop_->RunCommand("chamferButton"); // Closes the panel and opens its own a little later
    });
    Bridge()->run("filletButton");
    EXPECT_TRUE(QTest::qWaitFor([&]() { return sawSecond; }, 60000));
    QTest::qWait(100);
    EXPECT_TRUE(sawSecond);
    EXPECT_FALSE(Bridge()->PanelOpen());
    EXPECT_TRUE(Shows("Items"));
}

TEST_F(TabletControlsTest, AnotherCommandAsksAboutUnsavedChanges) {
    const auto edit = [&](QMessageBox::StandardButton answer) {
        WhenPanelOpens([&, answer](QDialog& panel) {
            panel.findChild<QDoubleSpinBox*>("dz")->setValue(70.0);
            QTimer::singleShot(100, [answer]() {
                auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                ASSERT_NE(box, nullptr);
                box->button(answer)->click();
            });
            desktop_->RunCommand("edit.undo");
            if (answer == QMessageBox::Cancel) {
                EXPECT_TRUE(panel.isVisible());
                panel.reject();
            }
        });
        desktop_->EditStep("seed");
        QTest::qWait(400);
    };
    edit(QMessageBox::Cancel);
    EXPECT_NEAR(Volume(), kBlock, 1.0);
    ASSERT_TRUE(session_.SetParameter("seed", "dx", 100.0).ok);
    edit(QMessageBox::Save);
    // The change was kept, and then the undo that had asked for it took it back.
    EXPECT_TRUE(session_.CanRedo());
    ASSERT_TRUE(session_.Redo().ok);
    EXPECT_NEAR(Volume(), 6000.0 * 70.0, 1.0) << Toast();
}

TEST_F(TabletControlsTest, TheCardShowsTheNewSize) {
    Select(SelectionKind::Body, {});
    const QString before = Bridge()->SelectionSize();
    ASSERT_FALSE(before.isEmpty());
    ASSERT_TRUE(Shows(before));
    ASSERT_TRUE(session_.SetParameter("seed", "dz", 55.0).ok);
    emit workspace_->DocumentMutated();
    QTest::qWait(50);
    ASSERT_NE(Bridge()->SelectionSize(), before);
    EXPECT_TRUE(Shows(Bridge()->SelectionSize()));
    EXPECT_FALSE(Shows(before));
}

TEST_F(TabletControlsTest, EverySketchCommandHasAButton) {
    // The ones that need no open sketch are in the menus.
    const std::set<QString> elsewhere{"sketch.space", "sketch.helix", "sketch.project_surface",
                                      "sketch.crossing", "sketch.bridge", "sketch.on_face"};
    desktop_->StartSketch(2);
    QTest::qWait(50);
    ASSERT_TRUE(Bridge()->Sketch().value("open").toBool());
    Click("More");
    const std::function<bool(QQuickItem*, const QString&)> holds = [&](QQuickItem* parent, const QString& id) {
        const auto children = parent->childItems();
        return std::any_of(children.begin(), children.end(), [&](QQuickItem* child) {
            return child->isVisible() && (child->property("helpId").toString() == id || holds(child, id));
        });
    };
    const auto has = [&](const QString& id) { return holds(overlay_->quickWindow()->contentItem(), id); };
    int seen = 0;
    for (const auto* control : desktop_->findChildren<QObject*>()) {
        const QString id = control->objectName();
        if (id.startsWith("sketch.") && !elsewhere.contains(id)) {
            ++seen;
            EXPECT_TRUE(has(id)) << id.toStdString();
        }
    }
    EXPECT_GT(seen, 40);
    Click("Center rect");
    EXPECT_EQ(Bridge()->Sketch().value("tool").toString(), "sketch.rect_center");
    EXPECT_FALSE(Shows("Center rect")) << "the group closes";
}

TEST_F(TabletControlsTest, InchesAreShownAndTyped) {
    ASSERT_TRUE(document::SetUnit(session_, document::LengthUnit::Inch).ok);
    const auto depth = [&]() {
        for (const auto& each : Bridge()->History().front().toMap().value("parameters").toList()) {
            if (each.toMap().value("name") == "dz") {
                return each.toMap();
            }
        }
        return QVariantMap{};
    };
    EXPECT_EQ(depth().value("unit"), "in");
    Bridge()->typeFeatureParameter("seed", "dz", 2.0);
    EXPECT_NEAR(Volume(), 6000.0 * 50.8, 1.0) << Toast();
    EXPECT_NEAR(depth().value("value").toDouble(), 2.0, 1.0e-9);

    Click("Section");
    Click("Top");
    Bridge()->typeHandleValue(0, 0.5);
    EXPECT_NEAR(viewport_->Section()->origin.z, 12.7, 1.0e-6);
    EXPECT_EQ(Bridge()->SectionState().value("text"), "0.5 in");
}

TEST_F(TabletControlsTest, MaterialAndLightAreButtons) {
    Click("Visualize");
    Click("Warm");
    EXPECT_EQ(Toast(), "Lighting: warm");
    Bridge()->applyAppearance("glass");
    EXPECT_EQ(desktop_->Appearance(), "glass");
    EXPECT_TRUE(desktop_->IsModified());
}

TEST_F(TabletControlsTest, PhotorealisticPictureWorksByTouch) {
    SelectTopFace();
    Click("Render");
    ASSERT_TRUE(Bridge()->Render().value("open").toBool()) << Toast();
    EXPECT_EQ(Bridge()->SelectionKindString(), "none");
    EXPECT_FALSE(Shows("Items"));
    EXPECT_FALSE(overlay_->testAttribute(Qt::WA_AlwaysStackOnTop)) << "it would hide the dialogs";
    EXPECT_FALSE(Bridge()->CanUndo()) << "the steps of the model are not those of the picture";
    auto& page = *desktop_->findChild<ui::desktop::RenderPage*>("renderPage");
    EXPECT_TRUE(QTest::qWaitFor([&]() { return page.PassesShown() > 0 && page.Canvas().size() == overlay_->size(); }, 30000));

    // The picture stays clear of the panels, and grows when they are closed.
    const auto* panel = overlay_->rootObject()->findChild<QQuickItem*>("renderPanel");
    ASSERT_NE(panel, nullptr);
    const QRectF narrow = page.Canvas().PictureRect();
    EXPECT_LE(narrow.right(), panel->mapToScene({0, 0}).x());
    Click("Materials");
    EXPECT_FALSE(panel->isVisible());
    EXPECT_GT(page.Canvas().PictureRect().width(), narrow.width());
    Click("Materials");

    // A tap selects the body, and the next material is for it.
    page.ShowCorner();
    const QPointF middle = page.Canvas().PictureRect().center();
    Bridge()->tap(middle.x(), middle.y());
    Bridge()->searchMaterials("gold");
    QTest::qWait(50);
    Click("Gold");
    ASSERT_EQ(page.Settings().bodyMaterials.size(), 1U) << Toast();
    EXPECT_EQ(page.Settings().bodyMaterials.at("body_1"), "gold");
    EXPECT_EQ(Bridge()->Render().value("material").toString(), "gold");
    Click("Undo");
    EXPECT_TRUE(page.Settings().bodyMaterials.empty());
    EXPECT_FALSE(Bridge()->Render().value("canUndo").toBool());

    // One finger turns the camera, two move it and come closer.
    const auto before = page.Canvas().Camera();
    Bridge()->grab(400.0, 400.0);
    Bridge()->dragTo(440.0, 400.0, 40.0, 0.0);
    EXPECT_NE(page.Canvas().Camera().position, before.position);
    EXPECT_EQ(page.Canvas().Camera().focalPoint, before.focalPoint);
    const auto distance = [&]() {
        const auto& camera = page.Canvas().Camera();
        return std::hypot(camera.position[0] - camera.focalPoint[0], camera.position[1] - camera.focalPoint[1],
                          camera.position[2] - camera.focalPoint[2]);
    };
    const double far1 = distance();
    Bridge()->zoom(400.0, 400.0, 2.0);
    EXPECT_NEAR(distance(), 0.5 * far1, 1e-6 * far1);

    const auto turned = page.Canvas().Camera();
    Click("Done");
    EXPECT_FALSE(Bridge()->Render().value("open").toBool());
    EXPECT_TRUE(Shows("Items"));
    EXPECT_NEAR(viewport_->CaptureCameraState().position[0], turned.position[0], 1e-6);
}

TEST_F(TabletControlsTest, PanelsOfThePictureSetEverythingTheDesktopCan) {
    Click("Render");
    auto& page = *desktop_->findChild<ui::desktop::RenderPage*>("renderPage");
    const auto& settings = page.Settings();
    const auto control = [&](const char* id) {
        for (const auto& entry : Bridge()->RenderControls()) {
            if (entry.toMap().value("id").toString() == QLatin1String(id)) {
                return entry.toMap();
            }
        }
        return QVariantMap{};
    };
    // A list of parts, once there is more than one
    EXPECT_TRUE(control("renderParts").isEmpty());
    document::FeatureNode block;
    block.type = document::FeatureType::Box;
    block.origin = {200, 0, 0};
    block.parameters = {{"dx", 20}, {"dy", 20}, {"dz", 20}};
    ASSERT_TRUE(session_.AddFeature(block).ok);
    desktop_->RefreshFromDocument();
    Bridge()->UpdateRender(ui::shell::RenderChange::State);
    EXPECT_EQ(control("renderParts").value("kind").toString(), "choice");
    ASSERT_EQ(control("renderParts").value("choices").toStringList().size(), 3);
    Bridge()->setRenderControl("renderParts", 2);
    QTest::qWait(50);
    EXPECT_EQ(page.Selected().size(), 1U);
    EXPECT_EQ(control("renderParts").value("value").toInt(), 2);
    Bridge()->setRenderControl("renderSeveral", 1);
    Bridge()->setRenderControl("renderParts", 1);
    QTest::qWait(50);
    EXPECT_EQ(page.Selected().size(), 2U);
    Bridge()->useMaterial("gold");
    EXPECT_EQ(settings.bodyMaterials.size(), 2U);

    Click("Lighting");
    EXPECT_EQ(control("renderLighting").value("text").toString(), "Soft studio");
    EXPECT_FALSE(control("renderSunHeight").value("usable").toBool());
    Bridge()->setRenderControl("renderLighting", 4);
    QTest::qWait(50);
    EXPECT_EQ(settings.lighting, render::Lighting::SunAndSky);
    EXPECT_TRUE(control("renderSunHeight").value("usable").toBool());
    Bridge()->setRenderControl("renderSunHeight", 15);
    EXPECT_EQ(settings.sunHeight, 15.0);
    Bridge()->setRenderControl("renderLightsFollow", 1);
    EXPECT_TRUE(settings.lightsFollowCamera);

    Click("Background");
    Bridge()->setRenderControl("renderTopColor", 0x1f6fe5);
    EXPECT_EQ(settings.backdropTop.name(), "#1f6fe5");
    EXPECT_EQ(control("renderTopColor").value("text").toString(), "#1f6fe5");

    Click("Camera");
    Bridge()->setRenderControl("renderViewAngle", 50);
    EXPECT_EQ(page.Canvas().Camera().viewAngle, 50.0);
    EXPECT_EQ(control("renderViewAngle").value("value").toDouble(), 50.0);

    Click("Picture");
    Bridge()->setRenderControl("renderWidth", 90);
    Bridge()->setRenderControl("renderHeight", 60);
    EXPECT_EQ(settings.width, 90);
    EXPECT_EQ(settings.height, 60);

    // Every input has a name, or it would be an empty line.
    for (const char* panel : {"materials", "lighting", "background", "camera", "picture"}) {
        Bridge()->SetRenderPanel(panel);
        EXPECT_GT(Bridge()->RenderControlCount(), 3) << panel;
        for (const auto& entry : Bridge()->RenderControls()) {
            const auto map = entry.toMap();
            EXPECT_FALSE(map.value("label").toString().isEmpty() && map.value("text").toString().isEmpty())
                << map.value("id").toString().toStdString();
        }
    }

    QTemporaryDir folder;
    const QString file = folder.filePath("tablet.png");
    QTimer::singleShot(400, [&]() {
        if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            dialog->findChild<QLineEdit*>()->setText(file);
            static_cast<QDialog*>(dialog)->accept();
        }
    });
    Click("Save Picture");
    EXPECT_TRUE(QTest::qWaitFor([&]() { return QFile::exists(file) && !page.IsSaving(); }, 30000)) << Toast();
    EXPECT_EQ(QImage(file).size(), QSize(90, 60));
    EXPECT_LT(Bridge()->RenderProgress().value("saving").toDouble(), 0.0);
}

TEST_F(TabletControlsTest, DrawingSheetWorksByTouch) {
    SelectTopFace();
    StartDrawing();
    ASSERT_TRUE(Bridge()->Sheet().value("open").toBool()) << Toast();
    EXPECT_EQ(Bridge()->SelectionKindString(), "none");
    EXPECT_FALSE(Shows("Items"));
    EXPECT_FALSE(overlay_->testAttribute(Qt::WA_AlwaysStackOnTop)) << "it would hide the panels of the commands";
    EXPECT_FALSE(Bridge()->CanUndo()) << "the steps of the model are not those of the drawing";

    WhenPanelOpens([](QDialog& panel) {
        panel.findChild<QComboBox*>("orientation")->setCurrentIndex(4); // Top
        panel.accept();
    });
    Click("Views");
    Click("Base View");
    EXPECT_FALSE(Shows("Projected")) << "the group closes";
    QTest::qWait(400);
    const auto& canvas = *desktop_->findChild<ui::desktop::DrawingCanvas*>("drawingCanvas");
    ASSERT_EQ(canvas.CurrentSheet().views.size(), 1u) << Toast();
    const auto view = [&]() -> const drawing::View& { return canvas.CurrentSheet().views.front(); };
    const auto place = [&](double u, double v) { return canvas.ToScreen(drawing::ToSheet(view(), {u, v})); };
    QTest::qWait(50);
    EXPECT_EQ(canvas.size(), overlay_->size()) << "the sheet lies under the fingers";

    // A finger's width beside the edge still finds it.
    const auto low = canvas.CurrentModel().Geometry(canvas.CurrentSheet(), view())->low;
    const auto high = canvas.CurrentModel().Geometry(canvas.CurrentSheet(), view())->high;
    const double middle = 0.5 * (low.u + high.u);
    Click("Dimensions");
    Click("Dimension");
    EXPECT_EQ(Bridge()->Sheet().value("tool").toString(), "drawingDimensionButton");
    const QPointF edge = place(middle, high.v) + QPointF(0, 14);
    Bridge()->tap(edge.x(), edge.y());
    // Keeping the finger down shows the dimension, and lifting it puts it there.
    const QPointF above = place(middle, high.v) - QPointF(0, 40);
    Bridge()->drawStart(above.x() + 30, above.y());
    Bridge()->drawMove(above.x(), above.y());
    EXPECT_TRUE(canvas.CurrentSheet().dimensions.empty());
    Bridge()->drawEnd(above.x(), above.y());
    EXPECT_EQ(canvas.CurrentSheet().dimensions.size(), 1u) << Toast();

    // A drag moves the view under it, and beside everything it moves the sheet.
    Click("Select");
    const auto before = view().at;
    const QPointF grip = place(middle, 0.5 * (low.v + high.v));
    Drag(grip, grip + QPointF(40, 0));
    EXPECT_GT(view().at.u, before.u + 1.0);
    const auto moved = view().at;
    const QPointF corner = canvas.ToScreen({0, 0});
    Drag(corner + QPointF(20, -20), corner + QPointF(60, -20));
    EXPECT_NEAR(canvas.ToScreen({0, 0}).x(), corner.x() + 40, 1.0);
    EXPECT_NEAR(view().at.u, moved.u, 1.0e-9);

    // A second finger takes a started move back.
    const QPointF again = place(middle, 0.5 * (low.v + high.v));
    Bridge()->drawStart(again.x(), again.y());
    Bridge()->drawMove(again.x() + 60, again.y());
    Bridge()->drawCancel(again.x() + 60, again.y());
    EXPECT_NEAR(view().at.u, moved.u, 1.0e-9);

    Click("Sheets");
    Click("New Sheet");
    ASSERT_TRUE(Shows("Sheet 2"));
    Click("Sheet 1");
    EXPECT_EQ(Bridge()->Sheet().value("current").toInt(), 0);
    Bridge()->tap(again.x(), again.y());
    ASSERT_TRUE(Bridge()->Sheet().value("hasSelection").toBool());
    Click("Delete");
    EXPECT_TRUE(canvas.CurrentSheet().views.empty());
    Bridge()->undo();
    EXPECT_EQ(canvas.CurrentSheet().views.size(), 1u);

    Click("Done");
    EXPECT_FALSE(Bridge()->Sheet().value("open").toBool());
    EXPECT_TRUE(overlay_->testAttribute(Qt::WA_AlwaysStackOnTop)) << "the 3D view lies below it";
    EXPECT_TRUE(Shows("Items"));
    EXPECT_EQ(session_.ListFeatures().size(), 1u);
}

TEST_F(TabletControlsTest, AFingerDragsASelectedPart) {
    const QTemporaryDir folder;
    const auto file = folder.filePath("block.SPARK").toStdString();
    document::DocumentSession part;
    AddBlock(part);
    ASSERT_TRUE(document::SaveDocument(part.ExportState(), file).ok);
    ASSERT_TRUE(session_.RemoveFeature("seed").ok);
    document::ComponentLibrary library;
    for (const double x : {0.0, 150.0}) {
        document::FeatureNode placed;
        placed.type = document::FeatureType::Component;
        placed.componentFile = document::ComponentFileName(document::ComponentPath(file));
        placed.component = library.Load(placed.componentFile);
        placed.plane = document::PlaceFromAngles({x, 0.0, 0.0}, {});
        placed.parameters[document::param::kGrounded] = x == 0.0 ? 1.0 : 0.0;
        const auto result = session_.AddFeature(placed);
        ASSERT_TRUE(result.ok) << result.error;
    }
    emit workspace_->DocumentMutated();
    const auto bodies = session_.ListBodies();
    ASSERT_EQ(bodies.size(), 2u);
    viewport_->SetStandardView(viewport::StandardView::Top);
    QTest::qWait(20);
    const auto leftOf = [&](const std::string& id) { return session_.GetBodyBoundingBox(id).value.min; };
    const auto find = [&](const std::string& body) {
        // Near the edge, away from the arrows in the middle
        for (int y = 5; y < viewport_->height(); y += 10) {
            for (int x = 5; x < viewport_->width(); x += 10) {
                if (viewport_->ItemAt(x, y, viewport::SelectionFilter::Bodies).bodyId == body) {
                    return QPointF(x + 35, y + 35); // A tap may hit from beside the body.
                }
            }
        }
        return QPointF();
    };
    const QPointF loose = find(bodies[1].id);
    ASSERT_FALSE(loose.isNull());

    // Without a selection the view turns, and the part stays.
    const auto camera = viewport_->CaptureCameraState();
    const auto before = leftOf(bodies[1].id);
    Drag(loose, loose + QPointF(0, 60));
    EXPECT_NE(viewport_->CaptureCameraState().position, camera.position);
    EXPECT_NEAR(leftOf(bodies[1].id).y, before.y, 1.0e-6);

    viewport_->RestoreCameraState(camera);
    Pick(SelectionKind::Body, bodies[1].id, {}, true);
    Drag(loose, loose + QPointF(0, 60));
    EXPECT_EQ(viewport_->CaptureCameraState().position, camera.position);
    EXPECT_LT(leftOf(bodies[1].id).y, before.y - 1.0);
    EXPECT_NEAR(leftOf(bodies[1].id).z, before.z, 1.0e-3);
    Bridge()->undo();
    EXPECT_NEAR(leftOf(bodies[1].id).y, before.y, 1.0e-6) << "one step";

    // The arrows go away while the parts are apart, and a finger moves only the picture.
    WhenPanelOpens([](QDialog& panel) { panel.accept(); });
    Bridge()->run("explodeButton");
    QTest::qWait(300);
    ASSERT_TRUE(viewport_->ShowsExplodedView()) << Toast();
    Pick(SelectionKind::Body, bodies[1].id, {}, true);
    EXPECT_TRUE(Bridge()->Handles().isEmpty());
    viewport_->SetStandardView(viewport::StandardView::Top);
    const QPointF apart = find(bodies[1].id);
    ASSERT_FALSE(apart.isNull());
    const auto content = session_.ContentId();
    Drag(apart, apart + QPointF(0, 60));
    EXPECT_GT(find(bodies[1].id).y(), apart.y() + 30.0);
    EXPECT_EQ(session_.ContentId(), content);

    Bridge()->run("explodeButton");
    QTest::qWait(50);
    EXPECT_FALSE(viewport_->ShowsExplodedView());
}

TEST_F(TabletControlsTest, AddAsksForSizeAndPosition) {
    WhenPanelOpens([](QDialog& panel) {
        for (const auto& [name, value] : {std::pair{"radius", 7.0}, {"height", 12.0}, {"x", 200.0}, {"y", -30.0}, {"z", 5.0}}) {
            auto* box = panel.findChild<QDoubleSpinBox*>(name);
            ASSERT_NE(box, nullptr) << name;
            box->setValue(value);
        }
        panel.accept();
    });
    Click("Add");
    Click("Cylinder");
    QTest::qWait(300);
    ASSERT_EQ(session_.ListBodies().size(), 2u) << Toast();
    const auto box = session_.ListBodies().back().bounds;
    EXPECT_NEAR(box.SizeZ(), 12.0, 0.01);
    EXPECT_NEAR(0.5 * (box.min.x + box.max.x), 200.0, 0.01);
    EXPECT_NEAR(0.5 * (box.min.y + box.max.y), -30.0, 0.01);
    EXPECT_NEAR(box.min.z, 5.0, 0.01);

    // The position can be changed later too.
    WhenPanelOpens([](QDialog& panel) {
        auto* x = panel.findChild<QDoubleSpinBox*>("x");
        ASSERT_NE(x, nullptr);
        EXPECT_NEAR(x->value(), 200.0, 1.0e-6);
        x->setValue(150.0);
        panel.accept();
    });
    desktop_->EditStep(session_.ListFeatures().back().id);
    QTest::qWait(300);
    const auto moved = session_.ListBodies().back().bounds;
    EXPECT_NEAR(0.5 * (moved.min.x + moved.max.x), 150.0, 0.01);

    WhenPanelOpens([](QDialog& panel) { panel.reject(); });
    Click("Add");
    Click("Box");
    QTest::qWait(300);
    EXPECT_EQ(session_.ListBodies().size(), 2u) << "Cancel adds nothing";
}

TEST_F(TabletControlsTest, PanelsHaveLargeRowsAndDigits) {
    WhenPanelOpens([this](QDialog& panel) {
        auto* dx = panel.findChild<QDoubleSpinBox*>("dx");
        ASSERT_NE(dx, nullptr);
        EXPECT_GE(dx->height(), 32);
        EXPECT_LE(panel.geometry().bottom(), workspace_->height());
        EXPECT_LE(panel.geometry().right(), workspace_->width());
        auto* keys = panel.findChild<QWidget*>("touchKeys");
        ASSERT_NE(keys, nullptr);
        ASSERT_TRUE(keys->isVisible());
        const auto press = [&](const QString& key) {
            auto* button = keys->findChild<QPushButton*>("key" + key);
            ASSERT_NE(button, nullptr) << key.toStdString();
            EXPECT_GE(button->height(), 32);
            QTest::mouseClick(button, Qt::LeftButton);
        };
        auto* line = dx->findChild<QLineEdit*>();
        QTest::mouseClick(line, Qt::LeftButton);
        QTest::qWait(20);
        press("2");
        press("5");
        press("0");
        const auto* back = keys->findChild<QPushButton*>("keyBackspace");
        ASSERT_NE(back, nullptr);
        EXPECT_FALSE(back->icon().isNull()) << "the fonts of Android have no character for it";
        press("Backspace");
        press(QLocale().decimalPoint());
        press("5");
        panel.accept();
    });
    desktop_->EditStep("seed");
    QTest::qWait(300);
    EXPECT_NEAR(Volume(), 25.5 * 60.0 * 40.0, 1.0e-3) << Toast();
}

TEST_F(TabletControlsTest, HintsNameNoKeysThatATabletLacks) {
    Bridge()->ShowToast("Click the next point. Press Esc to stop.");
    EXPECT_EQ(Toast(), "Click the next point.");
    Bridge()->ShowToast("Click a corner, or type the width and height.");
    EXPECT_EQ(Toast(), "Click a corner.");
    Bridge()->ShowToast("Place a screw or bolt from the Content Center first.");
    EXPECT_EQ(Toast(), "Place a screw or bolt with Standard part first.");
    Bridge()->ShowToast("Box added");
    EXPECT_EQ(Toast(), "Box added");
}

TEST_F(TabletControlsTest, AWorkPlaneIsTappedAndSketchedOn) {
    document::FeatureNode plane;
    plane.type = document::FeatureType::WorkPlane;
    plane.name = "Work Plane1";
    plane.plane.origin = {0.0, 0.0, 80.0};
    const auto added = session_.AddFeature(plane);
    ASSERT_TRUE(added.ok) << added.error;
    emit workspace_->DocumentMutated();
    const std::string id = session_.ListFeatures().back().id;
    Bridge()->DatumPicked(id, {}, 500.0, 300.0);
    EXPECT_EQ(viewport_->SelectedDatum(), id);
    EXPECT_EQ(Bridge()->SelectionKindString(), "datum");
    EXPECT_EQ(Bridge()->SelectionLabel(), "Work Plane1");
    ASSERT_TRUE(Labels(Bridge()->Actions()).contains("Sketch"));
    Bridge()->run("sketch.on_face");
    QTest::qWait(100);
    ASSERT_TRUE(Bridge()->Sketch().value("open").toBool()) << Toast();
    Bridge()->run("sketch.circle");
    Drag({500.0, 375.0}, {540.0, 375.0});
    Click("Done");
    EXPECT_EQ(session_.ListFeatures().back().referenceFeatureId, id) << "the sketch lies on the plane";

    // A tap on nothing lets go of the plane, and so does a second tap on it.
    Bridge()->DatumPicked(id, {}, -1000.0, -1000.0);
    PickNothing();
    EXPECT_EQ(Bridge()->SelectionKindString(), "none");
    EXPECT_TRUE(viewport_->SelectedDatum().empty());
}

TEST_F(TabletControlsTest, AUsedSketchDoesNotStaySelected) {
    Bridge()->run("sketch:2");
    Bridge()->run("sketch.rect");
    QTest::qWait(50);
    Drag({400.0, 300.0}, {600.0, 450.0});
    Click("Done");
    ASSERT_EQ(Bridge()->SelectionKindString(), "sketch");
    WhenPanelOpens([](QDialog& panel) { panel.accept(); });
    Bridge()->run("extrudeButton");
    QTest::qWait(300);
    ASSERT_EQ(session_.ListBodies().size(), 2u) << Toast();
    EXPECT_NE(Bridge()->SelectionKindString(), "sketch");
}

TEST_F(TabletControlsTest, CopiesInItemsHaveNumbersAndShowTheSelection) {
    const std::string first = AddBox(200.0, 10.0);
    const std::string second = AddBox(300.0, 10.0);
    QStringList names;
    for (const auto& item : Bridge()->Items()) {
        names << item.toMap().value("name").toString();
    }
    EXPECT_EQ(QSet<QString>(names.begin(), names.end()).size(), names.size()) << names.join(", ").toStdString();
    Pick(SelectionKind::Body, second);
    for (const auto& item : Bridge()->Items()) {
        EXPECT_EQ(item.toMap().value("selected").toBool(), item.toMap().value("id").toString().toStdString() == second);
    }
}

TEST_F(TabletControlsTest, HistoryUsesPlainWords) {
    document::FeatureNode pushed;
    pushed.type = document::FeatureType::PushPullFace;
    pushed.targetBodyId = "body_1";
    pushed.targetFaceId = TopFace(session_);
    pushed.parameters = {{document::param::kOffset, 5.0}};
    ASSERT_TRUE(session_.AddFeature(pushed).ok);
    document::FeatureNode row;
    row.type = document::FeatureType::PatternRectangular;
    row.targetBodyId = "body_1";
    row.parameters = {{"spacingX", 200.0}, {"spacingY", 100.0}, {"countX", 2.0}, {"countY", 1.0}, {document::param::kBothSides, 1.0}};
    const auto added = session_.AddFeature(row);
    ASSERT_TRUE(added.ok) << added.error;
    bool sawSwitch = false;
    for (const auto& step : Bridge()->History()) {
        for (const auto& each : step.toMap().value("parameters").toList()) {
            const auto parameter = each.toMap();
            const QString label = parameter.value("label").toString();
            EXPECT_FALSE(label.isEmpty());
            EXPECT_NE(label, parameter.value("name").toString()) << label.toStdString();
            if (parameter.value("name").toString() == QLatin1String(document::param::kBothSides)) {
                sawSwitch = true;
                EXPECT_TRUE(parameter.value("isSwitch").toBool());
                EXPECT_EQ(parameter.value("unit").toString(), "");
            }
        }
    }
    EXPECT_TRUE(sawSwitch);
}

TEST_F(TabletControlsTest, FitAndHomeLeaveRoomForThePanels) {
    viewport_->renderWindow()->SetSize(1000, 750);
    for (const bool home : {false, true}) {
        Bridge()->setCoveredRight(300.0);
        home ? Bridge()->setView("home") : Bridge()->fitAll();
        viewport_->FinishTurn();
        for (int i = 0; i < 8; ++i) {
            const kernel::Vec3 corner{i & 1 ? 100.0 : 0.0, i & 2 ? 60.0 : 0.0, i & 4 ? 40.0 : 0.0};
            const auto at = viewport::ProjectToScreen(viewport_->CaptureCameraState(), viewport_->width(), viewport_->height(), corner);
            ASSERT_TRUE(at);
            EXPECT_GE(at->x, 90.0) << home;
            EXPECT_LE(at->x, viewport_->width() - 300.0) << home;
        }
    }
}

TEST_F(TabletControlsTest, TheFileMenuStartsAnAssembly) {
    QTimer::singleShot(200, workspace_.get(), [this]() {
        auto* ask = workspace_->findChild<QDialog*>("newDocumentDialog");
        if (!ask) {
            ask = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        }
        ASSERT_NE(ask, nullptr);
        ask->accept();
    });
    Bridge()->UpdateTitle("Part1");
    Click("Part1");
    Click("New Assembly");
    QTest::qWait(400);
    EXPECT_TRUE(Bridge()->Title().contains("Assembly")) << Bridge()->Title().toStdString();
}

TEST_F(TabletControlsTest, BackClosesOneThingAtATime) {
    EXPECT_FALSE(workspace_->GoBack());
    Click("Items");
    Click("Add");
    ASSERT_TRUE(Shows("Cylinder"));
    EXPECT_TRUE(workspace_->GoBack());
    QTest::qWait(50);
    EXPECT_FALSE(Shows("Cylinder"));
    auto* touch = overlay_->rootObject();
    EXPECT_EQ(touch->property("sidePanel").toString(), "items");
    EXPECT_TRUE(workspace_->GoBack());
    EXPECT_EQ(touch->property("sidePanel").toString(), "");
    EXPECT_FALSE(workspace_->GoBack());

    Click("Add");
    bool isAsked = false;
    WhenPanelOpens([&](QDialog&) {
        isAsked = true;
        EXPECT_TRUE(workspace_->GoBack());
    });
    Click("Box");
    QTest::qWait(200);
    EXPECT_TRUE(isAsked);
    EXPECT_FALSE(Bridge()->PanelOpen());
    EXPECT_EQ(session_.ListBodies().size(), 1U) << "the box was not made";
    EXPECT_FALSE(workspace_->GoBack());
}

TEST_F(TabletControlsTest, ShowsNoQmlErrors) {
    g_messages.clear();
    const QtMessageHandler previous = qInstallMessageHandler(RecordMessage);
    for (const char* panel : {"Items", "History", "Visualize", "Search", "More", "Tools", "Measure", "Section"}) {
        Click(panel);
    }
    SelectTopFace();
    Bridge()->run("sketch:2");
    QTest::qWait(50);
    Bridge()->run("sketch.cancel");
    QTest::qWait(50);
    StartDrawing();
    Click("Sheets");
    Click("New Sheet");
    Click("Done");
    Click("Render");
    for (const char* panel : {"Lighting", "Background", "Camera", "Picture", "Materials"}) {
        Click(panel);
    }
    Bridge()->SetRenderPanel("background");
    QTest::qWait(50);
    Click("Top color");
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
    const QTemporaryDir settings; // The tests must not touch the settings of the person who runs them.
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    return spark3d::kernel::EndProgram(RUN_ALL_TESTS());
}
