// Rights in single folders, the archive, states with own names, and several patterns for part numbers.
#include "shared_vault.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/vault_server.hpp"

#include <QCryptographicHash>
#include <QThread>

#include <algorithm>
#include <map>
#include <string>

using namespace spark3d::test;

namespace {

constexpr int kViewer = static_cast<int>(Role::Viewer);
constexpr int kEditor = static_cast<int>(Role::Editor);
constexpr int kApprover = static_cast<int>(Role::Approver);
const Vault::User kAdmin{"Admin", Role::Administrator};

std::string HashOfText(const std::string& text) {
    return QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
}

/// Puts a file straight into a vault. An assembly names the paths of its parts.
Id Store(Vault& vault, const std::string& path, const std::vector<std::string>& parts = {}) {
    CommitItem item;
    item.path = path;
    item.content = HashOfText(path);
    item.uses = parts;
    item.isCounted = true;
    for (const auto& part : parts) {
        item.counts[part] = 1;
    }
    item.properties["Title"] = "Title of " + path;
    Write(vault.IncomingFolder() / "upload", path);
    vault.AcceptContent(vault.IncomingFolder() / "upload", item.content);
    return vault.CommitFiles(kAdmin, {{item}, {}, false, "PC"}).front();
}

std::vector<std::string> PathsOf(const std::vector<FileInfo>& files) {
    std::vector<std::string> paths;
    for (const auto& file : files) {
        paths.push_back(file.path);
    }
    std::ranges::sort(paths);
    return paths;
}
using Paths = std::vector<std::string>;

// --- Rights, which only a vault on a server has ----------------------------------------------------

class FolderRightsTest : public testing::Test {
protected:
    void SetUp() override {
        const fs::path place = ToPath(folder.path()) / "vault";
        Vault::Create(place, "Shop", "Admin", "long password");
        thread.start();
        QMetaObject::invokeMethod(&context, [&]() {
            server = new VaultServer(place);
            Vault& vault = server->Files();
            vault.AddUser(kAdmin, {"Ed", Role::Editor, true}, "long password");
            vault.AddUser(kAdmin, {"Vera", Role::Viewer, true}, "long password");
            open = vault.AddFolder(kAdmin, 0, "Open");
            secret = vault.AddFolder(kAdmin, 0, "Secret");
            inside = vault.AddFolder(kAdmin, secret, "Inside");
            screw = Store(vault, "Open/screw.SPARK");
            rotor = Store(vault, "Secret/rotor.SPARK");
            blade = Store(vault, "Secret/Inside/blade.SPARK");
            pump = Store(vault, "Open/pump.SPARKS", {"Open/screw.SPARK", "Secret/rotor.SPARK"});
            server->Listen(0, false);
            address = {QStringLiteral("127.0.0.1"), server->Port(), server->CertificateFingerprint()};
        }, Qt::BlockingQueuedConnection);
        admin = Join("Admin");
        ed = Join("Ed");
        vera = Join("Vera");
    }
    void TearDown() override {
        QMetaObject::invokeMethod(&context, [&]() { delete server; }, Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
    }
    std::unique_ptr<VaultClient> Join(const std::string& name) const {
        auto client = std::make_unique<VaultClient>(address);
        static_cast<void>(client->Connect());
        static_cast<void>(client->SignIn(name, "long password"));
        return client;
    }
    static std::map<std::string, int> RolesIn(VaultClient& client) {
        std::map<std::string, int> roles;
        for (const auto& one : client.Folders()) {
            roles[one.name] = one.role;
        }
        return roles;
    }

    QTemporaryDir folder;
    QThread thread;
    struct Context : QObject {
        explicit Context(QThread& to) { moveToThread(&to); }
    } context{thread};
    VaultServer* server = nullptr;
    ServerAddress address;
    std::unique_ptr<VaultClient> admin, ed, vera;
    Id open = 0, secret = 0, inside = 0, screw = 0, rotor = 0, blade = 0, pump = 0;
};

using Roles = std::map<std::string, int>;

TEST_F(FolderRightsTest, AProgramFollowsTheChangesThatItMaySee) {
    admin->SetRightsOfFolder(secret, {{"", kNoAccess}});
    const auto first = admin->ChangesAfter(0, 2);
    ASSERT_EQ(first.changes.size(), 2U);
    EXPECT_EQ(first.last, first.changes[1].id);
    EXPECT_GT(admin->ChangesAfter(first.last, 1).last, first.last);

    const auto all = admin->ChangesAfter(0, 1000);
    const auto some = vera->ChangesAfter(0, 1000);
    EXPECT_EQ(some.last, all.last) << "so that it goes on after the hidden ones";
    EXPECT_EQ(all.last, admin->LastChange());
    EXPECT_LT(some.changes.size(), all.changes.size());
    for (const auto& change : some.changes) {
        EXPECT_TRUE(change.path.starts_with("Open/")) << change.path << change.action;
    }
    EXPECT_TRUE(vera->ChangesAfter(some.last, 1000).changes.empty());
}

TEST_F(FolderRightsTest, TheNearestFolderCounts) {
    EXPECT_EQ(RolesIn(*ed), (Roles{{"Open", kAsElsewhere}, {"Secret", kAsElsewhere}, {"Inside", kAsElsewhere}})) << "nothing is set";
    admin->SetRightsOfFolder(secret, {{"", kNoAccess}, {"ed", kViewer}});
    admin->SetRightsOfFolder(inside, {{"Vera", kApprover}});
    EXPECT_EQ(admin->RightsOfFolder(secret), (std::vector<FolderRight>{{"", kNoAccess}, {"ed", kViewer}}));
    EXPECT_EQ(RolesIn(*ed), (Roles{{"Open", kEditor}, {"Secret", kViewer}, {"Inside", kViewer}}));
    EXPECT_EQ(RolesIn(*vera), (Roles{{"Open", kViewer}, {"Secret", kNoAccess}, {"Inside", kApprover}})) << "Secret leads to Inside";
    EXPECT_EQ(RolesIn(*admin), (Roles{{"Open", kAsElsewhere}, {"Secret", kAsElsewhere}, {"Inside", kAsElsewhere}}));

    // Less than in the whole vault, and more
    EXPECT_NE(ErrorOf([&] { ed->CheckOut({rotor}, "PC"); }), "");
    EXPECT_NE(ErrorOf([&] { ed->CheckOut({screw, rotor}, "PC"); }), "") << "all or none";
    ed->CheckOut({screw}, "PC");
    ed->UndoCheckOut({screw});
    EXPECT_NE(ErrorOf([&] { ed->MoveFile(screw, secret); }), "");
    EXPECT_NE(ErrorOf([&] { ed->AddFolder(inside, "More"); }), "");
    vera->SetState({blade}, State::Released, "Good");
    EXPECT_NE(ErrorOf([&] { vera->SetState({screw}, State::InReview, {}); }), "");
    const std::string text = "from Vera";
    Write(ToPath(folder.filePath(QStringLiteral("own.stl"))), text);
    vera->Upload(ToPath(folder.filePath(QStringLiteral("own.stl"))), HashOfText(text));
    CommitItem own;
    own.content = HashOfText(text);
    own.path = "Open/own.stl";
    EXPECT_NE(ErrorOf([&] { vera->CommitFiles({{own}, {}, false, "PC"}); }), "");
    own.path = "Secret/Inside/New/own.stl";
    EXPECT_EQ(vera->CommitFiles({{own}, {}, false, "PC"}).size(), 1U);

    admin->SetRightsOfFolder(secret, {});
    admin->SetRightsOfFolder(inside, {});
    ed->CheckOut({rotor}, "PC");
    EXPECT_EQ(RolesIn(*vera).at("Secret"), kAsElsewhere);
}

TEST_F(FolderRightsTest, HiddenFilesAreNowhere) {
    ASSERT_EQ(vera->Search("rotor").size(), 1U);
    const Id order = ed->AddOrder("Rotor", "Faster");
    ed->AddToOrder(order, {rotor}, OrderAction::Release);
    static_cast<void>(ed->AddNote(rotor, 1, "Too thin", {}));
    const Id branch = ed->StartBranch("Try", {rotor});
    admin->SetRightsOfFolder(secret, {{"", kNoAccess}});

    EXPECT_EQ(RolesIn(*vera).count("Secret"), 0U);
    EXPECT_EQ(RolesIn(*vera).count("Try"), 0U) << "a copy of a hidden file";
    EXPECT_EQ(PathsOf(vera->Search("")), (Paths{"Open/pump.SPARKS", "Open/screw.SPARK"}));
    EXPECT_TRUE(vera->FilesIn(secret).empty());
    EXPECT_TRUE(vera->Files({rotor}).empty());
    EXPECT_TRUE(vera->FilesAt({"Secret/rotor.SPARK"}).empty());
    EXPECT_TRUE(vera->Notes({rotor}).empty());
    EXPECT_TRUE(vera->Pictures({rotor}).empty());
    EXPECT_TRUE(vera->Orders().empty());
    EXPECT_TRUE(vera->Branches().empty());
    EXPECT_TRUE(ed->Tasks().empty());
    EXPECT_NE(ErrorOf([&] { static_cast<void>(vera->Details(rotor)); }), "");
    EXPECT_NE(ErrorOf([&] { static_cast<void>(vera->Order(order)); }), "");
    EXPECT_NE(ErrorOf([&] { static_cast<void>(vera->FilesOfBranch(branch)); }), "");
    EXPECT_NE(ErrorOf([&] { static_cast<void>(vera->FetchList({pump})); }), "") << "it needs the rotor";
    EXPECT_NE(ErrorOf([&] { static_cast<void>(vera->DesignOf({pump})); }), "");
    EXPECT_NE(ErrorOf([&] { static_cast<void>(ed->StartBranch("Other", {pump})); }), "");
    EXPECT_NE(ErrorOf([&] { static_cast<void>(ed->AddNote(rotor, 1, "Hello", {})); }), "");
    EXPECT_EQ(vera->FetchList({screw}).size(), 1U);

    // An assembly says that there is something, and not what.
    const auto list = vera->PartsList(pump);
    ASSERT_EQ(list.items.size(), 3U);
    EXPECT_EQ(std::ranges::count(list.items, std::string("(no access)"), &StructureItem::path), 1);
    for (const auto& item : list.items) {
        EXPECT_EQ(item.properties.empty(), item.path == "(no access)");
    }
    const auto uses = vera->Details(pump).uses;
    EXPECT_EQ(std::ranges::count(uses, std::string("(no access)"), &Link::path), 1);
    EXPECT_EQ(admin->Search("rotor").size(), 2U) << "an administrator sees everything";
}

TEST_F(FolderRightsTest, TheArchiveNamesNoHiddenFolder) {
    admin->SetArchived(inside, true);
    EXPECT_EQ(vera->Archive().size(), 1U);
    admin->SetRightsOfFolder(secret, {{"", kNoAccess}});
    EXPECT_TRUE(vera->Archive().empty());
    EXPECT_EQ(admin->Archive().size(), 1U);
}

TEST_F(FolderRightsTest, OnlyAnAdministratorSetsThem) {
    EXPECT_NE(ErrorOf([&] { ed->SetRightsOfFolder(open, {}); }), "");
    EXPECT_NE(ErrorOf([&] { static_cast<void>(ed->RightsOfFolder(open)); }), "");
    EXPECT_NE(ErrorOf([&] { admin->SetRightsOfFolder(open, {{"Nobody", kViewer}}); }), "");
    EXPECT_NE(ErrorOf([&] { admin->SetRightsOfFolder(open, {{"Ed", static_cast<int>(Role::Administrator)}}); }), "");
    EXPECT_NE(ErrorOf([&] { admin->SetRightsOfFolder(0, {{"Ed", kViewer}}); }), "");
    EXPECT_NE(ErrorOf([&] { admin->SetRightsOfFolder(9999, {{"Ed", kViewer}}); }), "");
    EXPECT_TRUE(admin->RightsOfFolder(open).empty()) << "all or nothing";
}

TEST_F(FolderRightsTest, ABranchChangesOnlyWhatItsUserMayChange) {
    const Id branch = ed->StartBranch("Try", {rotor, screw});
    admin->SetRightsOfFolder(secret, {{"Ed", kViewer}});
    const auto files = ed->FilesOfBranch(branch);
    const auto copy = std::ranges::find(files, rotor, &BranchFile::origin);
    ASSERT_NE(copy, files.end());
    ed->CheckOut({copy->file}, "PC"); // Trying something out is fine.
    CommitItem item;
    item.file = copy->file;
    item.baseVersion = 1;
    item.path = "Branches/Try/Secret/rotor.SPARK";
    const fs::path place = ToPath(folder.filePath(QStringLiteral("rotor")));
    Write(place, "thicker");
    item.content = HashOfText("thicker");
    ed->Upload(place, item.content);
    static_cast<void>(ed->CommitFiles({{item}, {}, false, "PC"}));
    EXPECT_NE(ErrorOf([&] { ed->TakeOver(branch, {}, {}); }), "");
    admin->TakeOver(branch, {}, {});
    EXPECT_EQ(ed->Files({rotor}).at(0).version, 2);
}

// --- Archive, states and numbers -------------------------------------------------------------------

class VaultRulesTest : public testing::Test {
protected:
    void SetUp() override {
        const fs::path place = ToPath(folder.path()) / "vault";
        Vault::Create(place, "Shop", "Admin", "long password");
        vault = std::make_unique<Vault>(place);
        old = vault->AddFolder(kAdmin, 0, "Old");
        inside = vault->AddFolder(kAdmin, old, "Inside");
        rotor = Store(*vault, "Old/Inside/rotor.SPARK");
        screw = Store(*vault, "screw.SPARK");
    }
    void Set(const std::function<void(VaultSettings&)>& change) {
        auto settings = vault->Settings();
        change(settings);
        vault->ChangeSettings(kAdmin, settings);
    }
    FileInfo At(Id file) const { return vault->Files({file}).at(0); }

    QTemporaryDir folder;
    std::unique_ptr<Vault> vault;
    const Vault::User approver{"Ann", Role::Approver};
    const Vault::User editor{"Ed", Role::Editor};
    Id old = 0, inside = 0, rotor = 0, screw = 0;
};

TEST_F(VaultRulesTest, NothingIsArchivedWhileSomeoneWorksOnIt) {
    EXPECT_NE(ErrorOf([&] { vault->SetArchived(editor, old, true); }), "");
    EXPECT_NE(ErrorOf([&] { vault->SetArchived(approver, 0, true); }), "");
    vault->CheckOut(editor, {rotor}, "PC");
    EXPECT_NE(ErrorOf([&] { vault->SetArchived(approver, old, true); }), "");
    vault->UndoCheckOut(editor, {rotor});
    const Id order = vault->AddOrder(editor, "Rotor", "Faster");
    vault->AddToOrder(editor, order, {rotor}, OrderAction::Release);
    EXPECT_NE(ErrorOf([&] { vault->SetArchived(approver, old, true); }), "");
    EXPECT_TRUE(vault->Archive().empty());
    vault->TakeFromOrder(editor, order, {rotor});

    vault->SetArchived(approver, old, true);
    ASSERT_EQ(vault->Archive().size(), 1U);
    EXPECT_EQ(vault->Archive()[0].path, "Old");
    EXPECT_EQ(vault->Archive()[0].user, "Ann");
    EXPECT_TRUE(std::ranges::all_of(vault->Folders(), &FolderInfo::archived)) << "with the folders in it";
    EXPECT_TRUE(vault->Search("rotor").empty());
    EXPECT_EQ(PathsOf(vault->FilesIn(inside)), Paths{"Old/Inside/rotor.SPARK"});
    EXPECT_NE(ErrorOf([&] { vault->SetArchived(approver, inside, true); }), "") << "it is already";
    EXPECT_NE(ErrorOf([&] { vault->NeedNoArchive({0, inside}); }), "");
    vault->NeedNoArchive({0});
    vault->SetArchived(approver, old, false);
    EXPECT_EQ(vault->Search("rotor").size(), 1U);
}

TEST_F(VaultRulesTest, AStateCanHaveAnotherName) {
    Set([](auto& settings) {
        settings.stages = {{"Waiting for a Quote", State::InWork, Role::Editor}, {"First Series", State::Released, Role::Approver}};
    });
    EXPECT_NE(ErrorOf([&] { vault->SetStage(editor, {screw}, "Unknown", {}); }), "");
    vault->SetStage(editor, {screw}, "waiting for a quote", "Asked two");
    EXPECT_EQ(At(screw).stage, "Waiting for a Quote");
    EXPECT_EQ(At(screw).state, State::InWork);
    EXPECT_EQ(vault->Search("quote").size(), 1U);
    vault->SetStage(editor, {screw}, {}, {});
    EXPECT_EQ(At(screw).stage, "");

    EXPECT_NE(ErrorOf([&] { vault->SetStage(editor, {screw}, "First Series", {}); }), "");
    vault->SetStage(approver, {screw}, "First Series", "Go");
    EXPECT_EQ(At(screw).state, State::Released);
    EXPECT_EQ(At(screw).stage, "First Series");
    EXPECT_NE(ErrorOf([&] { vault->CheckOut(editor, {screw}, "PC"); }), "") << "it is released like any other";
    vault->Revise(editor, {screw}, {});
    EXPECT_EQ(At(screw).stage, "") << "another state";
}

TEST_F(VaultRulesTest, StatesAndPatternsNeedDifferentNames) {
    const auto refused = [this](const std::function<void(VaultSettings&)>& change) { return !ErrorOf([&] { Set(change); }).empty(); };
    EXPECT_TRUE(refused([](auto& s) { s.stages = {{"released", State::InWork, Role::Editor}}; }));
    EXPECT_TRUE(refused([](auto& s) { s.stages = {{"A", State::InWork, Role::Editor}, {"a", State::InWork, Role::Editor}}; }));
    EXPECT_TRUE(refused([](auto& s) { s.stages = {{"", State::InWork, Role::Editor}}; }));
    EXPECT_TRUE(refused([](auto& s) { s.stages = {{"A", State::InWork, Role::Viewer}}; }));
    EXPECT_TRUE(refused([](auto& s) { s.numbers = {"P-#", 1}; s.numberRules = {{{"P-#", 1}, kPartType, 0}}; }));
    EXPECT_TRUE(refused([](auto& s) { s.numberRules = {{{"", 1}, kPartType, 0}}; }));
    EXPECT_TRUE(refused([](auto& s) { s.numberRules = {{{"A-#", 1}, "Car", 0}}; }));
}

TEST_F(VaultRulesTest, EachPatternCountsForItself) {
    Set([](auto& settings) {
        settings.numbers = {"P-##", 1};
        settings.numberRules = {{{"A-##", 5}, kAssemblyType, 0}};
    });
    EXPECT_EQ(vault->TakeNumbers(editor, 2, "A-##"), (Paths{"A-05", "A-06"}));
    EXPECT_EQ(vault->TakeNumbers(editor, 1), Paths{"P-01"});
    EXPECT_NE(ErrorOf([&] { static_cast<void>(vault->TakeNumbers(editor, 1, "B-##")); }), "");
    EXPECT_EQ(vault->Settings().numberRules[0].numbers.next, 7);
}

// --- The same in Google Drive ----------------------------------------------------------------------

class SharedRulesTest : public SharedVaultTest {};

TEST_F(SharedRulesTest, FilesGetTheNumbersOfTheirKindAndFolder) {
    auto office = Open("Office");
    const Id motors = office.client->AddFolder(0, "Motors");
    auto settings = office.client->Settings();
    settings.numbers = {"P-##", 1};
    settings.numberRules = {{{"M-##", 1}, {}, motors}, {{"A-##", 1}, kAssemblyType, 0}};
    office.client->ChangeSettings(settings);
    const fs::path own = Home("own");
    SaveModel(own / "screw.SPARK", Model(1));
    SaveModel(own / "pump.SPARKS", Model(2, {"screw.SPARK"}));
    SaveModel(own / "rotor.SPARK", Model(3));
    Add(office, {own / "pump.SPARKS"});
    office.files->Add(office.files->PlanAdd({own / "rotor.SPARK"}, "motors"), {}, false);
    EXPECT_EQ(NumberOf(office, "screw.SPARK"), "P-01");
    EXPECT_EQ(NumberOf(office, "pump.SPARKS"), "A-01");
    EXPECT_EQ(NumberOf(office, "Motors/rotor.SPARK"), "M-01");
}

TEST_F(SharedRulesTest, AnArchivedFolderIsClosedOnEveryDevice) {
    auto office = Open("Office");
    const Id motors = office.client->AddFolder(0, "Old");
    office.client->SetArchived(motors, true);
    auto laptop = Open("Laptop");
    ASSERT_EQ(laptop.client->Archive().size(), 1U);
    EXPECT_NE(ErrorOf([&] { static_cast<void>(laptop.client->AddFolder(motors, "New")); }), "");
    EXPECT_NE(ErrorOf([&] { laptop.client->RenameFolder(motors, "Older"); }), "");
    EXPECT_NE(ErrorOf([&] { laptop.client->DeleteFolder(motors); }), "");
    laptop.client->SetArchived(motors, false);
    static_cast<void>(laptop.client->AddFolder(motors, "New"));
}

} // namespace
