// Reading, checking and keeping plugins, which can come from strangers.
#include "spark3d/package/package.hpp"
#include "spark3d/services/plugins/plugin.hpp"
#include "spark3d/services/plugins/plugin_answers.hpp"
#include "spark3d/services/plugins/plugin_folder.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::services::plugins;

const std::string kIcon = "\x89PNG\r\n\x1a\n and so on";
const std::string kGood = R"({"api": 1, "id": "shop-tools", "name": "Shop Tools", "version": "1.2", "author": "Shop", "commands": [
  {"id": "plate", "title": "Plate", "tip": "A plate", "script": "plate.js", "icon": "plate.png", "fields": [
    {"name": "width", "label": "Width", "kind": "length", "value": 60, "min": 10, "max": 500},
    {"name": "turn", "label": "Turn", "kind": "angle"},
    {"name": "count", "label": "Holes", "kind": "count", "value": 4, "min": 0, "max": 20},
    {"name": "round", "label": "Round corners", "kind": "yes_no", "value": true},
    {"name": "size", "label": "Screw", "kind": "choice", "choices": ["M4", "M5"], "value": "M5"},
    {"name": "note", "label": "Name", "kind": "text", "value": "Plate"},
    {"name": "on", "label": "Faces", "kind": "pick", "of": ["face", "edge"], "many": true}]}]})";

std::map<std::string, std::string> Files(const std::string& manifest) {
    return {{"addon.json", manifest}, {"plate.js", "model.box(1, 1, 1);"}, {"plate.png", kIcon}};
}

spark3d::kernel::Result<Plugin> Read(const std::map<std::string, std::string>& files) {
    return ReadPlugin([&](const std::string& name, std::size_t most) -> std::optional<std::string> {
        const auto found = files.find(name);
        return found == files.end() || found->second.size() > most ? std::nullopt : std::optional(found->second);
    });
}

/// kGood with `from` replaced by `to`.
std::string With(const std::string& from, const std::string& to) {
    std::string text = kGood;
    const auto at = text.find(from);
    EXPECT_NE(at, std::string::npos) << from;
    return text.replace(at, from.size(), to);
}

class PluginFolderTest : public ::testing::Test {
protected:
    void SetUp() override {
        root = fs::temp_directory_path() / ("spark3d-plugins-" + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
        fs::remove_all(root);
        fs::create_directories(root / "source");
        for (const auto& [name, content] : Files(kGood)) {
            Write(root / "source" / name, content);
        }
    }
    void TearDown() override { fs::remove_all(root); }
    static void Write(const fs::path& file, const std::string& content) { std::ofstream(file, std::ios::binary) << content; }

    fs::path root;
};

} // namespace

TEST(PluginTest, ReadsEveryKindOfField) {
    const auto read = Read(Files(kGood));
    ASSERT_TRUE(read) << read.error;
    const auto& plugin = read.value;
    EXPECT_EQ(plugin.id, "shop-tools");
    EXPECT_EQ(plugin.name, "Shop Tools");
    ASSERT_EQ(plugin.commands.size(), 1u);
    const auto& command = plugin.commands[0];
    EXPECT_EQ(command.script, "model.box(1, 1, 1);");
    EXPECT_EQ(command.icon, kIcon);
    ASSERT_EQ(command.fields.size(), 7u);
    EXPECT_EQ(command.fields[0].kind, FieldKind::Length);
    EXPECT_DOUBLE_EQ(command.fields[0].value, 60.0);
    EXPECT_DOUBLE_EQ(command.fields[0].max, 500.0);
    EXPECT_DOUBLE_EQ(command.fields[1].value, 0.0);
    EXPECT_DOUBLE_EQ(command.fields[3].value, 1.0);
    EXPECT_DOUBLE_EQ(command.fields[4].value, 1.0);
    EXPECT_EQ(command.fields[5].text, "Plate");
    EXPECT_TRUE(command.fields[6].picksFaces && command.fields[6].picksEdges && command.fields[6].many);
    EXPECT_FALSE(command.fields[6].picksBodies);
}

TEST(PluginTest, RefusesWhatIsWrong) {
    const std::map<std::string, std::pair<std::string, std::string>> wrong{
        {"newer version", {R"("api": 1)", R"("api": 3)"}},
        {"has to be 1", {R"("api": 1)", R"("api": "1")"}},
        {"small letters", {R"("id": "shop-tools")", R"("id": "../shop")"}},
        {"no \"version\"", {R"("version": "1.2", )", ""}},
        {"one line", {R"("name": "Shop Tools")", R"("name": "Shop\nTools")"}},
        {"at most 80", {R"("name": "Shop Tools")", R"("name": ")" + std::string(81, 'x') + '"'}},
        {"has to be a text", {R"("tip": "A plate")", R"("tip": 5)"}},
        {"beside addon.json", {R"("script": "plate.js")", R"("script": "../plate.js")"}},
        {"ending .js", {R"("script": "plate.js")", R"("script": "plate.exe")"}},
        {"is missing", {R"("script": "plate.js")", R"("script": "other.js")"}},
        {"between", {R"("value": 60)", R"("value": 6)"}},
        {"up to 1000000", {R"("max": 500)", R"("max": 1e300)"}},
        {"whole", {R"("value": 4)", R"("value": 4.5)"}},
        {"one of the choices", {R"("value": "M5")", R"("value": "M6")"}},
        {"1 to 100", {R"(["M4", "M5"])", "[]"}},
        {"\"of\" takes", {R"(["face", "edge"])", R"(["file"])"}},
        {"no kind", {R"("kind": "angle")", R"("kind": "file")"}},
        {"two fields", {R"("name": "turn")", R"("name": "width")"}},
        {"starts with a letter", {R"("name": "turn")", R"("name": "__proto__")"}},
        {"true or false", {R"("many": true)", R"("many": 1)"}},
    };
    for (const auto& [reason, change] : wrong) {
        const auto read = Read(Files(With(change.first, change.second)));
        EXPECT_FALSE(read) << reason;
        EXPECT_NE(read.error.find(reason), std::string::npos) << reason << " is not in: " << read.error;
    }
    for (const std::string& manifest : {std::string(), std::string("[]"), std::string("null"), std::string("{\"api\": 1"), std::string(100000, '['),
                                        With("Shop Tools", "\xff\xfe"), std::string(300 * 1024, ' ') + kGood}) {
        EXPECT_FALSE(Read(Files(manifest))) << manifest.substr(0, 40);
    }
    auto files = Files(kGood);
    files["plate.png"] = "MZ";
    EXPECT_NE(Read(files).error.find("not a PNG"), std::string::npos);
}

TEST(PluginTest, OnlyPartsOfTheProgramHaveBuilders) {
    const std::string manifest = R"({"api": 1, "id": "boxes", "name": "Boxes", "version": "1", "commands": [
      {"id": "box", "title": "Box", "builder": "cabinet.box", "icon_name": "trade-cabinet", "where": "anywhere"}]})";
    const auto source = [&](const std::string& name, std::size_t) { return name == "addon.json" ? std::optional(manifest) : std::nullopt; };
    const auto foreign = ReadPlugin(source);
    ASSERT_FALSE(foreign);
    EXPECT_NE(foreign.error.find("come with Spark Designer"), std::string::npos) << foreign.error;
    const auto own = ReadPlugin(source, true);
    ASSERT_TRUE(own) << own.error;
    EXPECT_TRUE(own.value.isBuiltIn);
    EXPECT_EQ(own.value.commands[0].builder, "cabinet.box");
    EXPECT_EQ(own.value.commands[0].iconName, "trade-cabinet");
    EXPECT_EQ(own.value.commands[0].place, Place::Anywhere);
    EXPECT_TRUE(own.value.commands[0].script.empty());
}

TEST(PluginTest, ANewOneIsReadyToUse) {
    const auto made = NewPlugin("My Clever Add-On 2!");
    ASSERT_TRUE(made) << made.error;
    EXPECT_EQ(made.value.id, "my-clever-add-on-2");
    EXPECT_EQ(made.value.name, "My Clever Add-On 2!");
    ASSERT_EQ(made.value.commands.size(), 1u);
    EXPECT_EQ(made.value.commands[0].fields.size(), 4u);
    EXPECT_FALSE(made.value.commands[0].script.empty());
    EXPECT_EQ(NewPlugin("\xC3\x84\xC3\x96").value.id, "my-add-on") << "no letter that an ID can have";
    EXPECT_FALSE(NewPlugin(""));
    EXPECT_FALSE(NewPlugin(std::string(81, 'x')));
}

// A damaged file must end in an error or in a plugin, never in a crash.
TEST(PluginTest, AnswersOfProgramsAreCheckedAndCompleted) {
    const auto plugin = Read(Files(kGood));
    ASSERT_TRUE(plugin) << plugin.error;
    const auto& command = plugin.value.commands.front();
    const auto whole = CompleteAnswers(command, R"({"width": 80, "on": [{"face": "body_1/face/1"}]})");
    ASSERT_TRUE(whole) << whole.error;
    for (const char* part : {R"("width":80)", R"("count":4)", R"("round":true)", R"("size":"M5")", R"("note":"Plate")", R"("on":[{"face":"body_1/face/1"}])"}) {
        EXPECT_NE(whole.value.find(part), std::string::npos) << part << " in " << whole.value;
    }
    const std::string on = R"(, "on": [{"edge": "e"}]})";
    for (const std::string& wrong : {std::string("[]"), std::string("{"), std::string("{}"), R"({"width": 5)" + on, R"({"width": "wide")" + on, R"({"count": 1.5)" + on,
                                    R"({"round": 1)" + on, R"({"size": "M6")" + on, R"({"other": 1)" + on, std::string(R"({"on": []})"),
                                    std::string(R"({"on": [{"body": "b"}]})"), std::string(R"({"on": {"face": "f"}})"), std::string(R"({"on": ["f"]})")}) {
        EXPECT_FALSE(CompleteAnswers(command, wrong)) << wrong;
    }
    const auto fields = DescribeFields(command);
    EXPECT_NE(fields.find(R"("choices":["M4","M5"])"), std::string::npos) << fields;
    EXPECT_NE(fields.find(R"("of":["face","edge"])"), std::string::npos) << fields;
}

TEST(PluginTest, SurvivesDamage) {
    for (std::size_t i = 0; i < kGood.size(); ++i) {
        static_cast<void>(Read(Files(kGood.substr(0, i))));
        for (const char c : {'\0', '"', '{', ']', '9', '\xff'}) {
            auto damaged = kGood;
            damaged[i] = c;
            static_cast<void>(Read(Files(damaged)));
        }
    }
}

TEST_F(PluginFolderTest, AddsReplacesAndRemoves) {
    const auto opened = OpenPlugin(root / "source");
    ASSERT_TRUE(opened) << opened.error;
    const PluginFolder folder(root / "kept");
    EXPECT_TRUE(folder.All().empty());
    Write(root / "source" / "other.exe", "not named in addon.json");
    ASSERT_TRUE(folder.Add(opened.value));
    EXPECT_FALSE(fs::exists(root / "kept" / "shop-tools" / "other.exe"));
    auto newer = opened.value;
    newer.commands[0].script = "print(2);";
    ASSERT_TRUE(folder.Add(newer));
    fs::create_directories(root / "kept" / "damaged");
    fs::create_directories(root / "kept" / "Not An ID");
    fs::copy(root / "kept" / "shop-tools", root / "kept" / "renamed");

    const auto all = folder.All();
    ASSERT_EQ(all.size(), 3u);
    EXPECT_EQ(all[0].id, "damaged");
    EXPECT_FALSE(all[0].plugin);
    EXPECT_FALSE(all[1].plugin) << "another add-on must not take its place";
    ASSERT_TRUE(all[2].plugin) << all[2].plugin.error;
    EXPECT_EQ(all[2].plugin.value.commands[0].script, "print(2);");

    EXPECT_TRUE(folder.Remove("shop-tools"));
    EXPECT_TRUE(folder.Remove("damaged"));
    EXPECT_FALSE(folder.Remove("shop-tools"));
    EXPECT_FALSE(folder.Remove(".."));
    EXPECT_FALSE(folder.Remove(""));
    EXPECT_TRUE(fs::exists(root / "source" / "addon.json"));
}

TEST_F(PluginFolderTest, OpensZipFiles) {
    std::vector<spark3d::package::Entry> entries;
    for (const auto& [name, content] : Files(kGood)) {
        entries.push_back({name, content});
    }
    Write(root / "a.zip", spark3d::package::Write(entries).value());
    const auto opened = OpenPlugin(root / "a.zip");
    ASSERT_TRUE(opened) << opened.error;
    EXPECT_EQ(opened.value.commands[0].icon, kIcon);

    for (auto& entry : entries) {
        entry.name = "folder/" + entry.name;
    }
    Write(root / "b.zip", spark3d::package::Write(entries).value());
    EXPECT_NE(OpenPlugin(root / "b.zip").error.find("at its top"), std::string::npos);
    Write(root / "c.zip", "PK\x03\x04 broken");
    EXPECT_FALSE(OpenPlugin(root / "c.zip"));
    EXPECT_FALSE(OpenPlugin(root / "missing.zip"));
}

TEST_F(PluginFolderTest, LinksAreNotFollowed) {
    Write(root / "secret.js", "secret");
    fs::remove(root / "source" / "plate.js");
    std::error_code error;
    fs::create_symlink(root / "secret.js", root / "source" / "plate.js", error);
    if (error) {
        GTEST_SKIP() << "links need special rights here";
    }
    EXPECT_NE(OpenPlugin(root / "source").error.find("plate.js"), std::string::npos);
}
