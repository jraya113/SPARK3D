// The window with the animation, and the videos it saves.
#include "desktop_test_fixture.hpp"

#include "spark3d/document/animation.hpp"

#include <QDialogButtonBox>
#include <QImage>
#include <QSlider>
#include <QTableWidget>

namespace {

using Kind = spark3d::document::AnimationAction::Kind;

class DesktopAnimationTest : public DesktopWorkspaceTest {
protected:
    DesktopAnimationTest() {
        EXPECT_TRUE(session.SetGlobalParameter("width", "20").ok);
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{"dx", 20.0}, {"dy", 10.0}, {"dz", 10.0}};
        f.formulas = {{"dx", "width"}};
        body = session.AddFeature(f).affectedBodyIds.at(0);
        workspace.RefreshFromDocument();
    }

    void Use(const std::function<void(QDialog&)>& act, QDialogButtonBox::StandardButton close) {
        bool done = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            act(*dialog);
            dialog->findChild<QDialogButtonBox*>()->button(close)->click();
            done = true;
        });
        Click(QStringLiteral("animationButton"));
        EXPECT_TRUE(done);
    }

    static void Press(QDialog& dialog, const char* name) { dialog.findChild<QPushButton*>(QString::fromLatin1(name))->click(); }
    static QTableWidget& Table(QDialog& dialog) { return *dialog.findChild<QTableWidget*>(QStringLiteral("animationTable")); }
    static void Set(QDialog& dialog, int row, int column, double value) {
        qobject_cast<QDoubleSpinBox*>(Table(dialog).cellWidget(row, column))->setValue(value);
    }
    static void Choose(QDialog& dialog, int row, const char* text) {
        auto* box = qobject_cast<QComboBox*>(Table(dialog).cellWidget(row, 0));
        const int index = box->findText(QString::fromLatin1(text));
        ASSERT_GE(index, 0) << text;
        box->setCurrentIndex(index);
    }
    static QImage Shown(QDialog& dialog, double seconds) {
        dialog.findChild<QSlider*>(QStringLiteral("animationTime"))->setValue(static_cast<int>(seconds * 30.0));
        return dialog.findChild<QLabel*>(QStringLiteral("animationPicture"))->pixmap().toImage();
    }
    static std::string Message(QDialog& dialog) {
        return dialog.findChild<QLabel*>(QStringLiteral("animationMessage"))->text().toStdString();
    }

    /// Animates the width from 20 to 40 mm in 0.2 seconds, which is 7 pictures.
    static void Widen(QDialog& dialog) {
        Choose(dialog, 0, "Parameter width");
        Set(dialog, 0, 2, 40.0);
        Set(dialog, 0, 4, 0.2);
    }

    /// Saves under a name with the button of the window.
    void SaveAs(QDialog& dialog, const QString& path) {
        dialog.findChild<QComboBox*>(QStringLiteral("videoSize"))->setCurrentIndex(0);
        PickFile(path);
        Press(dialog, "saveVideo");
    }

    std::string body;
};

} // namespace

TEST_F(DesktopAnimationTest, AnActionIsShownAndKeptInTheDocument) {
    Use([&](QDialog& dialog) {
        ASSERT_EQ(Table(dialog).rowCount(), 1) << "a new animation starts with one turn";
        const auto front = Shown(dialog, 0.0);
        EXPECT_FALSE(front.isNull());
        EXPECT_NE(Shown(dialog, 1.0), front) << "the model does not turn";
        Press(dialog, "addAction");
        Choose(dialog, 1, "Parameter width");
        EXPECT_NEAR(qobject_cast<QDoubleSpinBox*>(Table(dialog).cellWidget(1, 1))->value(), 20.0, 1e-9);
        Set(dialog, 1, 2, 60.0);
        EXPECT_NE(Shown(dialog, 10.0), Shown(dialog, 5.0)) << "the width does not change";
        EXPECT_NEAR(Volume(body), 2000.0, 1e-6) << "the document changed";
    }, QDialogButtonBox::Ok);
    const auto animation = session.GetAnimation();
    ASSERT_EQ(animation.actions.size(), 2u);
    EXPECT_EQ(animation.actions[1].kind, Kind::Parameter);
    EXPECT_EQ(animation.actions[1].target, "width");
    EXPECT_DOUBLE_EQ(animation.actions[1].start, 5.0);
    EXPECT_DOUBLE_EQ(animation.actions[1].to, 60.0);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.GetAnimation().actions.empty());
}

TEST_F(DesktopAnimationTest, SinglePartsMoveTurnAndDisappear) {
    FeatureNode f;
    f.type = FeatureType::Box;
    f.parameters = {{"dx", 20.0}, {"dy", 10.0}, {"dz", 10.0}};
    f.origin = {0.0, 0.0, 10.0};
    f.outputBodyId = "lid";
    ASSERT_TRUE(session.AddFeature(f).ok);
    workspace.RefreshFromDocument();
    constexpr int kAxis = 6;
    Use([&](QDialog& dialog) {
        const auto axis = [&]() { return qobject_cast<QComboBox*>(Table(dialog).cellWidget(0, kAxis)); };
        EXPECT_FALSE(axis()->isEnabled()) << "The view has none";
        Choose(dialog, 0, "Move lid");
        ASSERT_TRUE(axis()->isEnabled());
        const auto start = Shown(dialog, 0.0);
        const auto raised = Shown(dialog, 5.0);
        EXPECT_NE(raised, start);
        axis()->setCurrentIndex(0);
        EXPECT_NE(Shown(dialog, 5.0), raised);
        Choose(dialog, 0, "Turn lid");
        axis()->setCurrentIndex(2);
        EXPECT_NE(Shown(dialog, 5.0), start);
        Choose(dialog, 0, "Show or hide lid");
        EXPECT_EQ(Shown(dialog, 0.0), start);
        const auto half = Shown(dialog, 2.5);
        const auto gone = Shown(dialog, 5.0);
        EXPECT_NE(half, start);
        EXPECT_NE(half, gone);
        EXPECT_NE(gone, start);
        EXPECT_EQ(Shown(dialog, 0.0), start) << "It is solid again";
        EXPECT_EQ(Message(dialog), "");
    }, QDialogButtonBox::Ok);
    const auto action = session.GetAnimation().actions.at(0);
    EXPECT_EQ(action.kind, Kind::ShowPart);
    EXPECT_EQ(action.target, "lid");

    // A part that is gone is said, not guessed.
    ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);
    workspace.RefreshFromDocument();
    Use([](QDialog& dialog) {
        Shown(dialog, 1.0);
        EXPECT_NE(Message(dialog).find("deleted"), std::string::npos) << Message(dialog);
    }, QDialogButtonBox::Cancel);
}

TEST_F(DesktopAnimationTest, TheExplodedViewIsAnimated) {
    FeatureNode f;
    f.type = FeatureType::Box;
    f.parameters = {{"dx", 20.0}, {"dy", 10.0}, {"dz", 10.0}};
    f.origin = {0.0, 0.0, 10.0};
    f.outputBodyId = "lid";
    Use([](QDialog& dialog) {
        EXPECT_EQ(qobject_cast<QComboBox*>(Table(dialog).cellWidget(0, 0))->findText(QStringLiteral("Exploded view")), -1) << "one body";
    }, QDialogButtonBox::Cancel);
    ASSERT_TRUE(session.AddFeature(f).ok);
    Use([](QDialog& dialog) {
        Choose(dialog, 0, "Exploded view");
        const auto together = Shown(dialog, 0.0);
        const auto half = Shown(dialog, 2.5);
        EXPECT_NE(half, together);
        EXPECT_NE(Shown(dialog, 5.0), half);
        EXPECT_EQ(Shown(dialog, 0.0), together);
    }, QDialogButtonBox::Ok);
    EXPECT_EQ(session.GetAnimation().actions.at(0).kind, Kind::ExplodeView);
}

TEST_F(DesktopAnimationTest, MistakesAreExplained) {
    Use([&](QDialog& dialog) {
        Set(dialog, 0, 4, 0.0);
        EXPECT_NE(Message(dialog).find("Row 1"), std::string::npos) << Message(dialog);
        EXPECT_FALSE(dialog.findChild<QPushButton*>(QStringLiteral("saveVideo"))->isEnabled());
        Set(dialog, 0, 4, 1.0);
        EXPECT_EQ(Message(dialog), "");
        Choose(dialog, 0, "Parameter width");
        Set(dialog, 0, 2, -5.0); // The box cannot be made at the end.
        Shown(dialog, 1.0);
        EXPECT_NE(Message(dialog), "");
    }, QDialogButtonBox::Cancel);
    EXPECT_TRUE(session.GetAnimation().actions.empty());
}

TEST_F(DesktopAnimationTest, PlayRunsToTheEnd) {
    Use([&](QDialog& dialog) {
        Set(dialog, 0, 4, 0.3);
        auto* slider = dialog.findChild<QSlider*>(QStringLiteral("animationTime"));
        Press(dialog, "playAnimation");
        EXPECT_TRUE(QTest::qWaitFor([&]() { return slider->value() == slider->maximum(); }, 20000));
        EXPECT_EQ(dialog.findChild<QPushButton*>(QStringLiteral("playAnimation"))->text(), QStringLiteral("Play"));
    }, QDialogButtonBox::Cancel);
}

TEST_F(DesktopAnimationTest, SavesAVideoAndPictures) {
    Use([&](QDialog& dialog) {
        Widen(dialog);
        SaveAs(dialog, folder.filePath(QStringLiteral("part.avi")));
        EXPECT_NE(Message(dialog).find("part.avi"), std::string::npos) << Message(dialog);
        SaveAs(dialog, folder.filePath(QStringLiteral("part.png")));
        SaveAs(dialog, folder.filePath(QStringLiteral("part.png")));
        EXPECT_NE(Message(dialog).find("already"), std::string::npos) << Message(dialog);
    }, QDialogButtonBox::Cancel);
    QFile video(folder.filePath(QStringLiteral("part.avi")));
    ASSERT_TRUE(video.open(QIODevice::ReadOnly));
    const QByteArray bytes = video.readAll();
    EXPECT_TRUE(bytes.startsWith("RIFF"));
    const auto frames = bytes.indexOf("avih") + 8 + 16;
    EXPECT_EQ(qFromLittleEndian<quint32>(bytes.constData() + frames), 7u);
    const QImage first(folder.filePath(QStringLiteral("part_00001.png")));
    const QImage last(folder.filePath(QStringLiteral("part_00007.png")));
    EXPECT_EQ(first.size(), QSize(1280, 720));
    EXPECT_NE(first, last);
    EXPECT_FALSE(QFile::exists(folder.filePath(QStringLiteral("part_00008.png"))));
    EXPECT_FALSE(QFile::exists(folder.filePath(QStringLiteral("part.avi.part"))));
}

TEST_F(DesktopAnimationTest, AFailedVideoLeavesTheOldFileAlone) {
    const QString path = folder.filePath(QStringLiteral("part.avi"));
    {
        QFile old(path);
        ASSERT_TRUE(old.open(QIODevice::WriteOnly));
        old.write("old");
    }
    Use([&](QDialog& dialog) {
        Choose(dialog, 0, "Parameter width");
        Set(dialog, 0, 2, -5.0);
        Set(dialog, 0, 4, 0.2);
        PickFile(path);
        Answer(QMessageBox::Yes); // To write over the file
        Press(dialog, "saveVideo");
        EXPECT_NE(Message(dialog), "");
    }, QDialogButtonBox::Cancel);
    QFile old(path);
    ASSERT_TRUE(old.open(QIODevice::ReadOnly));
    EXPECT_EQ(old.readAll(), QByteArray("old"));
    EXPECT_FALSE(QFile::exists(path + QStringLiteral(".part")));
}
