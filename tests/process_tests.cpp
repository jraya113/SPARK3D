#include "spark3d/process/process_runner.hpp"
#include "spark3d/process/program_search.hpp"
#include "spark3d/process/temporary_folder.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using spark3d::process::BuildWindowsCommandLine;
using spark3d::process::kTimedOut;
using spark3d::process::PathToUtf8;
using spark3d::process::QuoteWindowsArgument;
using spark3d::process::RunProcess;

// "Zubehör 部品" in UTF-8, spelled out so that the source encoding does not matter.
const std::string kUtf8Name = "Zubeh\xC3\xB6r \xE9\x83\xA8\xE5\x93\x81";
const std::filesystem::path kUnicodeName(u"Zubeh\u00F6r \u90E8\u54C1");

TEST(ProcessTest, PathsBecomeUtf8) {
    EXPECT_EQ(PathToUtf8(kUnicodeName), kUtf8Name);
    EXPECT_EQ(PathToUtf8({}), "");
}

TEST(ProcessTest, WindowsArgumentsAreQuotedSoTheyReadBackUnchanged) {
    EXPECT_EQ(QuoteWindowsArgument("plain"), "plain");
    EXPECT_EQ(QuoteWindowsArgument(R"(C:\dir\file)"), R"(C:\dir\file)");
    EXPECT_EQ(QuoteWindowsArgument(""), R"("")");
    EXPECT_EQ(QuoteWindowsArgument("two words"), R"("two words")");
    EXPECT_EQ(QuoteWindowsArgument(R"(C:\my dir\)"), R"("C:\my dir\\")");
    EXPECT_EQ(QuoteWindowsArgument(R"(say "hi")"), R"("say \"hi\"")");
    EXPECT_EQ(QuoteWindowsArgument(R"(a\"b)"), R"("a\\\"b")");
    EXPECT_EQ(QuoteWindowsArgument(kUtf8Name), "\"" + kUtf8Name + "\"");
    EXPECT_EQ(BuildWindowsCommandLine({"ccx", "-i", "my job"}), R"(ccx -i "my job")");
}

TEST(ProcessTest, RunsProgramsWithNonEnglishArgumentsAndReportsExitCodes) {
    const auto dir = std::filesystem::temp_directory_path() / "spark3d_process_tests";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto source = dir / kUnicodeName;
    const auto copy = dir / (kUnicodeName.native() + std::filesystem::path("2").native());
    std::ofstream(source) << "data";

#ifdef _WIN32
    const std::vector<std::string> copyCommand{"cmd.exe", "/c", "copy", PathToUtf8(source), PathToUtf8(copy)};
    const std::vector<std::string> exitCommand{"cmd.exe", "/c", "exit", "3"};
#else
    const std::vector<std::string> copyCommand{"cp", PathToUtf8(source), PathToUtf8(copy)};
    const std::vector<std::string> exitCommand{"sh", "-c", "exit 3"};
#endif
    EXPECT_EQ(RunProcess(copyCommand), 0);
    EXPECT_TRUE(std::filesystem::exists(copy));
    EXPECT_EQ(RunProcess(exitCommand), 3);
    EXPECT_NE(RunProcess({"spark3d-no-such-program"}), 0);
    EXPECT_EQ(RunProcess({}), -1);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST(ProcessTest, StopsAProgramAtTheTimeLimit) {
#ifdef _WIN32
    const std::vector<std::string> slow{"ping.exe", "-n", "60", "127.0.0.1"};
    const std::vector<std::string> quick{"cmd.exe", "/c", "exit", "3"};
#else
    const std::vector<std::string> slow{"sleep", "60"};
    const std::vector<std::string> quick{"sh", "-c", "exit 3"};
#endif
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(RunProcess(slow, {std::chrono::milliseconds(300), {}}), kTimedOut);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(30));
    EXPECT_EQ(RunProcess(quick, {std::chrono::seconds(30), {}}), 3);
}

TEST(ProcessTest, RunsInTheGivenFolder) {
    const auto dir = std::filesystem::temp_directory_path() / kUnicodeName;
    std::filesystem::create_directories(dir);
#ifdef _WIN32
    const std::vector<std::string> command{"cmd.exe", "/c", "mkdir", "made"};
#else
    const std::vector<std::string> command{"mkdir", "made"};
#endif
    EXPECT_EQ(RunProcess(command, {{}, dir}), 0);
    EXPECT_TRUE(std::filesystem::is_directory(dir / "made"));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST(ProcessTest, GivesAProgramVariablesOnTopOfItsOwn) {
#ifdef _WIN32
    _putenv_s("SPARK3D_TEST_OLD", "1");
    const std::vector<std::string> command{"cmd.exe", "/c", "if %SPARK3D_TEST_OLD%%SPARK3D_TEST_NEW%==2two (exit 5) else (exit 6)"};
#else
    setenv("SPARK3D_TEST_OLD", "1", 1);
    const std::vector<std::string> command{"sh", "-c", "[ \"$SPARK3D_TEST_OLD$SPARK3D_TEST_NEW\" = 2two ] && [ -n \"$PATH\" ] && exit 5"};
#endif
    EXPECT_EQ(RunProcess(command, {{}, {}, {{"SPARK3D_TEST_OLD", "2"}, {"SPARK3D_TEST_NEW", "two"}}}), 5);
    EXPECT_NE(RunProcess(command), 5);
}

TEST(ProcessTest, DoesNotStartAProgramFromTheCurrentFolder) {
    const spark3d::process::TemporaryFolder folder("spark3d_test_");
    const auto before = std::filesystem::current_path();
#ifdef _WIN32
    const char* const file = "spark3d-planted.exe";
    std::filesystem::copy_file(spark3d::process::FindOnPath(L"cmd.exe"), folder.Path() / file);
    const std::vector<std::string> command{"spark3d-planted", "/c", "exit 0"};
    EXPECT_TRUE(spark3d::process::FindOnPath(L"spark3d-planted.exe").empty());
#else
    const char* const file = "spark3d-planted";
    std::filesystem::create_symlink("/bin/true", folder.Path() / file);
    const std::vector<std::string> command{file};
    EXPECT_TRUE(spark3d::process::FindOnPath(file).empty());
#endif
    std::filesystem::current_path(folder.Path());
    const int code = RunProcess(command);
    std::filesystem::current_path(before);
    EXPECT_NE(code, 0);
}

TEST(TemporaryFolderTest, IsNewAndDisappearsWithItsFiles) {
    std::filesystem::path path;
    {
        const spark3d::process::TemporaryFolder folder("spark3d_test_");
        const spark3d::process::TemporaryFolder other("spark3d_test_");
        path = folder.Path();
        ASSERT_TRUE(std::filesystem::is_directory(path));
        EXPECT_NE(path, other.Path());
        std::ofstream(path / "file.txt") << "text";
    }
    EXPECT_FALSE(std::filesystem::exists(path));
}

} // namespace
