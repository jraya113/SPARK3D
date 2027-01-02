// How SPARK3D came onto a computer with Linux, and what installs a newer version there.
#include "spark3d/services/updates/this_copy.hpp"

#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

namespace {

using namespace spark3d::services::updates;

class LinuxCopyTest : public ::testing::Test {
protected:
    [[nodiscard]] QString In(const char* name) const { return folder.path() + QString::fromLatin1(name); }
    void Make(const char* name) const {
        QDir().mkpath(QFileInfo(In(name)).path());
        QFile file(In(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    }
    [[nodiscard]] Kind Installed() const { return LinuxKindOf(In("/opt/spark-designer/bin"), {folder.path(), {}, {}}); }

    QTemporaryDir folder;
};

TEST_F(LinuxCopyTest, TheListOfTheSystemSaysWhichPackageItIs) {
#ifdef Q_OS_WIN
    GTEST_SKIP() << "needs the links of Linux";
#endif
    EXPECT_EQ(Installed(), Kind::LinuxFolder) << "unpacked by hand";
    QDir().mkpath(In("/var/lib/rpm"));
    EXPECT_EQ(Installed(), Kind::LinuxFolder) << "a system with rpm, still unpacked by hand";
    QDir().mkpath(In("/usr/bin"));
    ASSERT_TRUE(QFile::link(In("/opt/spark-designer/bin/SparkDesigner"), In("/usr/bin/spark-designer")));
    EXPECT_EQ(Installed(), Kind::RpmPackage);
    QDir().mkpath(In("/var/lib/pacman/local/spark-designer-0.9.0-1"));
    EXPECT_EQ(Installed(), Kind::ArchPackage);
    Make("/var/lib/dpkg/info/spark-designer.list");
    EXPECT_EQ(Installed(), Kind::DebPackage);
    EXPECT_EQ(LinuxKindOf(In("/srv/Spark Designer/bin"), {folder.path(), {}, {}}), Kind::LinuxFolder);
}

TEST_F(LinuxCopyTest, AnAppImageCountsOnlyForTheProgramInside) {
    Make("/Spark Designer.AppImage");
    const LinuxTraces traces{folder.path(), In("/Spark Designer.AppImage"), In("/mount")};
    EXPECT_EQ(LinuxKindOf(In("/mount/bin"), traces), Kind::AppImage);
    // Started by Spark Vault, which runs from an AppImage itself
    EXPECT_EQ(LinuxKindOf(In("/mounted/bin"), traces), Kind::LinuxFolder);
}

TEST(LinuxPackageTest, EachKindHasItsFileAndItsCommand) {
    EXPECT_EQ(PackageName(Kind::DebPackage, "v0.9.0"), "Spark-Designer-v0.9.0-linux-x64.deb");
    EXPECT_EQ(PackageName(Kind::RpmPackage, "v0.9.0"), "Spark-Designer-v0.9.0-linux-x64.rpm");
    EXPECT_EQ(PackageName(Kind::ArchPackage, "v0.9.0"), "Spark-Designer-v0.9.0-linux-x64.pkg.tar.zst");
    EXPECT_EQ(PackageName(Kind::AppImage, "v0.9.0"), "Spark-Designer-v0.9.0-linux-x64.AppImage");
    const QString file = QStringLiteral("/a folder/x");
    for (const Kind kind : {Kind::DebPackage, Kind::RpmPackage, Kind::ArchPackage}) {
        EXPECT_TRUE(IsSystemPackage(kind));
        const auto commands = InstallCommands(kind, file);
        ASSERT_FALSE(commands.isEmpty());
        for (const auto& command : commands) {
            EXPECT_GE(command.size(), 3);
            EXPECT_EQ(command.last(), file);
        }
    }
    for (const Kind kind : {Kind::AppImage, Kind::LinuxFolder, Kind::WindowsSetup}) {
        EXPECT_FALSE(IsSystemPackage(kind));
        EXPECT_TRUE(InstallCommands(kind, file).isEmpty());
    }
}

} // namespace
