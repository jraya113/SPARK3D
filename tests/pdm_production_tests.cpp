// Part numbers, files made at a release, and pictures for the lists: in the vault itself, and between devices.
#include "google_stand_in.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/part_numbers.hpp"
#include "spark3d/package/writer.hpp"
#include "spark3d/services/pdm/drive_vault.hpp"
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

namespace {

fs::path ToPath(const QString& text) {
    return fs::path(text.toStdU16String());
}

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    QFile file(QString::fromStdU16String(path.u16string()));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly)) << path;
    file.write(QByteArray::fromStdString(text));
}

template <typename Run>
std::string ErrorOf(Run&& run) {
    try {
        run();
    } catch (const VaultError& error) {
        return error.what();
    }
    return {};
}

/// A part, or an assembly of the parts at these places
json Model(double size, const std::vector<std::string>& parts = {}) {
    json features = json::array({{{"type", "Box"}, {"size", size}}});
    for (const auto& part : parts) {
        features.push_back({{"type", "Component"}, {"component", part}});
    }
    return {{"version", 3}, {"features", features}, {"properties", json::object()}, {"nextFeature", 2}};
}

void SaveModel(const fs::path& address, const json& document) {
    const auto place = package::PlaceOf(address);
    fs::create_directories(place.file.parent_path());
    const auto kind = document["features"].size() > 1 ? package::Kind::Assembly : package::Kind::Part;
    ASSERT_EQ(package::SaveAt(address, kind, {{"document.json", document.dump(1), 3}}), "");
}

const std::string kPicture = "iVBORw0KGgoAAAA";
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

TEST_F(ProductionTest, AReleaseWaitsForItsFiles) {
    const Id part = Add("arm.SPARK");
    const Id other = Add("arm.stl");
    vault->SetState(approver, {part, other}, State::Released, {});
    const auto due = vault->DueReleases("Ann");
    ASSERT_EQ(due.size(), 1U) << "only files of SPARK3D";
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

class SharedNumbersTest : public testing::Test {
protected:
    struct Device {
        std::unique_ptr<VaultClient> client;
        std::unique_ptr<Workspace> files;
        fs::path root;
    };
    void SetUp() override {
        qputenv("SPARK3D_GOOGLE_STAND_IN", google.Address().toLatin1());
        vault = DriveVault::Make(*Drive(), "Models");
    }
    void TearDown() override { qunsetenv("SPARK3D_GOOGLE_STAND_IN"); }
    static std::unique_ptr<GoogleDrive> Drive() {
        return std::make_unique<GoogleDrive>(GoogleClient{"client.apps.example", "not a secret"}, "1//lasting+token", GoogleAddresses::Current());
    }
    fs::path Home(const std::string& name) const { return ToPath(folder.path()) / name; }
    Device Open(const std::string& name) {
        Device device;
        device.client = std::make_unique<VaultClient>(std::make_unique<DriveVault>(Drive(), vault, Home(name) / "lists", name));
        const auto about = device.client->Connect();
        device.client->SignIn("Ada", {});
        device.root = Home(name) / "copies";
        device.files = std::make_unique<Workspace>(*device.client, about, device.root, name);
        device.files->SetPainter([](const fs::path&) { return kPicture; });
        return device;
    }
    static void Add(Device& device, const std::vector<fs::path>& files) { device.files->Add(device.files->PlanAdd(files, {}), {}, false); }
    static std::string NumberOf(Device& device, const std::string& path) {
        const auto files = device.client->FilesAt({path});
        return files.empty() || !files[0].properties.contains(kNumberProperty) ? std::string() : files[0].properties.at(kNumberProperty);
    }
    /// What the copy in the vault's folder says of itself
    static std::string NumberIn(Device& device, const std::string& path) { return package::PartNumbersIn(device.root / path)[""]; }

    spark3d::test::GoogleStandIn google;
    QTemporaryDir folder;
    DriveVault::Found vault;
};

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
