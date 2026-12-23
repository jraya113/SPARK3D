#include "desktop_test_fixture.hpp"

#include <QDir>
#include <QDirIterator>

namespace {

class DesktopRecoveryTest : public DesktopWorkspaceTest {
protected:
    DesktopRecoveryTest() { workspace.SetRecoveryFolder(Folder()); }

    QString Folder() const { return folder.filePath(QStringLiteral("recovery")); }

    QStringList Copies(const QString& pattern = QStringLiteral("*.spark3d")) const {
        QStringList out;
        for (QDirIterator it(Folder(), {pattern}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            out << it.next();
        }
        return out;
    }

    /// Copies are written on another thread.
    bool Has(int count) const {
        return QTest::qWaitFor([&]() { return Copies(QStringLiteral("*.json")).size() == count && Copies().size() == count; }, 5000);
    }

    /// What a crashed program would have left: the copies, without a program that holds them.
    void Crash() {
        ASSERT_TRUE(Has(1));
        const QString left = Folder() + QStringLiteral("/crashed");
        ASSERT_TRUE(QDir().mkpath(left));
        for (const QString& file : Copies() + Copies(QStringLiteral("*.json"))) {
            ASSERT_TRUE(QFile::copy(file, left + QLatin1Char('/') + QFileInfo(file).fileName()));
        }
        workspace.SetRecoveryFolder(folder.filePath(QStringLiteral("other"))); // Ends the first program
        ASSERT_TRUE(Has(1));
        workspace.SetRecoveryFolder(Folder());
    }

    void UseOffer(const char* button) {
        bool wasShown = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = QApplication::activeModalWidget();
            ASSERT_NE(dialog, nullptr);
            wasShown = true;
            dialog->findChild<QPushButton*>(QLatin1String(button))->click();
        });
        workspace.OfferRecovery();
        EXPECT_TRUE(wasShown);
    }
};

} // namespace

TEST_F(DesktopRecoveryTest, OnlyUnsavedChangesAreCopied) {
    workspace.SaveForRecovery();
    EXPECT_TRUE(Copies().isEmpty());
    AddBox(10, 20, 30);
    workspace.SaveForRecovery();
    EXPECT_TRUE(Has(1));
    PickFile(folder.filePath(QStringLiteral("saved.spark3d")));
    Run("file.save");
    EXPECT_TRUE(Has(0)) << status;
}

TEST_F(DesktopRecoveryTest, ACrashLosesNothingThatWasCopied) {
    AddBox(10, 20, 30);
    const QString file = folder.filePath(QStringLiteral("part.spark3d"));
    PickFile(file);
    Run("file.save");
    AddBox(5, 5, 5, {50, 0, 0});
    workspace.SaveForRecovery();
    Crash();
    Answer(QMessageBox::Discard);
    Run("file.close"); // The next start begins without a document.

    UseOffer("recoveryOpen");
    EXPECT_EQ(session.ListBodies().size(), 2u) << status;
    EXPECT_EQ(title, "part *");
    EXPECT_TRUE(workspace.IsModified());
    // A new copy takes the place of the old one.
    EXPECT_TRUE(QTest::qWaitFor([&]() { return Copies().size() == 1 && !Copies().front().contains(QStringLiteral("crashed")); }, 5000));

    Run("file.save"); // Goes to the file from before the crash
    EXPECT_FALSE(workspace.IsModified()) << status;
    EXPECT_TRUE(Has(0));
    session.Reset();
    EXPECT_TRUE(workspace.OpenFile(file));
    EXPECT_EQ(session.ListBodies().size(), 2u);
}

TEST_F(DesktopRecoveryTest, CopiesCanWaitOrBeDeleted) {
    AddBox(10, 20, 30);
    workspace.SaveForRecovery();
    Crash();
    UseOffer("recoveryLater");
    EXPECT_EQ(Copies().size(), 1);
    Answer(QMessageBox::Yes, {}, 199);
    UseOffer("recoveryDelete");
    EXPECT_TRUE(Has(0));
    workspace.OfferRecovery(); // Shows nothing
}

TEST_F(DesktopRecoveryTest, AnotherRunningProgramKeepsItsCopies) {
    AddBox(10, 20, 30);
    workspace.SaveForRecovery();
    ASSERT_TRUE(Has(1));
    DocumentSession otherSession;
    DesktopWorkspace other(otherSession);
    other.SetRecoveryFolder(Folder());
    other.OfferRecovery(); // Would wait for an answer if it showed something
    EXPECT_EQ(Copies().size(), 1);
}

TEST_F(DesktopRecoveryTest, AnOpenPanelIsNotCopied) {
    const auto body = AddBox(40, 40, 20);
    Select(Face(body, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        workspace.SaveForRecovery();
        EXPECT_LE(workspace.findChild<QTimer*>(QStringLiteral("recoveryTimer"))->interval(), 10000);
        panel.reject();
    });
    EXPECT_TRUE(Copies().isEmpty());
}

TEST_F(DesktopRecoveryTest, TheTimeCanBeChosen) {
    auto* timer = workspace.findChild<QTimer*>(QStringLiteral("recoveryTimer"));
    EXPECT_EQ(timer->interval(), 5 * 60 * 1000);
    QTimer::singleShot(0, [&]() { Accept(*OpenDialog(), {{"minutes", 2}}); });
    workspace.findChild<QAction*>(QStringLiteral("automaticSavingAction"))->trigger();
    EXPECT_EQ(timer->interval(), 2 * 60 * 1000);
    QTimer::singleShot(0, [&]() { Accept(*OpenDialog(), {{"minutes", 5}, {"on", 0}}); });
    workspace.findChild<QAction*>(QStringLiteral("automaticSavingAction"))->trigger();
    EXPECT_FALSE(timer->isActive());
    QTimer::singleShot(0, [&]() { Accept(*OpenDialog(), {{"on", 1}}); });
    workspace.findChild<QAction*>(QStringLiteral("automaticSavingAction"))->trigger();
    EXPECT_TRUE(timer->isActive());
}
