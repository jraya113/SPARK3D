#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/services/updates/release.hpp"
#include "spark3d/services/updates/signature.hpp"

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <string>

class QNetworkAccessManager;
class QNetworkReply;
class QUrl;

namespace spark3d::services::updates {

/// A package on this computer that has passed all checks
struct Download {
    QString file;
    std::string sum;
};

/// Looks for new versions on GitHub, and downloads them. It sends nothing about the person or the computer, not even the
/// version that is there.
class Updater final : public QObject {
public:
    explicit Updater(QNetworkAccessManager& network, std::string publicKey = ReleaseKey(), QObject* parent = nullptr);
    ~Updater() override;

    using Found = kernel::Result<std::optional<Release>>;
    using Progress = std::function<void(qint64 received, qint64 all)>;

    /// The newest release that is newer than `current`, or none. Each call stops the one before, whose `done` is then
    /// never called.
    void Look(const Version& current, Channel channel, std::function<void(const Found&)> done);

    /// Downloads a package of the release into the folder. It is only there under its name when the signature of the
    /// release and the checksum of the package are right.
    void Get(const Release& release, const std::string& package, const QString& folder, Progress progress,
             std::function<void(const kernel::Result<Download>&)> done);
    void Stop();

    /// Whether downloads can be checked. Without a key there are none.
    [[nodiscard]] bool CanCheck() const { return !publicKey_.empty(); }

private:
    struct Job;
    /// Asks for a small file, of at most `most` bytes.
    void Ask(const QUrl& url, qint64 most, std::function<void(const kernel::Result<std::string>&)> done);
    void GetSums(const std::shared_ptr<Job>& job);
    void GetPackage(const std::shared_ptr<Job>& job);
    [[nodiscard]] QNetworkReply* Send(const QUrl& url);

    QNetworkAccessManager& network_;
    std::string publicKey_;
    QPointer<QNetworkReply> reply_;
};

/// Whether the file still is what was downloaded. Asked again right before it is started.
[[nodiscard]] bool IsUnchanged(const Download& download);

} // namespace spark3d::services::updates
