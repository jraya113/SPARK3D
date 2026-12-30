// Add-ons with a program of their own: their addon.json, their files, and the JSON of the add-on kit.
#include "spark3d/addon/json.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/services/plugins/plugin_folder.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::services::plugins;

const std::string kAddon = R"({"api": 2, "id": "shop", "name": "Shop", "version": "1",
  "program": {"windows": "win/shop.exe", "linux": "linux/shop"}, "commands": [
  {"id": "list", "title": "List", "group": "Reports", "where": "anywhere"}, {"id": "do", "title": "Do It"}]})";

std::string With(const std::string& from, const std::string& to) {
    std::string text = kAddon;
    const auto at = text.find(from);
    EXPECT_NE(at, std::string::npos) << from;
    return text.replace(at, from.size(), to);
}

spark3d::kernel::Result<Plugin> Read(const std::string& manifest) {
    return ReadPlugin([&](const std::string& name, std::size_t) { return name == "addon.json" ? std::optional(manifest) : std::nullopt; });
}

class AddonFolderTest : public ::testing::Test {
protected:
    void SetUp() override {
        root = fs::temp_directory_path() / ("spark3d-addons-" + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
        fs::remove_all(root);
        for (const auto& [name, content] : files) {
            Write(root / "source" / name, content);
        }
    }
    void TearDown() override { fs::remove_all(root); }
    static void Write(const fs::path& file, const std::string& content) {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << content;
    }
    static std::string Content(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

    const std::map<std::string, std::string> files{
        {"addon.json", kAddon}, {"win/shop.exe", "MZ"}, {"linux/shop", "ELF"}, {"data/sizes.csv", "1;2"}};
    fs::path root;
};

} // namespace

TEST(AddonTest, ReadsWhatAnAddonWithAProgramHas) {
    const auto read = Read(kAddon);
    ASSERT_TRUE(read) << read.error;
    const auto& addon = read.value;
    EXPECT_TRUE(addon.HasProgram());
    EXPECT_EQ(addon.windowsProgram, "win/shop.exe");
    EXPECT_EQ(addon.linuxProgram, "linux/shop");
    EXPECT_TRUE(addon.runsWith.empty());
    ASSERT_EQ(addon.commands.size(), 2u);
    EXPECT_EQ(addon.commands[0].group, "Reports");
    EXPECT_EQ(addon.commands[0].place, Place::Anywhere);
    EXPECT_EQ(addon.commands[1].place, Place::Part);
    EXPECT_TRUE(addon.commands[1].script.empty());
}

TEST(AddonTest, RefusesWhatIsWrong) {
    const std::map<std::string, std::pair<std::string, std::string>> wrong{
        {"needs \"api\" 2", {R"("api": 2)", R"("api": 1)"}},
        {"ending .exe", {"win/shop.exe", "win/shop.bat"}},
        {"in the folder of the add-on", {"win/shop.exe", "../shop.exe"}},
        {"\"linux\" has to be a file", {"linux/shop", "/usr/bin/shop"}},
        {"name of a program", {"\"program\"", "\"runs_with\": \"../python\", \"program\""}},
        {"name a file", {R"("windows": "win/shop.exe", "linux": "linux/shop")", ""}},
        {"an object", {R"({"windows": "win/shop.exe", "linux": "linux/shop"})", "5"}},
        {"either", {R"("title": "List")", R"("title": "List", "script": "a.js")"}},
        {"\"where\" takes", {"anywhere", "drawing"}},
    };
    for (const auto& [reason, change] : wrong) {
        const auto read = Read(With(change.first, change.second));
        EXPECT_FALSE(read) << reason;
        EXPECT_NE(read.error.find(reason), std::string::npos) << reason << " is not in: " << read.error;
    }
}

TEST(AddonTest, NamesOfFilesStayInsideTheFolder) {
    for (const char* good : {"a.dll", "a/b c/d.txt", ".hidden", "common/CONTENT.txt", "\xc3\xa9.txt"}) {
        EXPECT_TRUE(IsInnerFile(good)) << good;
    }
    for (const char* bad : {"", "/a", "a/", "a//b", "..", "../a", "a/../b", "./a", "a\\b", "C:a", "a.", "a /b", "nul", "x/COM1.txt", "a\nb", "a?"}) {
        EXPECT_FALSE(IsInnerFile(bad)) << bad;
    }
}

TEST_F(AddonFolderTest, AllFilesAreCopied) {
    Write(root / "source" / ".git" / "config", "secret");
    const auto opened = OpenPlugin(root / "source");
    ASSERT_TRUE(opened) << opened.error;
    EXPECT_EQ(opened.value.files.size(), files.size());
    const PluginFolder folder(root / "kept");
    ASSERT_TRUE(folder.Add(opened.value));
    for (const auto& [name, content] : files) {
        EXPECT_EQ(Content(root / "kept" / "shop" / name), content) << name;
    }
    EXPECT_FALSE(fs::exists(root / "kept" / "shop" / ".git"));

    auto newer = opened.value;
    newer.files.pop_back();
    const auto gone = root / "kept" / "shop" / opened.value.files.back().name;
    ASSERT_TRUE(folder.Add(newer));
    EXPECT_FALSE(fs::exists(gone)) << "nothing of the older version stays";
    ASSERT_EQ(folder.All().size(), 1u);
    EXPECT_TRUE(folder.Remove("shop"));
    EXPECT_TRUE(fs::is_empty(root / "kept"));
}

TEST_F(AddonFolderTest, OnlyTheProgramForThisSystemIsNeeded) {
    const std::string own = OpenPlugin(root / "source").value.Program();
    ASSERT_FALSE(own.empty());
    fs::remove(root / "source" / (own == "linux/shop" ? "win/shop.exe" : "linux/shop"));
    const auto built = OpenPlugin(root / "source");
    EXPECT_TRUE(built) << built.error;
    fs::remove(root / "source" / own);
    EXPECT_NE(OpenPlugin(root / "source").error.find(own + " is missing"), std::string::npos);
}

TEST_F(AddonFolderTest, ZipFilesCanHaveFolders) {
    std::vector<spark3d::package::Entry> entries;
    for (const auto& [name, content] : files) {
        entries.push_back({name, content});
    }
    Write(root / "a.zip", spark3d::package::Write(entries).value());
    const auto opened = OpenPlugin(root / "a.zip");
    ASSERT_TRUE(opened) << opened.error;
    EXPECT_EQ(opened.value.files.size(), files.size());

    entries.push_back({"data/con", "x"});
    Write(root / "b.zip", spark3d::package::Write(entries).value());
    EXPECT_FALSE(OpenPlugin(root / "b.zip"));
}

TEST(AddonTest, OneFileCanServeAllSystems) {
    const auto read = Read(With(R"({"windows": "win/shop.exe", "linux": "linux/shop"})", R"("shop.py", "runs_with": "python")"));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.windowsProgram, "shop.py");
    EXPECT_EQ(read.value.linuxProgram, "shop.py");
    EXPECT_EQ(read.value.runsWith, "python");
}

#ifndef _WIN32
TEST_F(AddonFolderTest, TheProgramCanBeStarted) {
    const auto opened = OpenPlugin(root / "source");
    ASSERT_TRUE(opened) << opened.error;
    const PluginFolder folder(root / "kept");
    ASSERT_TRUE(folder.Add(opened.value));
    const auto mayRun = [](const fs::path& file) { return (fs::status(file).permissions() & fs::perms::owner_exec) != fs::perms::none; };
    EXPECT_TRUE(mayRun(folder.ProgramOf(opened.value)));
    EXPECT_FALSE(mayRun(root / "kept" / "shop" / "data" / "sizes.csv"));
}
#endif

TEST(AddonKitJsonTest, WritesWhatItReads) {
    using spark3d::addon::Json;
    for (const char* text : {R"({"a":[1,-2.5,1e+30,true,false,null],"b":{"c":"x"}})", "[]", "{}", R"("a\"b\\c")", "\"\xc3\xa9\"", "0.1"}) {
        EXPECT_EQ(Json::Parse(text).Write(), text);
    }
    EXPECT_EQ(Json::Parse(R"( { "a" : [ 1 , 2 ] } )").Write(), R"({"a":[1,2]})");
    EXPECT_EQ(Json::Parse(R"("\u00e9\n\ud83d\ude00")").Text(), "\xc3\xa9\n\xf0\x9f\x98\x80");
    EXPECT_EQ(Json("a\nb").Write(), R"("a\u000ab")") << "a message has to stay in one line";
    const Json body{{"size", Json::List{1, 2}}, {"name", "x"}};
    EXPECT_EQ(body["size"][1].Number(), 2.0);
    EXPECT_TRUE(body["none"]["deeper"][7].IsNull());
    EXPECT_EQ(body["name"].Number(), 0.0);
    EXPECT_EQ(body.Write(), R"({"name":"x","size":[1,2]})");
}

TEST(AddonKitJsonTest, RefusesWhatIsNoJson) {
    using spark3d::addon::Json;
    for (const std::string& text : std::vector<std::string>{"", "{", "[1,]", "{\"a\"}", "[1 2]", "\"a", "\"\\x\"", "\"\\u12\"", "nul", "1 2", "1e999", std::string(100000, '[')}) {
        EXPECT_THROW(static_cast<void>(Json::Parse(text)), std::runtime_error) << text.substr(0, 20);
    }
}
