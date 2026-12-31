// Work instructions of the program Instructor in the vault, and the link to their model
#include "shared_vault.hpp"

#include "spark3d/package/file_links.hpp"
#include "spark3d/package/instruction_link.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/package/safe_file.hpp"
#include "spark3d/services/pdm/design_copy.hpp"

#include <QCryptographicHash>

#include <algorithm>
#include <tuple>

namespace {

using namespace spark3d::test;
using nlohmann::ordered_json;
namespace package = spark3d::package;

std::string Bytes(const fs::path& path) {
    QFile file(QString::fromStdU16String(path.u16string()));
    return file.open(QIODevice::ReadOnly) ? file.readAll().toStdString() : std::string();
}

std::string Hash(const fs::path& path) {
    return QCryptographicHash::hash(QByteArray::fromStdString(Bytes(path)), QCryptographicHash::Sha256).toHex().toStdString();
}

/// As Instructor writes it, with a value that SPARK3D does not know
void SaveInstruction(const fs::path& file, const std::string& link, const std::string& sha = {}) {
    ordered_json source{{"path", link}, {"later", 7}};
    if (!sha.empty()) {
        source["sha256"] = sha;
    }
    const ordered_json project{{"zeta", "first"}, {"model", {{"file", "Pump.SPARK"}, {"source", source}}}, {"alpha", {1, 2}}};
    package::Writer writer;
    ASSERT_TRUE(writer.Add(*package::Pack({"project.json", project.dump(1), 0})));
    ASSERT_TRUE(writer.Add(*package::Pack({"media/one.png", "not really a picture", 0})));
    fs::create_directories(file.parent_path());
    ASSERT_EQ(package::WriteSafely(file, std::move(writer).Finish()), "");
}

std::string LinkIn(const fs::path& file) {
    const auto link = package::InstructionLinkIn(file);
    return link ? link->path : std::string();
}

TEST(InstructionLinkTest, ChangesOnlyThePath) {
    QTemporaryDir folder;
    const fs::path file = ToPath(folder.path()) / "Pump.WINST";
    SaveInstruction(file, "../Pump/Pump.SPARK", "abc");
    ASSERT_TRUE(package::IsInstructionAt(file));
    const auto link = package::InstructionLinkIn(file);
    ASSERT_TRUE(link);
    EXPECT_EQ(link->path, "../Pump/Pump.SPARK");
    EXPECT_EQ(link->sha256, "abc");
    const std::string before = Bytes(file);
    EXPECT_EQ(package::ChangeFileLinks(file, [](const std::string& path) { return path; }), "");
    EXPECT_EQ(Bytes(file), before);
    EXPECT_EQ(package::ChangeFileLinks(file, [](const std::string&) { return std::string("New.SPARK"); }), "");
    const auto reader = package::Reader::OpenFile(file);
    ASSERT_TRUE(reader);
    EXPECT_EQ(reader->Read("media/one.png"), "not really a picture");
    const auto project = ordered_json::parse(*reader->Read("project.json"));
    EXPECT_EQ(project.dump(), R"({"zeta":"first","model":{"file":"Pump.SPARK","source":{"path":"New.SPARK","later":7,"sha256":"abc"}},"alpha":[1,2]})");
}

TEST(InstructionLinkTest, FollowsNoLinkToOtherThings) {
    QTemporaryDir folder;
    const fs::path file = ToPath(folder.path()) / "Pump.winst";
    for (const char* path : {"", "/etc/Pump.SPARK", "C:/Pump.SPARK", "\\\\server\\Pump.SPARK", "//server/Pump.SPARK", "../secret.txt", "Pump"}) {
        SaveInstruction(file, path);
        const std::string before = Bytes(file);
        EXPECT_FALSE(package::InstructionLinkIn(file)) << path;
        EXPECT_EQ(package::ChangeFileLinks(file, [](const std::string&) { return std::string("New.SPARK"); }), "") << path;
        EXPECT_EQ(Bytes(file), before) << path;
    }
    SaveInstruction(file, "Pump.STEP");
    EXPECT_TRUE(package::InstructionLinkIn(file));
    Write(file, "no package");
    EXPECT_FALSE(package::InstructionLinkIn(file));
}

class PdmInstructionsTest : public SharedVaultTest {
protected:
    void SetUp() override {
        SharedVaultTest::SetUp();
        first = Open("first");
        outside = ToPath(folder.path()) / "work";
        SaveModel(outside / "Pump/Bolt.SPARK", Model(1));
        SaveModel(outside / "Pump/Pump.SPARK", Model(2, {"Bolt.SPARK"}));
    }
    static spark3d::services::pdm::FileInfo FileAt(Device& device, const std::string& path) {
        const auto files = device.client->FilesAt({path});
        return files.empty() ? spark3d::services::pdm::FileInfo{} : files.front();
    }
    /// The instructions of a file
    static std::vector<std::string> UsersOf(Device& device, const std::string& path) {
        std::vector<std::string> paths;
        for (const auto& link : device.client->Details(FileAt(device, path).id).usedIn) {
            if (package::IsInstruction(link.path)) {
                paths.push_back(link.path);
            }
        }
        return paths;
    }
    static std::string MadeFrom(Device& device, const std::string& path) {
        const auto file = FileAt(device, path);
        const auto made = file.properties.find(kMadeFromProperty);
        return made == file.properties.end() ? std::string() : made->second;
    }
    void AddPumpWithInstruction() {
        SaveInstruction(outside / "Steps/Pump.winst", "../Pump/Pump.SPARK", Hash(outside / "Pump/Pump.SPARK"));
        Add(first, {outside / "Steps/Pump.winst"});
    }

    Device first;
    fs::path outside;
};

using Paths = std::vector<std::string>;

TEST_F(PdmInstructionsTest, TakesItsAssemblyAlongAndSaysWhichVersion) {
    AddPumpWithInstruction();
    EXPECT_EQ(UsersOf(first, "Pump/Pump.SPARK"), Paths{"Steps/Pump.winst"});
    EXPECT_NE(FileAt(first, "Pump/Bolt.SPARK").id, 0);
    EXPECT_EQ(MadeFrom(first, "Steps/Pump.winst"), "1");
    const auto uses = first.client->Details(FileAt(first, "Steps/Pump.winst").id).uses;
    ASSERT_EQ(uses.size(), 1U);
    EXPECT_EQ(uses.front().quantity, 0); // It is no part.
}

TEST_F(PdmInstructionsTest, FollowsWhenEitherFileIsMovedOrRenamed) {
    AddPumpWithInstruction();
    first.client->RenameFile(FileAt(first, "Pump/Pump.SPARK").id, "Big Pump.SPARK");
    Device second = Open("second");
    second.files->Get({FileAt(second, "Steps/Pump.winst").id});
    EXPECT_EQ(LinkIn(second.root / "Steps/Pump.winst"), "../Pump/Big Pump.SPARK");
    EXPECT_TRUE(fs::exists(second.root / "Pump/Big Pump.SPARK"));
    second.client->MoveFile(FileAt(second, "Steps/Pump.winst").id, FileAt(second, "Pump/Bolt.SPARK").folder);
    first = Open("first"); // Later, when it no longer trusts what it has read
    first.files->Get({FileAt(first, "Pump/Pump.winst").id});
    EXPECT_EQ(LinkIn(first.root / "Pump/Pump.winst"), "Big Pump.SPARK");
    EXPECT_EQ(UsersOf(first, "Pump/Big Pump.SPARK"), Paths{"Pump/Pump.winst"});
}

/// tests/data/instruction was saved by Instructor itself.
TEST_F(PdmInstructionsTest, FollowsInAFileThatInstructorWrote) {
    const fs::path made = outside / "Real";
    fs::copy(fs::path(SPARK3D_INSTRUCTION_DATA), made, fs::copy_options::recursive);
    Add(first, {made / "Work instructions/cover.winst"});
    for (const char* name : {"cover_assembly", "housing", "gasket", "cover"}) {
        EXPECT_NE(FileAt(first, "Cover/" + std::string(name) + ".SPARK").id, 0) << name;
    }
    const std::string winst = "Work instructions/cover.winst";
    EXPECT_EQ(UsersOf(first, "Cover/cover_assembly.SPARK"), Paths{winst});
    EXPECT_EQ(MadeFrom(first, winst), "1");
    EXPECT_EQ(Bytes(first.root / winst), Bytes(made / winst));

    first.client->RenameFile(FileAt(first, "Cover/cover_assembly.SPARK").id, "Pump cover.SPARK");
    Device second = Open("second");
    second.files->Get({FileAt(second, winst).id});
    EXPECT_EQ(LinkIn(second.root / winst), "../Cover/Pump cover.SPARK");
    EXPECT_TRUE(fs::exists(second.root / "Cover/Pump cover.SPARK"));
    const auto before = package::Reader::OpenFile(made / winst);
    const auto after = package::Reader::OpenFile(second.root / winst);
    ASSERT_TRUE(before && after);
    ASSERT_EQ(before->Names(), after->Names());
    for (const auto& name : before->Names()) {
        if (name != "project.json") {
            EXPECT_EQ(before->Read(name), after->Read(name)) << name;
        }
    }
    auto was = ordered_json::parse(before->Read("project.json").value_or(""));
    was["model"]["source"]["path"] = "../Cover/Pump cover.SPARK";
    EXPECT_EQ(was.dump(), ordered_json::parse(after->Read("project.json").value_or("")).dump());
}

TEST_F(PdmInstructionsTest, ALinkThatLeadsNowhereStopsNothing) {
    SaveInstruction(outside / "Alone.winst", "Gone/Pump.SPARK", "abc");
    Add(first, {outside / "Alone.winst"});
    const auto id = FileAt(first, "Alone.winst").id;
    ASSERT_NE(id, 0);
    EXPECT_TRUE(first.client->Details(id).uses.empty());
    EXPECT_EQ(MadeFrom(first, "Alone.winst"), "");
    first.files->CheckOut({id});
    SaveInstruction(first.root / "Alone.winst", "../../../../../../../../../../Far.SPARK");
    std::ignore = first.files->CheckIn({id}, {}, false);
    EXPECT_EQ(FileAt(first, "Alone.winst").version, 2);
    Device second = Open("second");
    second.files->Get({id});
    EXPECT_EQ(LinkIn(second.root / "Alone.winst"), "../../../../../../../../../../Far.SPARK");
}

TEST_F(PdmInstructionsTest, MadeOutsideFromACopyOfTheVault) {
    Add(first, {outside / "Pump/Pump.SPARK"});
    std::error_code failed;
    const fs::path copy = first.root / "Pump.SPARK";
    ASSERT_TRUE(fs::exists(copy, failed));
    SaveInstruction(outside / "Steps/Pump.winst", fs::relative(copy, outside / "Steps").generic_string(), Hash(copy));
    const auto plan = first.files->PlanAdd({outside / "Steps/Pump.winst"}, {});
    ASSERT_EQ(plan.size(), 1U);
    first.files->Add(plan, {}, false);
    EXPECT_EQ(LinkIn(first.root / "Pump.winst"), "Pump.SPARK");
    EXPECT_EQ(UsersOf(first, "Pump.SPARK"), Paths{"Pump.winst"});
    EXPECT_EQ(MadeFrom(first, "Pump.winst"), "1");
}

TEST_F(PdmInstructionsTest, FindsTheOlderVersionThatItWasMadeFrom) {
    AddPumpWithInstruction();
    const auto pump = FileAt(first, "Pump/Pump.SPARK").id;
    const std::string old = Hash(first.root / "Pump/Pump.SPARK");
    first.files->CheckOut({pump});
    SaveModel(first.root / "Pump/Pump.SPARK", Model(3, {"Bolt.SPARK"}));
    std::ignore = first.files->CheckIn({pump}, {}, false);
    const auto id = FileAt(first, "Steps/Pump.winst").id;
    const auto checkIn = [&](const std::string& sha) {
        first.files->CheckOut({id});
        SaveInstruction(first.root / "Steps/Pump.winst", "../Pump/Pump.SPARK", sha);
        std::ignore = first.files->CheckIn({id}, {}, false);
        return MadeFrom(first, "Steps/Pump.winst");
    };
    EXPECT_EQ(checkIn(old), "1");
    EXPECT_EQ(checkIn(Hash(first.root / "Pump/Pump.SPARK")), "2");
    EXPECT_EQ(checkIn("abc"), "");
}

TEST_F(PdmInstructionsTest, ACopyOfTheDesignHasItsOwn) {
    AddPumpWithInstruction();
    const auto pump = FileAt(first, "Pump/Pump.SPARK").id;
    auto design = first.client->DesignOf({pump, FileAt(first, "Steps/Pump.winst").id});
    NameCopies(design, {"Mixer", "Pump", "Mixer"});
    static_cast<void>(CopyDesign(*first.client, *first.files, design, {}));
    const auto copy = std::ranges::find_if(design, [](const DesignFile& each) { return package::IsInstruction(each.path); });
    ASSERT_NE(copy, design.end());
    const auto uses = first.client->Details(FileAt(first, copy->path).id).uses;
    ASSERT_EQ(uses.size(), 1U);
    EXPECT_NE(uses.front().file, pump);
    EXPECT_EQ((fs::path(copy->path).parent_path() / LinkIn(first.root / copy->path)).lexically_normal(), fs::path(uses.front().path));
}

TEST_F(PdmInstructionsTest, ADamagedInstructionIsStillStored) {
    Write(outside / "Bad.winst", "no package");
    Add(first, {outside / "Bad.winst"});
    EXPECT_NE(FileAt(first, "Bad.winst").id, 0);
}

} // namespace
