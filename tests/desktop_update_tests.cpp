#include "desktop_test_fixture.hpp"
#include "fake_github.hpp"

#include "app_options.hpp"
#include "settings.hpp"
#include "spark3d/ui/desktop/update_controller.hpp"

#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTextBrowser>
#include <QUrl>

using namespace spark3d::ui::desktop;
using spark3d::services::updates::Channel;

namespace {

class DesktopUpdateTest : public DesktopWorkspaceTest {
protected:
    ~DesktopUpdateTest() override { Forget(); }
    void SetUp() override {
        DesktopWorkspaceTest::SetUp();
        Forget();
    }
    static void Forget() {
        auto settings = Settings();
        for (const char* key : {"updates/lastLook", "updates/reopen", "updates/expected", "updates/skipped", kLookForUpdates, kUpdateReviews}) {
            settings.remove(QLatin1String(key));
        }
    }
};

/// Takes the pages that would open in the web browser.
class PageCatcher final : public QTextBrowser {
public:
    PageCatcher() { QDesktopServices::setUrlHandler(QStringLiteral("https"), this, "setSource"); }
    ~PageCatcher() override { QDesktopServices::unsetUrlHandler(QStringLiteral("https")); }
    QStringList pages;

protected:
    void doSetSource(const QUrl& page, QTextDocument::ResourceType) override { pages << page.toString(); }
};

} // namespace

TEST_F(DesktopUpdateTest, ItLooksByItselfOnceADay) {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    EXPECT_TRUE(UpdateController::IsTime(now));
    Settings().setValue(QStringLiteral("updates/lastLook"), now.addSecs(-3600));
    EXPECT_FALSE(UpdateController::IsTime(now));
    EXPECT_TRUE(UpdateController::IsTime(now.addDays(1)));
    Settings().setValue(QStringLiteral("updates/lastLook"), now.addDays(30));
    EXPECT_TRUE(UpdateController::IsTime(now)) << "the clock was wrong before";
    Settings().setValue(QLatin1String(kLookForUpdates), false);
    EXPECT_FALSE(UpdateController::IsTime(now.addYears(1)));
}

TEST_F(DesktopUpdateTest, StableVersionsAreTheUsualChoice) {
    EXPECT_EQ(UpdateController::ChosenChannel(), Channel::Stable);
    Settings().setValue(QLatin1String(kUpdateReviews), true);
    EXPECT_EQ(UpdateController::ChosenChannel(), Channel::Review);
}

TEST_F(DesktopUpdateTest, TheWindowShowsWhatIsNew) {
    spark3d::tests::FakeGitHub github;
    github.Publish("v9.0.0", {});
    UpdateController controller(workspace, &github);
    controller.ShowWindow();
    const QPointer<QDialog> window = workspace.findChild<QDialog*>(QStringLiteral("updateWindow"));
    ASSERT_TRUE(window);
    const auto* text = window->findChild<QLabel*>(QStringLiteral("updateText"));
    ASSERT_TRUE(QTest::qWaitFor([&]() { return text->text().contains(QStringLiteral("9.0.0")); }, 5000)) << text->text().toStdString();
    EXPECT_TRUE(window->findChild<QTextBrowser*>(QStringLiteral("updateNotes"))->toPlainText().contains(QStringLiteral("New: things")));
    // Without a signature nothing is downloaded.
    EXPECT_EQ(window->findChild<QPushButton*>(QStringLiteral("goOnWithUpdate"))->text(), QStringLiteral("Open Download Page"));
    EXPECT_EQ(github.asked.size(), 1u);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_FALSE(window);
}

TEST_F(DesktopUpdateTest, WithoutANetworkOneCanTryAgain) {
    spark3d::tests::FakeGitHub github;
    github.isOnline = false;
    UpdateController controller(workspace, &github);
    controller.ShowWindow();
    const QPointer<QDialog> window = workspace.findChild<QDialog*>(QStringLiteral("updateWindow"));
    ASSERT_TRUE(window);
    const auto* button = window->findChild<QPushButton*>(QStringLiteral("goOnWithUpdate"));
    EXPECT_TRUE(QTest::qWaitFor([&]() { return button->text() == QStringLiteral("Try Again"); }, 5000));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

TEST_F(DesktopUpdateTest, AfterAFailureItLooksAgainAndOpensThePage) {
    spark3d::tests::FakeGitHub github;
    github.isOnline = false;
    PageCatcher browser;
    UpdateController controller(workspace, &github);
    controller.ShowWindow();
    const QPointer<QDialog> window = workspace.findChild<QDialog*>(QStringLiteral("updateWindow"));
    ASSERT_TRUE(window);
    const auto* text = window->findChild<QLabel*>(QStringLiteral("updateText"));
    auto* button = window->findChild<QPushButton*>(QStringLiteral("goOnWithUpdate"));
    ASSERT_TRUE(QTest::qWaitFor([&]() { return button->text() == QStringLiteral("Try Again"); }, 5000));

    github.isOnline = true;
    button->click();
    ASSERT_TRUE(QTest::qWaitFor([&]() { return text->text().startsWith(QStringLiteral("There is no released version")); }, 5000)) << text->text().toStdString();
    EXPECT_TRUE(button->isHidden());
    window->findChild<QPushButton*>(QStringLiteral("updatePage"))->click();
    ASSERT_EQ(browser.pages.size(), 1) << "the list of all versions";
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    github.Publish("v9.0.0", {});
    controller.ShowWindow();
    const QPointer<QDialog> again = workspace.findChild<QDialog*>(QStringLiteral("updateWindow"));
    ASSERT_TRUE(again);
    auto* open = again->findChild<QPushButton*>(QStringLiteral("goOnWithUpdate"));
    ASSERT_TRUE(QTest::qWaitFor([&]() { return open->text() == QStringLiteral("Open Download Page"); }, 5000));
    open->click();
    ASSERT_EQ(browser.pages.size(), 2);
    EXPECT_TRUE(browser.pages.back().contains(QStringLiteral("v9.0.0"))) << browser.pages.back().toStdString();
    again->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
