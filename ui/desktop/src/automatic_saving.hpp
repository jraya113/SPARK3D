#pragma once

#include "spark3d/document/document_state.hpp"

#include <QObject>
#include <QString>

#include <memory>

class QTimer;

namespace spark3d::ui::desktop {

class DesktopWorkspace;
class RecoveryStore;
struct RecoveredDocument;

/// Copies unsaved changes into a folder every few minutes, and offers them after a crash.
class AutomaticSaving final : public QObject {
    Q_OBJECT

public:
    /// Belongs to the workspace.
    explicit AutomaticSaving(DesktopWorkspace& workspace);

    /// Starts the time until the next copy, or stops it when the user does not want any.
    void PlanRecovery();
    /// The time until the next copy runs.
    [[nodiscard]] bool IsPlanned() const;
    /// Copies now, as the timer does.
    void SaveForRecovery();
    /// Removes the copy of the open document.
    void ForgetRecovery();
    void ForgetRecovery(const QString& key);
    /// Offers what a crash left.
    void OfferRecovery();
    /// For tests.
    void SetRecoveryFolder(const QString& folder);
    void OnAutomaticSaving();

private:
    [[nodiscard]] document::DocumentState StateForRecovery() const;
    bool OpenRecovered(const RecoveredDocument& left);

    DesktopWorkspace& workspace_;
    std::shared_ptr<RecoveryStore> recovery_;
    QTimer* recoveryTimer_ = nullptr;
    bool recoveryFailed_ = false;
};

} // namespace spark3d::ui::desktop
