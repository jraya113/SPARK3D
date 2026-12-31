#include "pdm_mail.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QSpinBox>
#include <QTimer>

#include <chrono>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr std::chrono::milliseconds kAskAgain{500};

QString Q(const std::string& text) { return QString::fromStdString(text); }

} // namespace

PdmMailDialog::PdmMailDialog(PdmSession& session, bool isAdministrator, QWidget* parent)
    : PdmListDialog("pdmMailDialog", tr("E-Mail Notices"), session, parent), isAdministrator_(isAdministrator) {
    const auto line = [this](const char* name) {
        auto* field = new QLineEdit(this);
        field->setObjectName(QString::fromLatin1(name));
        connect(field, &QLineEdit::textChanged, this, [this]() { UpdateButtons(); });
        return field;
    };
    about_ = new QLabel(this);
    about_->setObjectName(QStringLiteral("pdmMailAbout"));
    about_->setWordWrap(true);
    form_->addRow(about_);
    address_ = line("pdmMailAddress");
    address_->setInputMethodHints(Qt::ImhEmailCharactersOnly);
    form_->addRow(tr("Your e-mail address"), address_);
    auto* row = new QHBoxLayout;
    AddButton(*row, "pdmMailSaveAddress", tr("Save My Address"), [this]() { return address_->text().trimmed() != Q(state_.address); }, [this]() { SaveAddress(); });
    row->addStretch();
    form_->addRow(row);
    if (isAdministrator_) {
        host_ = line("pdmMailHost");
        user_ = line("pdmMailUser");
        sender_ = line("pdmMailSender");
        AddAccount();
    }
    AddState("pdmMailState");
    Finish();
    resize(560, sizeHint().height());
    Load<MailState>(
        [](PdmSession::Access& access) { return access.client->Mail(); },
        [this](const MailState& state) {
            Show(state);
            address_->setText(Q(state.address));
            ShowAccount();
        },
        {});
}

void PdmMailDialog::AddAccount() {
    isOn_ = new QCheckBox(tr("This server sends e-mail"), this);
    isOn_->setObjectName(QStringLiteral("pdmMailIsOn"));
    form_->addRow(isOn_);
    form_->addRow(tr("Mail server"), host_);
    encryption_ = new QComboBox(this);
    encryption_->setObjectName(QStringLiteral("pdmMailEncryption"));
    encryption_->addItems({tr("STARTTLS, mostly port 587"), tr("TLS or SSL, mostly port 465")});
    form_->addRow(tr("Encryption"), encryption_);
    port_ = new QSpinBox(this);
    port_->setObjectName(QStringLiteral("pdmMailPort"));
    port_->setRange(1, 65535);
    form_->addRow(tr("Port"), port_);
    connect(encryption_, &QComboBox::activated, this, [this](int chosen) { port_->setValue(chosen == 1 ? kDirectMailPort : kMailPort); });
    form_->addRow(tr("User name"), user_);
    password_ = AddPassword(*form_, "pdmMailPassword", tr("Password"));
    form_->addRow(tr("Sender's address"), sender_);
    isBrief_ = new QCheckBox(tr("Leave out names and comments"), this);
    isBrief_->setObjectName(QStringLiteral("pdmMailIsBrief"));
    form_->addRow(isBrief_);
    auto* row = new QHBoxLayout;
    AddButton(*row, "pdmMailSaveAccount", tr("Save Account"), []() { return true; }, [this]() { SaveAccount(); });
    AddButton(*row, "pdmMailTest", tr("Send a Test"), [this]() { return state_.isOn && !state_.address.empty() && !state_.isSending; }, [this]() { Test(); });
    row->addStretch();
    form_->addRow(row);
}

void PdmMailDialog::Show(const MailState& state) {
    state_ = state;
    QString about = state.isOn         ? tr("You get an e-mail when something new waits for you in this vault.")
                    : isAdministrator_ ? tr("This server sends no e-mail yet. Enter an account that it can send with.")
                                       : tr("This server sends no e-mail yet. An administrator can turn it on.");
    if (state.isOn && state.address.empty()) {
        about = tr("Enter your address to get an e-mail when something new waits for you in this vault.");
    }
    if (!state.problem.empty()) {
        about += QLatin1Char('\n') + tr("The last e-mail did not go out. %1").arg(Q(state.problem));
    } else if (state.lastSent != 0) {
        about += QLatin1Char('\n') + tr("Last e-mail: %1").arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(state.lastSent), QLocale::ShortFormat));
    }
    about_->setText(about);
}

void PdmMailDialog::ShowAccount() {
    if (!isAdministrator_) {
        return;
    }
    const auto& account = state_.account;
    isOn_->setChecked(account.isOn);
    host_->setText(Q(account.host));
    encryption_->setCurrentIndex(account.isDirect ? 1 : 0);
    port_->setValue(account.port);
    user_->setText(Q(account.user));
    password_->clear();
    password_->setPlaceholderText(state_.hasPassword ? tr("The server knows it") : QString());
    sender_->setText(Q(account.sender));
    isBrief_->setChecked(account.isBrief);
}

MailAccount PdmMailDialog::Entered() const {
    MailAccount account;
    account.isOn = isOn_->isChecked();
    account.host = host_->text().trimmed().toStdString();
    account.port = port_->value();
    account.isDirect = encryption_->currentIndex() == 1;
    account.user = user_->text().trimmed().toStdString();
    account.password = password_->text().toStdString();
    account.sender = sender_->text().trimmed().toStdString();
    account.isBrief = isBrief_->isChecked();
    return account;
}

void PdmMailDialog::SaveAddress() {
    const auto address = address_->text().trimmed().toStdString();
    Load<MailState>(
        [address](PdmSession::Access& access) {
            access.client->SetMailAddress(address);
            return access.client->Mail();
        },
        [this](const MailState& state) { Show(state); }, address.empty() ? tr("You get no more e-mail.") : tr("Your address is saved."));
}

void PdmMailDialog::SaveAccount() {
    Load<MailState>(
        [account = Entered()](PdmSession::Access& access) {
            access.client->SetMailAccount(account);
            return access.client->Mail();
        },
        [this](const MailState& state) {
            Show(state);
            ShowAccount();
        },
        tr("The account is saved."));
}

void PdmMailDialog::Test() {
    Load<bool>(
        [](PdmSession::Access& access) {
            access.client->TestMail();
            return true;
        },
        [this](bool) { AwaitTest(); }, tr("Sending the test..."));
}

void PdmMailDialog::AwaitTest() {
    const auto show = [this](const MailState& state) {
        Show(state);
        if (state.isSending) {
            AwaitTest();
            return;
        }
        QTimer::singleShot(0, this, [this]() { // After the line below was set
            Say(state_.problem.empty() ? tr("The mail server has taken the test. Look for it in your mailbox.") : tr("The test did not go out."), !state_.problem.empty());
        });
    };
    QTimer::singleShot(kAskAgain, this, [this, show]() {
        Load<MailState>([](PdmSession::Access& access) { return access.client->Mail(); }, show, tr("Sending the test..."));
    });
}

} // namespace spark3d::ui::desktop
