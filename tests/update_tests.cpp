// New versions: their order, and what is refused as a download.
#include "fake_github.hpp"

#include "spark3d/services/updates/release.hpp"
#include "spark3d/services/updates/updater.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QTemporaryDir>

#include <gtest/gtest.h>

namespace {

using namespace spark3d::services::updates;
using spark3d::tests::FakeGitHub;
using spark3d::kernel::Result;

const std::string kSetup = "Spark-Designer-v0.9.0-windows-x64-setup.exe";

class UpdaterTest : public ::testing::Test {
protected:
    Updater::Found Look(const char* current, Channel channel = Channel::Stable) {
        std::optional<Updater::Found> out;
        QEventLoop loop;
        updater.Look(*ReadVersion(current), channel, [&](const auto& found) {
            out = found;
            loop.quit();
        });
        loop.exec();
        return *out;
    }
    Result<Download> Get(const Release& release, const std::string& package = kSetup) {
        std::optional<Result<Download>> out;
        QEventLoop loop;
        updater.Get(release, package, folder.path(), {}, [&](const auto& done) {
            out = done;
            loop.quit();
        });
        if (!out) {
            loop.exec();
        }
        return *out;
    }
    /// Publishes 0.9.0 and returns what an update to it says.
    Result<Download> GetAfter(const std::function<void()>& change) {
        github.Publish("v0.9.0", {{kSetup, "the setup"}});
        change();
        const auto found = Look("0.8.0");
        EXPECT_TRUE(found && found.value) << found.error;
        return Get(*found.value);
    }
    void ExpectNothing() { EXPECT_TRUE(QDir(folder.path()).isEmpty()) << "a refused download stays on the computer"; }

    int count = 0;
    QCoreApplication app{count, nullptr};
    QTemporaryDir folder;
    FakeGitHub github;
    Updater updater{github, github.PublicKey()};
};

} // namespace

TEST(VersionTest, TheOrderIsThatOfSemVer) {
    const std::vector<std::string> order{"0.8.0-alpha", "0.8.0-alpha.1", "0.8.0-review.2", "0.8.0-review.14", "0.8.0-review.x", "v0.8.0", "0.8.1-review.1", "0.8.1",
                                         "0.10.0",      "1.0.0",         "2027.1.1",       "2027.1.2",        "2027.1.10",      "2027.2.1", "2027.12.1",      "2028.1.1"};
    for (std::size_t i = 0; i < order.size(); ++i) {
        for (std::size_t j = 0; j < order.size(); ++j) {
            const auto a = ReadVersion(order[i]);
            const auto b = ReadVersion(order[j]);
            ASSERT_TRUE(a && b);
            EXPECT_EQ(*a < *b, i < j) << order[i] << " and " << order[j];
            EXPECT_EQ(*a == *b, i == j);
        }
    }
    EXPECT_EQ(ReadVersion("v0.8.0-review.14")->Text(), "0.8.0-review.14");
    for (const char* wrong : {"", "v", "1.2", "1.2.3.4", "01.2.3", "1.2.3-", "1.2.3-a..b", "1.2.3-01", "1.2.3 ", "1.2.x", "calculix-2.22-1", "1.2.99999999999999999999"}) {
        EXPECT_FALSE(ReadVersion(wrong)) << wrong;
    }
}

TEST(ReleaseTest, OnlyUsableOnesAreRead) {
    const auto read = ReadReleases(R"([{"tag_name":"v0.9.0","draft":true},{"tag_name":"calculix-2.22"},{"tag_name":"v0.9.0","prerelease":true},7,
        {"tag_name":"v0.8.5","body":null,"assets":[{"name":"a","size":3,"browser_download_url":"https://example.com/a"},
         {"name":"b","size":3,"browser_download_url":"https://github.com/jraya113/SPARK3D/releases/download/v0.8.5/b"}]}])");
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.size(), 1u);
    EXPECT_EQ(read.value[0].Find("a"), nullptr) << "from another address";
    EXPECT_NE(read.value[0].Find("b"), nullptr);
    for (const char* wrong : {"", "{}", "[", "{\"message\":\"rate limit\"}"}) {
        EXPECT_FALSE(ReadReleases(wrong)) << wrong;
    }
}

TEST_F(UpdaterTest, TheChannelSaysWhichVersionsCount) {
    github.Publish("v0.9.0", {});
    github.Publish("v0.10.0-review.1", {});
    github.Publish("v0.8.0", {});
    EXPECT_EQ(Look("0.8.0").value->tag, "v0.9.0");
    EXPECT_EQ(Look("0.8.0", Channel::Review).value->tag, "v0.10.0-review.1");
    EXPECT_EQ(Look("0.9.0-review.3").value->tag, "v0.9.0") << "the stable version after a review";
    EXPECT_FALSE(Look("0.9.0").value);
    EXPECT_FALSE(Look("0.10.0-review.1", Channel::Review).value);
}

TEST_F(UpdaterTest, NothingAboutThePersonIsSent) {
    github.Publish("v0.9.0", {});
    ASSERT_TRUE(Look("0.8.0"));
    ASSERT_EQ(github.asked.size(), 1u);
    EXPECT_EQ(github.asked[0].header(QNetworkRequest::UserAgentHeader).toString(), QStringLiteral("Spark Designer"));
    EXPECT_FALSE(github.asked[0].url().toString().contains(QStringLiteral("0.8.0")));
}

TEST_F(UpdaterTest, WithoutANetworkThereIsAReason) {
    github.isOnline = false;
    const auto found = Look("0.8.0");
    EXPECT_FALSE(found);
    EXPECT_NE(found.error.find("cannot be reached"), std::string::npos) << found.error;
}

TEST_F(UpdaterTest, ACheckedDownloadIsThere) {
    const auto done = GetAfter([]() {});
    ASSERT_TRUE(done) << done.error;
    QFile file(done.value.file);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_EQ(file.readAll(), QByteArray("the setup"));
    file.close();
    EXPECT_TRUE(IsUnchanged(done.value));
    ASSERT_TRUE(file.open(QIODevice::Append));
    file.write("!");
    file.close();
    EXPECT_FALSE(IsUnchanged(done.value));
}

TEST_F(UpdaterTest, AChangedPackageIsRefused) {
    const auto done = GetAfter([&]() { github.Put("v0.9.0", kSetup, "the Setup"); });
    ASSERT_FALSE(done);
    EXPECT_NE(done.error.find("was changed"), std::string::npos) << done.error;
    ExpectNothing();
}

TEST_F(UpdaterTest, ALongerPackageIsRefused) {
    EXPECT_FALSE(GetAfter([&]() { github.Put("v0.9.0", kSetup, std::string(5000, 'x')); }));
    ExpectNothing();
}

TEST_F(UpdaterTest, ChangedChecksumsAreRefused) {
    const auto done = GetAfter([&]() { github.Put("v0.9.0", "SHA256SUMS", std::string(64, '0') + "  " + kSetup + "\n"); });
    ASSERT_FALSE(done);
    EXPECT_NE(done.error.find("signature is wrong"), std::string::npos) << done.error;
    ExpectNothing();
}

TEST_F(UpdaterTest, TheSignatureOfAnotherKeyIsRefused) {
    const FakeGitHub other;
    const std::string sums = std::string(64, '0') + "  " + kSetup + "\n";
    EXPECT_FALSE(GetAfter([&]() {
        github.Put("v0.9.0", "SHA256SUMS", sums);
        github.Put("v0.9.0", "SHA256SUMS.minisig", other.Sign(sums, "Spark Designer v0.9.0"));
    }));
    ExpectNothing();
}

TEST_F(UpdaterTest, TheSignatureOfAnOldVersionIsRefused) {
    const std::string sums = std::string(64, '0') + "  " + kSetup + "\n";
    const auto done = GetAfter([&]() {
        github.Put("v0.9.0", "SHA256SUMS", sums);
        github.Put("v0.9.0", "SHA256SUMS.minisig", github.Sign(sums, "Spark Designer v0.7.0"));
    });
    ASSERT_FALSE(done);
    EXPECT_NE(done.error.find("another version"), std::string::npos) << done.error;
}

TEST_F(UpdaterTest, AReleaseWithoutASignatureOrPackageGivesNothing) {
    github.Publish("v0.9.0", {{kSetup, "the setup"}}, false);
    EXPECT_FALSE(Get(*Look("0.8.0").value));
    github.Publish("v0.9.1", {{"other", "x"}});
    EXPECT_FALSE(Get(*Look("0.9.0").value));
    ExpectNothing();
}

TEST_F(UpdaterTest, WithoutAKeyNothingPasses) {
    github.Publish("v0.9.0", {{kSetup, "the setup"}});
    const auto release = *Look("0.8.0").value;
    const std::string sums = "x";
    EXPECT_FALSE(CheckSignature(sums, github.Sign(sums, "c"), ""));
    EXPECT_FALSE(Updater(github, "").CanCheck());
}

TEST_F(UpdaterTest, DamagedSignaturesDontCrash) {
    const std::string whole = github.Sign("content", "Spark Designer v1.0.0");
    ASSERT_TRUE(CheckSignature("content", whole, github.PublicKey()));
    for (std::size_t i = 0; i < whole.size(); ++i) {
        EXPECT_FALSE(CheckSignature("content", whole.substr(0, i), github.PublicKey()) && i + 1 < whole.size()) << i;
        std::string changed = whole;
        changed[i] = changed[i] == 'A' ? 'B' : 'A';
        static_cast<void>(CheckSignature("content", changed, github.PublicKey()));
    }
}

/// Made by scripts/sign_release.py with a key that was thrown away, so that the two stay together.
TEST(SignatureTest, TheScriptWritesWhatTheProgramReads) {
    const std::string key = "RWQ/q1r745007JaX1EFPxC+s2rA1ABB8YjCZA52g4E+yRGzrcfUFvHwY";
    const std::string sums = "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824  Spark-Designer-v0.9.0-linux-x64.deb\n";
    const std::string signature =
        "untrusted comment: signature of a release of Spark Designer\n"
        "RUQ/q1r745007HQPVOCl0HXm6dbNJBhtGDgBPONyoIJddrEwiX83HsgQkq5BMVh7aXfOjfa/3d6XE1S/2DNm1O1mdNRK6WPn6gU=\n"
        "trusted comment: Spark Designer v0.9.0\n"
        "ACeJOiHUIPsvOwf1AuoMMe7w/RRNzJMXMGftRxgt2X8sasXUmWIBaYQtdCEmt9Vvq2H/Glczc/xX3paN5lsqCA==\n";
    const auto checked = CheckSums(sums, signature, key, "v0.9.0");
    ASSERT_TRUE(checked) << checked.error;
    EXPECT_EQ(checked.value.size(), 1u);
    EXPECT_FALSE(CheckSums(sums, signature, key, "v0.9.1"));
}
