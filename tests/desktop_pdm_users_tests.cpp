// The window that sets who may use a vault.
#include "desktop_pdm_fixture.hpp"

#include <QComboBox>
#include <QPushButton>

#include <string>

namespace {

class DesktopPdmUsersTest : public DesktopPdmTest {
protected:
    /// Opens the window, and closes it after `use`.
    void UseUsers(std::function<void(QDialog&)> use) {
        bool isUsed = false;
        Next<QDialog>([&isUsed, use = std::move(use)](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmUsersDialog"));
            use(dialog);
            isUsed = true;
            dialog.reject();
        });
        Click("pdmUsersButton");
        EXPECT_TRUE(isUsed);
        Settle();
    }
    static void WaitForRows(const QDialog& dialog, int count) {
        const auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("pdmUsers"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == count; }, 20000)) << Said(dialog);
    }
    static std::string Said(const QDialog& dialog) { return dialog.findChild<QLabel*>(QStringLiteral("pdmUsersState"))->text().toStdString(); }
    static void WaitUntilSaid(const QDialog& dialog, const char* text) {
        ASSERT_TRUE(QTest::qWaitFor([&]() { return Said(dialog).find(text) != std::string::npos; }, 20000)) << Said(dialog);
    }
    static void Press(QDialog& dialog, const char* name) { dialog.findChild<QPushButton*>(QString::fromLatin1(name))->click(); }
    void NextPassword(const QString& password) {
        Next<QDialog>([password](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmPasswordDialog"));
            Type(dialog, "pdmPassword", password);
            Type(dialog, "pdmPasswordAgain", password);
            dialog.accept();
        });
    }
    [[nodiscard]] pdm::UserInfo User(const std::string& name) const {
        for (const auto& user : vault->Users()) {
            if (user.name == name) {
                return user;
            }
        }
        ADD_FAILURE() << "there is no " << name;
        return {};
    }
    bool MaySignIn(const char* name, const char* password) const {
        pdm::VaultClient client({QStringLiteral("127.0.0.1"), server->Port(), server->CertificateFingerprint()});
        static_cast<void>(client.Connect());
        try {
            static_cast<void>(client.SignIn(name, password));
            return true;
        } catch (const pdm::VaultError&) {
            return false;
        }
    }
};

TEST_F(DesktopPdmUsersTest, AUserIsAddedAndCanSignIn) {
    Connect();
    UseUsers([this](QDialog& dialog) {
        WaitForRows(dialog, 2);
        NextText(QStringLiteral(" carla "));
        NextPassword(QStringLiteral("tr0ubadour and 3"));
        Press(dialog, "pdmAddUser");
        WaitForRows(dialog, 3);
        EXPECT_TRUE(Said(dialog).starts_with("Added carla.")) << Said(dialog);
    });
    EXPECT_EQ(User("carla").role, pdm::Role::Editor);
    EXPECT_TRUE(MaySignIn("carla", "tr0ubadour and 3"));
}

TEST_F(DesktopPdmUsersTest, RightsAndPasswordsAreChanged) {
    Connect();
    UseUsers([this](QDialog& dialog) {
        WaitForRows(dialog, 2);
        Press(dialog, "pdmResetPassword");
        EXPECT_EQ(Said(dialog), "Select a user first.");

        auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("pdmUsers"));
        table->setCurrentCell(table->findItems(QStringLiteral("ben"), Qt::MatchExactly).at(0)->row(), 0);
        NextPassword(QStringLiteral("a new password"));
        Press(dialog, "pdmResetPassword");
        WaitUntilSaid(dialog, "Changed the password of ben.");
        EXPECT_TRUE(MaySignIn("ben", "a new password"));

        auto* role = dialog.findChild<QComboBox*>(QStringLiteral("role:ben"));
        role->setCurrentIndex(0);
        emit role->activated(0);
        WaitUntilSaid(dialog, "Changed ben.");
    });
    EXPECT_EQ(User("ben").role, pdm::Role::Viewer);
    UseUsers([](QDialog& dialog) {
        WaitForRows(dialog, 2);
        dialog.findChild<QCheckBox*>(QStringLiteral("active:ben"))->click();
        WaitUntilSaid(dialog, "Changed ben.");
    });
    EXPECT_FALSE(User("ben").active);
    EXPECT_FALSE(MaySignIn("ben", "a new password"));
}

TEST_F(DesktopPdmUsersTest, TheLastAdministratorStaysOne) {
    Connect();
    UseUsers([](QDialog& dialog) {
        WaitForRows(dialog, 2);
        auto* role = dialog.findChild<QComboBox*>(QStringLiteral("role:ada"));
        role->setCurrentIndex(1);
        emit role->activated(1);
        WaitUntilSaid(dialog, "at least one administrator");
        // The list shows again what the server has.
        const auto isBack = [&]() {
            const auto* now = dialog.findChild<QComboBox*>(QStringLiteral("role:ada"));
            return now && now->currentIndex() == static_cast<int>(pdm::Role::Administrator);
        };
        EXPECT_TRUE(QTest::qWaitFor(isBack, 20000));
    });
    EXPECT_EQ(User("ada").role, pdm::Role::Administrator);
}

TEST_F(DesktopPdmUsersTest, OnlyAnAdministratorMayOpenIt) {
    Connect(QStringLiteral("ben"), QStringLiteral("battery staple"));
    EXPECT_FALSE(Button("pdmUsersButton")->isEnabled());
}

} // namespace
