#include "background_work.hpp"
#include "picked_file.hpp"
#include "spark3d/ui/files/picked_address.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProgressDialog>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWidget>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using spark3d::kernel::Result;
using spark3d::ui::desktop::IsFileAddress;
using spark3d::ui::desktop::PickedFile;
using spark3d::ui::desktop::ShownFile;
using spark3d::ui::desktop::ToPath;
using spark3d::ui::desktop::WriteInBackground;
using spark3d::ui::desktop::WritePickedFile;
using spark3d::ui::desktop::WritePickedText;

constexpr bool kThroughACopy = false;

class PickedFileTest : public ::testing::Test {
protected:
    [[nodiscard]] QString Path(const QString& name) const { return folder.filePath(name); }

    static void Put(const QString& path, const QByteArray& text) {
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        ASSERT_EQ(file.write(text), text.size());
    }

    [[nodiscard]] static QByteArray Get(const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("missing");
    }

    QTemporaryDir folder;
};

#ifdef Q_OS_UNIX
/// Moves the system's folder for temporary files.
class TemporaryPlace {
public:
    explicit TemporaryPlace(const QString& path) : had_(qEnvironmentVariableIsSet("TMPDIR")), before_(qgetenv("TMPDIR")) {
        qputenv("TMPDIR", path.toUtf8());
    }
    ~TemporaryPlace() { had_ ? qputenv("TMPDIR", before_) : qunsetenv("TMPDIR"); }
    TemporaryPlace(const TemporaryPlace&) = delete;
    TemporaryPlace& operator=(const TemporaryPlace&) = delete;

private:
    bool had_;
    QByteArray before_;
};
#endif

TEST_F(PickedFileTest, SaysWhatToDoWhenAFileMayNotBeChanged) {
    // A folder in its place stands for another app that refuses.
    ASSERT_TRUE(QDir(folder.path()).mkdir(QStringLiteral("arm.txt")));
    const auto saved = WritePickedFile(
        Path(QStringLiteral("arm.txt")),
        [](const std::filesystem::path& to) {
            std::ofstream(to) << "changed";
            return Result<bool>::Success(true);
        },
        kThroughACopy);
    ASSERT_FALSE(saved);
    EXPECT_NE(saved.error.find("arm.txt"), std::string::npos);
    EXPECT_NE(saved.error.find("Save As"), std::string::npos) << saved.error;
}

TEST_F(PickedFileTest, ADocumentLinksToACopyThatStays) {
    using spark3d::ui::desktop::FileToLink;
    QStandardPaths::setTestModeEnabled(true);
    const QString original = Path(QStringLiteral("bolt.SPARK"));
    Put(original, "first, and longer");
    const auto direct = FileToLink(original, true);
    ASSERT_TRUE(direct) << direct.error;
    EXPECT_EQ(direct.value, original);

    const auto linked = FileToLink(original, kThroughACopy);
    ASSERT_TRUE(linked) << linked.error;
    EXPECT_NE(linked.value, original);
    EXPECT_EQ(QFileInfo(linked.value).fileName(), QStringLiteral("bolt.SPARK"));
    EXPECT_EQ(Get(linked.value), "first, and longer");

    Put(original, "second");
    const auto again = FileToLink(original, kThroughACopy);
    ASSERT_TRUE(again) << again.error;
    EXPECT_EQ(again.value, linked.value) << "assemblies name it by this place";
    EXPECT_EQ(Get(linked.value), "second");

    ASSERT_TRUE(QFile::remove(original));
    EXPECT_FALSE(FileToLink(original, kThroughACopy));
    EXPECT_EQ(Get(linked.value), "second") << "the old copy stays";
    QDir(QFileInfo(linked.value).path()).removeRecursively();
    QStandardPaths::setTestModeEnabled(false);
}

TEST_F(PickedFileTest, ReadsACopyWithTheSameNameAndRemovesItAfterwards) {
    // More than one block, and a name that needs Unicode.
    const QByteArray text = QByteArray("part\0data", 9).repeated(300'000);
    const QString original = Path(QStringLiteral("Größe.step"));
    Put(original, text);

    QString copy;
    {
        const PickedFile picked(original, kThroughACopy);
        copy = picked.ReadablePath();
        EXPECT_NE(copy, original);
        EXPECT_EQ(QFileInfo(copy).fileName(), QFileInfo(original).fileName());
        EXPECT_EQ(Get(copy), text);
    }
    EXPECT_FALSE(QFileInfo::exists(copy));
    EXPECT_EQ(Get(original), text);
}

#ifdef Q_OS_LINUX
TEST_F(PickedFileTest, ReadsAFileThatDoesNotTellItsSize) {
    // Like a file from another app on Android
    ASSERT_EQ(QFileInfo(QStringLiteral("/proc/version")).size(), 0);
    const PickedFile picked(QStringLiteral("/proc/version"), kThroughACopy);
    EXPECT_GT(QFileInfo(picked.ReadablePath()).size(), 0);
}
#endif

TEST_F(PickedFileTest, LeavesNoFileToReadWhenThePickedOneIsGone) {
    const PickedFile picked(Path(QStringLiteral("gone.spark3d")), kThroughACopy);
    EXPECT_FALSE(QFileInfo::exists(picked.ReadablePath()));
    EXPECT_TRUE(picked.Error().contains(QStringLiteral("gone.spark3d"))) << picked.Error().toStdString();
}

#ifdef Q_OS_UNIX
TEST_F(PickedFileTest, WorksAfterTheTemporaryFolderWasClearedAway) {
    const QString file = Path(QStringLiteral("part.spark3d"));
    Put(file, "model");
    const TemporaryPlace place(Path(QStringLiteral("cleared")));

    const PickedFile picked(file, kThroughACopy);
    EXPECT_TRUE(picked.Error().isEmpty()) << picked.Error().toStdString();
    EXPECT_EQ(Get(picked.ReadablePath()), "model");
}

TEST_F(PickedFileTest, SaysThatThereIsNoPlaceForACopy) {
    const QString file = Path(QStringLiteral("part.spark3d"));
    Put(file, "model");
    const TemporaryPlace place(file + QStringLiteral("/never")); // No folder can be made in a file.

    const PickedFile picked(file, kThroughACopy);
    EXPECT_TRUE(picked.Error().contains(QStringLiteral("temporary copy of part.spark3d"))) << picked.Error().toStdString();
    // Keeps its name, or the core would complain about the kind of file.
    EXPECT_TRUE(picked.ReadablePath().endsWith(QStringLiteral("part.spark3d")));
    EXPECT_FALSE(QFileInfo::exists(picked.ReadablePath()));

    const auto written = WritePickedFile(
        file, [](const std::filesystem::path&) { return Result<bool>::Success(true); }, kThroughACopy);
    EXPECT_NE(written.error.find("temporary copy of part.spark3d"), std::string::npos) << written.error;
    EXPECT_EQ(Get(file), "model");
}
#endif

TEST_F(PickedFileTest, ReplacesTheWholePickedFile) {
    const QString file = Path(QStringLiteral("part.stl"));
    Put(file, "an older and much longer file");

    const auto written = WritePickedFile(
        file,
        [&](const std::filesystem::path& path) {
            EXPECT_NE(path, ToPath(file));
            EXPECT_EQ(path.extension(), ".stl");
            std::ofstream(path) << "new";
            return Result<bool>::Success(true);
        },
        kThroughACopy);

    EXPECT_TRUE(written) << written.error;
    EXPECT_EQ(Get(file), "new");
}

TEST_F(PickedFileTest, KeepsThePickedFileWhenTheExportFails) {
    const QString file = Path(QStringLiteral("part.stl"));
    Put(file, "old");

    const auto written = WritePickedFile(
        file,
        [](const std::filesystem::path& path) {
            std::ofstream(path) << "half";
            return Result<bool>::Failure("No bodies");
        },
        kThroughACopy);

    EXPECT_EQ(written.error, "No bodies");
    EXPECT_EQ(Get(file), "old");
}

#ifdef Q_OS_LINUX
// Such a file may hold other documents, which saving would drop.
TEST_F(PickedFileTest, DoesNotSaveOverAFileThatCannotBeRead) {
    const QString file = Path(QStringLiteral("pump.SPARK"));
    Put(file, "assembly and parts");
    const PickedFile opened(file, kThroughACopy);
    ASSERT_EQ(Get(opened.ReadablePath()), "assembly and parts");
    ASSERT_TRUE(QFile::remove(file));
    ASSERT_TRUE(QFile::link(QStringLiteral("/proc/self/mem"), file)); // Opens, but its start cannot be read.

    bool isCalled = false;
    const auto written = WritePickedFile(
        file,
        [&](const std::filesystem::path&) {
            isCalled = true;
            return Result<bool>::Success(true);
        },
        kThroughACopy);
    EXPECT_FALSE(written);
    EXPECT_NE(written.error.find("pump.SPARK"), std::string::npos) << written.error;
    EXPECT_FALSE(isCalled);
    // An open assembly still finds its parts in the copy.
    EXPECT_EQ(Get(opened.ReadablePath()), "assembly and parts");
}

TEST_F(PickedFileTest, SavesTheWholeFileAfterASaveThatStoppedHalfway) {
    const QString file = Path(QStringLiteral("pump.SPARK"));
    Put(file, "parts");
    const auto add = [&]() {
        return WritePickedFile(
            file,
            [](const std::filesystem::path& path) {
                std::ofstream(path, std::ios::app) << " more";
                return Result<bool>::Success(true);
            },
            kThroughACopy);
    };
    // The place is full while the file is brought back.
    const auto stopped = WritePickedFile(
        file,
        [&](const std::filesystem::path& path) {
            std::ofstream(path, std::ios::app) << " more";
            EXPECT_TRUE(QFile::remove(file));
            EXPECT_TRUE(QFile::link(QStringLiteral("/dev/full"), file));
            return Result<bool>::Success(true);
        },
        kThroughACopy);
    EXPECT_FALSE(stopped);
    ASSERT_TRUE(QFile::remove(file));
    Put(file, "par");
    EXPECT_TRUE(add());
    EXPECT_EQ(Get(file), "parts more more");
    EXPECT_TRUE(add()) << "and from then on from the file again";
    EXPECT_EQ(Get(file), "parts more more more");
}
#endif

TEST_F(PickedFileTest, ANewNameStartsEmpty) {
    const QString file = Path(QStringLiteral("new.SPARK"));
    for (const bool isMade : {false, true}) { // Android makes an empty file first.
        if (isMade) {
            Put(file, "");
        }
        const auto written = WritePickedFile(
            file,
            [](const std::filesystem::path& path) {
                EXPECT_FALSE(std::filesystem::exists(path));
                std::ofstream(path) << "new";
                return Result<bool>::Success(true);
            },
            kThroughACopy);
        EXPECT_TRUE(written) << written.error;
        EXPECT_EQ(Get(file), "new");
    }
}

TEST_F(PickedFileTest, ReportsAPickedFileThatCannotBeWritten) {
    const auto written = WritePickedFile(
        Path(QStringLiteral("no such folder/part.stl")),
        [](const std::filesystem::path& path) {
            std::ofstream(path) << "new";
            return Result<bool>::Success(true);
        },
        kThroughACopy);

    EXPECT_FALSE(written);
    EXPECT_NE(written.error.find("part.stl"), std::string::npos);
}

TEST_F(PickedFileTest, MessagesNameTheFileAndNotItsAddress) {
    const QString address = QStringLiteral("content://com.android.externalstorage.documents/document/bracket.stl");
    EXPECT_TRUE(IsFileAddress(address));
    EXPECT_EQ(ShownFile(address), QStringLiteral("bracket.stl"));
    // A path says more than the name alone.
    const QString path = Path(QStringLiteral("bracket.stl"));
    EXPECT_FALSE(IsFileAddress(path));
    EXPECT_EQ(ShownFile(path), path);
}

// Android compares addresses letter by letter, and Qt gives brackets back as %28 and %29.
TEST(PickedAddress, IsWrittenAsAndroidWritesIt) {
    using spark3d::ui::picked::AsAndroidWrites;
    const QString documents = QStringLiteral("content://com.android.externalstorage.documents/document/primary%3ADocuments%2F");
    const QString address = documents + QStringLiteral("Part1%20(1).SPARK");
    EXPECT_EQ(AsAndroidWrites(address), address);
    EXPECT_EQ(AsAndroidWrites(documents + QStringLiteral("Part1%20%281%29.SPARK")), address);
    EXPECT_EQ(AsAndroidWrites(documents + QStringLiteral("Part1 (1).SPARK")), address);
    EXPECT_EQ(AsAndroidWrites(documents + QStringLiteral("100%25 Bob's.stl")), documents + QStringLiteral("100%25%20Bob's.stl"));
    const QString inTree = QStringLiteral("content://app/tree/primary%3AParts/document/primary%3AParts%2F");
    EXPECT_EQ(AsAndroidWrites(inTree + QStringLiteral("a%281%29.stl")), inTree + QStringLiteral("a(1).stl"));
    // Not a document of Android's file window
    for (const auto* other : {"content://mail/attachment/a%281%29.stl", "/parts/a%281%29.stl", "content://app/document"}) {
        EXPECT_EQ(AsAndroidWrites(QString::fromLatin1(other)), QString::fromLatin1(other));
    }
}

TEST(PickedAddress, MessagesShowAReadableName) {
    const QString address = QStringLiteral("content://com.android.externalstorage.documents/document/primary%3ADocuments%2FPart1%20%281%29.SPARK");
    EXPECT_EQ(ShownFile(address), QStringLiteral("Part1 (1).SPARK"));
    EXPECT_EQ(ShownFile(QStringLiteral("content://app/document/primary%3Aa.stl")), QStringLiteral("a.stl"));
}

// Android numbers a name that is taken behind the ending.
TEST_F(PickedFileTest, TheCoreSeesTheEndingOfANumberedCopy) {
    const QString file = Path(QStringLiteral("part.stl (1)"));
    Put(file, "solid");
    const PickedFile picked(file, kThroughACopy);
    EXPECT_EQ(QFileInfo(picked.ReadablePath()).fileName(), QStringLiteral("part (1).stl"));
    EXPECT_EQ(Get(picked.ReadablePath()), "solid");
    const auto written = WritePickedFile(
        file,
        [](const std::filesystem::path& path) {
            EXPECT_EQ(path.extension(), ".stl");
            std::ofstream(path) << "new";
            return Result<bool>::Success(true);
        },
        kThroughACopy);
    EXPECT_TRUE(written) << written.error;
    EXPECT_EQ(Get(file), "new");
}

TEST_F(PickedFileTest, ReplacesATextWithoutLeavingItsEnd) {
    const QString file = Path(QStringLiteral("rules.json"));
    for (const bool canWriteBeside : {true, false}) {
        Put(file, "a much longer old text");
        EXPECT_TRUE(WritePickedText(file, "new", canWriteBeside));
        EXPECT_EQ(Get(file), "new");
    }
}

TEST_F(PickedFileTest, SaysWhyATextCannotBeWritten) {
    for (const bool canWriteBeside : {true, false}) {
        const auto written = WritePickedText(Path(QStringLiteral("no such folder/rules.json")), "rules", canWriteBeside);
        EXPECT_FALSE(written);
        EXPECT_FALSE(written.error.empty());
    }
}

#ifdef Q_OS_LINUX
// Like a picked file on a tablet: it can be written, but no file can be made beside it.
TEST_F(PickedFileTest, WritesATextWhereNoFileCanBeMadeBesideIt) {
    const QString file = QStringLiteral("/proc/self/comm"); // The name of this program
    const QByteArray before = Get(file);
    EXPECT_FALSE(WritePickedText(file, "rules", true));
    EXPECT_TRUE(WritePickedText(file, "rules", false));
    EXPECT_EQ(Get(file).toStdString(), "rules\n");
    EXPECT_TRUE(WritePickedText(file, before.trimmed(), false));
}
#endif

TEST_F(PickedFileTest, TheWindowStaysAliveWhileAFileIsWritten) {
    const QString file = Path(QStringLiteral("large.txt"));
    QWidget window;
    int ticks = 0;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &window, [&]() {
        ++ticks;
        if (auto* dialog = qobject_cast<QProgressDialog*>(QApplication::activeModalWidget()); dialog && ticks == 3) {
            QTest::keyClick(dialog, Qt::Key_Escape); // Half a file is no use, so this does nothing.
        }
    });
    timer.start(20);
    const auto written = WriteInBackground(&window, QStringLiteral("Export"), file, [](const std::filesystem::path& path) {
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        std::ofstream(path) << "all of it";
        return Result<bool>::Success(true);
    });
    EXPECT_TRUE(written) << written.error;
    EXPECT_GT(ticks, 5);
    EXPECT_EQ(Get(file), "all of it");
}

TEST_F(PickedFileTest, AFaultWhileWritingIsAMessage) {
    const auto written = WriteInBackground(nullptr, QStringLiteral("Export"), Path(QStringLiteral("a.txt")),
                                           [](const std::filesystem::path&) -> Result<bool> { throw std::runtime_error("no memory"); });
    EXPECT_FALSE(written);
    EXPECT_NE(written.error.find("no memory"), std::string::npos) << written.error;
}

} // namespace
