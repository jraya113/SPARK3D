// Damaged, missing and unused files of a vault.
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/vault_client.hpp"
#include "spark3d/services/pdm/vault_server.hpp"
#include "spark3d/services/pdm/workspace.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>

using namespace spark3d::services::pdm;
namespace fs = std::filesystem;

namespace {

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    QFile file(QString::fromStdU16String(path.u16string()));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly)) << path;
    file.write(QByteArray::fromStdString(text));
}

std::string HashOf(const std::string& text) {
    return QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
}

class StorageTest : public testing::Test {
protected:
    void SetUp() override {
        place = fs::path(folder.path().toStdU16String()) / "vault";
        Vault::Create(place, "Shop", "Admin", "long password");
        thread.start();
        OnServer([&] {
            server = new VaultServer(place);
            server->Files().AddUser(admin, {"Ed", Role::Editor, true}, "password of Ed");
            server->Listen(0, false);
            address = {QStringLiteral("127.0.0.1"), server->Port(), server->CertificateFingerprint()};
        });
        client = std::make_unique<VaultClient>(address);
        const auto about = client->Connect();
        client->SignIn("Admin", "long password");
        files = std::make_unique<Workspace>(*client, about, fs::path(folder.path().toStdU16String()) / "copies", "PC");
    }
    void TearDown() override {
        OnServer([&] { delete server; });
        thread.quit();
        thread.wait();
    }

    template <typename Run>
    void OnServer(Run&& run) {
        QMetaObject::invokeMethod(&context, std::forward<Run>(run), Qt::BlockingQueuedConnection);
    }
    /// Where the vault keeps these contents.
    fs::path Stored(const std::string& text) const {
        const auto hash = HashOf(text);
        return place / "contents" / hash.substr(0, 2) / hash;
    }
    fs::path Copy(const std::string& path) const { return fs::path(folder.path().toStdU16String()) / "copies" / path; }
    void Add(const std::string& path, const std::string& text) {
        Write(Copy(path), text);
        files->Add({{Copy(path), path}}, "First", false);
    }
    static void MakeOld(const fs::path& file) { fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::days(kDaysUnused + 1)); }

    struct Context : QObject {
        explicit Context(QThread& to) { moveToThread(&to); }
    };
    QTemporaryDir folder;
    QThread thread;
    Context context{thread};
    fs::path place;
    VaultServer* server = nullptr;
    ServerAddress address;
    const Vault::User admin{"Admin", Role::Administrator};
    std::unique_ptr<VaultClient> client;
    std::unique_ptr<Workspace> files;
};

TEST_F(StorageTest, FindsAndRepairsDamagedAndMissingFiles) {
    Add("good.stl", "good");
    Add("damaged.stl", "right");
    Add("lost.stl", "lost");
    EXPECT_EQ(client->Storage().unchecked, 3);
    EXPECT_TRUE(client->CheckStorage().problems.empty());
    EXPECT_EQ(client->Storage().unchecked, 0);

    Write(Stored("right"), "wrong");
    fs::remove(Stored("lost"));
    std::int64_t done = 0;
    const auto report = client->CheckStorage([&](std::int64_t now, std::int64_t) { done = now; });
    EXPECT_EQ(done, 3);
    EXPECT_EQ(report.files, 3);
    ASSERT_EQ(report.problems.size(), 2U);
    for (const auto& problem : report.problems) {
        EXPECT_EQ(problem.path, problem.isMissing ? "lost.stl" : "damaged.stl");
        EXPECT_EQ(problem.version, 1);
    }

    // The copies on this computer are still right.
    EXPECT_EQ(files->Repair(report.problems), 2);
    EXPECT_TRUE(client->Storage().problems.empty());
    EXPECT_TRUE(fs::exists(Stored("right")));
    EXPECT_FALSE(fs::exists(place / "damaged" / HashOf("right")));
    EXPECT_TRUE(client->CheckStorage().problems.empty());
}

TEST_F(StorageTest, AClockThatWasSetBackHidesNoDamage) {
    Add("damaged.stl", "right");
    const std::int64_t later = QDateTime::currentSecsSinceEpoch() + 5000;
    OnServer([&] { EXPECT_EQ(server->Files().CheckContents(admin, later, 1000).done, 1); }); // As if the clock was ahead then
    Write(Stored("right"), "wrong");
    EXPECT_EQ(client->CheckStorage().problems.size(), 1U);
}

TEST_F(StorageTest, AFileThatCannotBeReadIsDamaged) {
    Add("part.stl", "right");
    const auto stored = Stored("right");
    fs::permissions(stored, fs::perms::none);
    if (QFile file(QString::fromStdU16String(stored.u16string())); file.open(QIODevice::ReadOnly)) {
        file.close();
        const fs::path unreadable = "/sys/bus/platform/uevent"; // On Linux not even the administrator can read this one.
        if (!fs::exists(unreadable)) {
            GTEST_SKIP() << "every file can be read here";
        }
        fs::remove(stored);
        fs::create_symlink(unreadable, stored);
    }
    const auto report = client->CheckStorage();
    ASSERT_EQ(report.problems.size(), 1U);
    EXPECT_FALSE(report.problems[0].isMissing);
    EXPECT_EQ(client->Missing({HashOf("right")}).size(), 1U) << "a check-in brings it again too";
    EXPECT_EQ(files->Repair(report.problems), 1);
    EXPECT_TRUE(client->Storage().problems.empty());
    EXPECT_TRUE(client->CheckStorage().problems.empty());
}

TEST_F(StorageTest, TakesTheRightFileFromABackup) {
    Add("part.stl", "right");
    const auto backup = fs::path(folder.path().toStdU16String()) / "backup";
    OnServer([&] { server->Files().BackUp(backup); });
    Write(Stored("right"), "wrong");
    fs::permissions(Copy("part.stl"), fs::perms::owner_write, fs::perm_options::add);
    Write(Copy("part.stl"), "changed");
    const auto report = client->CheckStorage();
    ASSERT_EQ(report.problems.size(), 1U);
    EXPECT_EQ(files->Repair(report.problems), 0);
    EXPECT_EQ(files->Repair(report.problems, backup), 1);
    EXPECT_TRUE(client->Storage().problems.empty());
}

TEST_F(StorageTest, DeletesOnlyOldUploadsThatNothingUses) {
    Add("part.stl", "used");
    for (const char* text : {"old", "old and wanted", "fresh"}) {
        Write(Copy("upload"), text);
        client->Upload(Copy("upload"), HashOf(text));
    }
    MakeOld(Stored("used"));
    MakeOld(Stored("old"));
    MakeOld(Stored("old and wanted"));
    EXPECT_EQ(client->Storage().unused, 2);
    // Someone checks in the same file now. The vault says that it has the contents, so they must stay.
    EXPECT_TRUE(client->Missing({HashOf("old and wanted")}).empty());
    const auto cleaned = client->CleanUp();
    EXPECT_EQ(cleaned.files, 1);
    EXPECT_EQ(cleaned.bytes, 3);
    EXPECT_FALSE(fs::exists(Stored("old")));
    for (const char* text : {"used", "old and wanted", "fresh"}) {
        EXPECT_TRUE(fs::exists(Stored(text))) << text;
    }
    EXPECT_EQ(client->CleanUp().files, 0);
}

TEST_F(StorageTest, KeepsOldVersionsAndDeletedFiles) {
    Add("part.stl", "one");
    const auto id = client->FilesAt({"part.stl"}).at(0).id;
    files->CheckOut({id});
    Write(Copy("part.stl"), "two");
    files->CheckIn({id}, "Changed", false);
    client->DeleteFiles({id});
    MakeOld(Stored("one"));
    MakeOld(Stored("two"));
    EXPECT_EQ(client->CleanUp().files, 0);
    client->RestoreFile(id);
    files->Get({id}, 1);
    EXPECT_TRUE(fs::exists(Stored("one")));
}

TEST_F(StorageTest, NeedsAnAdministrator) {
    client->SignIn("Ed", "password of Ed");
    EXPECT_THROW(static_cast<void>(client->CleanUp()), VaultError);
    EXPECT_THROW(static_cast<void>(client->CheckStorage()), VaultError);
    EXPECT_EQ(client->Storage().files, 0);
}

} // namespace
