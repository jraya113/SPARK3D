#pragma once

#include "spark3d/document/document_session.hpp"

#include <QMainWindow>
#include <QString>

#include <string>
#include <vector>

class QQuickWidget;
class QUrl;

namespace spark3d::viewport {
struct BodyGeometry;
}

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

public slots:
    /// A file that another app shows with this one.
    void OpenUrl(const QUrl& url);

protected:
    /// Android's back button, and Escape on a computer.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void Show(const std::vector<viewport::BodyGeometry>& bodies, const std::string& finish);

    document::DocumentSession session_;
    QQuickWidget* view_ = nullptr;
    tablet::TabletBridge* bridge_ = nullptr;
    PhoneModel* model_ = nullptr;
    tablet::QuickVtkViewport* viewport_ = nullptr;
};

} // namespace spark3d::ui::phone
