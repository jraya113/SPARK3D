#pragma once

#include "spark3d/services/pdm/mail.hpp"

#include <QByteArray>
#include <QObject>
#include <QSslSocket>
#include <QString>
#include <QTimer>

#include <functional>

namespace spark3d::services::pdm {

struct Mail {
    std::string to;
    QString subject;
    QString text;
};
/// The mail as it goes to the mail server, with its head.
[[nodiscard]] QByteArray Written(const Mail& mail, const std::string& sender);

/// Hands one mail after the other to a mail server, by SMTP and only over an encrypted connection to a server that proves its
/// name. Never waits, so the vault answers meanwhile.
class MailSender final : public QObject {
    Q_OBJECT

public:
    struct Result {
        QString problem;             // Empty once the mail server has taken the mail
        bool isAboutAddress = false; // It refused only the one who gets it. Others can still get theirs.
        bool isForGood = false;      // And will refuse them the next time too.
    };
    using Done = std::function<void(const Result& result)>;

    explicit MailSender(QObject* parent);
    [[nodiscard]] bool IsBusy() const { return step_ != Step::Nothing; }
    /// Only when it is not busy.
    void Send(const MailAccount& account, const Mail& mail, Done done);

private:
    enum class Step { Nothing, Greeting, Hello, Encrypt, HelloAgain, Name, Password, SignedIn, From, To, Data, Text, Ending };

    [[nodiscard]] bool IsTalking() const { return IsBusy() && step_ != Step::Ending; }
    void Read();
    void Take(int code, const QByteArray& line, bool isLast);
    void Next(int code);
    void AfterHello();
    void SignIn();
    void StartMail();
    void Say(const QByteArray& line, Step next);
    void Finish(const QString& problem, bool isAboutAddress = false, bool isForGood = false);

    QSslSocket socket_;
    QTimer quiet_;
    MailAccount account_;
    QByteArray to_;
    QByteArray text_;
    QByteArray abilities_; // What the mail server says that it can do
    QByteArray answer_;    // Its last one
    Done done_;
    Step step_ = Step::Nothing;
};

} // namespace spark3d::services::pdm
