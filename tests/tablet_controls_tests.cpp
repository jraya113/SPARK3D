#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/tablet/tablet_workspace.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QStringList>
#include <QtTest/QTest>

#include <memory>
#include <string>

using namespace spark3d;
using ui::tablet::TabletWorkspace;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

QStringList g_messages;

void RecordMessage(QtMsgType, const QMessageLogContext&, const QString& message) {
    g_messages.append(message);
}

/// The tablet overlay drawn in software, clicked at the place where each control is shown.
class TabletControlsTest : public ::testing::Test {
protected:
    TabletControlsTest() {
        document::FeatureNode box;
        box.id = "seed";
        box.type = document::FeatureType::Box;
        box.outputBodyId = "body_1";
        box.parameters = {{"dx", 100.0}, {"dy", 60.0}, {"dz", 40.0}};
        EXPECT_TRUE(session_.AddFeature(box).ok);

        workspace_ = std::make_unique<TabletWorkspace>(session_);
        viewport_ = new viewport::ViewportWidget;
        viewport_->SyncDocument(session_);
        workspace_->AttachViewport(viewport_);
        QObject::connect(workspace_.get(), &TabletWorkspace::DocumentMutated, [this]() {
            ++mutations_;
            viewport_->SyncDocument(session_);
        });
        workspace_->resize(1000, 700);
        // The shared viewport needs OpenGL, which these tests do without.
        viewport_->hide();
        workspace_->show();
        overlay_ = workspace_->findChild<QQuickWidget*>();
        QApplication::processEvents();
    }

    void SelectTopFace() {
        for (const auto& face : session_.ListFaces("body_1")) {
            if (face.info.normal.z > 0.9) {
                SelectionInfo sel;
                sel.kind = SelectionKind::Face;
                sel.bodyId = "body_1";
                sel.subId = face.id;
                sel.occtIndex = face.currentIndex;
                viewport_->SetSelection(sel);
            }
        }
        QTest::qWait(250); // The action bar fades in
    }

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

    void Click(const QString& text) {
        QQuickItem* item = FindText(overlay_->quickWindow()->contentItem(), text);
        ASSERT_NE(item, nullptr) << "no control says " << text.toStdString();
        const QPointF center = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
        QTest::mouseClick(overlay_, Qt::LeftButton, Qt::NoModifier, center.toPoint());
        QTest::qWait(250); // Menus and popups fade
    }

    std::string Toast() const { return workspace_->Bridge()->ToastMessage().toStdString(); }
    double Volume() const { return session_.GetBodyVolume("body_1").value; }

    document::DocumentSession session_;
    std::unique_ptr<TabletWorkspace> workspace_;
    viewport::ViewportWidget* viewport_ = nullptr; // Owned by workspace_
    QQuickWidget* overlay_ = nullptr;
    int mutations_ = 0;
};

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

TEST_F(TabletControlsTest, OffersNoControlThatDoesNothing) {
    EXPECT_FALSE(Shows("Move"));
    SelectTopFace();
    EXPECT_TRUE(Shows("Extrude"));
    EXPECT_FALSE(Shows("Align"));
    EXPECT_FALSE(Shows("Hole Wizard"));
}

TEST_F(TabletControlsTest, EveryOfferedFaceCommandRuns) {
    SelectTopFace();
    const QStringList labels = workspace_->Bridge()->ValidCommandLabels();
    ASSERT_FALSE(labels.isEmpty());
    for (const QString& label : labels) {
        mutations_ = 0;
        workspace_->Bridge()->executeCommand(label);
        if (label == "Sketch on Face") {
            EXPECT_EQ(Toast().find("Sketch"), 0u) << Toast();
        } else {
            EXPECT_EQ(mutations_, 1) << label.toStdString() << ": " << Toast();
        }
        while (session_.ListFeatures().size() > 1 && session_.Undo().ok) {
        }
        viewport_->SyncDocument(session_);
        SelectTopFace();
    }
}

TEST_F(TabletControlsTest, ShellHollowsTheBody) {
    SelectTopFace();
    Click("Shell");
    EXPECT_NEAR(Volume(), 100.0 * 60.0 * 40.0 - 96.0 * 56.0 * 38.0, 1.0) << Toast();
}

TEST_F(TabletControlsTest, KeypadAcceptsFractionsOfAMillimeter) {
    SelectTopFace();
    const double before = Volume();
    Click("Tools");
    auto* spin = overlay_->rootObject()->findChild<QObject*>("exactDimSpin");
    ASSERT_NE(spin, nullptr);
    auto* input = spin->property("contentItem").value<QQuickItem*>();
    ASSERT_NE(input, nullptr);
    EXPECT_EQ(input->property("text").toString(), QLocale().toString(5.0, 'f', 2));

    const QPointF center = input->mapToScene(QPointF(input->width() / 2, input->height() / 2));
    QTest::mouseClick(overlay_, Qt::LeftButton, Qt::NoModifier, center.toPoint());
    QTest::keyClick(overlay_, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClicks(overlay_, QLocale().toString(2.25, 'f', 2));
    Click("Apply");
    EXPECT_NEAR(Volume() - before, 2.25 * 100.0 * 60.0, 0.5) << Toast();
}

TEST_F(TabletControlsTest, DimensionWithoutSelectionSaysWhatToDo) {
    workspace_->Bridge()->applyQuickDimension(5.0);
    EXPECT_EQ(Toast(), "Tap a face or edge first.");
    EXPECT_EQ(mutations_, 0);
}

TEST_F(TabletControlsTest, LightingLabelsAreButtons) {
    Click("Visualize");
    Click("Warm");
    EXPECT_EQ(Toast(), "Lighting: warm");
    Click("Lab");
    EXPECT_EQ(Toast(), "Lighting: lab");
}

TEST_F(TabletControlsTest, ClosingReportsNoQmlErrors) {
    SelectTopFace();
    g_messages.clear();
    const QtMessageHandler previous = qInstallMessageHandler(RecordMessage);
    workspace_.reset();
    qInstallMessageHandler(previous);
    EXPECT_TRUE(g_messages.filter("TypeError").isEmpty()) << g_messages.join('\n').toStdString();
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
    return RUN_ALL_TESTS();
}
