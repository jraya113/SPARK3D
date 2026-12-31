#pragma once

#include "spark3d/services/updates/updater.hpp"

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>

#include <optional>

class QPushButton;

namespace spark3d::ui::desktop {

class DesktopWorkspace;
class UpdateWindow;

/// Looks for new versions of SPARK3D, by itself at most once a day, and replaces this one when the person wants it.
class UpdateController final : public QObject {
    Q_OBJECT

public:
    /// Belongs to the workspace. `network` only for tests.
    explicit UpdateController(DesktopWorkspace& workspace, QNetworkAccessManager* network = nullptr);

    /// The one of this workspace
    [[nodiscard]] static UpdateController* Of(const DesktopWorkspace& workspace);

    /// Once, when the program has started: opens what an update closed, and looks for a new version when it is time.
    void Start();
    /// Opens the window and looks.
    void ShowWindow();

    /// What the person has chosen in the options
    [[nodiscard]] static services::updates::Channel ChosenChannel();
    /// Whether SPARK3D may look by itself now
    [[nodiscard]] static bool IsTime(const QDateTime& now);

private:
    friend class UpdateWindow;
    void LookQuietly();
    /// Shows in the status bar that there is a new version.
    void Announce(const services::updates::Release& release);
    /// Closes SPARK3D and lets the setup replace it. It starts again by itself.
    [[nodiscard]] bool Replace(const services::updates::Download& download, const services::updates::Version& version);
    /// Remembers the open files, which come back with the next start.
    void KeepOpenFiles(const services::updates::Version& expected) const;

    DesktopWorkspace& workspace_;
    QNetworkAccessManager* network_;
    services::updates::Updater quiet_; // Looks by itself
    QPointer<QPushButton> sign_;
    QPointer<UpdateWindow> window_;
};

} // namespace spark3d::ui::desktop
