#include "spark3d/electronics/kicad.hpp"
#include "spark3d/electronics/kicad_project.hpp"
#include "spark3d/electronics/kicad_windows.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

using namespace spark3d::electronics;
using Words = std::vector<std::string>;

/// A folder with programs in place of the one that comes with SPARK3D
class KicadProgramTest : public ::testing::Test {
protected:
    KicadProgramTest() {
        const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
        folder_ = fs::temp_directory_path() / (std::string("spark3d_kicad_") + test->name());
        fs::remove_all(folder_);
        fs::create_directories(folder_);
        if (const char* before = std::getenv("SPARK3D_TOOLCHAINS_DIR")) {
            before_ = before;
        }
        Use(folder_.string());
    }
    ~KicadProgramTest() override {
        Use(before_);
        std::error_code ec;
        fs::remove_all(folder_, ec);
    }

    static void Use(const std::string& toolchains) {
#ifdef _WIN32
        _putenv_s("SPARK3D_TOOLCHAINS_DIR", toolchains.c_str());
#else
        toolchains.empty() ? unsetenv("SPARK3D_TOOLCHAINS_DIR") : setenv("SPARK3D_TOOLCHAINS_DIR", toolchains.c_str(), 1);
#endif
    }

    static void Write(const fs::path& file, const std::string& text = {}) {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }

    static std::string Read(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    fs::path folder_;
    std::string before_;
};

#ifdef _WIN32
constexpr const char* kCli = "kicad-cli.exe";
constexpr const char* kKicad = "kicad.exe";
#else
constexpr const char* kCli = "kicad-cli";
constexpr const char* kKicad = "kicad";
#endif

TEST_F(KicadProgramTest, TheOneThatComesWithSpark3dIsFoundFirst) {
    Write(folder_ / "kicad" / "bin" / kCli);
    EXPECT_EQ(FindKicadCli(), folder_ / "kicad" / "bin" / kCli);
    fs::remove_all(folder_ / "kicad");
    Write(folder_ / "kicad" / "10.0.9" / "KiCad.AppImage");
    EXPECT_EQ(FindKicadCli(), folder_ / "kicad" / "10.0.9" / "KiCad.AppImage");
}

TEST(KicadWindowTest, InstalledProgramsLieBesideEachOther) {
    const auto cli = fs::path("tools") / kCli;
    const auto kicad = (fs::path("tools") / kKicad).generic_string();
    const auto generic = [](Words words) {
        words.front() = fs::path(words.front()).generic_string();
        return words;
    };
    EXPECT_EQ(generic(KicadWindowCommand(cli, KicadWindow::Project, "a.kicad_pro")), (Words{kicad, "a.kicad_pro"}));
    EXPECT_EQ(generic(KicadWindowCommand(cli, KicadWindow::GerberViewer)), (Words{kicad, "--frame=gerb"}));
    EXPECT_TRUE(KicadCheckCommand(cli).empty());
    EXPECT_TRUE(KicadWindowCommand({}, KicadWindow::Project).empty());
}

TEST(KicadWindowTest, AnAppImageIsToldWhichProgramToRun) {
    const fs::path image = "KiCad.AppImage";
    EXPECT_EQ(KicadWindowCommand(image, KicadWindow::Board, "a.kicad_pcb"), (Words{"KiCad.AppImage", "kicad", "--frame=pcb", "a.kicad_pcb"}));
    EXPECT_EQ(KicadWindowCommand(image, KicadWindow::ImageConverter), (Words{"KiCad.AppImage", "bitmap2component"}));
    EXPECT_EQ(KicadCheckCommand(image), (Words{"KiCad.AppImage", "kicad-cli", "version"}));
}

#ifndef _WIN32
TEST_F(KicadProgramTest, AnAppImageExportsBoardsToo) {
    const auto image = folder_ / "KiCad.AppImage";
    Write(image, "#!/bin/sh\nfor a in \"$@\"; do case \"$a\" in --output=*) out=\"${a#--output=}\";; esac; done\nprintf '%s\\n' \"$@\" > \"$out\"\n");
    fs::permissions(image, fs::perms::owner_all);
    const auto made = ExportKicadBoardToStep(image, folder_ / "a.kicad_pcb", {}, folder_ / "a.step");
    ASSERT_TRUE(made) << made.error;
    EXPECT_TRUE(Read(folder_ / "a.step").starts_with("kicad-cli\npcb\nexport\nstep\n")) << Read(folder_ / "a.step");
}

TEST_F(KicadProgramTest, AnAppImageThatCannotStartSaysWhatIsMissing) {
    const auto image = folder_ / "KiCad.AppImage";
    Write(image, "#!/bin/sh\nexit 127\n");
    fs::permissions(image, fs::perms::owner_all);
    const auto made = ExportKicadBoardToStep(image, folder_ / "a.kicad_pcb", {}, folder_ / "a.step");
    EXPECT_FALSE(made);
    EXPECT_NE(made.error.find("fuse3"), std::string::npos) << made.error;
}
#endif

TEST_F(KicadProgramTest, ANewProjectHasABoardOfItsSize) {
    const auto project = folder_ / "Lamp" / "Lamp.kicad_pro";
    const auto made = MakeKicadProject(project, {60.0, 40.5});
    ASSERT_TRUE(made) << made.error;
    const auto board = ReadKicadBoard(folder_ / "Lamp" / "Lamp.kicad_pcb");
    ASSERT_TRUE(board) << board.error;
    EXPECT_NEAR(board.value.device.size.u, 60.0, 1e-3);
    EXPECT_NEAR(board.value.device.size.v, 40.5, 1e-3);
    EXPECT_TRUE(board.value.device.components.empty());
    EXPECT_NE(Read(project).find("\"Lamp.kicad_pro\""), std::string::npos);
    EXPECT_TRUE(Read(folder_ / "Lamp" / "Lamp.kicad_sch").starts_with("(kicad_sch"));

    EXPECT_EQ(KicadProjectOf(folder_ / "Lamp" / "Lamp.kicad_pcb"), project);
    EXPECT_EQ(KicadProjectOf(project), project);
    EXPECT_TRUE(KicadProjectOf(folder_ / "Lamp" / "Other.kicad_pcb").empty());
}

TEST_F(KicadProgramTest, ANewProjectReplacesNothing) {
    Write(folder_ / "Lamp.kicad_pcb", "mine");
    const auto made = MakeKicadProject(folder_ / "Lamp.kicad_pro", {60.0, 40.0});
    EXPECT_FALSE(made);
    EXPECT_NE(made.error.find("Lamp.kicad_pcb is there already"), std::string::npos) << made.error;
    EXPECT_EQ(Read(folder_ / "Lamp.kicad_pcb"), "mine");
    EXPECT_FALSE(fs::exists(folder_ / "Lamp.kicad_sch"));
    EXPECT_FALSE(MakeKicadProject(folder_ / "Other.kicad_pro", {0.0, 40.0}));
    EXPECT_FALSE(MakeKicadProject(folder_ / "Other.txt", {60.0, 40.0}));
}

/// With the real KiCad, when this computer has one
TEST_F(KicadProgramTest, KicadReadsANewProject) {
    Use(before_);
    if (FindKicadCli().empty()) {
        GTEST_SKIP() << "KiCad is not installed";
    }
    ASSERT_TRUE(MakeKicadProject(folder_ / "Lamp.kicad_pro", {60.0, 40.0}));
    const auto made = ExportKicadBoardToStep({}, folder_ / "Lamp.kicad_pcb", {}, folder_ / "Lamp.step");
    EXPECT_TRUE(made) << made.error;
}

} // namespace
