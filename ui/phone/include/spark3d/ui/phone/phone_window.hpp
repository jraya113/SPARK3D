#pragma once

#include "spark3d/document/document_session.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <QMainWindow>
#include <QString>

#include <string>
#include <vector>

class QQuickWidget;
class QUrl;

namespace spark3d::ui::tablet {
class QuickVtkViewport;
class TabletBridge;
} // namespace spark3d::ui::tablet

namespace spark3d::ui::phone {

class PhoneModel;

/// The whole app on a phone: opens models and assemblies and shows them. It fits screens of every
/// shape, also while the phone turns or a foldable opens.
class PhoneWindow : public QMainWindow {
    Q_OBJECT

public:
    /// `folder` keeps the copies of opened files. Empty uses the app's own folder.
    explicit PhoneWindow(const QString& folder = {}, QWidget* parent = nullptr);

    [[nodiscard]] PhoneModel* Model() const noexcept { return model_; }
    [[nodiscard]] tablet::TabletBridge* Bridge() const noexcept { return bridge_; }
    [[nodiscard]] tablet::QuickVtkViewport* Viewport() const noexcept { return viewport_; }
    [[nodiscard]] const document::DocumentSession& Session() const noexcept { return session_; }

    /// Adds "Open from Spark Vault" to the start screen. It shows the QML `page` over the start screen, and the
    /// page finds `vault` under that name. The page goes away when a file opens or when it emits its
    /// signal closed(). Its function goBack(), if it has one, returns false when the back button may
    /// close it. `vault` must outlive the window. Null takes the button away.
    void SetVault(QObject* vault, const QUrl& page);

    /// Android's back button. Goes back one step, or closes the window when there is none left. False while a
    /// file is opening: the app may go into the background then, and the file opens there. Also false after it closed a
    /// file that another app opened with this one, because the user came from that app.
    [[nodiscard]] bool GoBack();

public slots:
    /// A file that another app shows with this one.
    void OpenUrl(const QUrl& url);

protected:
    /// Android's back button, and Escape on a computer.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// Whether there was a step to go back.
    bool StepBack();
    void Show(const std::vector<viewport::BodyGeometry>& bodies, const std::string& finish,
              const std::vector<viewport::BodyLook>& looks);

    document::DocumentSession session_;
    std::vector<viewport::BodyLook> looks_; // Colors from the file on show
    QQuickWidget* view_ = nullptr;
    tablet::TabletBridge* bridge_ = nullptr;
    PhoneModel* model_ = nullptr;
    bool isForOtherApp_ = false; // The file on show, or the one that is opening
    tablet::QuickVtkViewport* viewport_ = nullptr;
};

} // namespace spark3d::ui::phone
