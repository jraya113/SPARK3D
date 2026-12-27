// Branches of the PDM vault.
#include "spark3d/services/pdm/vault.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <tuple>

using namespace spark3d::services::pdm;
namespace fs = std::filesystem;

namespace {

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

class BranchesTest : public testing::Test {
protected:
    void SetUp() override {
        Vault::Create(Place(), "Test vault", "Admin", "long password");
        vault = std::make_unique<Vault>(Place());
    }
    fs::path Place() const { return fs::path(folder.path().toStdU16String()) / "vault"; }

    /// Checks in a file, or a new version of it, that holds one of each of `uses`.
    Id Store(const std::string& path, const std::vector<std::string>& uses = {}, Id file = 0) {
        const QByteArray text = QByteArray::fromStdString(path + std::to_string(++number)); // Never the same twice
        CommitItem item;
        item.file = file;
        item.path = path;
        item.uses = uses;
        item.content = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex().toStdString();
        const auto upload = vault->IncomingFolder() / std::to_string(number);
        QFile out(QString::fromStdU16String(upload.u16string()));
        EXPECT_TRUE(out.open(QIODevice::WriteOnly) && out.write(text) == text.size());
        out.close();
        vault->AcceptContent(upload, item.content);
        if (file != 0) {
            item.baseVersion = Get(file).version;
            vault->CheckOut(editor, {file}, "PC");
        }
        return vault->CommitFiles(editor, {{item}, "Stored", false, "PC"}).front();
    }
    FileInfo Get(Id file) const { return vault->Files({file}).at(0); }
    Id Find(const std::string& path) const {
        const auto found = vault->FilesAt({path});
        return found.empty() ? 0 : found.front().id;
    }
    BranchFile In(Id branch, const std::string& path) const {
        for (const auto& item : vault->FilesOfBranch(branch)) {
            if (item.path == path) {
                return item;
            }
        }
        ADD_FAILURE() << path << " is not in the branch";
        return {};
    }

    QTemporaryDir folder;
    std::unique_ptr<Vault> vault;
    int number = 0;
    const Vault::User editor{"Ed", Role::Editor};
    const Vault::User approver{"Ann", Role::Approver};
};

TEST_F(BranchesTest, TriesAChangeAndTakesItOver) {
    const Id wheel = Store("parts/wheel.SPARK");
    const Id axle = Store("axle.SPARKS", {"parts/wheel.SPARK"});
    const Id car = Store("car.SPARKS", {"axle.SPARKS"});
    const auto stored = vault->Storage().files;
    const Id branch = vault->StartBranch(editor, "Lighter", {axle});
    EXPECT_EQ(vault->Storage().files, stored) << "nothing is stored twice";
    EXPECT_EQ(vault->FilesOfBranch(branch).size(), 2U) << "without the car above";
    const Id wheelThere = Find("Branches/Lighter/parts/wheel.SPARK");
    const Id axleThere = Find("Branches/Lighter/axle.SPARKS");
    ASSERT_NE(wheelThere, 0);
    EXPECT_EQ(vault->Details(axleThere).uses.at(0).file, wheelThere) << "the branch uses its own parts";
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "changes nothing");
    EXPECT_REFUSED(vault->SetState(approver, {wheelThere}, State::Released, {}), "is in a branch");
    EXPECT_REFUSED(vault->StartBranch(editor, "Again", {wheelThere}), "in a branch already");

    Store("Branches/Lighter/parts/wheel.SPARK", {}, wheelThere);
    Store("Branches/Lighter/parts/rim.SPARK");
    Store("Branches/Lighter/axle.SPARKS", {"Branches/Lighter/parts/wheel.SPARK", "Branches/Lighter/parts/rim.SPARK"}, axleThere);
    EXPECT_EQ(Get(wheel).version, 1) << "the main version does not see it";
    EXPECT_EQ(In(branch, "parts/wheel.SPARK").change, BranchChange::Changed);
    EXPECT_EQ(In(branch, "parts/rim.SPARK").change, BranchChange::New);

    const auto content = Get(wheelThere).content;
    vault->TakeOver(editor, branch, {}, "Half the weight");
    EXPECT_EQ(Get(wheel).version, 2);
    EXPECT_EQ(Get(wheel).content, content);
    EXPECT_EQ(Get(car).version, 1);
    const auto uses = vault->Details(axle).uses;
    ASSERT_EQ(uses.size(), 2U);
    EXPECT_EQ(uses[0].path, "parts/rim.SPARK");
    EXPECT_EQ(uses[1].file, wheel);
    EXPECT_EQ(uses[1].version, 2);
    EXPECT_TRUE(Get(wheelThere).deleted);
    EXPECT_REFUSED(vault->DropBranch(editor, branch), "was taken over already");
    EXPECT_EQ(vault->Branches().at(0).state, BranchState::TakenOver);
    for (const auto& left : vault->Folders()) {
        EXPECT_NE(left.name, "Lighter");
    }
    vault->SetState(approver, {wheel, Find("parts/rim.SPARK"), axle}, State::Released, {});
}

TEST_F(BranchesTest, SomeoneChoosesWhenBothSidesChanged) {
    const Id wheel = Store("wheel.SPARK");
    const Id hub = Store("hub.SPARK");
    const Id axle = Store("axle.SPARKS", {"wheel.SPARK", "hub.SPARK"});
    const Id branch = vault->StartBranch(editor, "Lighter", {axle});
    const Id wheelThere = Find("Branches/Lighter/wheel.SPARK");
    const Id hubThere = Find("Branches/Lighter/hub.SPARK");
    for (const auto& [path, there, here] : {std::tuple{"wheel.SPARK", wheelThere, wheel}, std::tuple{"hub.SPARK", hubThere, hub}}) {
        Store(std::string("Branches/Lighter/") + path, {}, there);
        Store(path, {}, here);
    }
    Store("axle.SPARKS", {"wheel.SPARK", "hub.SPARK"}, axle);
    EXPECT_EQ(In(branch, "axle.SPARKS").change, BranchChange::Same) << "only the main version changed";
    EXPECT_EQ(In(branch, "hub.SPARK").change, BranchChange::Both);
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "hub.SPARK, wheel.SPARK. Choose");
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {{wheelThere}, {}}, {}), "main version: hub.SPARK. Choose");
    const auto wanted = Get(wheelThere).content;
    const auto kept = Get(hub).content;
    vault->TakeOver(editor, branch, {{wheelThere}, {hubThere}}, {});
    EXPECT_EQ(Get(wheel).content, wanted);
    EXPECT_EQ(Get(wheel).version, 3);
    EXPECT_EQ(Get(hub).content, kept);
    EXPECT_EQ(Get(axle).version, 2);
}

TEST_F(BranchesTest, WhatIsInTheWayStopsAllOfIt) {
    const Id wheel = Store("wheel.SPARK");
    const Id hub = Store("hub.SPARK");
    const Id branch = vault->StartBranch(editor, "Lighter", {wheel, hub});
    const Id wheelThere = Find("Branches/Lighter/wheel.SPARK");
    Store("Branches/Lighter/wheel.SPARK", {}, wheelThere);
    Store("Branches/Lighter/hub.SPARK", {}, Find("Branches/Lighter/hub.SPARK"));
    vault->SetState(approver, {wheel}, State::Released, {});
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "wheel.SPARK is Released");
    EXPECT_EQ(Get(hub).version, 1);
    vault->Revise(editor, {wheel}, {});
    vault->CheckOut(editor, {wheelThere}, "PC");
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "is checked out");
    vault->UndoCheckOut(editor, {wheelThere});
    Store("Branches/Lighter/new.SPARK");
    Store("new.SPARK");
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "added to the main version too");
    vault->DeleteFiles(editor, {Find("Branches/Lighter/new.SPARK"), hub});
    EXPECT_EQ(In(branch, "hub.SPARK").change, BranchChange::Lost);
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "Choose which");
    vault->TakeOver(editor, branch, {{}, {Find("Branches/Lighter/hub.SPARK")}}, {});
    EXPECT_EQ(Get(wheel).version, 2);
    EXPECT_TRUE(Get(hub).deleted);
}

TEST_F(BranchesTest, ALoopIsRefusedWhenTheBranchComesBack) {
    const Id a = Store("a.SPARKS");
    const Id b = Store("b.SPARKS");
    const Id branch = vault->StartBranch(editor, "Turned", {a, b});
    Store("Branches/Turned/a.SPARKS", {"Branches/Turned/b.SPARKS"}, Find("Branches/Turned/a.SPARKS"));
    Store("b.SPARKS", {"a.SPARKS"}, b);
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "would contain itself");
    EXPECT_EQ(Get(a).version, 1);
}

TEST_F(BranchesTest, AnAssemblyKeepsItsPartsInTheMainVersion) {
    const Id wheel = Store("parts/wheel.SPARK");
    const Id axle = Store("axle.SPARKS", {"parts/wheel.SPARK"});
    const Id bolt = Store("lib/bolt.SPARK");
    const Id branch = vault->StartBranch(editor, "Bolted", {axle});
    const Id axleThere = Find("Branches/Bolted/axle.SPARKS");
    // The way from the branch to this bolt would lead nowhere from the main folder.
    Store("Branches/Bolted/axle.SPARKS", {"Branches/Bolted/parts/wheel.SPARK", "lib/bolt.SPARK"}, axleThere);
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "uses lib/bolt.SPARK from outside the branch");
    EXPECT_EQ(Get(axle).version, 1);
    // Both copies of one part at once
    Store("Branches/Bolted/axle.SPARKS", {"Branches/Bolted/parts/wheel.SPARK", "parts/wheel.SPARK"}, axleThere);
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "uses parts/wheel.SPARK from outside the branch");

    vault->AddToBranch(editor, branch, {bolt, wheel}); // The branch has the wheel already.
    EXPECT_EQ(vault->FilesOfBranch(branch).size(), 3U);
    Store("Branches/Bolted/axle.SPARKS", {"Branches/Bolted/parts/wheel.SPARK", "Branches/Bolted/lib/bolt.SPARK"}, axleThere);
    vault->TakeOver(editor, branch, {}, {});
    const auto uses = vault->Details(axle).uses;
    ASSERT_EQ(uses.size(), 2U);
    EXPECT_EQ(uses[0].file, bolt);
    EXPECT_EQ(uses[1].file, wheel);
    EXPECT_REFUSED(vault->AddToBranch(editor, branch, {bolt}), "was taken over already");
}

TEST_F(BranchesTest, ARenamedPartStopsTheTakeOver) {
    const Id wheel = Store("wheel.SPARK");
    const Id axle = Store("axle.SPARKS");
    const Id branch = vault->StartBranch(editor, "Named", {axle, wheel});
    const Id wheelThere = Find("Branches/Named/wheel.SPARK");
    vault->RenameFile(editor, wheelThere, "disc.SPARK");
    Store("Branches/Named/axle.SPARKS", {"Branches/Named/disc.SPARK"}, Find("Branches/Named/axle.SPARKS"));
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "Branches/Named/disc.SPARK is wheel.SPARK there");
    EXPECT_EQ(Get(axle).version, 1);
    vault->RenameFile(editor, wheel, "disc.SPARK");
    vault->TakeOver(editor, branch, {}, {});
    EXPECT_EQ(vault->Details(axle).uses.at(0).file, wheel);
}

TEST_F(BranchesTest, AMovedPartStopsTheTakeOver) {
    const Id wheel = Store("wheel.SPARK");
    const Id axle = Store("axle.SPARKS");
    const Id branch = vault->StartBranch(editor, "Sorted", {axle, wheel});
    const Id wheelThere = Find("Branches/Sorted/wheel.SPARK");
    const Id parts = vault->AddFolder(editor, Get(wheelThere).folder, "parts");
    vault->MoveFile(editor, wheelThere, parts);
    Store("Branches/Sorted/axle.SPARKS", {"Branches/Sorted/parts/wheel.SPARK"}, Find("Branches/Sorted/axle.SPARKS"));
    EXPECT_REFUSED(vault->TakeOver(editor, branch, {}, {}), "parts/wheel.SPARK is wheel.SPARK there");
    EXPECT_EQ(Get(axle).version, 1);
}

TEST_F(BranchesTest, ADroppedBranchLeavesTheMainVersionAlone) {
    const Id wheel = Store("wheel.SPARK");
    const Id branch = vault->StartBranch(editor, "Lighter", {wheel});
    const Id there = Find("Branches/Lighter/wheel.SPARK");
    Store("Branches/Lighter/wheel.SPARK", {}, there);
    vault->DropBranch(editor, branch);
    EXPECT_EQ(Get(wheel).version, 1);
    EXPECT_TRUE(Get(there).deleted);
    EXPECT_REFUSED(vault->StartBranch(editor, "Lighter", {wheel}), "Choose another name");
    EXPECT_REFUSED(vault->FilesOfBranch(branch), "was dropped");
}

TEST_F(BranchesTest, ABranchOfAReleaseHasItsPartsAsTheyWere) {
    const Id wheel = Store("wheel.SPARK");
    const Id axle = Store("axle.SPARKS", {"wheel.SPARK"});
    vault->SetState(approver, {wheel, axle}, State::Released, {});
    const auto released = Get(wheel).content;
    vault->Revise(editor, {wheel}, {});
    Store("wheel.SPARK", {}, wheel);
    const Id branch = vault->StartBranch(editor, "Repair", {axle});
    EXPECT_EQ(Get(Find("Branches/Repair/wheel.SPARK")).content, released);
    EXPECT_EQ(Get(Find("Branches/Repair/axle.SPARKS")).state, State::InWork);
    EXPECT_EQ(In(branch, "wheel.SPARK").change, BranchChange::Same);
    EXPECT_EQ(In(branch, "wheel.SPARK").baseVersion, 1);
}

} // namespace
