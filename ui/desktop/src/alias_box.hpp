#pragma once

#include "command_catalog.hpp"

#include <QFrame>
#include <QPointer>

#include <functional>

class QLineEdit;
class QListWidget;
class QTimer;

namespace spark3d::ui::desktop {

/// The box that appears beside the pointer while the letters of a command are typed. It lists the
/// commands that begin with them. A command starts by itself once no other one fits.
class AliasBox final : public QFrame {
    Q_OBJECT

public:
    using Search = std::function<std::vector<const CatalogCommand*>(const QString& typed)>;

    AliasBox(const CommandCatalog& catalog, Search search, QWidget* parent);

    /// Starts with the first letters. Runs the command at once when they mean only one.
    void Begin(const QString& typed, const QPoint& at);
    /// Shows the box or only the text in the status bar.
    void SetListed(bool listed) { listed_ = listed; }
    /// How long to wait before an exact match runs while longer ones fit too. 0 waits for Enter.
    void SetPause(int milliseconds) { pause_ = milliseconds; }

signals:
    void Chosen(const QString& commandId);
    void Typed(const QString& text, bool fits);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void Look();
    void Run(int row);
    void Leave();

    const CommandCatalog& catalog_;
    Search search_;
    QLineEdit* input_ = nullptr;
    QListWidget* list_ = nullptr;
    QTimer* timer_ = nullptr;
    QTimer* nothing_; // Closes the box when no command fits
    std::vector<QString> found_;
    QPoint at_;
    QPointer<QWidget> before_; // What had the keyboard
    bool listed_ = true;
    int pause_ = 1000;
};

} // namespace spark3d::ui::desktop
