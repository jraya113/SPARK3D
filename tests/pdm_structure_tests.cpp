#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/workspace.hpp"

#include <gtest/gtest.h>

#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>

#include <algorithm>
#include <atomic>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <thread>

using namespace spark3d::services::pdm;
namespace fs = std::filesystem;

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

#define EXPECT_REFUSED(expression, part)                                            \
    do {                                                                            \
        const std::string reason = ErrorOf([&] { static_cast<void>(expression); }); \
        EXPECT_FALSE(reason.empty());                                               \
        EXPECT_NE(reason.find(part), std::string::npos) << reason;                  \
    } while (false)

using Counts = std::map<std::string, int>;

class StructureTest : public testing::Test {
protected:
    void SetUp() override {
        Vault::Create(Folder(), "Test vault", "Admin", "long password");
        vault = std::make_unique<Vault>(Folder());
    }

    fs::path Folder() const { return ToPath(folder.filePath(QStringLiteral("vault"))); }

    std::string Store(Vault& in, const std::string& text) const {
        const std::string hash = QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
        static std::atomic<int> uploads{0};
        const fs::path upload = in.IncomingFolder() / ("upload" + std::to_string(++uploads));
        Write(upload, text);
        in.AcceptContent(upload, hash);
        return hash;
    }

    /// Checks in what holds these files, with how often.
    CommitItem Item(Id file, const std::string& path, const Counts& counts, const Counts& standard = {}) {
        CommitItem item;
        item.file = file;
        item.baseVersion = file == 0 ? 0 : Get(file).version;
        item.path = path;
        item.content = Store(*vault, path + std::to_string(++number));
        for (const auto& [use, count] : counts) {
            item.uses.push_back(use);
        }
        item.isCounted = true;
        item.counts = counts;
        item.standardParts = standard;
        return item;
    }
    Id Add(const std::string& path, const Counts& counts = {}, const Counts& standard = {}) {
        return vault->CommitFiles(editor, {{Item(0, path, counts, standard)}, "First", false, "PC"}).front();
    }
    void Change(const std::vector<std::pair<Id, Counts>>& files) {
        Commit commit{{}, "Changed", false, "PC"};
        std::vector<Id> ids;
        for (const auto& [file, counts] : files) {
            ids.push_back(file);
            commit.items.push_back(Item(file, Get(file).path, counts));
        }
        vault->CheckOut(editor, ids, "PC");
        try {
            vault->CommitFiles(editor, commit);
        } catch (const VaultError&) {
            vault->UndoCheckOut(editor, ids);
            throw;
        }
    }
    void Release(const std::vector<Id>& files) { vault->SetState(approver, files, State::Released, {}); }
    void Revise(Id file) { vault->Revise(editor, {file}, {}); }

    FileInfo Get(Id file) const { return vault->Files({file}).at(0); }

    /// The version of each file that opening this one brings.
    std::map<std::string, int> Opened(Id file, int version = 0) const {
        std::map<std::string, int> versions;
        for (const auto& item : vault->FetchList({file}, version)) {
            versions[item.path] = item.version;
        }
        return versions;
    }
    static std::map<std::string, std::int64_t> TotalsOf(const Structure& structure) {
        std::map<std::string, std::int64_t> totals;
        for (std::size_t i = 1; i < structure.items.size(); ++i) {
            totals[structure.items[i].path] += structure.items[i].total;
        }
        return totals;
    }

    QTemporaryDir folder;
    std::unique_ptr<Vault> vault;
    int number = 0;
    const Vault::User editor{"Ed", Role::Editor};
    const Vault::User approver{"Ada", Role::Approver};
};

using Totals = std::map<std::string, std::int64_t>;
using Versions = std::map<std::string, int>;

// --- Assemblies that would contain themselves ----------------------------------------------------

TEST_F(StructureTest, AnAssemblyCannotContainItself) {
    const Id a = Add("a.sparks");
    const Id b = Add("b.sparks", {{"a.sparks", 1}});
    const Id c = Add("Pump/c.sparks", {{"b.sparks", 1}});
    EXPECT_REFUSED(Change({{a, {{"b.sparks", 1}}}}), "a.sparks would contain itself: a holds b, which holds a.");
    EXPECT_REFUSED(Change({{a, {{"Pump/c.sparks", 1}}}}), "a holds c, which holds b, which holds a.");
    EXPECT_EQ(Get(a).version, 1);
    EXPECT_TRUE(vault->Details(a).uses.empty());
    // Turned around in one check-in, it fits.
    Change({{c, {}}, {b, {{"Pump/c.sparks", 1}}}, {a, {{"b.sparks", 1}}}, });
}

TEST_F(StructureTest, TurningAnAssemblyAroundIsOneCheckIn) {
    const Id a = Add("a.sparks");
    const Id b = Add("b.sparks", {{"a.sparks", 1}});
    EXPECT_REFUSED(Change({{a, {{"b.sparks", 1}}}}), "contain itself");
    Change({{b, {}}, {a, {{"b.sparks", 1}}}});
    EXPECT_EQ(Opened(a), (Versions{{"a.sparks", 2}, {"b.sparks", 2}}));
}

TEST_F(StructureTest, NewFilesOfOneCheckInCannotContainEachOther) {
    const Commit commit{{Item(0, "a.sparks", {{"b.sparks", 1}}), Item(0, "b.sparks", {{"a.sparks", 1}})}, {}, false, "PC"};
    EXPECT_REFUSED(vault->CommitFiles(editor, commit), "contain itself");
    EXPECT_TRUE(vault->FilesIn(0).empty());
}

TEST_F(StructureTest, GoingBackToAnOldVersionCannotCloseALoop) {
    const Id b = Add("b.sparks");
    const Id a = Add("a.sparks", {{"b.sparks", 1}});
    Change({{a, {}}});
    Change({{b, {{"a.sparks", 1}}}});
    EXPECT_REFUSED(vault->RollBack(editor, a, 1, {}), "contain itself");
    EXPECT_EQ(Get(a).version, 2);
    vault->RollBack(editor, b, 1, {});
    vault->RollBack(editor, a, 1, {});
    EXPECT_EQ(vault->Details(a).uses.size(), 1U);
}

TEST_F(StructureTest, AnOldVersionOfItselfIsRefusedToo) {
    const Id a = Add("a.sparks");
    const Id b = Add("b.sparks", {{"a.sparks", 1}});
    Release({a, b});
    Revise(a);
    // The released b keeps version 1 of a, so nothing would run forever, but it would the next time b is changed.
    EXPECT_REFUSED(Change({{a, {{"b.sparks", 1}}}}), "contain itself");
}

TEST_F(StructureTest, AFixedOldVersionCannotCloseALoop) {
    const Id a = Add("a.sparks");
    const Id b = Add("b.sparks", {{"a.sparks", 1}});
    Change({{b, {}}});
    const Id c = Add("c.sparks", {{"b.sparks", 1}});
    Change({{a, {{"c.sparks", 1}}}}); // a, c, b without a
    EXPECT_REFUSED(vault->SetFollow(editor, c, {b}, Follow::Version, 1), "contain itself");
    EXPECT_EQ(Opened(c).at("b.sparks"), 2);
}

TEST_F(StructureTest, OnlyOneOfSeveralProgramsClosesALoop) {
    // Each thread has a connection of its own to the database, as separate programs have.
    for (int round = 0; round < 10; ++round) {
        const std::string end = std::to_string(round) + ".sparks";
        const std::vector<std::string> names{"a" + end, "b" + end, "c" + end};
        std::vector<Id> ids;
        for (const auto& name : names) {
            ids.push_back(Add(name));
        }
        vault->CheckOut(editor, ids, "PC");
        std::vector<Commit> commits;
        for (std::size_t i = 0; i < 3; ++i) {
            commits.push_back({{Item(ids[i], names[i], {{names[(i + 1) % 3], 1}})}, {}, false, "PC"});
        }
        std::vector<std::string> errors(3);
        std::vector<std::thread> threads;
        for (std::size_t i = 0; i < 3; ++i) {
            threads.emplace_back([&, i]() {
                errors[i] = ErrorOf([&] {
                    Vault own(Folder());
                    own.CommitFiles(editor, commits[i]);
                });
            });
        }
        for (auto& thread : threads) {
            thread.join();
        }
        EXPECT_EQ(std::ranges::count_if(errors, [](const auto& error) { return error.find("contain itself") != std::string::npos; }), 1)
            << errors[0] << "|" << errors[1] << "|" << errors[2];
        EXPECT_EQ(std::ranges::count(errors, std::string()), 2);
    }
}

TEST_F(StructureTest, RandomChangesNeverMakeALoop) {
    std::mt19937 random(7);
    constexpr int kFiles = 8;
    std::vector<Id> ids;
    std::vector<std::string> names;
    for (int i = 0; i < kFiles; ++i) {
        names.push_back("f" + std::to_string(i) + ".sparks");
        ids.push_back(Add(names.back()));
    }
    const auto pick = [&random](int most) { return static_cast<int>(random() % static_cast<unsigned>(most)); };
    std::vector<std::set<int>> uses(kFiles); // Of the latest versions
    const std::function<bool(int, int)> reaches = [&](int from, int to) {
        return from == to || std::ranges::any_of(uses[static_cast<std::size_t>(from)], [&](int next) { return reaches(next, to); });
    };
    int refused = 0;
    for (int step = 0; step < 300; ++step) {
        const int file = pick(kFiles);
        std::set<int> parts;
        for (int i = pick(3); i >= 0; --i) {
            if (const int part = pick(kFiles); part != file) {
                parts.insert(part);
            }
        }
        const bool closes = std::ranges::any_of(parts, [&](int part) { return reaches(part, file); });
        Counts counts;
        for (const int part : parts) {
            counts[names[static_cast<std::size_t>(part)]] = 1;
        }
        const auto error = ErrorOf([&] { Change({{ids[static_cast<std::size_t>(file)], counts}}); });
        EXPECT_EQ(error.empty(), !closes) << error;
        if (closes) {
            ++refused;
        } else {
            uses[static_cast<std::size_t>(file)] = parts;
        }
        ASSERT_NO_THROW(static_cast<void>(vault->PartsList(ids[static_cast<std::size_t>(file)])));
    }
    EXPECT_GT(refused, 20);
}

TEST_F(StructureTest, ALoopFromAnOlderVersionStillOpens) {
    const Id a = Add("a.sparks");
    const Id b = Add("b.sparks", {{"a.sparks", 1}});
    vault->SetRules(1); // What SPARK3D did before
    Change({{a, {{"b.sparks", 1}}}});
    vault->SetRules(kRules);
    EXPECT_EQ(Opened(a).size(), 2U);
    EXPECT_EQ(vault->WhereUsed(a).items.size(), 2U);
    EXPECT_REFUSED(vault->PartsList(a), "contains itself");
    EXPECT_REFUSED(Change({{b, {{"a.sparks", 2}}}}), "contain itself");
    Change({{b, {}}});
    EXPECT_EQ(TotalsOf(vault->PartsList(a)), (Totals{{"b.sparks", 1}}));
}

// --- Parts list and Where Used -------------------------------------------------------------------

TEST_F(StructureTest, ThePartsListCountsAllLevels) {
    Add("bolt.spark");
    Add("plate.spark");
    Add("old.spark");
    Add("arm.sparks", {{"bolt.spark", 4}, {"plate.spark", 1}}, {{"library:nut", 4}});
    Add("side.sparks", {{"arm.sparks", 2}, {"bolt.spark", 1}});
    const Id robot = Add("robot.sparks", {{"side.sparks", 2}, {"arm.sparks", 1}, {"bolt.spark", 3}, {"old.spark", 0}}, {{"library:nut", 1}});
    const auto list = vault->PartsList(robot);
    // 5 arms: 2 in each of 2 sides, and 1 more.
    EXPECT_EQ(TotalsOf(list),
              (Totals{{"side.sparks", 2}, {"arm.sparks", 5}, {"plate.spark", 5}, {"bolt.spark", 5 * 4 + 2 + 3}, {"old.spark", 0}, {"library:nut", 21}}));
    EXPECT_EQ(list.items[0].path, "robot.sparks");
    EXPECT_EQ(list.items[0].total, 1);
    EXPECT_TRUE(list.notCounted.empty());
    EXPECT_EQ(std::ranges::count(list.items, std::string("arm.sparks"), &StructureItem::path), 1);
    EXPECT_EQ(vault->Details(robot).uses.at(1).quantity, 3); // The bolts
}

TEST_F(StructureTest, AnOldPartsListStaysTheSame) {
    const Id bolt = Add("bolt.spark");
    const Id arm = Add("arm.sparks", {{"bolt.spark", 4}});
    Change({{bolt, {}}});
    Change({{arm, {{"bolt.spark", 6}}}});
    const auto old = vault->PartsList(arm, 1);
    ASSERT_EQ(old.items.size(), 2U);
    EXPECT_EQ(old.items[1].version, 1);
    EXPECT_EQ(old.items[1].latest, 2);
    EXPECT_EQ(old.items[1].total, 4);
    EXPECT_EQ(TotalsOf(vault->PartsList(arm)), (Totals{{"bolt.spark", 6}}));
}

TEST_F(StructureTest, ManyWaysToAPartAreCountedOnce) {
    // Each level holds the next one twice, over two ways: 4 to the power of 40 is more than a number can hold.
    Add("l0a.sparks");
    Add("l0b.sparks");
    Id top = 0;
    for (int level = 1; level <= 40; ++level) {
        const std::string below = "l" + std::to_string(level - 1);
        for (const char* side : {"a", "b"}) {
            top = Add("l" + std::to_string(level) + side + ".sparks", {{below + "a.sparks", 2}, {below + "b.sparks", 2}});
        }
    }
    const auto totals = TotalsOf(vault->PartsList(top));
    EXPECT_EQ(totals.at("l39a.sparks"), 2);
    EXPECT_EQ(totals.at("l38a.sparks"), 8);
    EXPECT_EQ(totals.at("l0a.sparks"), std::numeric_limits<std::int64_t>::max());
}

TEST_F(StructureTest, WhereUsedGoesUpToTheTop) {
    const Id bolt = Add("bolt.spark");
    const Id arm = Add("arm.sparks", {{"bolt.spark", 4}});
    const Id robot = Add("robot.sparks", {{"arm.sparks", 2}, {"bolt.spark", 1}});
    const Id former = Add("former.sparks", {{"bolt.spark", 1}});
    Change({{former, {}}});
    const auto used = vault->WhereUsed(bolt);
    EXPECT_EQ(TotalsOf(used), (Totals{{"arm.sparks", 4}, {"robot.sparks", 9}}));
    EXPECT_EQ(used.items[0].file, bolt);
    EXPECT_EQ(used.links.size(), 3U);
    EXPECT_EQ(TotalsOf(vault->WhereUsed(robot)), Totals());

    // An old version counts where something released still holds it.
    vault->SetState(approver, {bolt, arm, robot}, State::Released, {});
    Revise(arm);
    Change({{arm, {}}});
    const auto fixed = vault->WhereUsed(bolt);
    EXPECT_EQ(TotalsOf(fixed), (Totals{{"arm.sparks", 4}, {"robot.sparks", 9}}));
    const auto old = std::ranges::find(fixed.items, arm, &StructureItem::file);
    EXPECT_EQ(old->version, 1);
    EXPECT_EQ(old->latest, 2);
    vault->DeleteFiles({"Admin", Role::Administrator}, {robot});
    EXPECT_EQ(TotalsOf(vault->WhereUsed(bolt)), Totals());
}

TEST_F(StructureTest, FilesFromOlderVersionsAreCountedLater) {
    const Id bolt = Add("bolt.spark");
    CommitItem item = Item(0, "arm.sparks", {{"bolt.spark", 1}});
    item.isCounted = false;
    item.counts.clear();
    const Id arm = vault->CommitFiles(editor, {{item}, {}, false, "PC"}).front();
    auto list = vault->PartsList(arm);
    EXPECT_EQ(list.notCounted, std::vector<int>{0});
    EXPECT_EQ(list.items[1].total, kNotCounted);
    EXPECT_REFUSED(vault->StoreCounts({"Vera", Role::Viewer}, {{arm, 1, {{"bolt.spark", 7}}, {}}}), "needs the role Editor");
    vault->StoreCounts(editor, {{arm, 1, {{"bolt.spark", 7}, {"other.spark", 2}}, {{"library:nut", 2}}}});
    vault->StoreCounts(editor, {{arm, 1, {{"bolt.spark", 9}}, {}}}); // Known already
    list = vault->PartsList(arm);
    EXPECT_TRUE(list.notCounted.empty());
    EXPECT_EQ(TotalsOf(list), (Totals{{"bolt.spark", 7}, {"library:nut", 2}}));
    EXPECT_EQ(vault->WhereUsed(bolt).items.at(1).total, 7);
}

TEST_F(StructureTest, PatternsAndMirrorsAreCounted) {
    const fs::path file = ToPath(folder.filePath(QStringLiteral("arm.spark3d")));
    Write(file, R"({"format": "spark3d", "features": [
        {"id": "c1", "type": "Component", "component": "bolt.spark", "outputBody": "b1", "targetBody": "", "suppressed": false},
        {"id": "c2", "type": "Component", "component": "bolt.spark", "outputBody": "b2", "targetBody": "", "suppressed": true},
        {"id": "c3", "type": "Component", "component": "plate.spark", "outputBody": "b3", "targetBody": "", "suppressed": true, "notLoaded": true},
        {"id": "c4", "type": "Component", "component": "gone.spark", "outputBody": "b4", "targetBody": "", "suppressed": false, "rolledBack": true},
        {"id": "c5", "type": "Component", "component": "library:nut", "outputBody": "b5", "targetBody": "", "suppressed": false},
        {"id": "p1", "type": "LinearPattern", "outputBody": "", "targetBody": "b1", "suppressed": false, "frames": [[], [], []]},
        {"id": "m1", "type": "Mirror", "outputBody": "", "targetBody": "p1_copy2", "suppressed": false},
        {"id": "p2", "type": "LinearPattern", "outputBody": "", "targetBody": "b3", "suppressed": true, "suppressedWith": "c3", "frames": [[]]},
        {"id": "p3", "type": "LinearPattern", "outputBody": "", "targetBody": "b1", "suppressed": true, "frames": [[]]},
        {"id": "s1", "type": "Constraint", "outputBody": "", "targetBody": "b1", "suppressed": false, "frames": [[]]}]})");
    const auto facts = ReadFacts(file);
    EXPECT_EQ(facts.counts, (Counts{{"bolt.spark", 5}, {"gone.spark", 0}, {"plate.spark", 2}}));
    EXPECT_EQ(facts.standardParts, (Counts{{"library:nut", 1}}));
}

// --- Which version of a part ----------------------------------------------------------------------

TEST_F(StructureTest, AReleaseKeepsItsParts) {
    const Id bolt = Add("bolt.spark");
    const Id arm = Add("arm.sparks", {{"bolt.spark", 4}});
    const Id robot = Add("robot.sparks", {{"arm.sparks", 1}});
    Release({robot, arm, bolt});
    const auto boltOfArm = [&]() {
        const auto items = vault->PartsList(arm).items;
        const auto item = std::ranges::find(items, "bolt.spark", &StructureItem::path);
        const auto use = vault->Details(arm).uses.at(0);
        EXPECT_EQ(item->state, use.state);
        EXPECT_EQ(item->revision, use.revision);
        return NameOf(item->state) + " " + item->revision;
    };
    // The part goes on, and the assembly still holds what was released.
    Revise(bolt);
    EXPECT_EQ(boltOfArm(), "Released A");
    Change({{bolt, {}}});
    EXPECT_EQ(boltOfArm(), "Released A");
    Change({{Add("x.spark"), {}}});
    EXPECT_EQ(Opened(robot), (Versions{{"robot.sparks", 1}, {"arm.sparks", 1}, {"bolt.spark", 1}}));
    EXPECT_TRUE(vault->Details(arm).uses.at(0).isFixed);
    EXPECT_EQ(vault->Details(arm).uses.at(0).version, 1);
    EXPECT_EQ(vault->Details(arm).uses.at(0).latest, 2);
    // Back in work, it follows the newest one again.
    Revise(arm);
    EXPECT_EQ(boltOfArm(), "In Work B");
    EXPECT_EQ(vault->WhereUsed(bolt).items.at(0).revision, "B");
    EXPECT_EQ(Opened(arm).at("bolt.spark"), 2);
    EXPECT_EQ(Opened(robot).at("bolt.spark"), 1);
}

TEST_F(StructureTest, ReleasingAgainDoesNotChangeTheEarlierRelease) {
    const Id bolt = Add("bolt.spark");
    const Id arm = Add("arm.sparks", {{"bolt.spark", 4}});
    const Id robot = Add("robot.sparks", {{"arm.sparks", 1}});
    Release({bolt, arm, robot});
    Revise(bolt);
    Change({{bolt, {}}});
    Release({bolt});
    // The arm gets the new bolt without a change of its own file.
    Revise(arm);
    Release({arm});
    EXPECT_EQ(Get(arm).version, 2);
    EXPECT_EQ(Get(arm).revision, "B");
    EXPECT_EQ(vault->Details(arm).versions.at(0).revision, "B");
    EXPECT_EQ(vault->Details(arm).versions.at(1).revision, "A");
    EXPECT_EQ(Opened(arm), (Versions{{"arm.sparks", 2}, {"bolt.spark", 2}}));
    EXPECT_EQ(vault->Details(arm).uses.at(0).quantity, 4);
    EXPECT_EQ(Opened(robot), (Versions{{"robot.sparks", 1}, {"arm.sparks", 1}, {"bolt.spark", 1}}));
    // Taking it out of use and back is no new release.
    vault->SetState(approver, {robot}, State::Obsolete, {});
    Release({robot});
    EXPECT_EQ(Get(robot).version, 1);
}

TEST_F(StructureTest, WorkCanFollowReleasedVersions) {
    const Id bolt = Add("bolt.spark");
    const Id arm = Add("arm.sparks", {{"bolt.spark", 4}});
    EXPECT_REFUSED(vault->SetFollow(editor, arm, {bolt}, Follow::Released, 0), "no released version yet");
    Release({bolt});
    vault->SetFollow(editor, arm, {bolt}, Follow::Released, 0);
    Revise(bolt);
    Change({{bolt, {}}});
    EXPECT_EQ(Opened(arm).at("bolt.spark"), 1);
    EXPECT_EQ(vault->Details(arm).uses.at(0).follow, Follow::Released);
    // It can be released although someone works on the bolt.
    Release({arm});
    EXPECT_EQ(Opened(arm).at("bolt.spark"), 1);
    Revise(arm);
    Release({bolt});
    EXPECT_EQ(Opened(arm).at("bolt.spark"), 2);
    EXPECT_EQ(Opened(arm, 1).at("bolt.spark"), 1);

    vault->SetFollow(editor, arm, {bolt}, Follow::Version, 1);
    EXPECT_EQ(Opened(arm).at("bolt.spark"), 1);
    EXPECT_REFUSED(vault->SetFollow(editor, arm, {bolt}, Follow::Version, 8), "does not have version 8");
    Change({{arm, {{"bolt.spark", 5}}}}); // It stays with a new version of the assembly,
    EXPECT_EQ(Opened(arm).at("bolt.spark"), 1);
    Change({{arm, {}}}); // but not when the part was gone in between.
    Change({{arm, {{"bolt.spark", 5}}}});
    EXPECT_EQ(Opened(arm).at("bolt.spark"), 2);
}

TEST_F(StructureTest, OnlyApprovedPartsAreReleased) {
    const Id bolt = Add("bolt.spark");
    const Id arm = Add("arm.sparks", {{"bolt.spark", 4}});
    EXPECT_REFUSED(Release({arm}), "uses bolt.spark, which is In Work");
    Change({{bolt, {}}});
    vault->SetFollow(editor, arm, {bolt}, Follow::Version, 1);
    Release({bolt});
    EXPECT_REFUSED(Release({arm}), "uses version 1 of bolt.spark, which was never released");
    vault->SetFollow(editor, arm, {bolt}, Follow::Version, 2);
    vault->SetState(approver, {bolt}, State::Obsolete, {});
    EXPECT_REFUSED(Release({arm}), "which is Obsolete");
    Release({bolt});
    Release({arm});
    EXPECT_REFUSED(vault->SetFollow(editor, arm, {bolt}, Follow::Latest, 0), "stay as they are");
    EXPECT_REFUSED(vault->SetFollow(editor, Add("free.sparks"), {bolt}, Follow::Latest, 0), "does not use bolt.spark");
}

TEST_F(StructureTest, AReleaseHasOneVersionOfEachPart) {
    const Id bolt = Add("bolt.spark");
    const Id arm = Add("arm.sparks", {{"bolt.spark", 4}});
    Release({bolt, arm});
    Revise(bolt);
    Change({{bolt, {}}});
    Release({bolt});
    const Id robot = Add("robot.sparks", {{"arm.sparks", 1}, {"bolt.spark", 1}});
    EXPECT_EQ(Opened(robot).at("bolt.spark"), 2); // The one closest to the top
    EXPECT_REFUSED(Release({robot}), "two versions of bolt.spark");
    EXPECT_EQ(Get(robot).state, State::InWork);
    vault->SetFollow(editor, robot, {bolt}, Follow::Version, 1);
    Release({robot});
    EXPECT_EQ(Opened(robot).at("bolt.spark"), 1);
}

} // namespace
