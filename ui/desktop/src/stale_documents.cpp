#include "stale_documents.hpp"

#include "document_address.hpp"
#include "file_path.hpp"

#include <QFileInfo>
#include <QGuiApplication>
#include <QStyle>
#include <QToolButton>

#include <algorithm>
#include <set>

namespace spark3d::ui::desktop {

namespace {

constexpr int kPauseMs = 200;        // Programs write a file in several steps
constexpr qsizetype kMostNamed = 3;
constexpr qsizetype kMostWatched = 400; // The system allows only so many. The others are checked with every other reason

/// The file on the disk that a part comes from, or nothing when there is none to watch.
QString FileToWatch(const document::ComponentPart& part) {
    const QString file = FileWith(QString::fromStdString(part.file)); // Several parts can be in one file.
    return QFileInfo::exists(file) ? file : QString();
}

QString Named(const QStringList& changed) {
    const qsizetype more = changed.size() - kMostNamed;
    const QString names = changed.mid(0, kMostNamed).join(QStringLiteral(", "));
    return more > 0 ? StaleDocuments::tr("%1 and %2 more").arg(names).arg(more) : names;
}

} // namespace

StaleDocuments::StaleDocuments(const document::ComponentLibrary& library, std::function<Parts()> shownParts, QToolButton& update, QObject* parent)
    : QObject(parent), library_(library), shownParts_(std::move(shownParts)), update_(update) {
    update_.setEnabled(false);
    wait_.setSingleShot(true);
    wait_.setInterval(kPauseMs);
    connect(&wait_, &QTimer::timeout, this, &StaleDocuments::Check);
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, &StaleDocuments::CheckSoon);
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, &StaleDocuments::CheckSoon);
    // Another program can have saved a part on a drive that tells nobody.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            CheckSoon();
        }
    });
}

void StaleDocuments::Show(QToolButton* tab) {
    std::erase_if(documents_, [](const Document& document) { return !document.tab; });
    if (std::none_of(documents_.begin(), documents_.end(), [tab](const Document& document) { return document.tab == tab; })) {
        documents_.push_back({tab, {}, false, {}, {}});
    }
    shown_ = tab;
    CheckSoon();
}

StaleDocuments::Parts StaleDocuments::AllParts() const {
    Parts out;
    for (const auto& document : documents_) {
        if (document.tab) {
            out.insert(out.end(), document.parts.begin(), document.parts.end());
        }
    }
    return out;
}

void StaleDocuments::CheckSoon() { wait_.start(); }

void StaleDocuments::Check() {
    wait_.stop();
    std::erase_if(documents_, [](const Document& document) { return !document.tab; });
    QStringList inShown;
    for (auto& document : documents_) {
        const bool isShown = document.tab == shown_;
        if (isShown) {
            document.parts = shownParts_();
        }
        const auto changed = ChangedIn(document);
        Mark(document, changed);
        if (isShown) {
            inShown = changed;
        }
    }
    update_.setEnabled(!inShown.isEmpty());
    update_.setToolTip(inShown.isEmpty() ? tr("Local Update: all parts are up to date")
                                         : tr("Local Update: take over the changes in %1").arg(Named(inShown)));
    Watch();
}

QStringList StaleDocuments::ChangedIn(const Document& document) const {
    QStringList names;
    for (const auto& part : document.parts) {
        if (const QString name = QString::fromStdString(part->name); !names.contains(name) && library_.HasChanged(*part)) {
            names << name;
        }
    }
    return names;
}

void StaleDocuments::Mark(Document& document, const QStringList& changed) {
    const bool isStale = !changed.isEmpty();
    if (document.isStale && document.tab->toolTip() == document.tip) {
        document.tab->setToolTip(document.ownTip);
    }
    if (isStale) {
        document.ownTip = document.tab->toolTip();
        const QString why = tr("Changed since this document read them: %1").arg(Named(changed));
        document.tip = document.ownTip.isEmpty() ? why : document.ownTip + QLatin1Char('\n') + why;
        document.tab->setToolTip(document.tip);
    }
    if (document.isStale != isStale) {
        document.isStale = isStale;
        document.tab->setProperty("stale", isStale);
        document.tab->style()->unpolish(document.tab);
        document.tab->style()->polish(document.tab);
    }
}

void StaleDocuments::Watch() {
    // Most programs replace a file when they save, which ends the watch on the file but not on its folder.
    std::set<QString> wanted;
    for (const auto& document : documents_) {
        for (const auto& part : document.parts) {
            if (const QString file = FileToWatch(*part); !file.isEmpty()) {
                wanted.insert(QFileInfo(file).absolutePath());
                wanted.insert(file);
            }
        }
    }
    const QStringList now = watcher_.files() + watcher_.directories();
    QStringList out;
    for (const auto& path : now) {
        if (wanted.erase(path) == 0) {
            out << path;
        }
    }
    if (!out.isEmpty()) {
        watcher_.removePaths(out);
    }
    const qsizetype room = std::max<qsizetype>(0, kMostWatched - (now.size() - out.size()));
    if (const QStringList in = QStringList(wanted.begin(), wanted.end()).mid(0, room); !in.isEmpty()) {
        watcher_.addPaths(in);
    }
}

} // namespace spark3d::ui::desktop
