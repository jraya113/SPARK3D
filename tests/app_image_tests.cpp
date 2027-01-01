// The menu entry of an AppImage, and how the programs find each other through it.
#include "spark3d/ui/desktop/app_image.hpp"

#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

namespace {

using namespace spark3d::ui::desktop;

void Write(const QString& path, const QByteArray& text) {
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly)) << path.toStdString();
    file.write(text);
}

QByteArray Read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

class AppImageTest : public testing::Test {
protected:
    [[nodiscard]] QString In(const QString& name) const { return folder_.filePath(name); }

    QTemporaryDir folder_;
};

TEST_F(AppImageTest, CountsOnlyForTheProgramInside) {
    Write(In(QStringLiteral("Spark Designer.AppImage")), "x");
    Write(In(QStringLiteral("mount/bin/SparkDesigner")), "x");
    Write(In(QStringLiteral("mount-2/bin/SparkDesigner")), "x");
    EXPECT_EQ(AppImageOf(In(QStringLiteral("Spark Designer.AppImage")), In(QStringLiteral("mount")), In(QStringLiteral("mount/bin"))), In(QStringLiteral("Spark Designer.AppImage")));
    // An installed program that Spark Vault started out of its AppImage
    EXPECT_TRUE(AppImageOf(In(QStringLiteral("Spark Designer.AppImage")), In(QStringLiteral("mount")), In(QStringLiteral("mount-2/bin"))).isEmpty());
    EXPECT_TRUE(AppImageOf(In(QStringLiteral("deleted.AppImage")), In(QStringLiteral("mount")), In(QStringLiteral("mount/bin"))).isEmpty());
    EXPECT_TRUE(AppImageOf({}, {}, In(QStringLiteral("mount/bin"))).isEmpty());
}

TEST_F(AppImageTest, AMenuEntryStartsTheFileWhateverItsName) {
    const QString entry = QStringLiteral("[Desktop Entry]\nName=Spark Designer\nExec=/usr/bin/spark3d %f\nIcon=spark3d\n");
    for (const auto& name : {R"(Spark Designer.AppImage)", R"(My programs/50% "new" $HOME `a` \b.AppImage)"}) {
        const QString program = QStringLiteral("/folder/") + QString::fromUtf8(name);
        const QString text = MenuEntryFor(entry, program);
        EXPECT_TRUE(text.contains(QStringLiteral(" %f\nIcon=spark3d\n"))) << text.toStdString();
        EXPECT_FALSE(text.contains(QStringLiteral("/usr/bin"))) << text.toStdString();
        Write(In(QStringLiteral("a.desktop")), text.toUtf8());
        EXPECT_EQ(ProgramOfMenuEntry(In(QStringLiteral("a.desktop"))), program);
    }
    EXPECT_TRUE(MenuEntryFor(entry, QStringLiteral("/a b.AppImage")).contains(QStringLiteral("\nTryExec=/a b.AppImage\nExec=\"/a b.AppImage\" %f\n")));
}

TEST_F(AppImageTest, ReadsTheEntryOfAPackage) {
    Write(In(QStringLiteral("spark3d.desktop")), "[Desktop Entry]\nExec=/usr/bin/spark3d %f\n");
    EXPECT_EQ(ProgramOfMenuEntry(In(QStringLiteral("spark3d.desktop"))), QStringLiteral("/usr/bin/spark3d"));
    EXPECT_TRUE(ProgramOfMenuEntry(In(QStringLiteral("none.desktop"))).isEmpty());
}

TEST_F(AppImageTest, AddsTheEntryWithItsIconAndFileTypes) {
    Write(In(QStringLiteral("share/applications/spark3d.desktop")), "[Desktop Entry]\nExec=/usr/bin/spark3d %f\n");
    Write(In(QStringLiteral("share/icons/hicolor/scalable/apps/spark3d.svg")), "<svg/>");
    Write(In(QStringLiteral("share/mime/packages/spark3d.xml")), "<mime-info/>");
    ASSERT_TRUE(AddToMenu(QStringLiteral("spark3d"), QStringLiteral("/a.AppImage"), In(QStringLiteral("share")), In(QStringLiteral("home"))));
    EXPECT_EQ(ProgramOfMenuEntry(In(QStringLiteral("home/applications/spark3d.desktop"))), QStringLiteral("/a.AppImage"));
    EXPECT_EQ(Read(In(QStringLiteral("home/icons/hicolor/scalable/apps/spark3d.svg"))), "<svg/>");
    EXPECT_EQ(Read(In(QStringLiteral("home/mime/packages/spark3d.xml"))), "<mime-info/>");

    // The program was called SPARK3D before, and its entry from then goes away.
    Write(In(QStringLiteral("share/applications/spark-designer.desktop")), "[Desktop Entry]\nExec=/usr/bin/spark-designer %f\n");
    Write(In(QStringLiteral("share/icons/hicolor/scalable/apps/spark-designer.svg")), "<svg/>");
    Write(In(QStringLiteral("share/mime/packages/spark-designer.xml")), "<mime-info/>");
    ASSERT_TRUE(AddToMenu(QStringLiteral("spark-designer"), QStringLiteral("/new.AppImage"), In(QStringLiteral("share")), In(QStringLiteral("home"))));
    EXPECT_EQ(ProgramOfMenuEntry(In(QStringLiteral("home/applications/spark-designer.desktop"))), QStringLiteral("/new.AppImage"));
    for (const auto* old : {"home/applications/spark3d.desktop", "home/icons/hicolor/scalable/apps/spark3d.svg", "home/mime/packages/spark3d.xml"}) {
        EXPECT_FALSE(QFile::exists(In(QString::fromLatin1(old)))) << old;
    }

    // Spark Vault has no file types of its own.
    Write(In(QStringLiteral("share/applications/spark-vault.desktop")), "[Desktop Entry]\nExec=/usr/bin/spark-vault\n");
    Write(In(QStringLiteral("share/icons/hicolor/scalable/apps/spark-vault.svg")), "<svg/>");
    EXPECT_TRUE(AddToMenu(QStringLiteral("spark-vault"), QStringLiteral("/b.AppImage"), In(QStringLiteral("share")), In(QStringLiteral("home"))));
    EXPECT_FALSE(QFile::exists(In(QStringLiteral("home/mime/packages/spark-vault.xml"))));

    EXPECT_FALSE(AddToMenu(QStringLiteral("other"), QStringLiteral("/a.AppImage"), In(QStringLiteral("share")), In(QStringLiteral("home"))));
    Write(In(QStringLiteral("file")), "x"); // A folder can't be made there.
    EXPECT_FALSE(AddToMenu(QStringLiteral("spark3d"), QStringLiteral("/a.AppImage"), In(QStringLiteral("share")), In(QStringLiteral("file"))));
}

} // namespace
