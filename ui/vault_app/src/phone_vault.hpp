#pragma once

#include "spark3d/ui/vault/vault_viewer.hpp"

#include <QMainWindow>
#include <QObject>
#include <QRectF>
#include <QString>

#include <functional>

class QQuickWidget;

namespace spark3d::ui::vault_app {

/// What the buttons of the tablet interface tell about their help. A phone shows none.
class NoHelp final : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    Q_INVOKABLE void showHelp(const QString&, const QRectF&, bool) {}
    Q_INVOKABLE void hoverHelp(const QString&, bool) {}
    Q_INVOKABLE void hideHelp() {}
};

/// Spark Vault on a phone: finds a file and hands it to the app that shows it. It never changes anything in the vault.
class PhoneVault final : public QMainWindow {
    Q_OBJECT

public:
    /// `copies` is the folder for the files that it gets. `open` shows one of them.
    PhoneVault(const QString& copies, std::function<void(const QString& file)> open);
    ~PhoneVault() override;

    [[nodiscard]] vault::VaultViewer& Viewer() { return viewer_; }
    [[nodiscard]] QQuickWidget* View() const { return view_; }
    /// Shows a message until the user taps it away. Empty takes it away.
    void Say(const QString& text);
    /// Android's back button. False when there is nothing to go back to.
    [[nodiscard]] bool GoBack();

signals:
    /// The user is done with the vault. The app should go into the background.
    void Left();

private slots:
    void SetDark(bool dark);

private:
    void ShowColors(bool dark);

    vault::VaultViewer viewer_;
    QQuickWidget* view_ = nullptr;
};

} // namespace spark3d::ui::vault_app
