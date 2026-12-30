// Add-ons with a library of their own: their addon.json, their files, and loading them.
#include "spark3d/package/package.hpp"
#include "spark3d/services/plugins/addon_library.hpp"
#include "spark3d/services/plugins/plugin_folder.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::services::plugins;

const std::string kAddon = R"({"api": 2, "id": "shop", "name": "Shop", "version": "1", "qt": "6.8",
  "library": {"windows": "win/shop.dll", "linux": "linux/shop.so"}, "commands": [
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

/// SPARK3D as the add-on sees it, which writes down what the add-on calls.
struct Listener {
    std::vector<std::string> calls;
    bool refuses = false;
    Spark3dHost host{sizeof(Spark3dHost), SPARK3D_ADDON_API, this,
                     [](void* self, const char* function, const char* arguments, Spark3dTake take, void* to) {
                         auto& me = *static_cast<Listener*>(self);
                         me.calls.push_back(std::string(function) + arguments);
                         const std::string answer = me.refuses ? "No" : "{}";
                         take(to, answer.data(), answer.size());
                         return me.refuses ? 0 : 1;
                     },
                     [](void*, const char*, const char*, void*) { return 0; }, nullptr};
};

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
        {"addon.json", kAddon}, {"win/shop.dll", "MZ"}, {"linux/shop.so", "ELF"}, {"data/sizes.csv", "1;2"}};
    fs::path root;
};

} // namespace

TEST(AddonTest, ReadsWhatAnAddonWithALibraryHas) {
    const auto read = Read(kAddon);
    ASSERT_TRUE(read) << read.error;
    const auto& addon = read.value;
    EXPECT_TRUE(addon.HasLibrary());
    EXPECT_EQ(addon.windowsLibrary, "win/shop.dll");
    EXPECT_EQ(addon.linuxLibrary, "linux/shop.so");
    EXPECT_EQ(addon.qt, "6.8");
    ASSERT_EQ(addon.commands.size(), 2u);
    EXPECT_EQ(addon.commands[0].group, "Reports");
    EXPECT_EQ(addon.commands[0].place, Place::Anywhere);
    EXPECT_EQ(addon.commands[1].place, Place::Part);
    EXPECT_TRUE(addon.commands[1].script.empty());
}

TEST(AddonTest, RefusesWhatIsWrong) {
    const std::map<std::string, std::pair<std::string, std::string>> wrong{
        {"needs \"api\" 2", {R"("api": 2)", R"("api": 1)"}},
        {"ending .dll", {"win/shop.dll", "win/shop.exe"}},
        {"in the folder of the add-on", {"win/shop.dll", "../shop.dll"}},
        {"ending .so", {"linux/shop.so", "/usr/lib/shop.so.1"}},
        {"name a file", {R"("windows": "win/shop.dll", "linux": "linux/shop.so")", ""}},
        {"an object", {R"({"windows": "win/shop.dll", "linux": "linux/shop.so"})", R"("shop.dll")"}},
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

    fs::remove(root / "source" / "linux" / "shop.so");
    EXPECT_NE(OpenPlugin(root / "source").error.find("linux/shop.so is missing"), std::string::npos);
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

TEST(AddonLibraryTest, StartsRunsAndStops) {
    Listener listener;
    {
        const auto loaded = AddonLibrary::Load(fs::path(SPARK3D_EXAMPLE_ADDON), listener.host);
        ASSERT_TRUE(loaded) << loaded.error;
        auto& addon = *loaded.value;
        EXPECT_EQ(addon.Run("boxes", "{}"), "");
        EXPECT_EQ(addon.Run("echo", R"({"size":5})"), R"({"size":5})");
        EXPECT_EQ(addon.Run("half", "{}"), "Stopped <b>half way</b>");
        EXPECT_NE(addon.Run("other", "{}").find("unknown reason"), std::string::npos);
        addon.Changed("selection");
    }
    ASSERT_EQ(listener.calls.size(), 6u);
    EXPECT_EQ(listener.calls.front(), R"(ui.status{"text": "Example started"})");
    EXPECT_TRUE(listener.calls[1].starts_with("model.add_feature{"));
    EXPECT_EQ(listener.calls[4], R"(ui.status{"text": "Example changed selection"})");
    EXPECT_EQ(listener.calls.back(), R"(ui.status{"text": "Example stopped"})");
}

TEST(AddonLibraryTest, SaysWhyItCannotStart) {
    Listener listener;
    listener.refuses = true;
    EXPECT_EQ(AddonLibrary::Load(fs::path(SPARK3D_EXAMPLE_ADDON), listener.host).error, "No");
    EXPECT_NE(AddonLibrary::Load(fs::path("/nowhere/shop.so"), listener.host).error.find("cannot be loaded"), std::string::npos);
}
