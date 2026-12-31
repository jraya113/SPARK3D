// Other names and folders for files that models use, and copies of whole designs.
#include "shared_vault.hpp"
#include "spark3d/package/file_links.hpp"
#include "spark3d/package/revisions.hpp"
#include "spark3d/services/pdm/design_copy.hpp"

#include <algorithm>
#include <iterator>
#include <set>

using namespace spark3d::test;
namespace package = spark3d::package;

namespace {

using Texts = std::vector<std::string>;

/// A drawing of the model at this place
void SaveDrawing(const fs::path& file, const std::string& model, const std::string& number = {}) {
    fs::create_directories(file.parent_path());
    const json drawing{{"titleBlock", {{"title", "Pump"}, {"number", number}, {"author", ""}, {"revision", "C"}, {"date", ""}}}};
    const json sheet{{"version", 2}, {"models", {{{"id", 0}, {"file", model}}}}, {"properties", {{"drawing", drawing.dump()}}}};
    ASSERT_EQ(package::SaveAt(file, package::Kind::Drawing, {{std::string(package::kDrawingEntry), sheet.dump(1), 2}}), "");
}

json DocumentIn(const fs::path& address) {
    const auto reader = package::OpenAt(address);
    return reader ? json::parse(reader->Read(package::kDocumentEntry).value_or("null")) : json();
}

TEST(FileLinks, EveryKindOfLinkGetsItsNewName) {
    const QTemporaryDir folder;
    const fs::path file = ToPath(folder.path()) / "Pump.SPARK";
    json pump = Model(1.0, {"parts/Shaft.SPARK", "parts/Shaft.SPARK", "library:nut", "#parts/Inner", "Box.SPARK/parts/Lid.SPARK"});
    pump["features"][1]["name"] = "Shaft:1";
    pump["features"][2]["name"] = "The long one";
    pump["properties"] = {{"parameterSheet", "sizes.xlsx"}, {"render", R"({"photo":"yard.png","sun":1})"}};
    SaveModel(file, pump);
    SaveModel(package::AddressOf({file, "parts/Inner"}), Model(2.0, {"parts/Shaft.SPARK"}));
    std::set<std::string> asked;
    EXPECT_EQ(package::ChangeFileLinks(file, [&](const std::string& link) {
        asked.insert(link);
        return link == "parts/Shaft.SPARK" ? std::string("../Axle.SPARK") : "new/" + link;
    }), "");
    EXPECT_EQ(asked, (std::set<std::string>{"parts/Shaft.SPARK", "Box.SPARK", "sizes.xlsx", "yard.png"}));
    EXPECT_EQ(ReadFacts(file).uses, (Texts{"../Axle.SPARK", "new/Box.SPARK", "new/sizes.xlsx", "new/yard.png"}));
    const json now = DocumentIn(file);
    EXPECT_EQ(now["features"][1]["name"], "Axle:1");
    EXPECT_EQ(now["features"][2]["name"], "The long one");
    EXPECT_EQ(now["features"][3]["component"], "library:nut");
    EXPECT_EQ(now["features"][4]["component"], "#parts/Inner");
    EXPECT_EQ(now["features"][5]["component"], "new/Box.SPARK/parts/Lid.SPARK");
    EXPECT_EQ(DocumentIn(package::AddressOf({file, "parts/Inner"}))["features"][1]["component"], "../Axle.SPARK");
}

TEST(FileLinks, AnotherNameIsNoNewRevision) {
    const QTemporaryDir folder;
    const fs::path file = ToPath(folder.path()) / "Pump.SPARK";
    SaveModel(file, Model(1.0, {"Shaft.SPARK"}));
    ASSERT_EQ(package::Release(file, "B"), "");
    EXPECT_EQ(package::ChangeFileLinks(file, [](const std::string&) { return std::string("Axle.SPARK"); }), "");
    const auto revision = package::RevisionsIn(file).at("");
    EXPECT_EQ(revision.now, "B");
    EXPECT_FALSE(revision.isChanged);
}

TEST(FileLinks, AFileWithoutAPackageBecomesOne) {
    const QTemporaryDir folder;
    const fs::path file = ToPath(folder.path()) / "Old.spark3d";
    Write(file, Model(1.0, {"Shaft.spark3d"}).dump());
    const auto same = [](const std::string& link) { return link; };
    EXPECT_EQ(package::ChangeFileLinks(file, same), "");
    EXPECT_FALSE(package::Reader::OpenFile(file)) << "nothing to change";
    EXPECT_EQ(package::ChangeFileLinks(file, [](const std::string&) { return std::string("Axle.spark3d"); }), "");
    EXPECT_EQ(ReadFacts(file).uses, Texts{"Axle.spark3d"});
    Write(file, "damaged");
    EXPECT_NE(package::ChangeFileLinks(file, same), "");
}

TEST(FileLinks, ANewDesignForgetsTheOldOne) {
    const QTemporaryDir folder;
    const fs::path file = ToPath(folder.path()) / "Pump.SPARK";
    json pump = Model(1.0, {"Shaft.SPARK", "Nut.SPARK"});
    pump["features"][1]["componentContent"] = "aa";
    pump["features"][2]["componentContent"] = "bb";
    pump["records"]["project"] = {{"partNumber", "P-7"}, {"title", "Pump"}};
    SaveModel(file, pump);
    ASSERT_EQ(package::Release(file, "B"), "");
    std::string problem;
    auto container = package::Container::Load(file, problem);
    ASSERT_TRUE(container && container->SetEntry("", {"linked/aa.SPARK", "a", 1}) && container->SetEntry("", {"linked/bb.SPARK", "b", 1}));
    ASSERT_EQ(container->Save(file), "");

    EXPECT_EQ(package::MakeNewDesign(file, [](const std::string& link) { return link == "Shaft.SPARK"; }), "");
    EXPECT_EQ(package::PartNumbersIn(file).at(""), "");
    EXPECT_EQ(package::RevisionsIn(file).at("").now, "");
    EXPECT_EQ(package::RevisionsIn(file).at("").released, "");
    container = package::Container::Load(file, problem);
    EXPECT_FALSE(container->Read("", "linked/aa.SPARK"));
    EXPECT_TRUE(container->Read("", "linked/bb.SPARK"));
    const json now = DocumentIn(file);
    EXPECT_FALSE(now["features"][1].contains("componentContent"));
    EXPECT_EQ(now["features"][2]["componentContent"], "bb");
    EXPECT_EQ(now["records"]["project"]["title"], "Pump");
}

class NamesTest : public SharedVaultTest {
protected:
    /// Pump/pump.SPARK with parts/bolt.SPARK, and Drawings/pump drawing.SPARK
    void AddPump(Device& device) {
        SaveModel(device.root / "Pump" / "parts" / "bolt.SPARK", Model(1.0));
        SaveModel(device.root / "Pump" / "pump.SPARK", Model(2.0, {"parts/bolt.SPARK"}));
        SaveDrawing(device.root / "Drawings" / "pump drawing.SPARK", "../Pump/pump.SPARK", "P-0001");
        Add(device, {device.root / "Drawings" / "pump drawing.SPARK"});
    }
    static Id At(Device& device, const std::string& path) {
        const auto files = device.client->FilesAt({path});
        return files.empty() ? 0 : files[0].id;
    }
    static Id FolderAt(Device& device, const std::string& name) {
        const auto folders = device.client->Folders();
        const auto found = std::ranges::find(folders, name, &FolderInfo::name);
        return found == folders.end() ? 0 : found->id;
    }
    static LocalState StateOf(Device& device, Id file) { return device.files->StateOf(device.client->Files({file}).at(0)); }
    static Texts UsesOf(Device& device, const std::string& path) { return ReadFacts(device.root / path).uses; }
};

TEST_F(NamesTest, APartInUseGetsAnotherName) {
    auto office = Open("Office");
    AddPump(office);
    const Id bolt = At(office, "Pump/parts/bolt.SPARK");
    const Id pump = At(office, "Pump/pump.SPARK");
    auto laptop = Open("Laptop");
    laptop.files->Get({pump});
    office.client->SetState({bolt, pump}, State::Released, {}); // Released assemblies follow too.
    office.client->Revise({bolt}, {});
    const std::string content = office.client->Files({pump})[0].content;
    office.client->RenameFile(bolt, "screw.SPARK");
    office.client->RenameFile(bolt, "stud.SPARK");
    EXPECT_EQ(office.client->Files({pump})[0].content, content) << "a version never changes";

    // On a device that had both, and on one that has nothing yet
    laptop = Open("Laptop"); // Later, when it no longer trusts what it has read
    const auto got = laptop.files->Get({bolt});
    EXPECT_EQ(got.moved.size(), 1U);
    EXPECT_EQ(got.changed, std::vector<fs::path>{laptop.root / "Pump" / "pump.SPARK"});
    auto tablet = Open("Tablet");
    tablet.files->Get({pump});
    for (auto* device : {&laptop, &tablet}) {
        EXPECT_EQ(UsesOf(*device, "Pump/pump.SPARK"), Texts{"parts/stud.SPARK"});
        EXPECT_TRUE(fs::exists(device->root / "Pump" / "parts" / "stud.SPARK"));
        EXPECT_FALSE(fs::exists(device->root / "Pump" / "parts" / "bolt.SPARK"));
        EXPECT_EQ(StateOf(*device, pump), LocalState::Current) << "that is no change of the user";
        EXPECT_TRUE(device->files->Get({pump}).changed.empty()) << "corrected once";
    }
    // An old version, in a folder for comparing
    const auto old = tablet.client->FetchList({pump}, 1);
    ASSERT_EQ(old.size(), 2U);
    EXPECT_EQ(ReadFacts(tablet.files->CopyTo(old[0], Home("compare"))).uses, Texts{"parts/stud.SPARK"});
}

TEST_F(NamesTest, TheNextVersionHasTheNewNames) {
    auto office = Open("Office");
    AddPump(office);
    const Id bolt = At(office, "Pump/parts/bolt.SPARK");
    const Id pump = At(office, "Pump/pump.SPARK");
    office.client->RenameFile(bolt, "screw.SPARK");
    office.files->CheckOut({pump});
    office.files->CheckIn({pump}, {}, true);
    EXPECT_EQ(office.client->Files({pump})[0].version, 1) << "a corrected name is no version";
    SaveModel(office.root / "Pump" / "pump.SPARK", Model(3.0, {"parts/screw.SPARK"}));
    EXPECT_NE(ErrorOf([&] { office.client->RenameFile(bolt, "stud.SPARK"); }).find("checked out by Ada"), std::string::npos);
    office.files->CheckIn({pump}, {}, false);
    const auto list = office.client->FetchList({pump});
    EXPECT_TRUE(list[0].links.empty());
    EXPECT_EQ(office.client->Details(pump).uses.at(0).file, bolt);
    // The first version again, whose contents have the first name
    office.files->RollBack(pump, 1, {});
    EXPECT_EQ(UsesOf(office, "Pump/pump.SPARK"), Texts{"parts/screw.SPARK"});
    EXPECT_EQ(StateOf(office, pump), LocalState::Current);
}

TEST_F(NamesTest, FilesAndFoldersMove) {
    auto office = Open("Office");
    AddPump(office);
    const Id bolt = At(office, "Pump/parts/bolt.SPARK");
    const Id pump = At(office, "Pump/pump.SPARK");
    const Id drawing = At(office, "Drawings/pump drawing.SPARK");
    office.client->MoveFile(bolt, office.client->AddFolder(0, "Common"));
    office.files->Get({drawing});
    EXPECT_EQ(UsesOf(office, "Pump/pump.SPARK"), Texts{"../Common/bolt.SPARK"});
    office.client->MoveFile(pump, 0); // It names its parts from its own folder.
    office.files->Get({drawing});
    EXPECT_EQ(UsesOf(office, "pump.SPARK"), Texts{"Common/bolt.SPARK"});
    EXPECT_EQ(UsesOf(office, "Drawings/pump drawing.SPARK"), Texts{"../pump.SPARK"});
    office.client->RenameFolder(FolderAt(office, "Common"), "Shared");
    office.files->Get({pump});
    EXPECT_EQ(UsesOf(office, "pump.SPARK"), Texts{"Shared/bolt.SPARK"});
    for (const Id file : {bolt, pump, drawing}) {
        EXPECT_EQ(StateOf(office, file), LocalState::Current);
    }
    auto laptop = Open("Laptop"); // Repeats all of it from the first entry on
    laptop.files->Get({drawing});
    EXPECT_EQ(UsesOf(laptop, "pump.SPARK"), Texts{"Shared/bolt.SPARK"});
    EXPECT_EQ(UsesOf(laptop, "Drawings/pump drawing.SPARK"), Texts{"../pump.SPARK"});
}

TEST_F(NamesTest, AModelInWorkFollows) {
    auto office = Open("Office");
    AddPump(office);
    SaveModel(office.root / "Pump" / "parts" / "nut.SPARK", Model(4.0));
    Add(office, {office.root / "Pump" / "parts" / "nut.SPARK"});
    const Id nut = At(office, "Pump/parts/nut.SPARK");
    const Id pump = At(office, "Pump/pump.SPARK");
    office.files->CheckOut({pump});
    const fs::path file = office.root / "Pump" / "pump.SPARK";
    SaveModel(file, Model(2.0, {"parts/bolt.SPARK", "parts/nut.SPARK"})); // The vault does not know of the nut yet.
    office.client->RenameFile(nut, "ring.SPARK");
    EXPECT_NE(ErrorOf([&] { office.files->CheckIn({pump}, {}, false); }).find("is called Pump/parts/ring.SPARK in the vault now"), std::string::npos);
    office.files->Protect({file});
    EXPECT_NE(ErrorOf([&] { office.files->Get({nut}); }).find("not saved"), std::string::npos);
    EXPECT_TRUE(fs::exists(office.root / "Pump" / "parts" / "nut.SPARK"));
    office.files->Protect({});
    office.files->Get({nut});
    EXPECT_EQ(UsesOf(office, "Pump/pump.SPARK"), (Texts{"parts/bolt.SPARK", "parts/ring.SPARK"}));
    EXPECT_EQ(StateOf(office, pump), LocalState::Changed);
    office.files->CheckIn({pump}, {}, false);
    EXPECT_EQ(office.client->Details(pump).uses.size(), 2U);
    EXPECT_EQ(At(office, "Pump/parts/nut.SPARK"), 0);
}

TEST(DesignCopy, NamesAndChoices) {
    Design design{{{1, "Pump/pump.SPARK", 1, {}, 0}, kAssemblyType, {2, 3}},     {{2, "Pump/parts/frame.SPARK", 1, {}, 0}, kAssemblyType, {4}},
                  {{3, "Common/pump.SPARK", 1, {}, 0}, kPartType, {}},           {{4, "Pump/parts/Pump bolt.SPARK", 1, {}, 0}, kPartType, {}},
                  {{5, "Drawings/frame drawing.SPARK", 1, {}, 0}, kDrawingType, {2}}};
    NameCopies(design, {"New/Mixer", "pump", "mixer"});
    Texts paths;
    std::ranges::transform(design, std::back_inserter(paths), &DesignFile::path);
    EXPECT_EQ(paths, (Texts{"New/Mixer/mixer.SPARK", "New/Mixer/parts/frame.SPARK", "New/Mixer/mixer 2.SPARK", "New/Mixer/parts/mixer bolt.SPARK",
                            "New/Mixer/frame drawing.SPARK"}));
    const auto copied = [&] {
        std::vector<Id> out;
        for (const auto& file : design) {
            if (file.isCopied) {
                out.push_back(file.file.file);
            }
        }
        return out;
    };
    using Ids = std::vector<Id>;
    ChooseCopy(design, 2, false);
    EXPECT_EQ(copied(), (Ids{1, 3})) << "its part and its drawing stay the old ones too";
    ChooseCopy(design, 4, true);
    EXPECT_EQ(copied(), (Ids{1, 2, 3, 4}));
    ChooseCopy(design, 1, false);
    EXPECT_TRUE(copied().empty());
    ChooseCopy(design, 5, true);
    EXPECT_EQ(copied(), (Ids{1, 2, 5}));
    ChooseCopy(design, 99, true);
}

TEST_F(NamesTest, AWholeDesignIsCopied) {
    auto office = Open("Office");
    office.client->ChangeSettings({{"P-####", 1}, {}});
    AddPump(office);
    SaveModel(office.root / "Common" / "nut.SPARK", Model(7.0));
    const Id pump = At(office, "Pump/pump.SPARK");
    office.files->CheckOut({pump});
    json model = Model(2.0, {"parts/bolt.SPARK", "../Common/nut.SPARK"});
    model["records"]["project"]["partNumber"] = NumberOf(office, "Pump/pump.SPARK");
    SaveModel(office.root / "Pump" / "pump.SPARK", model);
    office.files->CheckIn({pump}, {}, false);
    const Id nut = At(office, "Common/nut.SPARK");
    office.client->SetState({pump, nut, At(office, "Pump/parts/bolt.SPARK")}, State::Released, {});
    office.client->RenameFolder(FolderAt(office, "Common"), "Shared"); // The contents still have the old name.

    auto laptop = Open("Laptop");
    auto design = laptop.client->DesignOf({pump});
    ASSERT_EQ(design.size(), 4U);
    EXPECT_EQ(std::ranges::count(design, kDrawingType, &DesignFile::type), 1);
    ChooseCopy(design, nut, false);
    NameCopies(design, {"Mixer", "pump", "mixer"});
    const auto paths = CopyDesign(*laptop.client, *laptop.files, design, "For the kitchen");
    EXPECT_EQ(paths.size(), 3U);
    const Id mixer = At(laptop, "Mixer/mixer.SPARK");
    ASSERT_NE(mixer, 0);
    const auto file = laptop.client->Files({mixer})[0];
    EXPECT_EQ(file.state, State::InWork);
    EXPECT_EQ(file.revision, "A");
    EXPECT_EQ(file.comment, "For the kitchen");
    std::set<Id> uses;
    for (const auto& use : laptop.client->Details(mixer).uses) {
        uses.insert(use.file);
    }
    EXPECT_EQ(uses, (std::set<Id>{nut, At(laptop, "Mixer/parts/bolt.SPARK")}));
    EXPECT_EQ(laptop.client->Details(At(laptop, "Mixer/mixer drawing.SPARK")).uses.at(0).file, mixer);
    std::set<std::string> numbers;
    for (const char* path : {"Pump/pump.SPARK", "Pump/parts/bolt.SPARK", "Shared/nut.SPARK", "Mixer/mixer.SPARK", "Mixer/parts/bolt.SPARK"}) {
        EXPECT_NE(NumberOf(laptop, path), "") << path;
        numbers.insert(NumberOf(laptop, path));
    }
    EXPECT_EQ(numbers.size(), 5U) << "each has its own";
    EXPECT_EQ(UsesOf(laptop, "Mixer/mixer.SPARK"), (Texts{"../Shared/nut.SPARK", "parts/bolt.SPARK"}));
    EXPECT_TRUE(fs::exists(laptop.root / "Shared" / "nut.SPARK"));
    EXPECT_NE(ErrorOf([&] { CopyDesign(*laptop.client, *laptop.files, design, {}); }).find("is in the vault already"), std::string::npos);
    for (auto& each : design) {
        each.isCopied = false;
    }
    EXPECT_NE(ErrorOf([&] { CopyDesign(*laptop.client, *laptop.files, design, {}); }), "");
}

} // namespace
