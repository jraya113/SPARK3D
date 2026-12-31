#pragma once

#include "pdm_copies.hpp"
#include "pdm_session.hpp"
#include "release_maker.hpp"

#include <QObject>
#include <QThreadPool>

#include <atomic>
#include <deque>
#include <memory>
#include <string>

namespace spark3d::ui::desktop {

/// Makes the PDF, DXF and STEP files of what this user released, and puts them into the vault. The vault remembers what is
/// still missing, so work that was interrupted goes on the next time.
class PdmReleaseFiles final : public QObject {
    Q_OBJECT

public:
    PdmReleaseFiles(PdmSession& session, QObject* parent);
    ~PdmReleaseFiles() override;

    /// After connecting and after each release. `vault` names the vault in the settings of this computer.
    void Look(const std::string& vault);
    /// Makes them once more, also for a version that was released before vaults did this.
    void MakeAgain(const services::pdm::DueRelease& release);
    /// Another vault, or none.
    void Clear();
    [[nodiscard]] bool IsIdle() const { return !isMaking_ && waiting_.empty() && !isLooking_; }

signals:
    void Message(const QString& text);
    void Made(services::pdm::Id file); // Or tried to

private:
    using Id = services::pdm::Id;
    struct Job {
        services::pdm::DueRelease release;
        services::pdm::ReleaseKinds kinds;
        bool again = false;
        bool ended = false; // The program did not survive it the last time.
    };
    void Add(const Job& job);
    void Next();
    void Make(const Job& job, const PdmCopies& copies);
    void Store(const Job& job, const MadeFiles& made, const PdmCopies& copies);
    void Finish(const Job& job, const QString& message);
    [[nodiscard]] QString MarkOf(const Job& job) const;

    PdmSession& session_;
    QString vault_;
    std::deque<Job> waiting_;
    bool isMaking_ = false;
    bool isLooking_ = false;
    int visit_ = 0;
    std::shared_ptr<std::atomic<bool>> stopped_ = std::make_shared<std::atomic<bool>>(false);
    QThreadPool maker_;
};

} // namespace spark3d::ui::desktop
