#pragma once

#include "spark3d/services/updates/this_copy.hpp"
#include "spark3d/services/updates/updater.hpp"

#include <QDialog>
#include <QString>

#include <optional>

class QLabel;
class QProcess;
class QProgressBar;
class QPushButton;
class QTextBrowser;

namespace spark3d::ui::desktop {

class UpdateController;

inline constexpr const char* kSkippedUpdate = "updates/skipped"; // Setting: the tag of a release

/// Says what is new in the newest version, downloads it and installs it.
class UpdateWindow final : public QDialog {
    Q_OBJECT

public:
    UpdateWindow(UpdateController& controller, QWidget* parent);

signals:
    /// The person wants to hear no more of this version.
    void Skipped();

private:
    void Look();
    void Take(const services::updates::Updater::Found& found);
    /// The large button: downloads, installs or opens the page, whatever comes next.
    void GoOn();
    void Get();
    void Install();
    void InstallPackage();
    void ShowProgress(qint64 received, qint64 all);
    void OpenPage() const;
    /// The text and the buttons for the present state
    void Say(const QString& text, const QString& next);

    enum class Next { Look,
                      Page,
                      Download,
                      Install };

    UpdateController& controller_;
    services::updates::Updater updater_;
    services::updates::Kind kind_;
    std::optional<services::updates::Release> release_;
    std::optional<services::updates::Download> download_;
    Next next_ = Next::Look;
    QLabel* text_;
    QTextBrowser* notes_;
    QProgressBar* progress_;
    QPushButton* go_;
    QPushButton* skip_;
    QPushButton* page_;
    QProcess* installing_ = nullptr;
};

} // namespace spark3d::ui::desktop
