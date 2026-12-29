#pragma once

#include "command_catalog.hpp"

#include <QObject>

#include <functional>
#include <vector>

class QLineEdit;
class QTreeWidget;

namespace spark3d::ui::desktop {

/// What is open while someone searches, as far as it matters for one command.
struct SearchContext {
    bool atHome = false;
    bool inSketch = false;
    bool hasComponents = false;
    bool isReadOnly = false; // A drawing or a presentation, which cannot change its model
    bool isEnabled = true;   // The button of the command
};

/// Why the command cannot run now, in a few words. Empty when it can.
[[nodiscard]] QString WhyNot(const CatalogCommand& command, const SearchContext& now);

/// Finds commands while someone types into a field, by their names, by other words for them and in spite of
/// slips. The list below the field shows the tab and the keys of each. Enter runs the marked one.
class CommandSearch final : public QObject {
    Q_OBJECT

public:
    using Catalog = std::function<const CommandCatalog*()>;
    using State = std::function<SearchContext(const CatalogCommand&)>;
    using Tip = std::function<QString(const CatalogCommand&)>;

    CommandSearch(QLineEdit& field, Catalog catalog, State state, Tip tip, QWidget* window);

    /// Puts the cursor into the field.
    void Begin();

signals:
    void Chosen(const QString& commandId);
    /// The marked command cannot run now, with the reason.
    void Refused(const QString& reason);
    /// Esc ended the search.
    void Left();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void Look();
    void Place();
    void Run(int row);
    void Step(int by);

    QLineEdit& field_;
    Catalog catalog_;
    State state_;
    Tip tip_;
    QTreeWidget* list_ = nullptr;
    std::vector<QString> found_;
};

} // namespace spark3d::ui::desktop
