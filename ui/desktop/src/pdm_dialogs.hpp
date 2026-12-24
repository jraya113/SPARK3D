#pragma once

#include "pdm_session.hpp"

#include <QDialog>
#include <QRect>
#include <QUrl>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace spark3d::ui::desktop {

/// Where a dialog goes while the keyboard of a tablet covers the screen from `keyboardTop` down, so
/// that its buttons stay in reach. It is moved up, and only made lower when that is not enough.
[[nodiscard]] QRect AboveKeyboard(const QRect& dialog, int screenTop, int keyboardTop);

/// A dialog that says below its fields why it cannot be accepted yet.
class PdmDialog : public QDialog {
public:
    void accept() override;
#ifdef Q_OS_ANDROID
    void paintEvent(QPaintEvent* event) override;
#endif

protected:
    PdmDialog(const char* name, const QString& title, const QString& acceptText, QWidget* parent);
    /// Why the entries cannot be used, or nothing.
    [[nodiscard]] virtual QString Problem() const { return {}; }
    void Finish(); // Adds the message and the buttons
    void Fit();    // Makes the dialog as high as its fields need now

    QFormLayout* form_ = nullptr;

private:
    void KeepAboveKeyboard();

    QString acceptText_;
    QLabel* message_ = nullptr;
};

[[nodiscard]] QLineEdit* AddPassword(QFormLayout& form, const char* name, const QString& label);

/// Asks where the vault is, on a server or in Google Drive, and for a user. Another button makes a vault on this computer
/// instead.
class PdmConnectDialog final : public PdmDialog {
public:
    /// What is known about Google already.
    struct Google {
        bool first = false;     // Google Drive was used last
        bool hasClient = false; // The client file was chosen before
        bool hasVault = false;  // So this one opens again
    };
    PdmConnectDialog(const PdmSession::Login& last, const QString& localName, const Google& google, QWidget* parent);
    [[nodiscard]] PdmSession::Login Entered() const;
    [[nodiscard]] bool WantsServer() const { return wantsServer_; }
    [[nodiscard]] bool WantsDrive() const;
    [[nodiscard]] QString ClientFile() const; // Empty to use the one from before
    [[nodiscard]] bool WantsOtherVault() const;

private:
    void ShowFields();
    [[nodiscard]] QString Problem() const override;

    PdmSession::Login last_;
    QString localName_;
    Google google_;
    bool wantsServer_ = false;
    QComboBox* place_ = nullptr;
    QLineEdit* server_ = nullptr;
    QLineEdit* clientFile_ = nullptr;
    QCheckBox* otherVault_ = nullptr;
    QLabel* driveNote_ = nullptr;
    QLabel* serverNote_ = nullptr;
    QPushButton* setUp_ = nullptr;
    QLineEdit* user_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLineEdit* folder_ = nullptr;
};

/// Shows the code that Google wants to have. Whoever made it closes it when Google has answered.
class PdmCodeDialog final : public PdmDialog {
public:
    PdmCodeDialog(const QUrl& page, const QString& code, QWidget* parent);
    void accept() override;

private:
    QUrl page_;
    QString code_;
};

/// Lets the user choose one of the vaults in their Google Drive, or name a new one.
class PdmDriveVaultDialog final : public PdmDialog {
public:
    PdmDriveVaultDialog(const DriveLogin::Contents& drive, const std::string& last, QWidget* parent);
    [[nodiscard]] int Chosen() const; // -1 for a new vault
    [[nodiscard]] QString Name() const;

private:
    [[nodiscard]] QString Problem() const override;

    QComboBox* vaults_ = nullptr;
    QLineEdit* name_ = nullptr;
};

/// Asks for everything that a new vault on this computer needs.
class PdmServerDialog final : public PdmDialog {
public:
    PdmServerDialog(const QString& vault, const QString& copies, QWidget* parent);
    [[nodiscard]] QString Name() const;
    [[nodiscard]] QString User() const;
    [[nodiscard]] QString Password() const;
    [[nodiscard]] QString Vault() const;
    [[nodiscard]] QString Copies() const;
    [[nodiscard]] bool Network() const;

private:
    [[nodiscard]] QString Problem() const override;

    QLineEdit* name_ = nullptr;
    QLineEdit* user_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLineEdit* again_ = nullptr;
    QLineEdit* vault_ = nullptr;
    QLineEdit* copies_ = nullptr;
    QCheckBox* network_ = nullptr;
};

/// Lists the files that go into the vault and asks what is new in them.
class PdmCheckInDialog final : public PdmDialog {
public:
    struct Row {
        QString path;
        bool optional = false; // The user may leave it out
    };
    PdmCheckInDialog(const QString& title, const QString& acceptText, const std::vector<Row>& rows, bool keep, QWidget* parent);
    [[nodiscard]] bool IsChosen(int row) const;
    [[nodiscard]] QString Comment() const;
    [[nodiscard]] bool Keeps() const;

private:
    QTableWidget* files_ = nullptr;
    QPlainTextEdit* comment_ = nullptr;
    QCheckBox* keep_ = nullptr;
};

/// The people who may use the vault. Each change is sent at once.
class PdmUsersDialog final : public PdmDialog {
public:
    PdmUsersDialog(PdmSession& session, QWidget* parent);

private:
    void Load();
    void Show(const std::vector<services::pdm::UserInfo>& users);
    void Send(std::function<void(PdmSession::Access&)> work, const QString& done);
    void Say(const QString& text, bool problem);

    PdmSession& session_;
    QTableWidget* table_ = nullptr;
    QLabel* state_ = nullptr;
};

/// Asks for a new password, and for the old one when it is the user's own.
class PdmPasswordDialog final : public PdmDialog {
public:
    PdmPasswordDialog(const QString& user, bool own, QWidget* parent);
    [[nodiscard]] QString Old() const;
    [[nodiscard]] QString Password() const;

private:
    [[nodiscard]] QString Problem() const override;

    QLineEdit* old_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLineEdit* again_ = nullptr;
};

} // namespace spark3d::ui::desktop
