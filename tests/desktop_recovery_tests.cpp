#include "desktop_test_fixture.hpp"
#include "recovery_store.hpp"
#include "spark3d/ui/desktop/crash_reports.hpp"

#include <QDir>
#include <QDirIterator>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

using spark3d::ui::desktop::RecoveryStore;
using spark3d::ui::desktop::TrimCrashReports;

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

    /// `saveAs` is the answer to the window that asks for a file afterwards.
    void UseOffer(const char* button, const QString& saveAs = {}) {
        bool wasShown = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = QApplication::activeModalWidget();
            ASSERT_NE(dialog, nullptr);
            wasShown = true;
            if (!saveAs.isEmpty()) {
                PickFile(saveAs);
            }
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
    PickFile(folder.filePath(QStringLiteral("saved.SPARK")));
    Run("file.save");
    EXPECT_TRUE(Has(0)) << status;
}

TEST_F(DesktopRecoveryTest, ACrashLosesNothingThatWasCopied) {
    AddBox(10, 20, 30);
    const QString file = folder.filePath(QStringLiteral("part.SPARK"));
    PickFile(file);
    Run("file.save");
    AddBox(5, 5, 5, {50, 0, 0});
    workspace.SaveForRecovery();
    Crash();
    Answer(QMessageBox::Discard);
    Run("file.close"); // The next start begins without a document.

    UseOffer("recoveryRestore");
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
    UseOffer("recoveryDiscard");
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
    EXPECT_EQ(timer->interval(), 60 * 1000);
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

TEST_F(DesktopRecoveryTest, ACopyKnowsWhetherItIsCurrent) {
    RecoveryStore store(Folder());
    EXPECT_FALSE(store.IsCurrent(QStringLiteral("a"), QStringLiteral("1")));
    store.Write({QStringLiteral("a"), session.ExportState(), QStringLiteral("Part"), {}, {}, QStringLiteral("1")});
    EXPECT_TRUE(store.IsCurrent(QStringLiteral("a"), QStringLiteral("1")));
    EXPECT_FALSE(store.IsCurrent(QStringLiteral("a"), QStringLiteral("2")));
    EXPECT_FALSE(store.IsCurrent(QStringLiteral("b"), QStringLiteral("1")));
    store.Forget(QStringLiteral("a"));
    EXPECT_FALSE(store.IsCurrent(QStringLiteral("a"), QStringLiteral("1")));
}

TEST_F(DesktopRecoveryTest, APictureComesWithTheCopy) {
    QImage picture(800, 600, QImage::Format_RGB32);
    picture.fill(Qt::red);
    {
        RecoveryStore store(Folder());
        store.Write({QStringLiteral("a"), session.ExportState(), QStringLiteral("Part"), {}, picture, {}});
        store.Wait();
        ASSERT_TRUE(QDir().mkpath(Folder() + QStringLiteral("/crashed")));
        for (const QString& file : Copies(QStringLiteral("a.*"))) {
            ASSERT_TRUE(QFile::copy(file, Folder() + QStringLiteral("/crashed/") + QFileInfo(file).fileName()));
        }
    }
    RecoveryStore next(Folder());
    const auto left = next.Left();
    ASSERT_EQ(left.size(), 1);
    EXPECT_EQ(QImage(left.front().picture).size(), QSize(192, 144));
    next.Remove(left.front());
    next.Wait();
    EXPECT_TRUE(Copies(QStringLiteral("a.*")).isEmpty());
}

TEST_F(DesktopRecoveryTest, OnlyOldCopiesThatWereOfferedGo) {
    AddBox(10, 20, 30);
    workspace.SaveForRecovery();
    Crash();
    const QString note = Copies(QStringLiteral("*.json")).front();
    QFile file(note);
    ASSERT_TRUE(file.open(QIODevice::ReadWrite));
    auto text = QJsonDocument::fromJson(file.readAll()).object();
    text[QStringLiteral("time")] = QDateTime::currentDateTimeUtc().addDays(-40).toString(Qt::ISODate);
    ASSERT_TRUE(file.resize(0) && file.seek(0));
    file.write(QJsonDocument(text).toJson());
    file.close();
    {
        RecoveryStore store(Folder());
        const auto left = store.Left();
        ASSERT_EQ(left.size(), 1); // Nobody saw it yet.
        store.Postpone(left.front());
    }
    EXPECT_TRUE(RecoveryStore(Folder()).Left().isEmpty());
    EXPECT_TRUE(Copies().isEmpty());
}

TEST_F(DesktopRecoveryTest, ACopyCanGetAnotherName) {
    AddBox(10, 20, 30);
    const QString file = folder.filePath(QStringLiteral("part.SPARK"));
    PickFile(file);
    Run("file.save");
    const auto before = QFileInfo(file).size();
    AddBox(5, 5, 5, {50, 0, 0});
    workspace.SaveForRecovery();
    Crash();
    Answer(QMessageBox::Discard);
    Run("file.close");
    const QString other = folder.filePath(QStringLiteral("other.SPARK"));
    UseOffer("recoverySaveAs", other);
    EXPECT_TRUE(QFile::exists(other)) << status;
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(QFileInfo(file).size(), before);
    EXPECT_EQ(session.ListBodies().size(), 2u);
}

TEST(CrashReportsTest, OnlyTheNewestStay) {
    QTemporaryDir folder;
    for (int i = 0; i < 4; ++i) {
        QFile file(folder.filePath(QStringLiteral("%1.dmp").arg(i)));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        ASSERT_TRUE(file.setFileTime(QDateTime::currentDateTime().addDays(-i), QFileDevice::FileModificationTime));
    }
    TrimCrashReports(folder.path(), 2);
    EXPECT_EQ(QDir(folder.path()).entryList({QStringLiteral("*.dmp")}, QDir::Files), (QStringList{QStringLiteral("0.dmp"), QStringLiteral("1.dmp")}));
}
