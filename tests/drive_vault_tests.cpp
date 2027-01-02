#include "google_stand_in.hpp"
#include "spark3d/services/pdm/drive_vault.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/workspace.hpp"

#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTemporaryDir>
#include <QTimer>

#include <atomic>
#include <map>
#include <memory>
#include <thread>

using namespace spark3d::services::pdm;
using spark3d::test::GoogleStandIn;
using Trouble = GoogleStandIn::Trouble;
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

template <typename Run>
std::string ErrorOf(Run&& run) {
    try {
        run();
    } catch (const VaultError& error) {
        return error.what();
    }
    return {};
}

#define EXPECT_REFUSED(expression, part)                                            \
    do {                                                                            \
        const std::string reason = ErrorOf([&] { static_cast<void>(expression); }); \
        EXPECT_FALSE(reason.empty());                                               \
        EXPECT_NE(reason.find(part), std::string::npos) << reason;                  \
    } while (false)

const GoogleClient kClient{"client.apps.example", "not a secret"};
const std::string kToken = "1//lasting+token";

class DriveVaultTest : public testing::Test {
protected:
    /// SPARK3D on one device.
    struct Device {
        std::unique_ptr<VaultClient> client;
        std::unique_ptr<Workspace> files;
        fs::path root;
    };

    void SetUp() override {
        qputenv("SPARK3D_GOOGLE_STAND_IN", google.Address().toLatin1());
        const auto drive = Drive();
        vault = DriveVault::Make(*drive, "Models");
    }
    void TearDown() override { qunsetenv("SPARK3D_GOOGLE_STAND_IN"); }

    static std::unique_ptr<GoogleDrive> Drive() { return std::make_unique<GoogleDrive>(kClient, kToken, GoogleAddresses::Current()); }

    fs::path Home(const std::string& name) const { return ToPath(folder.path()) / name; }

    std::unique_ptr<VaultClient> Client(const std::string& name, const std::string& user = "Ada") {
        auto client = std::make_unique<VaultClient>(std::make_unique<DriveVault>(Drive(), vault, Home(name) / "lists", name));
        about = client->Connect();
        client->SignIn(user, {});
        return client;
    }

    Device Open(const std::string& name, const std::string& user = "Ada") {
        Device device;
        device.client = Client(name, user);
        device.root = Home(name) / "copies";
        device.files = std::make_unique<Workspace>(*device.client, about, device.root, name);
        return device;
    }

    static Id Add(Device& device, const std::string& path, const std::string& text) {
        const fs::path file = device.root / path;
        Write(file, text);
        device.files->Add({{file, path}}, "First", false);
        return device.client->FilesAt({path}).at(0).id;
    }

    /// The copy of the lists asks Google Drive again only after a while.
    static void LetTimePass() { QThread::msleep(2100); }

    GoogleStandIn google;
    QTemporaryDir folder;
    DriveVault::Found vault;
    VaultClient::About about;
};

TEST_F(DriveVaultTest, TwoDevicesShareAVault) {
    auto office = Open("Office");
    EXPECT_EQ(about.name, "Models");
    EXPECT_TRUE(about.isCloud);
    const Id part = Add(office, "Pump/housing.stl", "one");
    auto laptop = Open("Laptop");
    laptop.files->Get({part});
    EXPECT_EQ(Contents(laptop.root / "Pump/housing.stl"), "one");

    laptop.files->CheckOut({part});
    LetTimePass();
    EXPECT_EQ(office.client->Files({part}).at(0).checkedOutOn, "Laptop");
    EXPECT_REFUSED(office.files->CheckOut({part}), "on the computer Laptop");
    Write(laptop.root / "Pump/housing.stl", "two");
    laptop.files->CheckIn({part}, "Thicker", false);
    LetTimePass();
    office.files->Get({part});
    EXPECT_EQ(Contents(office.root / "Pump/housing.stl"), "two");
    const auto details = office.client->Details(part);
    ASSERT_EQ(details.versions.size(), 2U);
    EXPECT_EQ(details.versions[0].comment, "Thicker");
    EXPECT_EQ(office.client->LastChange(), laptop.client->LastChange());
    // Both say the same about everything, also about the times.
    EXPECT_EQ(details.history.size(), laptop.client->Details(part).history.size());
    EXPECT_EQ(details.versions[0].time, laptop.client->Details(part).versions[0].time);
}

TEST_F(DriveVaultTest, AChangeIsCheckedAgainstTheNewestLists) {
    auto office = Open("Office");
    const Id part = Add(office, "part.stl", "one");
    auto laptop = Open("Laptop");
    // Nothing is waited for: the laptop does not know yet what the office did.
    office.files->CheckOut({part});
    EXPECT_REFUSED(laptop.client->CheckOut({part}, "Laptop"), "on the computer Office");
    EXPECT_REFUSED(laptop.client->RenameFile(part, "other.stl"), "checked out");
}

TEST_F(DriveVaultTest, OnlyOneOfManyDevicesWins) {
    auto office = Open("Office");
    std::vector<Id> parts;
    for (int i = 0; i < 6; ++i) {
        parts.push_back(Add(office, "part" + std::to_string(i) + ".stl", "part" + std::to_string(i)));
    }
    constexpr int kDevices = 5;
    std::vector<std::atomic<int>> winners(parts.size());
    std::vector<std::string> strange(kDevices);
    std::vector<std::thread> devices;
    std::atomic<int> ready{0};
    for (int i = 0; i < kDevices; ++i) {
        devices.emplace_back([&, i]() {
            try {
                const std::string name = "Device" + std::to_string(i);
                VaultClient client(std::make_unique<DriveVault>(Drive(), vault, Home(name) / "lists", name));
                client.Connect();
                client.SignIn("Ada", {});
                ++ready;
                while (ready < kDevices) {
                    QThread::msleep(1);
                }
                for (std::size_t k = 0; k < parts.size(); ++k) {
                    try {
                        client.CheckOut({parts[k]}, name);
                        ++winners[k];
                    } catch (const VaultError& error) {
                        if (std::string(error.what()).find("on the computer") == std::string::npos) {
                            throw;
                        }
                    }
                    client.AddFolder(0, name + "-" + std::to_string(k)); // Each of these must arrive.
                }
            } catch (const std::exception& error) {
                strange[static_cast<std::size_t>(i)] = error.what();
            }
        });
    }
    for (auto& device : devices) {
        device.join();
    }
    for (const auto& text : strange) {
        EXPECT_EQ(text, "");
    }
    for (const auto& count : winners) {
        EXPECT_EQ(count, 1);
    }
    LetTimePass();
    EXPECT_EQ(office.client->Folders().size(), kDevices * parts.size());
    // A new device reads the whole history and gets the same lists.
    const auto fresh = Client("New");
    EXPECT_EQ(fresh->LastChange(), office.client->LastChange());
    EXPECT_EQ(fresh->CheckedOutFiles().size(), parts.size());
}

TEST_F(DriveVaultTest, LostAnswersDoNotRepeatOrLoseAChange) {
    auto office = Open("Office");
    std::atomic<int> count{0};
    google.SetTrouble([&count](const GoogleStandIn::Request& request) {
        const bool isEntry = request.path.startsWith(QLatin1String("/upload")) && request.query.value(QStringLiteral("uploadType")) == QLatin1String("multipart");
        return isEntry && count++ == 0 ? Trouble::LostAnswer : Trouble::None;
    });
    office.client->AddFolder(0, "Once");
    EXPECT_EQ(count, 2); // It was sent again, and Google Drive had it already.
    EXPECT_EQ(office.client->Folders().size(), 1U);
    EXPECT_EQ(google.Count("spark3d", "entry"), 2);

    google.SetTrouble([](const GoogleStandIn::Request& request) { return request.method == "POST" ? Trouble::LostRequest : Trouble::None; });
    EXPECT_REFUSED(office.client->AddFolder(0, "Never"), "connection to Google Drive failed");
    google.SetTrouble({});
    EXPECT_EQ(office.client->Folders().size(), 1U); // Undone here too
    office.client->AddFolder(0, "Again");
    EXPECT_EQ(Client("New")->Folders().size(), 2U);
}

TEST_F(DriveVaultTest, LargeFilesGoOnAfterALostConnection) {
    auto office = Open("Office");
    std::string text(20 * 1024 * 1024 + 7, 'x');
    for (std::size_t i = 0; i < text.size(); i += 997) {
        text[i] = static_cast<char>('a' + i % 23);
    }
    std::atomic<int> puts{0};
    google.SetTrouble([&puts](const GoogleStandIn::Request& request) {
        if (request.method != "PUT") {
            return Trouble::None;
        }
        const int number = ++puts;
        return number == 2 ? Trouble::LostRequest : number == 3 ? Trouble::LostAnswer : number == 4 ? Trouble::Busy : Trouble::None;
    });
    const Id part = Add(office, "large.stl", text);
    EXPECT_GE(puts, 6); // Three parts, and three troubles
    EXPECT_EQ(google.Count("spark3d", "content"), 1);
    google.SetTrouble({});
    auto laptop = Open("Laptop");
    laptop.files->Get({part});
    EXPECT_EQ(Contents(laptop.root / "large.stl"), text);
    // The same contents are not sent twice.
    Add(laptop, "copy.stl", text);
    EXPECT_EQ(google.Count("spark3d", "content"), 1);
}

TEST_F(DriveVaultTest, DamagedContentsAreNotUsed) {
    auto office = Open("Office");
    const Id part = Add(office, "part.stl", "one");
    google.Change([](auto& files) {
        for (auto& [id, file] : files) {
            if (file.contents == "one") {
                file.contents = "0ne";
            }
        }
    });
    auto laptop = Open("Laptop");
    EXPECT_REFUSED(laptop.files->Get({part}), "damaged on the way");
    EXPECT_FALSE(fs::exists(laptop.root / "part.stl"));
}

TEST_F(DriveVaultTest, AFailedCheckInLeavesNothingBehind) {
    auto office = Open("Office");
    google.SetTrouble([](const GoogleStandIn::Request& request) {
        return request.query.value(QStringLiteral("uploadType")) == QLatin1String("multipart") ? Trouble::LostRequest : Trouble::None;
    });
    EXPECT_REFUSED(Add(office, "part.stl", "one"), "connection to Google Drive failed");
    google.SetTrouble({});
    EXPECT_TRUE(office.client->FilesAt({"part.stl"}).empty());
    office.files->Add({{office.root / "part.stl", "part.stl"}}, "Second try", false);
    EXPECT_EQ(google.Count("spark3d", "content"), 1); // It had arrived the first time.
    EXPECT_EQ(Client("New")->FilesAt({"part.stl"}).size(), 1U);
}

TEST_F(DriveVaultTest, ADeviceThatWasAwayCatchesUp) {
    {
        const auto laptop = Client("Laptop");
        const auto office = Client("Office");
        for (int i = 0; i < 40; ++i) {
            office->AddFolder(0, "Folder " + std::to_string(i));
        }
    }
    const auto laptop = Client("Laptop");
    EXPECT_EQ(laptop->Folders().size(), 40U);
    // Without the look at all entries it still works, only slower.
    google.Change([](auto& files) {
        for (auto& [id, file] : files) {
            if (file.about.value("name", std::string()) == "00000020.json") {
                file.about["name"] = "renamed by hand.json";
            }
        }
    });
    EXPECT_EQ(Client("New")->Folders().size(), 40U);
}

TEST_F(DriveVaultTest, TheCopyOfTheListsCanBeMadeAgain) {
    Client("Office")->AddFolder(0, "Pump");
    const fs::path lists = Home("Office") / "lists";
    int damaged = 0;
    for (const auto& entry : fs::recursive_directory_iterator(lists)) {
        if (entry.is_regular_file() && entry.path().extension() != ".lock") {
            Write(entry.path(), "This is no database.");
            ++damaged;
        }
    }
    ASSERT_GT(damaged, 0);
    EXPECT_EQ(Client("Office")->Folders().size(), 1U);
}

TEST_F(DriveVaultTest, TwoProgramsOnOneDeviceDoNotDisturbEachOther) {
    const auto one = Client("Office");
    const auto two = Client("Office");
    one->AddFolder(0, "One");
    two->AddFolder(0, "Two");
    LetTimePass();
    EXPECT_EQ(one->Folders().size(), 2U);
    EXPECT_EQ(two->Folders().size(), 2U);
}

TEST_F(DriveVaultTest, FindsRepairsAndCleansUpFiles) {
    auto office = Open("Office");
    Add(office, "part.stl", "right");
    Add(office, "lost.stl", "lost");
    EXPECT_TRUE(office.client->Storage().problems.empty());
    const auto change = [&](const std::string& text, const std::function<void(GoogleStandIn::File&)>& how) {
        google.Change([&](auto& files) {
            for (auto& [id, file] : files) {
                if (file.contents == QByteArray::fromStdString(text)) {
                    how(file);
                }
            }
        });
    };
    change("right", [](auto& file) { file.about["sha256Checksum"] = "something else"; });
    change("lost", [](auto& file) { file.about["trashed"] = true; });
    const auto report = office.client->CheckStorage();
    ASSERT_EQ(report.problems.size(), 2U);
    EXPECT_EQ(office.files->Repair(report.problems), 2);
    auto laptop = Open("Laptop");
    EXPECT_TRUE(laptop.client->Storage().problems.empty());
    laptop.files->Get({laptop.client->FilesAt({"lost.stl"}).at(0).id});
    EXPECT_EQ(Contents(laptop.root / "lost.stl"), "lost");

    // The damaged file is no longer used, and neither is this upload. Another device still wants to name it.
    Write(laptop.root / "late.stl", "late");
    const auto late = QCryptographicHash::hash("late", QCryptographicHash::Sha256).toHex().toStdString();
    laptop.client->Upload(laptop.root / "late.stl", late);
    const auto unused = office.client->Storage().unused;
    const auto cleaned = office.client->CleanUp();
    EXPECT_EQ(cleaned.files, unused);
    EXPECT_GE(cleaned.files, 2);
    change("late", [](auto& file) { EXPECT_TRUE(file.about["trashed"].template get<bool>()); });
    CommitItem item;
    item.path = "late.stl";
    item.content = late;
    EXPECT_REFUSED(laptop.client->CommitFiles({{item}, "Late", false, "Laptop"}), "Try again");
    laptop.files->Add({{laptop.root / "late.stl", "late.stl"}}, "Late", false);
    LetTimePass();
    EXPECT_TRUE(office.client->Storage().problems.empty());
    EXPECT_EQ(office.client->FilesAt({"late.stl"}).size(), 1U);
}

TEST_F(DriveVaultTest, CleanUpKeepsWhatCouldRepairAFile) {
    auto office = Open("Office");
    Add(office, "part.stl", "right");
    std::string used;
    google.Change([&](auto& files) {
        for (auto& [id, file] : files) {
            if (file.contents == "right") {
                used = file.about.value("id", std::string());
            }
        }
    });
    office.client->Upload(office.root / "part.stl", office.client->FilesAt({"part.stl"}).at(0).content);
    auto laptop = Open("Laptop");
    EXPECT_EQ(laptop.client->Storage().unused, 1) << "the same contents again, which no version names";
    google.Change([&](auto& files) {
        for (auto& [id, file] : files) {
            if (file.about.value("id", std::string()) == used) {
                file.about["trashed"] = true;
            }
        }
    });
    const auto report = laptop.client->CheckStorage();
    EXPECT_EQ(report.problems.size(), 1U);
    EXPECT_EQ(report.unused, 0);
    EXPECT_EQ(laptop.client->CleanUp().files, 0);
    EXPECT_EQ(office.files->Repair(report.problems), 1);
    LetTimePass();
    EXPECT_EQ(laptop.client->CleanUp().files, 1);
    EXPECT_TRUE(laptop.client->Storage().problems.empty());
}

TEST_F(DriveVaultTest, DevicesShareAChangeOrder) {
    auto office = Open("Office");
    const Id part = Add(office, "wheel.stl", "one");
    const Id order = office.client->AddOrder("Stronger wheel", "It broke");
    office.client->AddToOrder(order, {part}, OrderAction::Release);
    office.client->MoveOrder(order, OrderState::InReview, "Please look");
    auto laptop = Open("Laptop", "Ben");
    ASSERT_EQ(laptop.client->Orders().size(), 1U);
    laptop.client->MoveOrder(order, OrderState::Approved, "Fine");
    laptop.client->MoveOrder(order, OrderState::Released, {});
    LetTimePass();
    const auto here = office.client->Order(order);
    const auto there = laptop.client->Order(order);
    EXPECT_EQ(here.order.state, OrderState::Released);
    EXPECT_TRUE(here.isIntact);
    ASSERT_EQ(here.record.size(), 5U);
    EXPECT_EQ(here.record.back().user, "Ben");
    EXPECT_EQ(here.record.back().hash, there.record.back().hash) << "both devices have the same record";
    EXPECT_EQ(office.client->Files({part}).at(0).state, State::Released);
}

TEST_F(DriveVaultTest, DevicesShareABranch) {
    auto office = Open("Office");
    const Id part = Add(office, "wheel.stl", "one");
    const Id branch = office.client->StartBranch("Lighter", {part});
    auto laptop = Open("Laptop", "Ben");
    const Id there = laptop.client->FilesAt({"Branches/Lighter/wheel.stl"}).at(0).id;
    laptop.files->CheckOut({there});
    EXPECT_EQ(Contents(laptop.root / "Branches/Lighter/wheel.stl"), "one");
    Write(laptop.root / "Branches/Lighter/wheel.stl", "two");
    laptop.files->CheckIn({there}, "Thinner", false);
    laptop.client->TakeOver(branch, {}, "Fine");
    LetTimePass();
    office.files->Get({part});
    EXPECT_EQ(Contents(office.root / "wheel.stl"), "two");
    EXPECT_EQ(office.client->Branches().at(0).state, BranchState::TakenOver);
}

TEST_F(DriveVaultTest, DevicesShareTheRulesOfTheCompany) {
    const auto office = Client("Office");
    const auto laptop = Client("Laptop");
    const std::vector<std::string> rules{R"({"name":"Our parts"})"};
    office->ChangeAnnotationRules({}, rules);
    LetTimePass();
    EXPECT_EQ(laptop->AnnotationRules(), rules);
    EXPECT_REFUSED(laptop->ChangeAnnotationRules({}, {}), "Someone else");
    bool isNewFormat = false;
    google.Change([&](auto& files) {
        for (auto& [id, file] : files) {
            isNewFormat = isNewFormat || file.contents.contains("\"format\":10");
        }
    });
    EXPECT_TRUE(isNewFormat) << "Older versions ask for an update";
}

TEST_F(DriveVaultTest, ANewerFormatIsNotTouched) {
    const auto office = Client("Office");
    office->AddFolder(0, "Pump");
    google.Change([](auto& files) {
        for (auto& [id, file] : files) {
            if (file.about.value("name", std::string()) == "00000002.json") {
                file.contents.replace("\"format\":6", "\"format\":11");
            }
        }
    });
    EXPECT_REFUSED(Client("Laptop"), "Update Spark Designer");
}

TEST_F(DriveVaultTest, OldEntriesKeepTheirRules) {
    // Before format 2, nobody checked whether two assemblies contain each other.
    auto office = Open("Office");
    Add(office, "a.stl", "one");
    Add(office, "b.stl", "two");
    google.Change([](auto& files) {
        for (auto& [id, file] : files) {
            const auto name = file.about.value("name", std::string());
            if (name.ends_with(".json")) {
                file.contents.replace("\"format\":6", "\"format\":1");
                if (name == "00000002.json") {
                    // As if both had come in together
                    auto entry = nlohmann::json::parse(file.contents.toStdString());
                    auto& items = entry["request"]["items"];
                    items.push_back(items[0]);
                    items[1]["path"] = "c.stl";
                    items[0]["uses"] = {"c.stl"};
                    items[1]["uses"] = {"a.stl"};
                    entry["last"] = entry["last"].template get<int>() + 1;
                    file.contents = QByteArray::fromStdString(entry.dump());
                } else if (name == "00000003.json") {
                    auto entry = nlohmann::json::parse(file.contents.toStdString());
                    entry["last"] = entry["last"].template get<int>() + 1;
                    file.contents = QByteArray::fromStdString(entry.dump());
                }
            }
        }
    });
    auto laptop = Open("Laptop");
    const auto files = laptop.client->FilesAt({"a.stl", "b.stl", "c.stl"});
    ASSERT_EQ(files.size(), 3U);
    EXPECT_EQ(laptop.client->Details(files[0].id).uses.at(0).path, "c.stl");
    // The folder of the vault still has the label by which older devices find it.
    EXPECT_EQ(google.Count("spark3dVault", "1"), 1);
    laptop.client->AddFolder(0, "New");
    int newer = 0;
    for (const auto& [id, file] : google.Files()) {
        newer += file.contents.contains("\"format\":6") ? 1 : 0;
    }
    EXPECT_EQ(newer, 1);
}

TEST_F(DriveVaultTest, TwoDevicesCannotCloseALoop) {
    auto office = Open("Office");
    auto laptop = Open("Laptop", "Ben");
    const Id a = Add(office, "a.stl", "one");
    const Id b = Add(office, "b.stl", "two");
    office.client->CheckOut({a}, "Office");
    laptop.client->CheckOut({b}, "Laptop");
    const std::string one = office.client->Files({a}).at(0).content;
    const std::string two = office.client->Files({b}).at(0).content;
    const auto commit = [](Id file, const std::string& use, const std::string& hash) {
        CommitItem item;
        item.file = file;
        item.baseVersion = 1;
        item.uses = {use};
        item.content = hash;
        return Commit{{item}, {}, false, {}};
    };
    // Neither has seen the change of the other when it starts.
    office.client->CommitFiles(commit(a, "b.stl", two));
    EXPECT_REFUSED(laptop.client->CommitFiles(commit(b, "a.stl", one)), "contain itself");
    EXPECT_EQ(office.client->WhereUsed(b).items.size(), 2U);
}

TEST_F(DriveVaultTest, WhatNeedsAServerIsRefused) {
    const auto office = Client("Office");
    EXPECT_REFUSED(office->SharedViews(), "needs a Spark Vault server");
    EXPECT_REFUSED(office->Users(), "needs a Spark Vault server");
    EXPECT_REFUSED(office->SetPassword("Ada", {}, "long password"), "needs a Spark Vault server");
    EXPECT_REFUSED(office->SignIn("  ", {}), "Give your name");
    office->StoreShapes({}); // Stays on this device.
    EXPECT_EQ(google.Count("spark3d", "entry"), 1);
}

TEST_F(DriveVaultTest, AVaultInTheBinIsNoticed) {
    Drive()->Bin(vault.id);
    EXPECT_REFUSED(Client("Office"), "lies in the bin");
    EXPECT_TRUE(DriveVault::List(*Drive()).empty());
}

TEST_F(DriveVaultTest, VaultsAreFoundByTheirLabel) {
    const auto drive = Drive();
    static_cast<void>(DriveVault::Make(*drive, "Another"));
    static_cast<void>(drive->MakeFolder("Holidays", {}));
    const auto found = DriveVault::List(*drive);
    ASSERT_EQ(found.size(), 2U);
    EXPECT_EQ(found[0].name, "Another");
    EXPECT_EQ(found[1].id, vault.id);
    EXPECT_REFUSED(DriveVault::Make(*drive, "a/b"), "");
    EXPECT_EQ(drive->Account(), "someone@example.com");
}

TEST_F(DriveVaultTest, TheAccessIsRenewed) {
    const auto office = Client("Office");
    google.EndAccess();
    office->AddFolder(0, "Pump");
    google.EndAccess(true);
    try {
        office->AddFolder(0, "Valve");
        ADD_FAILURE();
    } catch (const VaultError& error) {
        EXPECT_EQ(error.What(), VaultError::Kind::SignIn) << error.what();
    }
}

// --- The sign-in ------------------------------------------------------------------------------------

class GoogleSignInTest : public testing::Test {
protected:
    void SetUp() override {
        qputenv("SPARK3D_GOOGLE_STAND_IN", google.Address().toLatin1());
        browser.setAutoDeleteReplies(true);
    }
    void TearDown() override { qunsetenv("SPARK3D_GOOGLE_STAND_IN"); }

    GoogleStandIn google;
    QNetworkAccessManager browser;
};

TEST_F(GoogleSignInTest, TheBrowserBringsTheAnswer) {
    QUrl shown;
    const auto token = SignInToGoogle(kClient, GoogleAddresses::Current(), [&](const QUrl& page) {
        shown = page;
        // Others can knock at the port too.
        QUrl wrong = GoogleStandIn::Allow(page);
        wrong.setQuery(QStringLiteral("state=guessed&code=stolen"));
        browser.get(QNetworkRequest(wrong));
        browser.get(QNetworkRequest(GoogleStandIn::Allow(page)));
    }, {});
    EXPECT_EQ(token, kToken);
    const QUrlQuery asked(shown);
    EXPECT_EQ(asked.queryItemValue(QStringLiteral("scope"), QUrl::FullyDecoded), QStringLiteral("https://www.googleapis.com/auth/drive.file"));
    EXPECT_EQ(asked.queryItemValue(QStringLiteral("code_challenge_method")), QStringLiteral("S256"));
    EXPECT_FALSE(shown.toString().contains(QStringLiteral("secret")));
}

TEST_F(GoogleSignInTest, DecliningAndCancellingEndIt) {
    EXPECT_REFUSED(SignInToGoogle(kClient, GoogleAddresses::Current(), [&](const QUrl& page) {
        QUrl back = GoogleStandIn::Allow(page);
        back.setQuery(back.query().section(QLatin1Char('&'), 0, 0) + QStringLiteral("&error=access_denied"));
        browser.get(QNetworkRequest(back));
    }, {}), "you declined");
    bool stop = false;
    EXPECT_REFUSED(SignInToGoogle(kClient, GoogleAddresses::Current(), [&](const QUrl&) { stop = true; }, [&stop]() { return stop; }), "Cancelled");
}

TEST_F(GoogleSignInTest, ACodeIsEnoughOnAPhone) {
    QString seen;
    const auto token = SignInToGoogleWithCode(kClient, GoogleAddresses::Current(), [&](const QUrl& page, const QString& code) {
        EXPECT_EQ(page.path(), QStringLiteral("/device"));
        seen = code;
        QTimer::singleShot(1500, &browser, [this]() { google.AnswerCode(true); }); // After the first question
    }, {});
    EXPECT_EQ(token, kToken);
    EXPECT_EQ(seen, QStringLiteral("ABCD-EFGH"));
    const auto noShow = [](const QUrl&, const QString&) {};
    google.AnswerCode(false);
    EXPECT_REFUSED(SignInToGoogleWithCode(kClient, GoogleAddresses::Current(), noShow, {}), "you declined");
    EXPECT_REFUSED(SignInToGoogleWithCode(kClient, GoogleAddresses::Current(), noShow, []() { return true; }), "Cancelled");
}

TEST_F(GoogleSignInTest, OnlyAClientFileIsAccepted) {
    QTemporaryDir folder;
    const fs::path file = ToPath(folder.filePath(QStringLiteral("client.json")));
    Write(file, R"({"installed": {"client_id": "an id", "client_secret": "not a secret"}})");
    EXPECT_EQ(GoogleClient::Read(file).id, "an id");
    Write(file, R"({"web": {"client_id": "an id"}})");
    EXPECT_REFUSED(GoogleClient::Read(file), "Desktop app");
    for (const char* text : {"", "[1]", "{}", R"({"installed": 3})", R"({"installed": {"client_id": 3}})"}) {
        Write(file, text);
        EXPECT_REFUSED(GoogleClient::Read(file), "not a client file");
    }
    EXPECT_REFUSED(GoogleClient::Read(ToPath(folder.path()) / "none.json"), "cannot be read");
}

TEST_F(GoogleSignInTest, OnlyAStandInOnThisComputerIsUsed) {
    qputenv("SPARK3D_GOOGLE_STAND_IN", "http://example.com");
    EXPECT_EQ(GoogleAddresses::Current().token, QUrl(QStringLiteral("https://oauth2.googleapis.com/token")));
    qputenv("SPARK3D_GOOGLE_STAND_IN", "http://127.0.0.1@example.com");
    EXPECT_EQ(GoogleAddresses::Current().token, QUrl(QStringLiteral("https://oauth2.googleapis.com/token")));
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
