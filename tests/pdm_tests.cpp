#include "database.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/package/revisions.hpp"
#include "spark3d/services/pdm/vault_client.hpp"
#include "spark3d/services/pdm/vault_server.hpp"
#include "spark3d/services/pdm/workspace.hpp"

#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QProcess>
#include <QSslSocket>
#include <QTemporaryDir>
#include <QLockFile>
#include <QThread>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <future>
#include <memory>
#include <thread>

using namespace spark3d::services::pdm;
namespace fs = std::filesystem;

namespace {

fs::path ToPath(const QString& text) {
    return fs::path(text.toStdU16String());
}

std::string Contents(const fs::path& path) {
    QFile file(QString::fromStdU16String(path.u16string()));
    return file.open(QIODevice::ReadOnly) ? file.readAll().toStdString() : "<missing>";
}

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    QFile file(QString::fromStdU16String(path.u16string()));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly)) << path;
    file.write(QByteArray::fromStdString(text));
}

bool IsWritable(const fs::path& path) {
    return (fs::status(path).permissions() & fs::perms::owner_write) != fs::perms::none;
}

/// The text of the error, or nothing when none came.
template <typename Run>
std::string ErrorOf(Run&& run) {
    try {
        run();
    } catch (const VaultError& error) {
        return error.what();
    }
    return {};
}

#define EXPECT_REFUSED(expression, part)                                       \
    do {                                                                       \
        const std::string reason = ErrorOf([&] { static_cast<void>(expression); }); \
        EXPECT_FALSE(reason.empty());                                          \
        EXPECT_NE(reason.find(part), std::string::npos) << reason;             \
    } while (false)

// --- The vault itself -------------------------------------------------------------------------------

class VaultTest : public testing::Test {
protected:
    void SetUp() override {
        Vault::Create(Folder(), "Test vault", "Admin", "long password");
        vault = std::make_unique<Vault>(Folder());
    }

    fs::path Folder() const { return ToPath(folder.filePath(QStringLiteral("vault"))); }

    std::string Store(const std::string& text) {
        const std::string hash = QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
        const fs::path upload = vault->IncomingFolder() / "upload";
        Write(upload, text);
        vault->AcceptContent(upload, hash);
        return hash;
    }

    Id Add(const std::string& path, const std::string& text, std::vector<std::string> uses = {}) {
        return vault->CommitFiles(editor, {{{0, 0, path, Store(text), std::move(uses), {}}}, "First", false, "PC"}).front();
    }

    void Change(Id file, const std::string& text, std::vector<std::string> uses = {}) {
        vault->CheckOut(editor, {file}, "PC");
        vault->CommitFiles(editor, {{{file, Get(file).version, {}, Store(text), std::move(uses), {}}}, "Changed", false, "PC"});
    }

    FileInfo Get(Id file) { return vault->Files({file}).at(0); }

    QTemporaryDir folder;
    std::unique_ptr<Vault> vault;
    const Vault::User admin{"Admin", Role::Administrator};
    const Vault::User approver{"Ada", Role::Approver};
    const Vault::User editor{"Ed", Role::Editor};
    const Vault::User other{"Otto", Role::Editor};
    const Vault::User viewer{"Vera", Role::Viewer};
};

TEST_F(VaultTest, KeepsEveryVersion) {
    const Id part = Add("Pump/housing.spark3d", "one");
    Change(part, "two");
    Change(part, "three");
    const auto details = vault->Details(part);
    EXPECT_EQ(details.file.version, 3);
    EXPECT_EQ(details.file.path, "Pump/housing.spark3d");
    ASSERT_EQ(details.versions.size(), 3U);
    EXPECT_EQ(details.versions[2].comment, "First");
    EXPECT_EQ(details.versions[0].author, "Ed");
    const auto old = vault->FetchList({part}, 1);
    ASSERT_EQ(old.size(), 1U);
    EXPECT_EQ(Contents(vault->ContentPath(old[0].content)), "one");
    EXPECT_REFUSED(vault->FetchList({part}, 9), "does not have version 9");

    vault->RollBack(editor, part, 1, "It was better");
    EXPECT_EQ(Get(part).version, 4);
    EXPECT_EQ(Contents(vault->ContentPath(Get(part).content)), "one");
    EXPECT_EQ(Get(part).comment, "Back to version 1: It was better");
    // Everything is there after a restart.
    vault = std::make_unique<Vault>(Folder());
    EXPECT_EQ(Get(part).version, 4);
}

TEST_F(VaultTest, OnlyOneUserChangesAFileAtATime) {
    const Id part = Add("part.spark3d", "one");
    EXPECT_REFUSED(vault->CommitFiles(editor, {{{part, 1, {}, Store("two"), {}, {}}}, {}, false, "PC"}), "not checked out");
    vault->CheckOut(editor, {part}, "PC");
    EXPECT_EQ(Get(part).checkedOutBy, "Ed");
    vault->CheckOut(editor, {part}, "PC"); // Again does no harm.
    EXPECT_REFUSED(vault->CheckOut(editor, {part}, "Laptop"), "on the computer PC");
    EXPECT_REFUSED(vault->CheckOut(other, {part}, "PC 2"), "checked out by Ed");
    EXPECT_REFUSED(vault->CommitFiles(other, {{{part, 1, {}, Store("two"), {}, {}}}, {}, false, "PC"}), "checked out by Ed");
    EXPECT_REFUSED(vault->UndoCheckOut(other, {part}), "Only that user or an administrator");
    EXPECT_REFUSED(vault->CommitFiles(editor, {{{part, 0, {}, Store("two"), {}, {}}}, {}, false, "PC"}), "newer version");
    EXPECT_EQ(Get(part).version, 1);
    vault->UndoCheckOut(admin, {part});
    EXPECT_EQ(Get(part).checkedOutBy, "");
    // Contents that did not change make no version.
    vault->CheckOut(other, {part}, "PC 2");
    vault->CommitFiles(other, {{{part, 1, {}, Store("one"), {}, {}}}, {}, false, "PC 2"});
    EXPECT_EQ(Get(part).version, 1);
    EXPECT_EQ(Get(part).checkedOutBy, "");
}

TEST_F(VaultTest, ACheckOutOfSeveralFilesIsAllOrNothing) {
    const Id a = Add("a.spark3d", "a");
    const Id b = Add("b.spark3d", "b");
    vault->CheckOut(other, {b}, "PC 2");
    EXPECT_REFUSED(vault->CheckOut(editor, {a, b}, "PC"), "b.spark3d is checked out by Otto");
    EXPECT_EQ(Get(a).checkedOutBy, "");
}

TEST_F(VaultTest, KnowsWhatUsesWhat) {
    const Id bolt = Add("parts/bolt.spark3d", "bolt");
    const Id pump = Add("pump.spark3d", "pump", {"parts/bolt.spark3d"});
    ASSERT_EQ(vault->Details(pump).uses.size(), 1U);
    ASSERT_EQ(vault->Details(bolt).usedIn.size(), 1U);
    EXPECT_EQ(vault->Details(bolt).usedIn[0].path, "pump.spark3d");
    EXPECT_REFUSED(Add("bad.spark3d", "bad", {"parts/nut.spark3d"}), "uses parts/nut.spark3d, which is not in the vault");
    EXPECT_TRUE(vault->FilesAt({"bad.spark3d"}).empty()); // Nothing of a refused commit stays.

    Change(bolt, "better bolt");
    const auto latest = vault->FetchList({pump});
    ASSERT_EQ(latest.size(), 2U);
    EXPECT_EQ(latest[1].version, 2);
    const auto built = vault->FetchList({pump}, 1);
    ASSERT_EQ(built.size(), 2U);
    EXPECT_EQ(built[1].version, 1); // The bolt that the pump had then

    EXPECT_REFUSED(vault->DeleteFiles(editor, {bolt}), "pump.spark3d uses it");
    vault->DeleteFiles(editor, {bolt, pump}); // Together they may go.
    EXPECT_EQ(vault->DeletedFiles().size(), 2U);
    EXPECT_REFUSED(vault->RestoreFile(editor, pump), "Restore parts/bolt.spark3d first");
    vault->RestoreFile(editor, bolt);
    vault->RestoreFile(editor, pump);
    EXPECT_EQ(Get(pump).version, 1);
}

TEST_F(VaultTest, ReleasedFilesStayAsTheyAre) {
    const Id bolt = Add("bolt.spark3d", "bolt");
    const Id pump = Add("pump.spark3d", "pump", {"bolt.spark3d"});
    Change(bolt, "better bolt");
    EXPECT_EQ(Get(pump).revision, "A");
    vault->SetState(editor, {pump, bolt}, State::InReview, "Please look");
    EXPECT_REFUSED(vault->CheckOut(editor, {pump}, "PC"), "In Review");
    EXPECT_REFUSED(vault->SetState(editor, {pump}, State::Released, {}), "needs the role Approver");
    EXPECT_REFUSED(vault->SetState(approver, {pump}, State::Released, {}), "uses bolt.spark3d, which is In Review");
    vault->SetState(approver, {pump, bolt}, State::Released, "Good");
    EXPECT_EQ(Get(pump).state, State::Released);
    EXPECT_TRUE(vault->Details(pump).versions[0].released);
    EXPECT_EQ(vault->FetchList({pump}, 1)[1].version, 2); // As it was approved
    EXPECT_REFUSED(vault->CheckOut(editor, {pump}, "PC"), "Choose New Revision");
    EXPECT_REFUSED(vault->RollBack(editor, bolt, 1, {}), "Released");
    EXPECT_REFUSED(vault->RenameFile(editor, pump, "other.spark3d"), "Released");
    EXPECT_REFUSED(vault->DeleteFiles(editor, {pump}), "needs the role Administrator");
    EXPECT_REFUSED(vault->SetState(approver, {pump}, State::InWork, {}), "cannot become In Work");

    vault->Revise(editor, {bolt}, "Longer");
    EXPECT_EQ(Get(bolt).revision, "B");
    EXPECT_EQ(Get(bolt).state, State::InWork);
    Change(bolt, "longer bolt");
    EXPECT_EQ(vault->Details(bolt).versions[0].revision, "B");
    EXPECT_FALSE(vault->Details(bolt).versions[0].released);
    EXPECT_EQ(vault->FetchList({pump}, 1)[1].version, 2);
    vault->SetState(approver, {pump}, State::Obsolete, {});
    EXPECT_REFUSED(vault->CheckOut(editor, {pump}, "PC"), "Obsolete");
}

TEST_F(VaultTest, RolesLimitWhatUsersDo) {
    const Id part = Add("part.spark3d", "one");
    EXPECT_REFUSED(vault->CheckOut(viewer, {part}, "PC"), "needs the role Editor");
    EXPECT_REFUSED(vault->DeleteFiles(viewer, {part}), "needs the role Editor");
    EXPECT_REFUSED(vault->SetState(viewer, {part}, State::InReview, {}), "needs the role Editor");
    EXPECT_REFUSED(vault->AddUser(approver, {"New", Role::Administrator, true}, "long password"), "needs the role Administrator");
    EXPECT_REFUSED(vault->SetPassword(editor, "Admin", "long password"), "needs the role Administrator");
}

TEST_F(VaultTest, UsersSignInWithTheirPassword) {
    EXPECT_TRUE(vault->SignIn("admin", "long password")); // The case of a name does not matter.
    EXPECT_FALSE(vault->SignIn("Admin", "Long password"));
    EXPECT_FALSE(vault->SignIn("Nobody", "long password"));
    EXPECT_REFUSED(vault->AddUser(admin, {"Ed", Role::Editor, true}, "short"), "at least 8 characters");
    vault->AddUser(admin, {"Ed", Role::Editor, true}, "password of Ed");
    EXPECT_REFUSED(vault->AddUser(admin, {"ED", Role::Editor, true}, "password of Ed"), "already");
    ASSERT_TRUE(vault->SignIn("Ed", "password of Ed"));
    vault->SetPassword(editor, "Ed", "another password");
    EXPECT_FALSE(vault->SignIn("Ed", "password of Ed"));
    vault->ChangeUser(admin, {"Ed", Role::Editor, false});
    EXPECT_FALSE(vault->SignIn("Ed", "another password"));
    EXPECT_REFUSED(vault->ChangeUser(admin, {"Admin", Role::Viewer, true}), "at least one administrator");
    EXPECT_REFUSED(vault->ChangeUser(admin, {"Admin", Role::Administrator, false}), "at least one administrator");
    EXPECT_EQ(Contents(Folder() / "vault.db").find("another password"), std::string::npos);
}

TEST_F(VaultTest, NamesWorkOnEverySystem) {
    for (const char* name : {"", "..", ".", "a/b", "a\\b", "C:", "nul", "NUL.spark3d", "com1.txt", "end.", "end ", "new\nline", "what?"}) {
        EXPECT_TRUE(NameProblem(name)) << name;
    }
    EXPECT_FALSE(NameProblem("Gehäuse 2 (neu).spark3d"));
    EXPECT_FALSE(NameProblem("console.spark3d"));
    EXPECT_REFUSED(Add("../outside.spark3d", "x"), "must not");
    EXPECT_REFUSED(Add("/top.spark3d", "x"), "Enter a name");
    Add("Part.spark3d", "x");
    EXPECT_REFUSED(Add("PART.spark3d", "y"), "already"); // Windows would mix them up.
    Add("Folder/x.spark3d", "x");
    EXPECT_REFUSED(Add("folder", "y"), "already");
}

TEST_F(VaultTest, RevisionLettersSkipTheConfusingOnes) {
    EXPECT_EQ(NextRevision("A"), "B");
    EXPECT_EQ(NextRevision("H"), "J");
    EXPECT_EQ(NextRevision("Y"), "AA");
    EXPECT_EQ(NextRevision("AY"), "BA");
    EXPECT_EQ(NextRevision("YY"), "AAA");
}

TEST_F(VaultTest, SearchLooksAtNamesAndProperties) {
    vault->CommitFiles(editor, {{{0, 0, "Pump/housing.spark3d", Store("a"), {}, {{"Material", "Aluminum 6061"}}}}, {}, false, "PC"});
    Add("Pump/cover.spark3d", "b");
    EXPECT_EQ(vault->Search("pump").size(), 2U);
    ASSERT_EQ(vault->Search("ALUMINUM pump").size(), 1U);
    EXPECT_EQ(vault->Search("aluminum")[0].properties.at("Material"), "Aluminum 6061");
    EXPECT_TRUE(vault->Search("steel").empty());
}

TEST_F(VaultTest, SearchFindsCommentsOfAllVersions) {
    const Id file = Add("drone.spark3d", "one"); // With the comment "First"
    Add("other.spark3d", "x");
    vault->CheckOut(editor, {file}, "PC");
    vault->CommitFiles(editor, {{{file, 1, {}, Store("two"), {}, {}}}, "Added the wiring harness", false, "PC"});
    ASSERT_EQ(vault->Search("harness").size(), 1U);
    EXPECT_EQ(vault->Search("DRONE wiring").size(), 1U);
    EXPECT_EQ(vault->Search("first drone").size(), 1U) << "the comment of an older version";
    EXPECT_TRUE(vault->Search("other harness").empty());
}

TEST_F(VaultTest, ListsWhichFilesUseModels) {
    vault->CommitFiles(editor, {{{0, 0, "part.spark3d", Store("a"), {"sizes.xlsx"}, {}},
                                 {0, 0, "sizes.xlsx", Store("b"), {}, {}},
                                 {0, 0, "frame.spark3d", Store("c"), {"part.spark3d"}, {}}}, {}, false, "PC"});
    std::map<std::string, bool> uses;
    for (const auto& file : vault->FilesIn(0)) {
        uses[file.name] = file.usesModels;
    }
    EXPECT_EQ(uses, (std::map<std::string, bool>{{"part.spark3d", false}, {"sizes.xlsx", false}, {"frame.spark3d", true}}));
}

TEST_F(VaultTest, FoldersAreMadeRenamedAndDeleted) {
    const Id top = vault->AddFolder(editor, 0, "Old");
    vault->AddFolder(editor, top, "Inner");
    EXPECT_REFUSED(vault->AddFolder(editor, 0, "old"), "already");
    EXPECT_REFUSED(vault->DeleteFolder(editor, top), "not empty");
    const Id part = Add("Old/Inner/part.spark3d", "x");
    vault->RenameFolder(editor, top, "New");
    EXPECT_EQ(Get(part).path, "New/Inner/part.spark3d");
    vault->MoveFile(editor, part, 0);
    EXPECT_EQ(Get(part).path, "part.spark3d");
    vault->RenameFile(editor, part, "Part 2.spark3d");
    EXPECT_REFUSED(vault->RenameFile(editor, part, "part.txt"), "ending");
    EXPECT_EQ(Get(part).name, "Part 2.spark3d");
}

TEST_F(VaultTest, ABackupIsAVaultOfItsOwn) {
    const Id part = Add("part.spark3d", "one");
    const fs::path backup = ToPath(folder.filePath(QStringLiteral("backup")));
    vault->BackUp(backup);
    Change(part, "two");
    vault->BackUp(backup); // Brings the same backup up to date.
    {
        const Vault copy(backup);
        EXPECT_EQ(copy.Files({part}).at(0).version, 2);
        EXPECT_EQ(Contents(copy.ContentPath(copy.FetchList({part}, 1)[0].content)), "one");
        EXPECT_TRUE(copy.SignIn("Admin", "long password"));
    }
    const fs::path foreign = ToPath(folder.filePath(QStringLiteral("foreign")));
    Vault::Create(foreign, "Another", "Admin", "long password");
    EXPECT_REFUSED(vault->BackUp(foreign), "another vault");
    Write(ToPath(folder.filePath(QStringLiteral("papers/letter.txt"))), "Dear");
    EXPECT_REFUSED(vault->BackUp(ToPath(folder.filePath(QStringLiteral("papers")))), "must be empty");
}

TEST_F(VaultTest, AViewIsSharedByItsLink) {
    const std::string content = Store("a picture of the pump");
    EXPECT_REFUSED(vault->ShareView({"Vera", Role::Viewer}, "Pump", content, 7), "needs the role Editor");
    EXPECT_REFUSED(vault->ShareView({"Ed", Role::Editor}, "Pump", std::string(64, 'a'), 7), "did not arrive");
    EXPECT_REFUSED(vault->ShareView({"Ed", Role::Editor}, " ", content, 7), "a name");
    const auto view = vault->ShareView({"Ed", Role::Editor}, "Pump", content, 7);
    EXPECT_EQ(view.token.size(), 64U);
    EXPECT_NE(vault->ShareView({"Ed", Role::Editor}, "Pump again", content, 0).token, view.token);
    ASSERT_TRUE(vault->FindSharedView(view.token));
    EXPECT_FALSE(vault->FindSharedView(std::string(64, '0')));
    EXPECT_EQ(Contents(vault->SharedViewPath(view.token)), "a picture of the pump");

    vault->AddViewComment(view.token, {0, "Guest\n", "Too \u202ethin\u0007 here", 0, "{\"strokes\":[]}"});
    EXPECT_REFUSED(vault->AddViewComment(view.token, {0, "", "Hello", 0, ""}), "your name");
    EXPECT_REFUSED(vault->AddViewComment(view.token, {0, "Guest", " ", 0, ""}), "Write a comment");
    EXPECT_REFUSED(vault->AddViewComment(view.token, {0, "Guest", std::string(5000, 'x'), 0, ""}), "too long");
    EXPECT_REFUSED(vault->AddViewComment(view.token, {0, "Guest", "Hi", 0, std::string(30000, 'x')}), "too large");
    const auto comments = vault->FindSharedView(view.token)->comments;
    ASSERT_EQ(comments.size(), 1U);
    EXPECT_EQ(comments[0].name, "Guest");
    EXPECT_EQ(comments[0].text, "Too thin here");
    EXPECT_EQ(comments[0].mark, "{\"strokes\":[]}");

    // Each visitor gets all comments, so they have a limit together.
    const auto large = vault->ShareView({"Ed", Role::Editor}, "Large", content, 7);
    int count = 0;
    try {
        for (; count < 1000; ++count) {
            vault->AddViewComment(large.token, {0, "Guest", "", 0, std::string(20000, 'x')});
        }
    } catch (const VaultError& problem) {
        EXPECT_NE(std::string(problem.what()).find("full"), std::string::npos) << problem.what();
    }
    EXPECT_GT(count, 200);
    EXPECT_LT(count, 220);
    vault->DeleteSharedView({"Ed", Role::Editor}, large.id);

    // A backup takes the views along.
    const fs::path place = ToPath(folder.filePath(QStringLiteral("backup of views")));
    vault->BackUp(place);
    {
        const Vault copy(place);
        EXPECT_EQ(Contents(copy.SharedViewPath(view.token)), "a picture of the pump");
    }

    EXPECT_REFUSED(vault->DeleteViewComment({"Otto", Role::Editor}, comments[0].id), "Only Ed");
    vault->DeleteViewComment({"Ed", Role::Editor}, comments[0].id);
    EXPECT_TRUE(vault->FindSharedView(view.token)->comments.empty());
    EXPECT_REFUSED(vault->DeleteSharedView({"Otto", Role::Editor}, view.id), "Only Ed");
    vault->DeleteSharedView({"Admin", Role::Administrator}, view.id);
    EXPECT_FALSE(vault->FindSharedView(view.token));
    EXPECT_TRUE(vault->HasContent(content)) << "the other view still needs it";
    vault->DeleteSharedView({"Ed", Role::Editor}, vault->SharedViews({"Ed", Role::Editor}).at(0).id);
    EXPECT_FALSE(vault->HasContent(content));
}

TEST_F(VaultTest, AnEndedViewIsDeletedForGood) {
    const Vault::User ed{"Ed", Role::Editor};
    const Vault::User otto{"Otto", Role::Editor};
    const std::string content = Store("the secret pump");
    const auto view = vault->ShareView(ed, "Pump", content, 1);
    const auto open = vault->ShareView(ed, "Open", content, 0);
    vault->AddViewComment(view.token, {0, "Guest", "remarkable-comment", 0, ""});
    const std::string file = (Folder() / "vault.db").string();
    Database(file).Run("UPDATE shared_views SET expires = 5 WHERE id = ?", view.id);

    // It opens for nobody, and only those who may delete it see that it is still there.
    EXPECT_FALSE(vault->FindSharedView(view.token));
    EXPECT_EQ(vault->SharedViews(otto).size(), 1U);
    EXPECT_EQ(vault->SharedViews({"Ed", Role::Viewer}).size(), 1U);
    ASSERT_EQ(vault->SharedViews(ed).size(), 2U);
    const auto ended = vault->SharedViews(admin).at(1);
    EXPECT_EQ(ended.name, "Pump");
    EXPECT_TRUE(ended.token.empty());
    EXPECT_EQ(ended.comments.size(), 1U);

    EXPECT_REFUSED(vault->DeleteSharedView(otto, view.id), "Only Ed");
    vault->DeleteSharedView(admin, view.id);
    EXPECT_EQ(vault->SharedViews(admin).size(), 1U);
    EXPECT_TRUE(vault->HasContent(content)) << "the open view still needs it";
    for (const char* end : {"", "-wal"}) {
        const fs::path part = file + end;
        EXPECT_TRUE(!fs::exists(part) || Contents(part).find("remarkable-comment") == std::string::npos) << end;
    }

    // A model that cannot be removed now goes the next time. A folder in its place stands for a file in use.
    fs::remove(vault->ContentPath(content));
    fs::create_directories(vault->ContentPath(content) / "in use");
    vault->DeleteSharedView(ed, open.id);
    EXPECT_TRUE(fs::exists(vault->ContentPath(content)));
    fs::remove(vault->ContentPath(content) / "in use");
    vault.reset();
    vault = std::make_unique<Vault>(Folder());
    EXPECT_FALSE(fs::exists(vault->ContentPath(content)));
}

TEST_F(VaultTest, EndedViewsAreDeletedAfterThirtyDays) {
    const Vault::User ed{"Ed", Role::Editor};
    const Id pump = Add("pump.spark3d", "the pump itself");
    const std::string content = Store("a look at the pump");
    const auto ended = vault->ShareView(ed, "Ended", content, 7);
    const auto later = vault->ShareView(ed, "Later", Store("another look"), 8);
    const auto endless = vault->ShareView(ed, "Endless", Store("a look for ever"), 0);
    const auto same = vault->ShareView(ed, "The file of the pump", Get(pump).content, 7); // A model that is in the vault too
    vault->AddViewComment(ended.token, {0, "Guest", "remarkable-comment", 0, ""});

    const std::int64_t limit = std::max(ended.expires, same.expires) + 30 * 86400;
    EXPECT_EQ(vault->DeleteOldViews(ended.expires), 0);
    EXPECT_EQ(vault->DeleteOldViews(std::min(ended.expires, same.expires) + 30 * 86400 - 1), 0) << "one second too early";
    EXPECT_EQ(vault->SharedViews(admin).size(), 4U);
    EXPECT_TRUE(vault->HasContent(content));
    EXPECT_EQ(vault->DeleteOldViews(limit), 2);
    const auto left = vault->SharedViews(admin);
    ASSERT_EQ(left.size(), 2U);
    EXPECT_EQ(left[0].id, endless.id);
    EXPECT_EQ(left[1].id, later.id);
    EXPECT_FALSE(vault->HasContent(content));
    EXPECT_EQ(Contents(vault->ContentPath(Get(pump).content)), "the pump itself") << "files of the vault stay";
    for (const char* end : {"", "-wal"}) {
        const fs::path part = (Folder() / "vault.db").string() + end;
        EXPECT_TRUE(!fs::exists(part) || Contents(part).find("remarkable-comment") == std::string::npos) << end;
    }

    EXPECT_EQ(vault->DeleteOldViews(limit + 100LL * 365 * 86400), 1);
    ASSERT_EQ(vault->SharedViews(admin).size(), 1U) << "one without an end stays";
    EXPECT_EQ(Contents(vault->SharedViewPath(endless.token)), "a look for ever");
}

TEST_F(VaultTest, TheServerDeletesOldViewsWhenItStarts) {
    const auto old = vault->ShareView({"Ed", Role::Editor}, "Old", Store("old look"), 1);
    const auto recent = vault->ShareView({"Ed", Role::Editor}, "Recent", Store("recent look"), 1);
    const std::int64_t now = old.time;
    {
        Database database((Folder() / "vault.db").string());
        database.Run("UPDATE shared_views SET expires = ? WHERE id = ?", now - 31 * std::int64_t{86400}, old.id);
        database.Run("UPDATE shared_views SET expires = ? WHERE id = ?", now - 29 * std::int64_t{86400}, recent.id);
    }
    vault.reset();
    VaultServer server(Folder());
    const auto left = server.Files().SharedViews(admin);
    ASSERT_EQ(left.size(), 1U);
    EXPECT_EQ(left[0].id, recent.id);
}

TEST_F(VaultTest, ShapesBelongToContents) {
    const Id bolt = Add("Parts/bolt.spark3d", "bolt");
    Add("Parts/letter.txt", "letter");
    const auto shapes = vault->Shapes({".spark3d"});
    ASSERT_EQ(shapes.size(), 1U);
    EXPECT_EQ(shapes[0].file, bolt);
    EXPECT_EQ(shapes[0].path, "Parts/bolt.spark3d");
    EXPECT_TRUE(shapes[0].shape.empty());
    EXPECT_REFUSED(vault->StoreShapes({"Vera", Role::Viewer}, {{shapes[0].content, "round"}}), "needs the role Editor");
    vault->StoreShapes({"Ed", Role::Editor}, {{shapes[0].content, "round"}, {std::string(64, 'a'), "unknown"}});
    EXPECT_EQ(vault->Shapes({".spark3d"})[0].shape, "round");
    vault->DeleteFiles({"Ed", Role::Editor}, {bolt});
    EXPECT_TRUE(vault->Shapes({".spark3d"}).empty());
}

TEST_F(VaultTest, ContentsHaveOnlyTheirOwnNames) {
    EXPECT_REFUSED(vault->ContentPath("../vault.db"), "not the name");
    EXPECT_REFUSED(vault->ContentPath(std::string(64, 'G')), "not the name");
}

// --- Over the network ---------------------------------------------------------------------------------

class ServerTest : public testing::Test {
protected:
    void SetUp() override {
        const fs::path place = ToPath(folder.filePath(QStringLiteral("vault")));
        Vault::Create(place, "Shop", "Admin", "long password");
        // On its own thread, because the client waits for the answers.
        thread.start();
        QMetaObject::invokeMethod(&context, [&]() {
            server = new VaultServer(place);
            server->Files().AddUser({"Admin", Role::Administrator}, {"Ed", Role::Editor, true}, "password of Ed");
            server->Files().AddUser({"Admin", Role::Administrator}, {"Otto", Role::Editor, true}, "password of Otto");
            server->Files().AddUser({"Admin", Role::Administrator}, {"Vera", Role::Viewer, true}, "password of Vera");
            server->Listen(0, false);
            address = {QStringLiteral("127.0.0.1"), server->Port(), server->CertificateFingerprint()};
        }, Qt::BlockingQueuedConnection);
    }

    void TearDown() override {
        QMetaObject::invokeMethod(&context, [&]() { delete server; }, Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
    }

    struct Person {
        Person(const ServerAddress& address, const std::string& name, const fs::path& root) : client(address) {
            about = client.Connect();
            client.SignIn(name, "password of " + name);
            files = std::make_unique<Workspace>(client, about, root, "PC of " + name);
        }
        VaultClient client;
        VaultClient::About about;
        std::unique_ptr<Workspace> files;
        FileInfo At(const std::string& path) { return client.FilesAt({path}).at(0); }
        LocalState State(const std::string& path) { return files->StateOf(At(path)); }
    };

    Person Join(const std::string& name) { return Person(address, name, Root(name)); }
    fs::path Root(const std::string& name) const { return ToPath(folder.filePath(QStringLiteral("copies/") + QString::fromStdString(name))); }

    /// A block, or an assembly of the parts in `uses`.
    void Save(const fs::path& path, double height, const std::vector<fs::path>& uses = {}) {
        using namespace spark3d::document;
        fs::create_directories(spark3d::package::HomeOf(path));
        DocumentSession session;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{"dx", 10}, {"dy", 10}, {"dz", height}};
        ASSERT_TRUE(session.AddFeature(box).ok);
        ComponentLibrary library;
        for (const auto& use : uses) {
            FeatureNode part;
            part.type = FeatureType::Component;
            part.componentFile = ComponentFileName(use);
            part.component = library.Load(part.componentFile);
            const auto added = session.AddFeature(part);
            ASSERT_TRUE(added.ok) << added.error;
        }
        auto state = session.ExportState();
        state.properties["material"] = "Steel";
        const auto saved = SaveDocument(state, path);
        ASSERT_TRUE(saved.ok) << saved.error;
    }

    QTemporaryDir folder;
    QThread thread;
    struct Context : QObject {
        explicit Context(QThread& to) { moveToThread(&to); }
    } context{thread};
    VaultServer* server = nullptr;
    ServerAddress address;
};

TEST_F(ServerTest, ItNeedsAPassword) {
    VaultClient client(address);
    EXPECT_EQ(client.Connect().name, "Shop");
    EXPECT_REFUSED(client.Folders(), "Sign in");
    EXPECT_REFUSED(client.SignIn("Ed", "wrong password"), "is wrong");
    EXPECT_EQ(client.SignIn("ed", "password of Ed").name, "Ed");
    EXPECT_TRUE(client.Folders().empty());
    EXPECT_REFUSED(client.AddUser({"New", Role::Editor, true}, "long password"), "needs the role Administrator");
    client.SignOut();
    EXPECT_REFUSED(client.Folders(), "Sign in");
}

TEST_F(ServerTest, GuessingPasswordsIsSlow) {
    VaultClient client(address);
    for (int i = 0; i < 5; ++i) {
        EXPECT_REFUSED(client.SignIn("Ed", "guess"), "");
    }
    EXPECT_REFUSED(client.SignIn("Ed", "password of Ed"), "too many wrong passwords");
}

TEST_F(ServerTest, GuessingFromManyAddressesIsSlow) {
    const auto signIn = [&](int from, const std::string& name, const std::string& password) {
        QSslSocket socket;
        socket.setPeerVerifyMode(QSslSocket::VerifyNone);
        EXPECT_TRUE(socket.bind(QHostAddress(QStringLiteral("127.0.0.%1").arg(from))));
        socket.connectToHostEncrypted(address.host, static_cast<quint16>(address.port));
        EXPECT_TRUE(socket.waitForEncrypted(10000)) << socket.errorString().toStdString();
        const std::string body = R"({"user":")" + name + R"(","password":")" + password + "\"}";
        socket.write(QByteArray::fromStdString("POST /api/sign-in HTTP/1.1\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body));
        QByteArray answer;
        while (!answer.contains("\r\n\r\n") && socket.waitForReadyRead(10000)) {
            answer += socket.readAll();
        }
        return answer.left(12).toStdString();
    };
    for (int i = 0; i < 20; ++i) {
        ASSERT_EQ(signIn(2 + i / 4, i % 2 == 0 ? "Ed" : "ED", "guess"), "HTTP/1.1 401") << i;
    }
    EXPECT_EQ(signIn(9, "Ed", "password of Ed"), "HTTP/1.1 429");
    EXPECT_EQ(signIn(9, "Otto", "password of Otto"), "HTTP/1.1 200") << "the others are not affected";
}

TEST_F(ServerTest, GuessingTheOldPasswordIsSlow) {
    auto ed = Join("Ed");
    for (int i = 0; i < 5; ++i) {
        EXPECT_REFUSED(ed.client.SetPassword("Ed", "a guess", "another password"), "old password is wrong");
    }
    EXPECT_REFUSED(ed.client.SetPassword("ED", "password of Ed", "another password"), "too many wrong passwords");
    EXPECT_NO_THROW(static_cast<void>(Join("Ed"))) << "signing in still works";
}

TEST_F(ServerTest, AnotherCertificateIsRefused) {
    EXPECT_EQ(VaultClient::AskFingerprint(address), address.fingerprint);
    ServerAddress wrong = address;
    wrong.fingerprint.replace(0, 4, QStringLiteral("0000"));
    VaultClient client(wrong);
    try {
        client.Connect();
        ADD_FAILURE() << "it connected";
    } catch (const VaultError& error) {
        EXPECT_EQ(error.What(), VaultError::Kind::Certificate) << error.what();
    }
    wrong.fingerprint.clear();
    EXPECT_REFUSED(VaultClient(wrong).Connect(), "another certificate");
}

TEST_F(ServerTest, AUserWhoIsTurnedOffIsOutAtOnce) {
    auto ed = Join("Ed");
    VaultClient admin(address);
    admin.SignIn("Admin", "long password");
    admin.ChangeUser({"Ed", Role::Viewer, true});
    EXPECT_REFUSED(ed.client.AddFolder(0, "New"), "needs the role Editor");
    admin.ChangeUser({"Ed", Role::Viewer, false});
    EXPECT_REFUSED(ed.client.Folders(), "can no longer sign in");
}

TEST_F(ServerTest, ANewPasswordNeedsTheOldOneHoweverTheNameIsWritten) {
    auto ed = Join("Ed");
    auto other = Join("Ed");
    for (const char* name : {"Ed", "ED", "ed"}) {
        EXPECT_REFUSED(ed.client.SetPassword(name, "a guess", "another password"), "old password is wrong");
    }
    ed.client.SetPassword("ED", "password of Ed", "another password");
    EXPECT_NO_THROW(static_cast<void>(ed.client.Folders()));
    EXPECT_REFUSED(other.client.Folders(), "Sign in");
}

TEST_F(ServerTest, AFileOnAnotherComputerIsNotAskedFor) {
    using namespace spark3d;
    auto ed = Join("Ed");
    const std::string text = R"({"features":[{"component":"//server/parts/bolt.spark3d"}]})";
    const package::Entry entry{std::string(package::kDocumentEntry), text};
    const fs::path file = ToPath(folder.filePath(QStringLiteral("pump.spark3d")));
    Write(file, package::Write({&entry, 1}).value());
    EXPECT_REFUSED(ed.files->PlanAdd({file}, {}), "on another computer (server)");
}

TEST_F(ServerTest, StrangeRequestsDoNoHarm) {
    const auto ask = [&](const QByteArray& text) {
        QSslSocket socket;
        socket.setPeerVerifyMode(QSslSocket::VerifyNone);
        socket.connectToHostEncrypted(address.host, static_cast<quint16>(address.port));
        EXPECT_TRUE(socket.waitForEncrypted(10000)) << socket.errorString().toStdString();
        socket.write(text);
        QByteArray answer;
        while (!answer.contains("\r\n\r\n") && socket.waitForReadyRead(10000)) {
            answer += socket.readAll();
        }
        return answer.left(12).toStdString();
    };
    EXPECT_EQ(ask("GET /other HTTP/1.1\r\n\r\n"), "HTTP/1.1 404");
    EXPECT_EQ(ask("nonsense\r\n\r\n"), "HTTP/1.1 400");
    EXPECT_EQ(ask("POST /api/about HTTP/1.1\r\nContent-Length: 0\r\n\r\n"), "HTTP/1.1 200");
    EXPECT_EQ(ask("POST /api/about HTTP/1.1\r\nContent-Length: 0\r\ncontent-length: 2\r\n\r\n{}"), "HTTP/1.1 400");
    EXPECT_EQ(ask("POST /api/about HTTP/1.1\r\nAccept: a\r\nAccept: b\r\nContent-Length: 0\r\n\r\n"), "HTTP/1.1 200");
    EXPECT_EQ(ask(QByteArray(20000, 'x')), "HTTP/1.1 431");
    EXPECT_EQ(ask("POST /api/about HTTP/1.1\r\nContent-Length: -5\r\n\r\n"), "HTTP/1.1 400");
    EXPECT_EQ(ask("POST /api/about HTTP/1.1\r\nContent-Length: 99999999999\r\n\r\n"), "HTTP/1.1 413");
    EXPECT_EQ(ask("POST /api/sign-in HTTP/1.1\r\nContent-Length: 3\r\n\r\n[1]"), "HTTP/1.1 400");
    EXPECT_EQ(ask("POST /api/about HTTP/1.1\r\nOrigin: https://example.com\r\nContent-Length: 2\r\n\r\n{}"), "HTTP/1.1 403");
    EXPECT_EQ(ask("GET /content/../../vault.db HTTP/1.1\r\n\r\n"), "HTTP/1.1 401");
    EXPECT_EQ(ask("PUT /content/abc HTTP/1.1\r\nContent-Length: 3\r\n\r\nabc"), "HTTP/1.1 401");
    EXPECT_EQ(Join("Ed").about.name, "Shop"); // And it still works.
}

TEST_F(ServerTest, OnlyNamesOfContentsAreDownloaded) {
    auto ed = Join("Ed");
    const fs::path file = ToPath(folder.filePath(QStringLiteral("mine.txt")));
    Write(file, "mine");
    for (const auto& name : {std::string("../../mine.txt"), std::string(), std::string(63, 'a') + "/", std::string(64, 'A')}) {
        EXPECT_REFUSED(ed.client.Download(name, file), "not one of any contents");
    }
    EXPECT_EQ(Contents(file), "mine");
}

TEST_F(ServerTest, AWebBrowserSeesOnlySharedViews) {
    auto ed = Join("Ed");
    const fs::path file = ToPath(folder.filePath(QStringLiteral("view.bin")));
    Write(file, "the model");
    const std::string content = QCryptographicHash::hash("the model", QCryptographicHash::Sha256).toHex().toStdString();
    ed.client.Upload(file, content);
    const auto view = ed.client.ShareView("Pump <b>", content, 1);

    const QByteArray host = "Host: 127.0.0.1:" + QByteArray::number(address.port) + "\r\n";
    const auto ask = [&](const QByteArray& first, const QByteArray& fields = {}, const QByteArray& body = {}) {
        QSslSocket socket;
        socket.setPeerVerifyMode(QSslSocket::VerifyNone);
        socket.connectToHostEncrypted(address.host, static_cast<quint16>(address.port));
        EXPECT_TRUE(socket.waitForEncrypted(10000)) << socket.errorString().toStdString();
        socket.write(first + " HTTP/1.1\r\nConnection: close\r\n" + host + fields + "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        QByteArray answer;
        while (socket.state() == QAbstractSocket::ConnectedState && socket.waitForReadyRead(10000)) {
            answer += socket.readAll();
        }
        return (answer + socket.readAll()).toStdString();
    };
    const auto has = [](const std::string& answer, const char* part) { return answer.find(part) != std::string::npos; };
    const QByteArray place = "/view/" + QByteArray::fromStdString(view.token);
    const QByteArray own = "Origin: https://127.0.0.1:" + QByteArray::number(address.port) + "\r\nSec-Fetch-Site: same-origin\r\n";
    const QByteArray other = "Origin: https://example.com\r\nSec-Fetch-Site: cross-site\r\nSec-Fetch-Mode: cors\r\n";

    const auto page = ask("GET " + place, "Sec-Fetch-Site: cross-site\r\nSec-Fetch-Mode: navigate\r\n"); // A link in a mail
    EXPECT_TRUE(page.starts_with("HTTP/1.1 200")) << page;
    EXPECT_TRUE(has(page, "script-src 'self'"));
    EXPECT_FALSE(has(page, "Pump")) << "the name only comes as text";
    EXPECT_TRUE(ask("GET /view-files/viewer.js", "Sec-Fetch-Site: same-origin\r\n").starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(ask("GET /view-files/scene.js", "Sec-Fetch-Site: same-origin\r\n").starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(ask("GET /view-files/../vault.db").starts_with("HTTP/1.1 404"));
    EXPECT_TRUE(ask("GET " + place + "/model", own).ends_with("the model"));
    EXPECT_TRUE(ask("GET " + place + "/model", other).starts_with("HTTP/1.1 403"));
    EXPECT_TRUE(ask("GET " + place + "/other", own).starts_with("HTTP/1.1 404"));
    EXPECT_TRUE(ask("GET /view/" + QByteArray(64, '0')).starts_with("HTTP/1.1 404"));
    EXPECT_TRUE(ask("GET /view/").starts_with("HTTP/1.1 404"));
    EXPECT_TRUE(ask("POST /api/folders", own, "{}").starts_with("HTTP/1.1 403"));

    const QByteArray comment = R"({"name":"Guest","text":"Too thin","mark":""})";
    EXPECT_TRUE(ask("POST " + place + "/comments", other, comment).starts_with("HTTP/1.1 403"));
    EXPECT_TRUE(ask("POST " + place + "/comments", own, "[1").starts_with("HTTP/1.1 400"));
    EXPECT_TRUE(ask("POST " + place + "/comments", own, QByteArray(200000, ' ')).starts_with("HTTP/1.1 413"));
    EXPECT_TRUE(has(ask("POST " + place + "/comments", own, comment), "Too thin"));
    ASSERT_EQ(ed.client.SharedViews().at(0).comments.size(), 1U);
    std::string last;
    for (int i = 0; i < 12; ++i) {
        last = ask("POST " + place + "/comments", own, comment);
    }
    EXPECT_TRUE(last.starts_with("HTTP/1.1 429")) << last;
    ed.client.DeleteSharedView(view.id);
    EXPECT_TRUE(ask("GET " + place).starts_with("HTTP/1.1 404"));
    EXPECT_TRUE(ask("GET " + place + "/model", own).starts_with("HTTP/1.1 404"));
}

TEST_F(ServerTest, AWebBrowserUsesTheVaultOnlyWhenItMay) {
    auto ed = Join("Ed");
    const fs::path file = Root("Ed") / "note.txt";
    Write(file, "the contents");
    ed.files->Add(ed.files->PlanAdd({file}, {}), {}, false);
    const auto stored = ed.At("note.txt");
    const auto own = QByteArray("Origin: https://127.0.0.1:" + QByteArray::number(address.port) + "\r\nSec-Fetch-Site: same-origin\r\n");
    const auto ask = [&](const QByteArray& first, const QByteArray& fields, const QByteArray& body = {}) {
        QSslSocket socket;
        socket.setPeerVerifyMode(QSslSocket::VerifyNone);
        socket.connectToHostEncrypted(address.host, static_cast<quint16>(address.port));
        EXPECT_TRUE(socket.waitForEncrypted(10000)) << socket.errorString().toStdString();
        socket.write(first + " HTTP/1.1\r\nConnection: close\r\nHost: 127.0.0.1:" + QByteArray::number(address.port) + "\r\n" + fields + "Content-Length: " +
                     QByteArray::number(body.size()) + "\r\n\r\n" + body);
        QByteArray answer;
        while (socket.state() == QAbstractSocket::ConnectedState && socket.waitForReadyRead(10000)) {
            answer += socket.readAll();
        }
        return (answer + socket.readAll()).toStdString();
    };
    const auto starts = [](const std::string& answer, const char* status) { return answer.starts_with(std::string("HTTP/1.1 ") + status); };
    const QByteArray login = R"({"user":"Vera","password":"password of Vera"})";

    EXPECT_TRUE(ask("GET /", "Sec-Fetch-Site: none\r\nSec-Fetch-Mode: navigate\r\n").find("/vault-files/vault.js") != std::string::npos);
    EXPECT_TRUE(starts(ask("GET /vault-files/vault.js", own), "200"));
    EXPECT_TRUE(starts(ask("GET /vault-files/vault.db", own), "404"));
    EXPECT_TRUE(starts(ask("POST /vault-api/sign-in", own, login), "403")) << "nobody has allowed it";

    VaultClient admin(address);
    static_cast<void>(admin.Connect());
    admin.SignIn("Admin", "long password");
    auto settings = admin.Settings();
    settings.browser = true;
    admin.ChangeSettings(settings);
    EXPECT_TRUE(admin.Settings().browser);

    EXPECT_TRUE(starts(ask("POST /vault-api/sign-in", own, R"({"user":"Vera","password":"wrong"})"), "401"));
    EXPECT_TRUE(starts(ask("POST /vault-api/folders", own, "{}"), "401"));
    EXPECT_TRUE(starts(ask("POST /vault-api/sign-in", "Origin: https://example.com\r\nSec-Fetch-Site: cross-site\r\nSec-Fetch-Mode: cors\r\n", login), "403"));
    const auto welcome = ask("POST /vault-api/sign-in", own, login);
    ASSERT_TRUE(starts(welcome, "200")) << welcome;
    const auto at = welcome.find("\"token\":\"");
    ASSERT_NE(at, std::string::npos);
    const QByteArray signedIn = own + "Authorization: Bearer " + QByteArray::fromStdString(welcome.substr(at + 9, 64)) + "\r\n";
    EXPECT_TRUE(ask("POST /vault-api/files-in", signedIn, R"({"folder":0})").find("note.txt") != std::string::npos);
    const QByteArray content = "GET /vault-content/" + QByteArray::fromStdString(stored.content);
    EXPECT_TRUE(ask(content, signedIn).ends_with("the contents"));
    EXPECT_TRUE(starts(ask(content, own), "401"));
    EXPECT_TRUE(starts(ask("GET /vault-api/folders", signedIn), "404"));
    for (const char* command : {"users", "add-user", "set-password", "change-settings", "commit", "delete-files", "stop"}) {
        EXPECT_TRUE(starts(ask(QByteArray("POST /vault-api/") + command, signedIn, "{}"), "404")) << command;
    }
    const QByteArray review = "{\"files\":[" + QByteArray::number(stored.id) + "],\"state\":1,\"comment\":\"\"}";
    EXPECT_TRUE(starts(ask("POST /vault-api/set-state", signedIn, review), "409")) << "Vera only looks";

    settings.browser = false;
    admin.ChangeSettings(settings);
    EXPECT_TRUE(starts(ask("POST /vault-api/folders", signedIn, "{}"), "403")) << "also for those who are signed in";
}

#ifdef SPARK3D_PYTHON
TEST_F(ServerTest, TheSampleForBusinessSystemsWritesATable) {
    auto ed = Join("Ed");
    const fs::path file = Root("Ed") / "arm.stl";
    Write(file, "an arm");
    ed.files->Add(ed.files->PlanAdd({file}, {}), {}, false);
    VaultClient admin(address);
    static_cast<void>(admin.Connect());
    admin.SignIn("Admin", "long password");
    const QString table = folder.filePath(QStringLiteral("table.csv"));
    const auto run = [&]() {
        QProcess python;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("SPARK_VAULT_PASSWORD"), QStringLiteral("password of Vera"));
        environment.insert(QStringLiteral("PYTHONDONTWRITEBYTECODE"), QStringLiteral("1"));
        python.setProcessEnvironment(environment);
        python.start(QStringLiteral(SPARK3D_PYTHON), {QStringLiteral(SPARK3D_VAULT_KIT "/released_parts.py"), QStringLiteral("--server"),
                                                      QStringLiteral("127.0.0.1:%1").arg(address.port), QStringLiteral("--fingerprint"), address.fingerprint,
                                                      QStringLiteral("--user"), QStringLiteral("Vera"), QStringLiteral("--table"), table});
        EXPECT_TRUE(python.waitForFinished(60000)) << python.errorString().toStdString();
        EXPECT_EQ(python.exitCode(), 0) << python.readAllStandardError().toStdString();
        QFile written(table);
        return written.open(QIODevice::ReadOnly) ? written.readAll().count('\n') : -1;
    };
    EXPECT_EQ(run(), 1) << "only the names of the columns";
    admin.SetState({ed.At("arm.stl").id}, State::Released, {});
    EXPECT_EQ(run(), 2);
    EXPECT_EQ(run(), 1) << "nothing new";
}
#endif

TEST_F(ServerTest, TwoPeopleWorkOnAnAssembly) {
    auto ed = Join("Ed");
    auto otto = Join("Otto");
    // Ed has a pump with a bolt beside it, somewhere on the disk.
    const fs::path mine = ToPath(folder.filePath(QStringLiteral("mine")));
    Save(mine / "parts" / "bolt.spark3d", 5);
    Save(mine / "pump.spark3d", 20, {mine / "parts" / "bolt.spark3d"});
    const auto plan = ed.files->PlanAdd({mine / "pump.spark3d"}, "Products");
    ASSERT_EQ(plan.size(), 2U);
    EXPECT_EQ(plan[1].path, "Products/parts/bolt.spark3d");
    ed.files->Add(plan, "Start", false);
    EXPECT_EQ(ed.At("Products/pump.spark3d").properties.at("Material"), "Steel");
    EXPECT_EQ(ed.State("Products/pump.spark3d"), LocalState::Current);
    EXPECT_FALSE(IsWritable(Root("Ed") / "Products" / "pump.spark3d"));
    EXPECT_REFUSED(ed.files->PlanAdd({mine / "pump.spark3d"}, "Products"), "already");

    // Otto gets the pump, and the bolt comes along.
    const Id pump = otto.At("Products/pump.spark3d").id;
    const Id bolt = otto.At("Products/parts/bolt.spark3d").id;
    EXPECT_EQ(otto.State("Products/pump.spark3d"), LocalState::Missing);
    EXPECT_EQ(otto.files->Get({pump}).changed.size(), 2U);
    const auto opened = spark3d::document::LoadDocument(Root("Otto") / "Products" / "pump.spark3d");
    ASSERT_TRUE(opened);
    EXPECT_FALSE(opened.value.features[1].component->shape.IsNull()) << opened.value.features[1].component->error;

    // Otto makes the bolt longer.
    otto.files->CheckOut({bolt});
    const fs::path ottosBolt = Root("Otto") / "Products" / "parts" / "bolt.spark3d";
    EXPECT_TRUE(IsWritable(ottosBolt));
    EXPECT_REFUSED(ed.files->CheckOut({bolt}), "checked out by Otto");
    Save(ottosBolt, 8);
    EXPECT_EQ(otto.State("Products/parts/bolt.spark3d"), LocalState::Changed);
    EXPECT_EQ(otto.files->CheckedOutParts({pump}).size(), 1U);
    EXPECT_TRUE(otto.files->CheckIn({bolt}, "Longer", false).empty());
    EXPECT_EQ(otto.State("Products/parts/bolt.spark3d"), LocalState::Current);
    EXPECT_FALSE(IsWritable(ottosBolt));

    // Ed sees it and gets it.
    EXPECT_EQ(ed.State("Products/parts/bolt.spark3d"), LocalState::Outdated);
    EXPECT_EQ(ed.files->Get({pump}).changed.size(), 1U);
    EXPECT_EQ(Contents(Root("Ed") / "Products" / "parts" / "bolt.spark3d"), Contents(ottosBolt));
    // The first pump comes with the first bolt.
    EXPECT_EQ(ed.files->Get({pump}, 1).changed.size(), 1U);
    EXPECT_EQ(Contents(Root("Ed") / "Products" / "parts" / "bolt.spark3d"), Contents(mine / "parts" / "bolt.spark3d"));
}

TEST_F(ServerTest, PartsInOneFileCountTheirRevisionsFromTheRelease) {
    using spark3d::package::RevisionsIn;
    auto ed = Join("Ed");
    const fs::path mine = ToPath(folder.filePath(QStringLiteral("mine"))) / "pump.SPARK";
    Save(mine, 20);
    Save(mine / "parts" / "bolt.SPARK", 5);
    Save(mine / "parts" / "cover.SPARK", 6);
    Save(mine, 20, {mine / "parts" / "bolt.SPARK", mine / "parts" / "cover.SPARK"});
    ed.files->Add(ed.files->PlanAdd({mine}, {}), "Start", false);
    const Id pump = ed.At("pump.SPARK").id;
    EXPECT_EQ(ed.At("pump.SPARK").properties.at("Contents"), "bolt, cover");

    QMetaObject::invokeMethod(&context, [&]() {
        const Vault::User admin{"Admin", Role::Administrator};
        server->Files().SetState(admin, {pump}, State::Released, {});
        server->Files().Revise(admin, {pump}, {});
    }, Qt::BlockingQueuedConnection);
    const fs::path copy = Root("Ed") / "pump.SPARK";
    ed.files->CheckOut({pump});
    EXPECT_EQ(RevisionsIn(copy)[""].released, "A");
    EXPECT_EQ(ed.State("pump.SPARK"), LocalState::Current) << "noting the release is no change";

    // Nothing was changed, so the vault gets no new version.
    std::vector<std::string> unchanged;
    ed.files->CheckIn({pump}, {}, false, &unchanged);
    EXPECT_EQ(unchanged.size(), 1U);
    EXPECT_EQ(ed.At("pump.SPARK").version, 1);
    EXPECT_EQ(ed.State("pump.SPARK"), LocalState::Current);

    ed.files->CheckOut({pump});
    Save(copy / "parts" / "bolt.SPARK", 8);
    EXPECT_EQ(ed.State("pump.SPARK"), LocalState::Changed);
    ed.files->CheckIn({pump}, "Longer bolt", false);
    EXPECT_EQ(ed.At("pump.SPARK").version, 2);
    EXPECT_EQ(ed.At("pump.SPARK").revision, "B");
    EXPECT_EQ(ed.At("pump.SPARK").properties.at("Contents"), "bolt (revision B), cover (revision A)");
    EXPECT_EQ(RevisionsIn(copy)[""].now, "B");
}

TEST_F(ServerTest, ALinkIntoAnotherFileNeedsThatFile) {
    const fs::path mine = ToPath(folder.filePath(QStringLiteral("mine")));
    Save(mine / "common" / "bolts.SPARK", 4);
    Save(mine / "common" / "bolts.SPARK" / "parts" / "long.SPARK", 9);
    Save(mine / "pump.SPARK", 20, {mine / "common" / "bolts.SPARK" / "parts" / "long.SPARK"});
    const auto facts = ReadFacts(mine / "pump.SPARK");
    EXPECT_EQ(facts.uses, std::vector<std::string>{"common/bolts.SPARK"});
    EXPECT_EQ(facts.counts.at("common/bolts.SPARK"), 1);
}

TEST_F(ServerTest, CheckingOutStartsFromTheNewestVersion) {
    auto ed = Join("Ed");
    auto otto = Join("Otto");
    const fs::path source = ToPath(folder.filePath(QStringLiteral("part.txt")));
    Write(source, "one");
    ed.files->Add(ed.files->PlanAdd({source}, {}), {}, false);
    const Id part = ed.At("part.txt").id;
    otto.files->Get({part});
    ed.files->CheckOut({part});
    Write(Root("Ed") / "part.txt", "two");
    ed.files->CheckIn({part}, {}, false);
    ASSERT_EQ(otto.State("part.txt"), LocalState::Outdated);

    // A file that is open with changes stays, and nothing stays reserved.
    otto.files->Protect({Root("Otto") / "part.txt"});
    EXPECT_REFUSED(otto.files->CheckOut({part}), "is open with changes");
    EXPECT_EQ(otto.At("part.txt").checkedOutBy, "");
    EXPECT_EQ(Contents(Root("Otto") / "part.txt"), "one");
    otto.files->Protect({});

    const auto fetched = otto.files->CheckOut({part});
    EXPECT_EQ(fetched.changed.size(), 1U);
    EXPECT_TRUE(fetched.kept.empty());
    EXPECT_EQ(Contents(Root("Otto") / "part.txt"), "two");
    EXPECT_TRUE(IsWritable(Root("Otto") / "part.txt"));
    EXPECT_EQ(otto.State("part.txt"), LocalState::Current);
    Write(Root("Otto") / "part.txt", "three");
    otto.files->CheckIn({part}, {}, false);
    EXPECT_EQ(ed.At("part.txt").version, 3);
}

TEST_F(ServerTest, ChangesWithoutACheckOutAreNotLost) {
    auto ed = Join("Ed");
    auto otto = Join("Otto");
    const fs::path source = ToPath(folder.filePath(QStringLiteral("part.txt")));
    Write(source, "one");
    ed.files->Add(ed.files->PlanAdd({source}, {}), {}, false);
    const Id part = ed.At("part.txt").id;
    const fs::path copy = Root("Ed") / "part.txt";
    fs::permissions(copy, fs::perms::owner_write, fs::perm_options::add);
    Write(copy, "mine");
    EXPECT_EQ(ed.State("part.txt"), LocalState::Unlocked);
    EXPECT_EQ(ed.files->Get({part}).kept, std::vector<std::string>{"part.txt"});
    EXPECT_EQ(Contents(copy), "mine");
    // The user can go on with them while nobody else changed the file.
    ed.files->CheckOut({part});
    EXPECT_EQ(ed.State("part.txt"), LocalState::Changed);
    ed.files->CheckIn({part}, {}, true);
    EXPECT_TRUE(IsWritable(copy)); // Kept checked out
    Write(copy, "mine again");
    ed.files->UndoCheckOut({part});
    EXPECT_EQ(Contents(copy), "mine");
    EXPECT_FALSE(IsWritable(copy));

    otto.files->CheckOut({part});
    Write(Root("Otto") / "part.txt", "Otto's");
    std::vector<std::string> unchanged;
    otto.files->CheckIn({part}, {}, false, &unchanged);
    EXPECT_TRUE(unchanged.empty());
    // Without changes there is no new version, and the caller learns that.
    const int before = otto.At("part.txt").version;
    otto.files->CheckOut({part});
    otto.files->CheckIn({part}, "Nothing new", false, &unchanged);
    EXPECT_EQ(unchanged, std::vector<std::string>{"part.txt"});
    EXPECT_EQ(otto.At("part.txt").version, before);
    fs::permissions(copy, fs::perms::owner_write, fs::perm_options::add);
    Write(copy, "too late");
    EXPECT_REFUSED(ed.files->CheckOut({part}), "was changed here without a check-out");
    EXPECT_EQ(ed.At("part.txt").checkedOutBy, "");
    EXPECT_TRUE(ed.files->Get({part}, 0, true).kept.empty());
    EXPECT_EQ(Contents(copy), "Otto's");
}

TEST_F(ServerTest, AFileThatIsInTheWayStays) {
    auto ed = Join("Ed");
    auto otto = Join("Otto");
    const fs::path source = ToPath(folder.filePath(QStringLiteral("part.txt")));
    Write(source, "one");
    ed.files->Add(ed.files->PlanAdd({source}, {}), {}, false);
    Write(Root("Otto") / "part.txt", "something else");
    EXPECT_EQ(otto.files->Get({otto.At("part.txt").id}).kept.size(), 1U);
    EXPECT_EQ(Contents(Root("Otto") / "part.txt"), "something else");
}

TEST_F(ServerTest, NewPartsGoInWithTheirAssembly) {
    auto ed = Join("Ed");
    const fs::path root = Root("Ed");
    Save(root / "pump.spark3d", 20);
    ed.files->Add(ed.files->PlanAdd({root / "pump.spark3d"}, "Ignored"), {}, true); // It has its place already.
    Save(root / "new" / "nut.spark3d", 3);
    Save(root / "pump.spark3d", 20, {root / "new" / "nut.spark3d"});
    EXPECT_EQ(ed.files->CheckIn({ed.At("pump.spark3d").id}, {}, false), std::vector<std::string>{"new/nut.spark3d"});
    EXPECT_EQ(ed.client.Details(ed.At("pump.spark3d").id).uses.size(), 1U);
    EXPECT_EQ(ed.State("new/nut.spark3d"), LocalState::Current);
    // A part outside would be missing on every other computer.
    const fs::path outside = ToPath(folder.filePath(QStringLiteral("far/away.spark3d")));
    Save(outside, 3);
    ed.files->CheckOut({ed.At("pump.spark3d").id});
    Save(root / "pump.spark3d", 20, {outside});
    EXPECT_REFUSED(ed.files->CheckIn({ed.At("pump.spark3d").id}, {}, false), "outside the folder of the vault");
}

TEST_F(ServerTest, APresentationGoesInWithItsModel) {
    using namespace spark3d::document;
    auto ed = Join("Ed");
    const fs::path root = Root("Ed");
    const fs::path model = root / "parts" / "pump.spark3d";
    Save(model, 20);
    PresentationFile show{ComponentFileName(model), {}, 1, {}};
    PresentationView view;
    view.name = "Assembled";
    show.views.Add(view);
    const fs::path file = root / "pump.spark3dshow";
    const auto saved = SavePresentation(show, file);
    ASSERT_TRUE(saved.ok) << saved.error;
    EXPECT_EQ(ReadFacts(file).uses, std::vector<std::string>{"parts/pump.spark3d"});

    ed.files->Add(ed.files->PlanAdd({file}, {}), {}, false);
    const auto uses = ed.client.Details(ed.At("pump.spark3dshow").id).uses;
    ASSERT_EQ(uses.size(), 1U);
    EXPECT_EQ(ed.State("parts/pump.spark3d"), LocalState::Current);

    auto otto = Join("Otto"); // Gets the model too
    otto.files->Get({otto.At("pump.spark3dshow").id});
    const auto read = LoadPresentation(Root("Otto") / "pump.spark3dshow");
    ASSERT_TRUE(read) << read.error;
    EXPECT_TRUE(fs::exists(ToPath(QString::fromStdString(read.value.model))));

    const fs::path damaged = root / "damaged.spark3dshow";
    Write(damaged, "not a presentation");
    EXPECT_REFUSED(ReadFacts(damaged), "is damaged");
}

TEST_F(ServerTest, ADrawingGoesInWithItsModels) {
    using namespace spark3d::document;
    auto ed = Join("Ed");
    const fs::path root = Root("Ed");
    Save(root / "parts" / "pump.spark3d", 20);
    Save(root / "parts" / "lid.spark3d", 10);
    const fs::path file = root / "pump.spark3ddraw";
    const SheetFile sheets{{{0, ComponentFileName(root / "parts" / "pump.spark3d")}, {1, ComponentFileName(root / "parts" / "lid.spark3d")}},
                           {},
                           {{"drawing", R"({"titleBlock":{"title":"Pump","number":"P-1"}})"}}};
    ASSERT_TRUE(SaveSheetFile(sheets, file).ok);
    const auto facts = ReadFacts(file);
    EXPECT_EQ(facts.uses, (std::vector<std::string>{"parts/lid.spark3d", "parts/pump.spark3d"}));
    EXPECT_EQ(facts.properties.at("Title"), "Pump");
    ed.files->Add(ed.files->PlanAdd({file}, {}), {}, false);
    EXPECT_EQ(ed.State("parts/lid.spark3d"), LocalState::Current);
    EXPECT_EQ(ed.State("parts/pump.spark3d"), LocalState::Current);
}

TEST_F(ServerTest, ARenamedFileIsRenamedHere) {
    auto ed = Join("Ed");
    auto otto = Join("Otto");
    const fs::path source = ToPath(folder.filePath(QStringLiteral("part.txt")));
    Write(source, "one");
    ed.files->Add(ed.files->PlanAdd({source}, {}), {}, false);
    const Id part = ed.At("part.txt").id;
    otto.files->Get({part});
    ed.client.RenameFile(part, "better.txt");
    otto.files->Get({part});
    EXPECT_EQ(Contents(Root("Otto") / "better.txt"), "one");
    EXPECT_FALSE(fs::exists(Root("Otto") / "part.txt"));
}

TEST_F(ServerTest, AnAdministratorTakesAFileBack) {
    auto ed = Join("Ed");
    const fs::path source = ToPath(folder.filePath(QStringLiteral("part.txt")));
    Write(source, "one");
    ed.files->Add(ed.files->PlanAdd({source}, {}), {}, true);
    const fs::path copy = Root("Ed") / "part.txt";
    ASSERT_TRUE(Workspace::Find(copy) && Workspace::Find(copy)->checkedOut);
    VaultClient admin(address);
    admin.SignIn("Admin", "long password");
    admin.UndoCheckOut({ed.At("part.txt").id});
    EXPECT_EQ(ed.State("part.txt"), LocalState::Current);
    EXPECT_FALSE(IsWritable(copy));
    ASSERT_TRUE(Workspace::Find(copy));
    EXPECT_FALSE(Workspace::Find(copy)->checkedOut);
    EXPECT_FALSE(Workspace::Find(source));
}

TEST_F(ServerTest, AFolderBelongsToOneVault) {
    auto ed = Join("Ed");
    VaultClient::About other = ed.about;
    other.id = "another";
    EXPECT_REFUSED(Workspace(ed.client, other, Root("Ed"), "PC"), "another vault");
}

TEST_F(ServerTest, TwoProgramsShareOneFolder) {
    auto one = Join("Ed");
    auto two = Join("Ed");
    const fs::path first = ToPath(folder.filePath(QStringLiteral("first.txt")));
    const fs::path second = ToPath(folder.filePath(QStringLiteral("second.txt")));
    Write(first, "one");
    Write(second, "two");
    one.files->Add(one.files->PlanAdd({first}, {}), {}, false);
    two.files->Add(two.files->PlanAdd({second}, {}), {}, false);
    // Neither forgets what the other one did.
    const fs::path copy = Root("Ed") / "first.txt";
    EXPECT_TRUE(Workspace::Find(copy));
    EXPECT_TRUE(Workspace::Find(Root("Ed") / "second.txt"));
    EXPECT_EQ(one.State("second.txt"), LocalState::Current);
    EXPECT_EQ(two.State("first.txt"), LocalState::Current);

    const Id file = one.At("first.txt").id;
    one.files->CheckOut({file});
    Write(copy, "changed");
    EXPECT_EQ(two.State("first.txt"), LocalState::Changed);
    two.files->CheckIn({file}, "From the other program", false);
    EXPECT_EQ(one.State("first.txt"), LocalState::Current);
    EXPECT_FALSE(IsWritable(copy));
    one.files->CheckOut({file});
    EXPECT_EQ(two.State("first.txt"), LocalState::Current);
    two.files->UndoCheckOut({file});
    EXPECT_EQ(Contents(copy), "changed");
}

/// Windows replaces no file that is open elsewhere, as by a virus scanner that looks at the list for a moment.
TEST_F(ServerTest, AListThatIsOpenElsewhereForAMomentCanBeSaved) {
    auto ed = Join("Ed");
    const fs::path source = ToPath(folder.filePath(QStringLiteral("part.txt")));
    Write(source, "one");
    ed.files->Add(ed.files->PlanAdd({source}, {}), {}, false);
    const Id file = ed.At("part.txt").id;
    std::ifstream open(Root("Ed") / ".spark3d-pdm.json");
    ASSERT_TRUE(open.is_open());
    auto closes = std::async(std::launch::async, [&open]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        open.close();
    });
    ed.files->CheckOut({file});
    closes.get();
    EXPECT_TRUE(Workspace::Find(Root("Ed") / "part.txt")->checkedOut);
}

TEST_F(ServerTest, OnlyOneProgramAtATimeChangesTheFiles) {
    auto ed = Join("Ed");
    const fs::path source = ToPath(folder.filePath(QStringLiteral("part.txt")));
    Write(source, "one");
    ed.files->Add(ed.files->PlanAdd({source}, {}), {}, false);
    const FileInfo file = ed.At("part.txt");
    {
        QLockFile other(QString::fromStdU16String((Root("Ed") / ".spark3d-pdm.lock").u16string()));
        ASSERT_TRUE(other.tryLock(0));
        EXPECT_REFUSED(ed.files->CheckOut({file.id}), "Another program is working");
        EXPECT_TRUE(ed.At("part.txt").checkedOutBy.empty());
        EXPECT_EQ(ed.files->StateOf(file), LocalState::Current); // Looking still works.
        ed.client.CheckOut({file.id}, "PC of Ed");               // As the other program does in the middle of its work
        EXPECT_EQ(ed.State("part.txt"), LocalState::Current);
        EXPECT_FALSE(Workspace::Find(Root("Ed") / "part.txt")->checkedOut);
    }
    EXPECT_EQ(ed.State("part.txt"), LocalState::Current);
    EXPECT_TRUE(Workspace::Find(Root("Ed") / "part.txt")->checkedOut);
}

TEST_F(ServerTest, LargeFilesArriveWhole) {
    auto ed = Join("Ed");
    auto otto = Join("Otto");
    std::string large(30U << 20U, 'x');
    for (std::size_t i = 0; i < large.size(); i += 997) {
        large[i] = static_cast<char>('a' + i % 26);
    }
    const fs::path source = ToPath(folder.filePath(QStringLiteral("scan.stl")));
    Write(source, large);
    ed.files->Add(ed.files->PlanAdd({source}, {}), {}, false);
    otto.files->Get({otto.At("scan.stl").id});
    EXPECT_EQ(Contents(Root("Otto") / "scan.stl"), large);
}

TEST(PdmAddress, IsReadAsPeopleTypeIt) {
    EXPECT_EQ(ParseAddress(QStringLiteral(" shop-server "))->host, QStringLiteral("shop-server"));
    EXPECT_EQ(ParseAddress(QStringLiteral("192.0.2.5:4000"))->port, 4000);
    EXPECT_EQ(ToText(*ParseAddress(QStringLiteral("[2001:db8::1]:4000"))), QStringLiteral("[2001:db8::1]:4000"));
    for (const char* text : {"", "a b", "server/path", "user@server", "server:x"}) {
        EXPECT_FALSE(ParseAddress(QString::fromLatin1(text))) << text;
    }
}

TEST(PdmServerProgram, MakesRunsAndBacksUpAVault) {
    QTemporaryDir folder;
    const QString program = QStringLiteral(SPARK3D_PDM_SERVER);
    const QString vault = folder.filePath(QStringLiteral("vault"));
    const auto run = [&](const QStringList& arguments, const QByteArray& input) {
        QProcess process;
        process.start(program, arguments);
        process.write(input);
        process.closeWriteChannel();
        EXPECT_TRUE(process.waitForFinished(30000));
        return process.exitCode();
    };
    EXPECT_EQ(run({QStringLiteral("--vault"), vault}, {}), 1); // There is none yet.
    EXPECT_EQ(run({QStringLiteral("--vault"), vault, QStringLiteral("--create"), QStringLiteral("Shop"), QStringLiteral("--administrator"),
                   QStringLiteral("Admin")}, "long password\n"), 0);
    EXPECT_FALSE(FingerprintOf(ToPath(vault)).isEmpty());

    QProcess server;
    server.start(program, {QStringLiteral("--vault"), vault, QStringLiteral("--port"), QStringLiteral("0")});
    QByteArray text;
    while (!text.contains("Fingerprint") && server.waitForReadyRead(30000)) {
        text += server.readAllStandardOutput();
    }
    const int port = QString::fromUtf8(text).section(QStringLiteral("on port "), 1).section(QLatin1Char('.'), 0, 0).toInt();
    ASSERT_GT(port, 0) << text.toStdString();
    EXPECT_EQ(run({QStringLiteral("--vault"), vault, QStringLiteral("--backup"), folder.filePath(QStringLiteral("backup"))}, {}), 0);
    VaultClient client({QStringLiteral("localhost"), port, FingerprintOf(ToPath(vault))});
    client.SignIn("Admin", "long password");
    client.StopServer();
    EXPECT_TRUE(server.waitForFinished(30000));
    EXPECT_TRUE(Vault::IsVault(ToPath(folder.filePath(QStringLiteral("backup")))));
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
