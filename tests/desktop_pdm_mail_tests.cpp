// The window for e-mail notices in the Spark Vault tab. The mail goes to a stand-in in this program.
#include "desktop_pdm_fixture.hpp"
#include "mail_stand_in.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>

namespace {

class DesktopPdmMailTest : public DesktopPdmTest {
protected:
    static QPushButton* ButtonIn(QDialog& dialog, const char* name) { return dialog.findChild<QPushButton*>(QString::fromLatin1(name)); }
    static QString TextOf(QDialog& dialog, const char* name) { return dialog.findChild<QLabel*>(QString::fromLatin1(name))->text(); }
    static bool Await(QDialog& dialog, const char* name, const QString& part) {
        return QTest::qWaitFor([&]() { return TextOf(dialog, name).contains(part); }, 15000);
    }
    static void Type(QDialog& dialog, const char* name, const char* text) { dialog.findChild<QLineEdit*>(QString::fromLatin1(name))->setText(QString::fromLatin1(text)); }
};

TEST_F(DesktopPdmMailTest, AnAdministratorSetsItUpAndTries) {
    MailStandIn mail;
    Connect();
    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmMailDialog"));
        ASSERT_TRUE(Await(dialog, "pdmMailAbout", QStringLiteral("no e-mail yet")));
        EXPECT_FALSE(ButtonIn(dialog, "pdmMailTest")->isEnabled());
        auto* encryption = dialog.findChild<QComboBox*>(QStringLiteral("pdmMailEncryption"));
        auto* port = dialog.findChild<QSpinBox*>(QStringLiteral("pdmMailPort"));
        EXPECT_EQ(port->value(), 587);
        encryption->setCurrentIndex(1);
        emit encryption->activated(1);
        EXPECT_EQ(port->value(), 465);
        encryption->setCurrentIndex(0);
        dialog.findChild<QCheckBox*>(QStringLiteral("pdmMailIsOn"))->setChecked(true);
        Type(dialog, "pdmMailHost", "localhost");
        Type(dialog, "pdmMailUser", "vault");
        Type(dialog, "pdmMailPassword", "secret");
        port->setValue(mail.serverPort());
        Type(dialog, "pdmMailAddress", "ada@example.com");
        ButtonIn(dialog, "pdmMailSaveAccount")->click();
        ASSERT_TRUE(Await(dialog, "pdmMailState", QStringLiteral("the mail comes from")));
        Type(dialog, "pdmMailSender", "vault@example.com");
        ButtonIn(dialog, "pdmMailSaveAddress")->click(); // Leaves the rest as it was typed.
        ASSERT_TRUE(Await(dialog, "pdmMailState", QStringLiteral("address is saved")));
        ButtonIn(dialog, "pdmMailSaveAccount")->click();
        ASSERT_TRUE(Await(dialog, "pdmMailState", QStringLiteral("account is saved")));
        EXPECT_EQ(dialog.findChild<QLineEdit*>(QStringLiteral("pdmMailPassword"))->text(), QString());
        ButtonIn(dialog, "pdmMailTest")->click();
        ASSERT_TRUE(Await(dialog, "pdmMailState", QStringLiteral("has taken the test"))) << TextOf(dialog, "pdmMailAbout").toStdString();
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QStringLiteral("/pdm-mail.png"));
        }
        dialog.reject();
    });
    Click("pdmMailButton");
    ASSERT_EQ(mail.letters.size(), 1U);
    EXPECT_EQ(mail.letters[0].to, "ada@example.com");
}

} // namespace
