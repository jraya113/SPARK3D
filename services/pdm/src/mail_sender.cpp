#include "mail_sender.hpp"

#include <QDateTime>
#include <QLocale>
#include <QSslConfiguration>
#include <QUuid>

#include <algorithm>
#include <chrono>
#include <utility>

namespace spark3d::services::pdm {

namespace {

constexpr std::chrono::seconds kPatience{30}; // For each answer
constexpr qsizetype kLongestLine = 4096;
constexpr qsizetype kLongestAnswer = 200; // Of what an administrator gets to see
constexpr qsizetype kLettersPerWord = 10; // Each takes 4 bytes at most, and a word in a head has 45.
constexpr qsizetype kLineOfText = 76;

QByteArray HeadText(const QString& text) {
    QByteArray out;
    const auto letters = text.simplified().toUcs4();
    for (qsizetype from = 0; from < letters.size(); from += kLettersPerWord) {
        const auto part = letters.mid(from, kLettersPerWord);
        const QString word = QString::fromUcs4(reinterpret_cast<const char32_t*>(part.constData()), part.size());
        out += (out.isEmpty() ? "" : "\r\n ") + QByteArray("=?UTF-8?B?") + word.toUtf8().toBase64() + "?=";
    }
    return out;
}

} // namespace

QByteArray Written(const Mail& mail, const std::string& sender) {
    const QByteArray from = QByteArray::fromStdString(sender);
    QByteArray out = "From: <" + from + ">\r\nTo: <" + QByteArray::fromStdString(mail.to) + ">\r\nSubject: " + HeadText(mail.subject) +
                     "\r\nDate: " + QDateTime::currentDateTimeUtc().toString(Qt::RFC2822Date).toLatin1() + "\r\nMessage-ID: <" +
                     QUuid::createUuid().toByteArray(QUuid::WithoutBraces) + from.mid(from.indexOf('@')) +
                     ">\r\nAuto-Submitted: auto-generated\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=utf-8\r\n"
                     "Content-Transfer-Encoding: base64\r\n\r\n";
    const QByteArray text = mail.text.toUtf8().toBase64(); // So no line can start with a dot.
    for (qsizetype at = 0; at < text.size(); at += kLineOfText) {
        out += text.mid(at, kLineOfText) + "\r\n";
    }
    return out;
}

MailSender::MailSender(QObject* parent) : QObject(parent) {
    quiet_.setSingleShot(true);
    quiet_.setInterval(kPatience);
    connect(&quiet_, &QTimer::timeout, this, [this]() { Finish(tr("The mail server does not answer.")); });
    connect(&socket_, &QSslSocket::readyRead, this, &MailSender::Read);
    connect(&socket_, &QSslSocket::encrypted, this, [this]() {
        if (step_ == Step::Encrypt) {
            Say("EHLO [127.0.0.1]", Step::HelloAgain); // Says nothing about this computer.
        }
    });
    connect(&socket_, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) { Finish(socket_.errorString()); });
}

void MailSender::Send(const MailAccount& account, const Mail& mail, Done done) {
    account_ = account;
    to_ = QByteArray::fromStdString(mail.to);
    text_ = Written(mail, account.sender);
    done_ = std::move(done);
    step_ = Step::Greeting;
    abilities_.clear();
    answer_.clear();
    const QString host = QString::fromStdString(account.host);
    const auto port = static_cast<quint16>(account.port);
    quiet_.start();
    socket_.setSslConfiguration(QSslConfiguration::defaultConfiguration()); // Nothing is left of the connection before.
    socket_.setPeerVerifyName(host); // Always, or the name of the server before would count.
    if (account.isDirect) {
        socket_.connectToHostEncrypted(host, port);
    } else {
        socket_.connectToHost(host, port);
    }
}

void MailSender::Read() {
    while (IsTalking() && socket_.canReadLine()) {
        const QByteArray line = socket_.readLine(kLongestLine).trimmed();
        bool isNumber = false;
        const int code = line.left(3).toInt(&isNumber);
        if (!isNumber) {
            Finish(tr("This is not a mail server."));
            return;
        }
        Take(code, line, line.size() < 4 || line.at(3) != '-');
    }
    if (IsTalking() && socket_.bytesAvailable() > kLongestLine) {
        Finish(tr("This is not a mail server."));
    }
}

void MailSender::Take(int code, const QByteArray& line, bool isLast) {
    quiet_.start();
    if (step_ == Step::Hello || step_ == Step::HelloAgain) {
        abilities_ += line.mid(4).toUpper() + '\n';
    }
    if (isLast) {
        answer_ = line;
        Next(code);
    }
}

void MailSender::Next(int code) {
    const int wanted = step_ == Step::Name || step_ == Step::Password ? 334 : step_ == Step::SignedIn ? 235 : step_ == Step::Data ? 354 : 0;
    if (wanted != 0 ? code != wanted : code / 100 != 2) {
        const QString said = QString::fromUtf8(answer_.left(kLongestAnswer)).simplified();
        const bool isSignIn = step_ == Step::Name || step_ == Step::Password || step_ == Step::SignedIn;
        const bool isAddress = step_ == Step::To;
        Finish(isSignIn    ? tr("The mail server refused the user name or the password: %1").arg(said)
               : isAddress ? tr("The mail server refused the address %1: %2").arg(QString::fromLatin1(to_), said)
                                    : tr("The mail server refused the mail: %1").arg(said),
               isAddress, isAddress && code / 100 == 5);
        return;
    }
    switch (step_) {
    case Step::Nothing:
    case Step::Ending: break;
    case Step::Greeting: Say("EHLO [127.0.0.1]", socket_.isEncrypted() ? Step::HelloAgain : Step::Hello); break;
    case Step::Hello:
    case Step::HelloAgain: AfterHello(); break;
    case Step::Encrypt:
        if (socket_.bytesAvailable() > 0) { // Someone in between could have added it.
            Finish(tr("The mail server said something before the encryption began."));
            return;
        }
        socket_.startClientEncryption();
        break;
    case Step::Name: Say(QByteArray::fromStdString(account_.user).toBase64(), Step::Password); break;
    case Step::Password: Say(QByteArray::fromStdString(account_.password).toBase64(), Step::SignedIn); break;
    case Step::SignedIn: StartMail(); break;
    case Step::From: Say("RCPT TO:<" + to_ + ">", Step::To); break;
    case Step::To: Say("DATA", Step::Data); break;
    case Step::Data: Say(text_ + ".", Step::Text); break;
    case Step::Text: Finish({}); break;
    }
}

void MailSender::AfterHello() {
    if (step_ == Step::HelloAgain) {
        SignIn();
    } else if (abilities_.contains("STARTTLS\n")) {
        abilities_.clear(); // What was said before the encryption does not count.
        Say("STARTTLS", Step::Encrypt);
    } else {
        Finish(tr("The mail server offers no encryption, so nothing was sent."));
    }
}

void MailSender::SignIn() {
    if (account_.user.empty()) {
        StartMail();
        return;
    }
    const auto lines = abilities_.split('\n');
    const auto ways = std::ranges::find_if(lines, [](const QByteArray& line) { return line.startsWith("AUTH ") || line.startsWith("AUTH="); });
    const auto known = ways == lines.end() ? QList<QByteArray>() : ways->mid(5).split(' ');
    if (known.contains("PLAIN")) {
        const QByteArray user = QByteArray::fromStdString(account_.user);
        Say("AUTH PLAIN " + (QByteArray(1, '\0') + user + QByteArray(1, '\0') + QByteArray::fromStdString(account_.password)).toBase64(), Step::SignedIn);
    } else if (known.contains("LOGIN")) {
        Say("AUTH LOGIN", Step::Name);
    } else {
        Finish(tr("The mail server takes no user name with a password."));
    }
}

void MailSender::StartMail() { Say("MAIL FROM:<" + QByteArray::fromStdString(account_.sender) + ">", Step::From); }

void MailSender::Say(const QByteArray& line, Step next) {
    step_ = next;
    socket_.write(line + "\r\n");
}

void MailSender::Finish(const QString& problem, bool isAboutAddress, bool isForGood) {
    if (!IsTalking()) {
        return; // Such as an error while the connection closes
    }
    step_ = Step::Ending;
    quiet_.stop();
    account_ = {}; // Forgets the password
    text_.clear();
    if (problem.isEmpty()) {
        socket_.write("QUIT\r\n");
        socket_.flush();
    }
    // Not at once, because this can run inside of a signal of the socket.
    QTimer::singleShot(0, this, [this, result = Result{problem, isAboutAddress, isForGood}, done = std::exchange(done_, {})]() {
        socket_.abort();
        step_ = Step::Nothing;
        done(result);
    });
}

} // namespace spark3d::services::pdm
