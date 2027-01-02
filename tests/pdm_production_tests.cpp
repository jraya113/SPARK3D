// Part numbers, files made at a release, and pictures for the lists: in the vault itself, and between devices.
#include "shared_vault.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/part_numbers.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/workspace.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace spark3d::services::pdm;
using nlohmann::json;
namespace fs = std::filesystem;
namespace package = spark3d::package;
using namespace spark3d::test;

namespace {

const VaultSettings kNumbers{{"P-####", 1}, {}};

TEST(PartNumbers, APatternMakesNumbers) {
    EXPECT_EQ(NumberFor("P-#####", 7), "P-00007");
    EXPECT_EQ(NumberFor("##/A", 1234), "1234/A");
    EXPECT_TRUE(FitsPattern("P-####", "P-0012"));
    EXPECT_TRUE(FitsPattern("P-####", "P-12345"));
    EXPECT_FALSE(FitsPattern("P-####", "P-12"));
    EXPECT_FALSE(FitsPattern("P-####", "P-00a1"));
    EXPECT_FALSE(FitsPattern("P-####", "Q-0012"));
    EXPECT_FALSE(PatternProblem("").has_value());
    EXPECT_FALSE(PatternProblem("P-####").has_value());
    for (const char* wrong : {"P-", "#-#", " P-#", "=A#", "#############"}) {
        EXPECT_TRUE(PatternProblem(wrong).has_value()) << wrong;
    }
}

TEST(PartNumbers, AreWrittenIntoEachPartOfAFile) {
    const QTemporaryDir folder;
    const fs::path file = ToPath(folder.path()) / "Pump.SPARK";
    SaveModel(file, Model(1.0, {"#parts/Shaft"}));
    SaveModel(package::AddressOf({file, "parts/Shaft"}), Model(2.0));
    using Numbers = std::map<std::string, std::string>;
    EXPECT_EQ(package::PartNumbersIn(file), (Numbers{{"", ""}, {"parts/Shaft", ""}}));
    EXPECT_EQ(package::SetPartNumbers(file, {{"parts/Shaft", "P-2"}}), "");
    EXPECT_EQ(package::PartNumbersIn(file), (Numbers{{"", ""}, {"parts/Shaft", "P-2"}}));
    EXPECT_EQ(ReadFacts(file).properties.at(kInnerNumbersProperty), "P-2");
    EXPECT_NE(package::SetPartNumbers(file, {{"parts/Other", "P-3"}}), "");
    Write(file, "damaged");
    EXPECT_TRUE(package::PartNumbersIn(file).empty());
}

class ProductionTest : public testing::Test {
protected:
    void SetUp() override {
        Vault::Create(Place(), "Test vault", "Admin", "long password");
        vault = std::make_unique<Vault>(Place());
    }
    fs::path Place() const { return ToPath(folder.path()) / "vault"; }
    std::string Store(const std::string& text) {
        const std::string hash = QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
        Write(vault->IncomingFolder() / "upload", text);
        vault->AcceptContent(vault->IncomingFolder() / "upload", hash);
        return hash;
    }
    Id Add(const std::string& path, const Properties& properties = {}) {
        CommitItem item;
        item.path = path;
        item.content = Store(path);
        item.properties = properties;
        item.picture = kPicture;
        return vault->CommitFiles(editor, {{item}, {}, false, "PC"}).front();
    }
    void Release(Id file) { vault->SetState(approver, {file}, State::Released, {}); }

    QTemporaryDir folder;
    std::unique_ptr<Vault> vault;
    const Vault::User admin{"Admin", Role::Administrator};
    const Vault::User approver{"Ann", Role::Approver};
    const Vault::User editor{"Ed", Role::Editor};
};

TEST_F(ProductionTest, GivesEachNumberOnce) {
    EXPECT_NE(ErrorOf([&] { static_cast<void>(vault->TakeNumbers(editor, 1)); }), "") << "no pattern yet";
    EXPECT_NE(ErrorOf([&] { vault->ChangeSettings(approver, kNumbers); }), "");
    EXPECT_NE(ErrorOf([&] { vault->ChangeSettings(admin, {{"P-", 1}, {}}); }), "");
    vault->ChangeSettings(admin, kNumbers);
    const Id old = Add("old.SPARK", {{kNumberProperty, "P-0002"}, {kInnerNumbersProperty, "P-0004, P-0005"}});
    EXPECT_EQ(vault->UsedNumbers({"P-0001", "P-0002", "P-0005"}), (std::vector<std::string>{"P-0002", "P-0005"}));
    vault->DeleteFiles(editor, {old});
    EXPECT_TRUE(vault->UsedNumbers({"P-0002"}).empty());
    EXPECT_EQ(vault->TakeNumbers(editor, 3), (std::vector<std::string>{"P-0001", "P-0003", "P-0006"})) << "a deleted file can come back";
    vault = std::make_unique<Vault>(Place());
    EXPECT_EQ(vault->Settings().numbers.next, 7);
    EXPECT_NE(ErrorOf([&] { static_cast<void>(vault->TakeNumbers(editor, 0)); }), "");
}

TEST_F(ProductionTest, KeepsTheRulesOfTheCompany) {
    using Texts = std::vector<std::string>;
    const Texts first{R"({"name":"Our parts"})"};
    const Texts second{R"({"name":"Our parts","rules":[]})", R"({"name":"Castings"})"};
    EXPECT_TRUE(vault->AnnotationRules().empty());
    EXPECT_NE(ErrorOf([&] { vault->ChangeAnnotationRules(approver, {}, first); }), "") << "Only administrators";
    vault->ChangeAnnotationRules(admin, {}, first);
    EXPECT_EQ(vault->AnnotationRules(), first);
    EXPECT_NE(ErrorOf([&] { vault->ChangeAnnotationRules(admin, {}, second); }), "") << "Someone else has changed them";
    vault->ChangeAnnotationRules(admin, first, second);
    for (const Texts& wrong : {Texts{"no rules"}, Texts{R"({"name":""})"}, Texts{R"({"name":3})"}, Texts{first[0], first[0]}, Texts(101, first[0]),
                               Texts{R"({"name":"Large","about":")" + std::string(1024 * 1024, 'a') + "\"}"}}) {
        EXPECT_NE(ErrorOf([&] { vault->ChangeAnnotationRules(admin, second, wrong); }), "") << wrong[0].substr(0, 40);
    }
    vault->ChangeSettings(admin, kNumbers); // Of an older program, which knows nothing of them
    vault = std::make_unique<Vault>(Place());
    EXPECT_EQ(vault->AnnotationRules(), second);
}

TEST_F(ProductionTest, AReleaseWaitsForItsFiles) {
    const Id part = Add("arm.SPARK");
    const Id other = Add("arm.stl");
    vault->SetState(approver, {part, other}, State::Released, {});
    const auto due = vault->DueReleases("Ann");
    ASSERT_EQ(due.size(), 1U) << "only files of Spark Designer";
    EXPECT_EQ(due[0].path, "arm.SPARK");
    EXPECT_EQ(due[0].version, 1);
    EXPECT_TRUE(vault->DueReleases("Ed").empty());

    ReleaseSet set;
    set.version = 1;
    set.files.push_back({"arm Rev A.step", Store("step"), 0});
    EXPECT_NE(ErrorOf([&] { vault->StoreReleaseFiles(editor, part, set, false); }), "");
    vault->StoreReleaseFiles(approver, part, set, false);
    EXPECT_TRUE(vault->DueReleases("Ann").empty());
    auto releases = vault->Details(part).releases;
    ASSERT_EQ(releases.size(), 1U);
    ASSERT_EQ(releases[0].files.size(), 1U);
    EXPECT_EQ(releases[0].revision, "A");
    EXPECT_EQ(releases[0].files[0].size, 4);

    // Another device was slower. Only someone who asks for it replaces the files.
    const auto last = vault->LastChange();
    set.files[0].content = Store("another");
    vault->StoreReleaseFiles(approver, part, set, false);
    EXPECT_EQ(vault->LastChange(), last);
    vault->StoreReleaseFiles(approver, part, set, true);
    EXPECT_EQ(vault->Details(part).releases[0].files[0].size, 7);
    set.files[0].name = "../arm.step";
    EXPECT_NE(ErrorOf([&] { vault->StoreReleaseFiles(approver, part, set, true); }), "");
    EXPECT_EQ(vault->Details(part).releases[0].files.size(), 1U);

    vault->Revise(approver, {part}, {});
    set.version = 2;
    EXPECT_NE(ErrorOf([&] { vault->StoreReleaseFiles(approver, part, set, true); }), "") << "never released";
}

TEST_F(ProductionTest, OneUserCanMakeTheFilesOfAll) {
    VaultSettings settings;
    settings.maker = "Robot";
    EXPECT_NE(ErrorOf([&] { vault->ChangeSettings(admin, settings); }), "") << "there is no such user";
    vault->AddUser(admin, {"Robot", Role::Editor, true}, "long password");
    EXPECT_NE(ErrorOf([&] { vault->ChangeSettings(admin, settings); }), "") << "it may not release";
    vault->ChangeUser(admin, {"Robot", Role::Approver, true});
    settings.maker = "robot";
    vault->ChangeSettings(admin, settings);
    EXPECT_EQ(vault->Settings().maker, "Robot");
    Release(Add("arm.SPARK"));
    EXPECT_TRUE(vault->DueReleases("Ann").empty());
    EXPECT_EQ(vault->DueReleases("Robot").size(), 1U);
    vault->ChangeUser(admin, {"Robot", Role::Approver, false});
    EXPECT_EQ(vault->DueReleases("Ann").size(), 1U) << "nobody else would make them";
}

TEST_F(ProductionTest, NothingIsDueWhenNothingIsWanted) {
    vault->ChangeSettings(admin, {{}, {false, false, false}});
    Release(Add("arm.SPARK"));
    EXPECT_TRUE(vault->DueReleases("Ann").empty());
    // As a device with an older version did it
    vault->ChangeSettings(admin, {});
    vault->SetRules(5);
    Release(Add("leg.SPARK"));
    EXPECT_TRUE(vault->DueReleases("Ann").empty());
}

TEST_F(ProductionTest, TheFilesOfAReleaseAreKept) {
    const Id part = Add("arm.SPARK");
    Release(part);
    ReleaseSet set;
    set.version = 1;
    set.files.push_back({"arm.step", Store("step"), 0});
    vault->StoreReleaseFiles(approver, part, set, false);
    const auto file = vault->ContentPath(set.files[0].content);
    fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::hours(24 * 30));
    EXPECT_EQ(vault->CleanUp(admin).files, 0);
    EXPECT_TRUE(fs::exists(file));
    const auto needed = vault->NeededContents();
    EXPECT_EQ(std::ranges::count(needed, set.files[0].content, &Vault::NeededContent::content), 1);
    const auto backup = ToPath(folder.path()) / "backup";
    vault->BackUp(backup);
    EXPECT_TRUE(fs::exists(Vault(backup).ContentPath(set.files[0].content)));
}

TEST_F(ProductionTest, PicturesBelongToContents) {
    const Id part = Add("arm.SPARK");
    const Id plain = Add("leg.SPARK");
    EXPECT_EQ(vault->Pictures({part, 99}).size(), 1U);
    const auto content = vault->Files({plain})[0].content;
    vault->StorePictures(editor, {{content, "iVBORw0KGgoBBBB"}});
    EXPECT_EQ(vault->Pictures({plain}).at(plain), kPicture) << "the first one stays";
    const std::string fresh = Store("fresh");
    vault->StorePictures(editor, {{fresh, "<script>"}, {content, std::string(100'000, 'A')}});
    vault->CheckOut(editor, {part}, "PC");
    CommitItem item;
    item.file = part;
    item.baseVersion = 1;
    item.content = fresh;
    vault->CommitFiles(editor, {{item}, {}, false, "PC"});
    EXPECT_TRUE(vault->Pictures({part}).empty()) << "that was no picture";
}

using SharedNumbersTest = SharedVaultTest;

TEST_F(SharedNumbersTest, NewPartsGetNumbers) {
    auto office = Open("Office");
    const fs::path mine = Home("Mine");
    SaveModel(mine / "Early.SPARK", Model(9.0));
    Add(office, {mine / "Early.SPARK"});
    EXPECT_EQ(NumberOf(office, "Early.SPARK"), "") << "off until someone chooses a pattern";

    office.client->ChangeSettings(kNumbers);
    SaveModel(mine / "Arm.SPARK", Model(1.0));
    SaveModel(mine / "Frame.SPARKS", Model(2.0, {"Arm.SPARK"}));
    Add(office, {mine / "Arm.SPARK"});
    EXPECT_EQ(NumberOf(office, "Arm.SPARK"), "P-0001");
    EXPECT_EQ(NumberIn(office, "Arm.SPARK"), "P-0001");
    EXPECT_EQ(package::PartNumbersIn(mine / "Arm.SPARK")[""], "") << "the file outside stays as it was";
    EXPECT_EQ(office.files->TakeNumbered().size(), 1U);
    EXPECT_TRUE(office.files->TakeNumbered().empty());

    // The same part comes again with an assembly from outside. Only its number differs from the one in the vault.
    Add(office, {mine / "Frame.SPARKS"});
    EXPECT_EQ(NumberOf(office, "Frame.SPARKS"), "P-0002");
    SaveModel(mine / "Arm.SPARK", Model(1.5));
    SaveModel(mine / "Cart.SPARKS", Model(3.0, {"Arm.SPARK"}));
    EXPECT_NE(ErrorOf([&] { Add(office, {mine / "Cart.SPARKS"}); }).find("with other contents"), std::string::npos);

    // A copy of a numbered part is another part.
    fs::copy_file(office.root / "Arm.SPARK", mine / "Leg.SPARK");
    Add(office, {mine / "Leg.SPARK"});
    EXPECT_EQ(NumberOf(office, "Leg.SPARK"), "P-0003");
    // One with a number of its own keeps it.
    auto own = Model(5.0);
    own["records"]["project"]["partNumber"] = "X-17";
    SaveModel(mine / "Own.SPARK", own);
    Add(office, {mine / "Own.SPARK"});
    EXPECT_EQ(NumberOf(office, "Own.SPARK"), "X-17");
    // A file of another program has none.
    Write(mine / "plate.stl", "solid");
    Add(office, {mine / "plate.stl"});
    EXPECT_EQ(NumberOf(office, "plate.stl"), "");

    auto laptop = Open("Laptop");
    EXPECT_EQ(NumberOf(laptop, "Leg.SPARK"), "P-0003");
    EXPECT_EQ(laptop.client->Settings(), office.client->Settings());
    EXPECT_EQ(laptop.client->Settings().numbers.next, 4);
    const Id arm = laptop.client->FilesAt({"Arm.SPARK"}).at(0).id;
    EXPECT_EQ(laptop.client->Pictures({arm}).at(arm), kPicture);
}

TEST_F(SharedNumbersTest, AnOldPartGetsItsNumberWithItsNextVersion) {
    auto office = Open("Office");
    SaveModel(office.root / "Arm.SPARK", Model(1.0));
    Add(office, {office.root / "Arm.SPARK"});
    const Id arm = office.client->FilesAt({"Arm.SPARK"}).at(0).id;
    office.client->ChangeSettings(kNumbers);

    office.files->CheckOut({arm});
    office.files->CheckIn({arm}, {}, false);
    EXPECT_EQ(office.client->Files({arm})[0].version, 1) << "no version only for a number";
    office.files->CheckOut({arm});
    SaveModel(office.root / "Arm.SPARK", Model(2.0));
    office.files->CheckIn({arm}, {}, true);
    EXPECT_EQ(NumberIn(office, "Arm.SPARK"), "P-0001");
    EXPECT_EQ(office.files->StateOf(office.client->Files({arm})[0]), LocalState::Current);
    // SPARK3D still had it open and saves it without the number: the vault gives the same one again.
    SaveModel(office.root / "Arm.SPARK", Model(3.0));
    office.files->Protect({office.root / "Arm.SPARK"});
    office.files->CheckIn({arm}, {}, true);
    EXPECT_EQ(NumberOf(office, "Arm.SPARK"), "P-0001");
    EXPECT_EQ(NumberIn(office, "Arm.SPARK"), "") << "it is open with changes";
    office.files->Protect({});
    SaveModel(office.root / "Arm.SPARK", Model(4.0));
    office.files->CheckIn({arm}, {}, false);
    EXPECT_EQ(NumberIn(office, "Arm.SPARK"), "P-0001");
}

TEST_F(SharedNumbersTest, AllDevicesSeeTheFilesOfARelease) {
    auto office = Open("Office");
    SaveModel(office.root / "Arm.SPARK", Model(1.0));
    Add(office, {office.root / "Arm.SPARK"});
    const Id arm = office.client->FilesAt({"Arm.SPARK"}).at(0).id;
    office.client->SetState({arm}, State::Released, {});
    const auto due = office.client->DueReleases();
    ASSERT_EQ(due.size(), 1U);
    const std::string hash = QCryptographicHash::hash("step", QCryptographicHash::Sha256).toHex().toStdString();
    Write(Home("made") / "Arm.step", "step");
    office.client->Upload(Home("made") / "Arm.step", hash);
    office.client->StoreReleaseFiles(arm, {due[0].version, {}, 0, {}, {}, {{"Arm Rev A.step", hash, 4}}}, false);

    auto laptop = Open("Laptop");
    EXPECT_TRUE(laptop.client->DueReleases().empty());
    const auto releases = laptop.client->Details(arm).releases;
    ASSERT_EQ(releases.size(), 1U);
    laptop.client->Download(releases[0].files.at(0).content, Home("got"));
    EXPECT_EQ(fs::file_size(Home("got")), 4U);
}

} // namespace
