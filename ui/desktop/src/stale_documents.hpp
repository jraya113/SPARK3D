#pragma once

#include "spark3d/document/component.hpp"

#include <QFileSystemWatcher>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <memory>
#include <vector>

class QToolButton;

namespace spark3d::ui::desktop {

/// Shows which open documents use parts whose files were saved after the document read them: their tabs turn
/// amber, and the Local Update button lights up for the one on show. It never updates anything by itself.
class StaleDocuments final : public QObject {
    Q_OBJECT

public:
    using Parts = std::vector<std::shared_ptr<const document::ComponentPart>>;

    /// `shownParts` gives the parts of the document on show, each one once.
    StaleDocuments(const document::ComponentLibrary& library, std::function<Parts()> shownParts, QToolButton& update, QObject* parent);

    /// The document of this tab is on show from now on. The one before keeps the parts that it has now.
    void Show(QToolButton* tab);
    /// Checks a moment later, when nothing else changes in the meantime.
    void CheckSoon();
    void Check();
    /// Of all open documents, as far as it knows them
    [[nodiscard]] Parts AllParts() const;

private:
    struct Document {
        QPointer<QToolButton> tab;
        Parts parts;
        bool isStale = false;
        QString ownTip; // Of the tab while it is not stale
        QString tip;
    };
    [[nodiscard]] QStringList ChangedIn(const Document& document) const;
    void Mark(Document& document, const QStringList& changed);
    void Watch();

    const document::ComponentLibrary& library_;
    std::function<Parts()> shownParts_;
    QToolButton& update_;
    QPointer<QToolButton> shown_;
    std::vector<Document> documents_;
    QFileSystemWatcher watcher_;
    QTimer wait_;
};

} // namespace spark3d::ui::desktop
