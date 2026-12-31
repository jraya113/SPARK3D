#include "pdm_release_files.hpp"

#include "file_path.hpp"
#include "settings.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <algorithm>
#include <exception>
#include <system_error>
#include <utility>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr const char* kMaking = "pdm/making"; // The release whose files are being made. Stays there if the program ends meanwhile.
constexpr uint kStackSize = 64 * 1024 * 1024; // Reading a model can go deep.
constexpr qsizetype kLongestProblem = 1500;   // Letters

QString Q(const std::string& text) { return QString::fromStdString(text); }

std::string HashOf(const std::filesystem::path& path) {
    QFile file(QString::fromStdU16String(path.u16string()));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
        throw VaultError("A file for production cannot be read. " + file.errorString().toStdString());
    }
    return hash.result().toHex().toStdString();
}

QString NameOf(const DueRelease& release) { return Q(release.path).section(QLatin1Char('/'), -1); }

/// Whether trying again later can help
bool IsPassing(const VaultError& problem) { return problem.What() != VaultError::Kind::Refused; }

} // namespace

PdmReleaseFiles::PdmReleaseFiles(PdmSession& session, QObject* parent) : QObject(parent), session_(session) {
    maker_.setMaxThreadCount(1);
    maker_.setStackSize(kStackSize);
    maker_.setThreadPriority(QThread::LowPriority);
}

PdmReleaseFiles::~PdmReleaseFiles() {
    Clear();
    maker_.waitForDone();
}

void PdmReleaseFiles::Clear() {
    ++visit_;
    *stopped_ = true;
    stopped_ = std::make_shared<std::atomic<bool>>(false);
    waiting_.clear();
    if (isMaking_) {
        Settings().remove(QLatin1String(kMaking)); // The program ends or leaves the vault as the user wants.
    }
    isMaking_ = false;
    isLooking_ = false;
}

QString PdmReleaseFiles::MarkOf(const Job& job) const {
    return QStringLiteral("%1/%2/%3").arg(vault_).arg(job.release.file).arg(job.release.version);
}

void PdmReleaseFiles::Look(const std::string& vault) {
    vault_ = Q(vault);
    if (isLooking_) {
        return;
    }
    isLooking_ = true;
    using Found = std::pair<ReleaseKinds, std::vector<DueRelease>>;
    session_.Run<Found>(
        {},
        [](PdmSession::Access& access) {
            auto due = access.client->DueReleases();
            return Found{due.empty() ? ReleaseKinds{} : access.client->Settings().releases, std::move(due)};
        },
        [this, visit = visit_](const Found& found) {
            if (visit != visit_) {
                return;
            }
            isLooking_ = false;
            for (const auto& release : found.second) {
                Job job{release, found.first, false, false};
                job.ended = !isMaking_ && Settings().value(QLatin1String(kMaking)).toString() == MarkOf(job);
                Add(job);
            }
            Next();
        },
        [this, visit = visit_](const PdmSession::Problem&) { // An older server makes no files, and one that is away is asked again.
            if (visit == visit_) {
                isLooking_ = false;
            }
        });
}

void PdmReleaseFiles::MakeAgain(const DueRelease& release) {
    session_.Run<ReleaseKinds>(
        {}, [](PdmSession::Access& access) { return access.client->Settings().releases; },
        [this, release, visit = visit_](const ReleaseKinds& kinds) {
            if (visit == visit_) {
                Add({release, kinds.Any() ? kinds : ReleaseKinds{}, true, false});
                Next();
            }
        },
        [this](const PdmSession::Problem& problem) { emit Message(QString::fromUtf8(problem.what())); });
}

void PdmReleaseFiles::Add(const Job& job) {
    const auto isSame = [&job](const Job& other) { return other.release.file == job.release.file && other.release.version == job.release.version; };
    if (std::ranges::none_of(waiting_, isSame)) {
        waiting_.push_back(job);
    }
}

void PdmReleaseFiles::Next() {
    if (isMaking_ || waiting_.empty()) {
        return;
    }
    isMaking_ = true;
    const Job job = waiting_.front(); // Stays there until it is done, so that Look does not add it again.
    if (job.ended) {
        Store(job, {{}, {tr("The program ended while it made these files. Try it again with Production Files.")}}, {});
        return;
    }
    emit Message(tr("Making the files for production of %1...").arg(NameOf(job.release)));
    session_.Run<PdmCopies>(
        {},
        [release = job.release](PdmSession::Access& access) {
            return CopyAside(*access.files, access.client->FetchList({release.file}, release.version));
        },
        [this, job, visit = visit_](const PdmCopies& copies) {
            if (visit == visit_) {
                Make(job, copies);
            }
        },
        [this, job, visit = visit_](const PdmSession::Problem& problem) {
            if (visit != visit_) {
                return;
            }
            if (IsPassing(problem)) {
                Finish(job, tr("The files for production of %1 are made later. %2").arg(NameOf(job.release), QString::fromUtf8(problem.what())));
            } else {
                Store(job, {{}, {QString::fromUtf8(problem.what())}}, {});
            }
        });
}

void PdmReleaseFiles::Make(const Job& job, const PdmCopies& copies) {
    Settings().setValue(QLatin1String(kMaking), MarkOf(job));
    maker_.start([this, job, copies, visit = visit_, stopped = stopped_]() {
        const auto folder = ToPath(copies.folder->filePath(QStringLiteral(".production")));
        std::error_code failed;
        std::filesystem::create_directory(folder, failed);
        MadeFiles made;
        try {
            made = MakeReleaseFiles(copies.file, Q(job.release.revision), job.kinds, ToPath(copies.folder->path()), folder,
                                    [&stopped]() { return stopped->load(); });
        } catch (const std::exception& error) { // Leaving this thread with it would end the program.
            made.problems << QString::fromUtf8(error.what());
        }
        QMetaObject::invokeMethod(this, [this, job, copies, made, visit]() {
            if (visit == visit_) {
                Settings().remove(QLatin1String(kMaking));
                Store(job, made, copies);
            }
        }, Qt::QueuedConnection);
    });
}

void PdmReleaseFiles::Store(const Job& job, const MadeFiles& made, const PdmCopies& copies) {
    session_.Run<int>(
        {},
        [job, made, copies](PdmSession::Access& access) { // `copies` keeps the folder with the files.
            ReleaseSet set;
            set.version = job.release.version;
            set.revision = job.release.revision;
            set.problem = made.problems.join(QLatin1Char('\n')).left(kLongestProblem).toStdString();
            for (const auto& file : made.files) {
                const auto hash = HashOf(file);
                access.client->Upload(file, hash);
                set.files.push_back({QString::fromStdU16String(file.filename().u16string()).toStdString(), hash, 0});
            }
            access.client->StoreReleaseFiles(job.release.file, set, job.again);
            return static_cast<int>(set.files.size());
        },
        [this, job, made, visit = visit_](int count) {
            if (visit != visit_) {
                return;
            }
            Settings().remove(QLatin1String(kMaking));
            const QString name = NameOf(job.release);
            QString text = count == 0   ? tr("There are no files for production of %1.").arg(name)
                           : count == 1 ? tr("Made 1 file for production of %1.").arg(name)
                                        : tr("Made %1 files for production of %2.").arg(count).arg(name);
            if (!made.problems.isEmpty()) {
                text += QLatin1Char(' ') + tr("Not everything worked. Production Files says why.");
            }
            Finish(job, text);
        },
        [this, job, visit = visit_](const PdmSession::Problem& problem) {
            if (visit == visit_) {
                Finish(job, tr("The files for production of %1 did not get into the vault. %2").arg(NameOf(job.release), QString::fromUtf8(problem.what())));
            }
        });
}

void PdmReleaseFiles::Finish(const Job& job, const QString& message) {
    waiting_.pop_front();
    isMaking_ = false;
    emit Message(message);
    emit Made(job.release.file);
    Next();
}

} // namespace spark3d::ui::desktop
