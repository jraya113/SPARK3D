#include "spark3d/services/updates/updater.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QUrl>

#include <memory>
#include <utility>

namespace spark3d::services::updates {

namespace {

constexpr const char* kList = "https://api.github.com/repos/jraya113/SPARK3D/releases?per_page=30";
constexpr int kTimeoutMs = 30000; // Without any new data
constexpr qint64 kLargestList = 8 * 1024 * 1024;
constexpr qint64 kLargestSums = 64 * 1024;
constexpr int kTooManyRequests = 429;
constexpr int kForbidden = 403;

/// Why there is no answer, or an empty text.
std::string Problem(const QNetworkReply& reply) {
    const int status = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == kTooManyRequests || status == kForbidden) {
        return "GitHub gets too many requests from this network now. Try again in an hour";
    }
    return reply.error() == QNetworkReply::NoError ? std::string() : "GitHub cannot be reached. " + reply.errorString().toStdString();
}

std::string HexOf(const QCryptographicHash& hash) { return hash.result().toHex().toStdString(); }

} // namespace

/// What Get works on
struct Updater::Job {
    Release release;
    Package package;
    QString file;
    std::string sum;
    Progress progress;
    std::function<void(const kernel::Result<Download>&)> done;

    void Fail(const std::string& why) const { done(kernel::Result<Download>::Failure(why)); }
};

Updater::Updater(QNetworkAccessManager& network, std::string publicKey, QObject* parent)
    : QObject(parent),
      network_(network),
      publicKey_(std::move(publicKey)) {}

Updater::~Updater() { Stop(); }

void Updater::Stop() {
    if (reply_) {
        reply_->disconnect(this);
        reply_->abort();
        reply_->deleteLater();
        reply_ = nullptr;
    }
}

QNetworkReply* Updater::Send(const QUrl& url) {
    Stop();
    QNetworkRequest request(url); // Qt follows an address to another one, but never from https to http.
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Spark Designer"));
    request.setTransferTimeout(kTimeoutMs);
    reply_ = network_.get(request);
    return reply_;
}

void Updater::Ask(const QUrl& url, qint64 most, std::function<void(const kernel::Result<std::string>&)> done) {
    QNetworkReply* reply = Send(url);
    connect(reply, &QNetworkReply::downloadProgress, this, [reply, most](qint64 received, qint64) {
        if (received > most) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, done = std::move(done)]() {
        reply->deleteLater();
        reply_ = nullptr;
        const std::string problem = Problem(*reply);
        done(problem.empty() ? kernel::Result<std::string>::Success(reply->readAll().toStdString()) : kernel::Result<std::string>::Failure(problem));
    });
}

void Updater::Look(const Version& current, Channel channel, std::function<void(const Found&)> done) {
    Ask(QUrl(QString::fromLatin1(kList)), kLargestList, [current, channel, done = std::move(done)](const auto& answer) {
        const auto releases = answer ? ReadReleases(answer.value) : kernel::Result<std::vector<Release>>::Failure(answer.error);
        if (!releases) {
            done(Found::Failure(releases.error));
            return;
        }
        const Release* newer = NewerThan(current, releases.value, channel);
        done(Found::Success(newer ? std::optional(*newer) : std::nullopt));
    });
}

void Updater::Get(const Release& release, const std::string& package, const QString& folder, Progress progress,
                  std::function<void(const kernel::Result<Download>&)> done) {
    auto job = std::make_shared<Job>();
    job->release = release;
    job->progress = std::move(progress);
    job->done = std::move(done);
    const Package* found = release.Find(package);
    if (found == nullptr || release.Find(kSumsFile) == nullptr || release.Find(kSignatureFile) == nullptr) {
        job->Fail("Version " + release.version.Text() + " has no download that Spark Designer can check. Its page on GitHub says more");
        return;
    }
    job->package = *found;
    if (!QDir().mkpath(folder)) {
        job->Fail("The folder for downloads cannot be written to");
        return;
    }
    job->file = QDir(folder).filePath(QString::fromStdString(package));
    GetSums(job);
}

void Updater::GetSums(const std::shared_ptr<Job>& job) {
    const auto address = [&](const char* name) { return QUrl(QString::fromStdString(job->release.Find(name)->url)); };
    Ask(address(kSumsFile), kLargestSums, [this, job, next = address(kSignatureFile)](const auto& sums) {
        if (!sums) {
            job->Fail(sums.error);
            return;
        }
        Ask(next, kLargestSums, [this, job, text = sums.value](const auto& signature) {
            if (!signature) {
                job->Fail(signature.error);
                return;
            }
            const auto checked = CheckSums(text, signature.value, publicKey_, job->release.tag);
            if (!checked) {
                job->Fail("The download was refused: " + checked.error);
                return;
            }
            const auto sum = checked.value.find(job->package.name);
            if (sum == checked.value.end()) {
                job->Fail("The download was refused: its checksum is missing");
                return;
            }
            job->sum = sum->second;
            GetPackage(job);
        });
    });
}

void Updater::GetPackage(const std::shared_ptr<Job>& job) {
    if (const Download there{job->file, job->sum}; IsUnchanged(there)) {
        job->done(kernel::Result<Download>::Success(there)); // From an earlier time
        return;
    }
    auto file = std::make_shared<QSaveFile>(job->file);
    if (!file->open(QIODevice::WriteOnly)) {
        job->Fail("The folder for downloads cannot be written to");
        return;
    }
    auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    QNetworkReply* reply = Send(QUrl(QString::fromStdString(job->package.url)));
    const auto take = [reply, file, hash, job]() {
        const QByteArray data = reply->readAll();
        hash->addData(data);
        if (file->write(data) != data.size() || file->pos() > job->package.size) {
            file->cancelWriting(); // commit() then fails.
            reply->abort();
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, take);
    connect(reply, &QNetworkReply::downloadProgress, this, [job](qint64 received, qint64) {
        if (job->progress) {
            job->progress(received, job->package.size);
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, hash, job, take]() {
        reply->deleteLater();
        reply_ = nullptr;
        const auto refuse = [&file, &job](const std::string& why) {
            file->cancelWriting();
            file->commit(); // Takes away what is there so far, before anyone hears of it.
            job->Fail(why);
        };
        if (const std::string problem = Problem(*reply); !problem.empty()) {
            refuse(file->error() == QFileDevice::NoError ? problem : "The download could not be written: " + file->errorString().toStdString());
            return;
        }
        take();
        if (HexOf(*hash) != job->sum) {
            refuse("The download was refused: it is damaged or was changed");
        } else if (!file->commit()) {
            job->Fail("The download could not be written: " + file->errorString().toStdString());
        } else {
            job->done(kernel::Result<Download>::Success({job->file, job->sum}));
        }
    });
}

bool IsUnchanged(const Download& download) {
    QFile file(download.file);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file) && HexOf(hash) == download.sum;
}

} // namespace spark3d::services::updates
