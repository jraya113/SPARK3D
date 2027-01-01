#pragma once

#include "spark3d/document/part_parameters.hpp"

#include <QObject>
#include <QString>

#include <functional>
#include <map>
#include <optional>
#include <vector>

class QLineEdit;
class QTabWidget;

namespace spark3d::ui::desktop {

/// Changes the parameters of placed parts from their assembly, and keeps parts in memory until they are saved with it.
/// A part that is open in another tab changes there, so there is only one version of it.
class PartParameterController final : public QObject {
    Q_OBJECT

public:
    /// What it needs from the window with the documents
    struct Host {
        std::function<bool()> isBusy; // A command or a sketch is open
        std::function<QString()> documentKey; // Tells the open documents apart
        std::function<bool(const QString& file)> isOpen;
        /// Runs in the tab of the file.
        std::function<document::CommandResult(const QString& file, const document::PartChange&)> changeOpen;
        std::function<bool(const QString& file)> saveOpen;
        /// Why the file cannot be written, or nothing
        std::function<QString(const QString& file)> whyNotWritable;
        /// Asks the user, because something else has changed the file meanwhile.
        std::function<bool(const QString& file)> mayReplace;
        std::function<QString(const QString& file, const document::DocumentState&)> write;
        std::function<void()> changed; // The document on show is another one now.
        std::function<void(const QString&)> tell;
        std::function<void(const QString&)> refuse;
    };
    PartParameterController(document::ICommandSession& session, document::ComponentLibrary& library, Host host, QWidget* window);

    /// Adds the page with the parameters of the placed parts to the Parameters window, when there are any.
    void AddPage(QTabWidget& pages, const QLineEdit& search, const std::function<void(const document::CommandResult&)>& show);

    /// Types `formula` for a parameter such as Box_width.
    document::CommandResult Set(const std::string& name, const std::string& formula);
    /// Gives the parts the numbers that the formulas of the assembly have now. Without `always` only when these
    /// numbers changed since the last time: a part that someone changed elsewhere waits for Local Update.
    document::CommandResult Follow(bool always);
    /// After a change of the document on show
    void FollowLater();

    /// Before the document on show is saved: writes the parts that were changed from here, and asks about those that are
    /// open. Returns false when nothing should be saved.
    [[nodiscard]] bool SaveParts();

    // A document of a tab, as it goes out of sight, comes from a draft or has been saved
    void TabLeft(const QString& key, const QString& file, bool isModified, const QString& content, const std::function<document::DocumentState()>& state);
    void TabOpened(const QString& key, const QString& content) { contents_[key] = content; }
    void TabClosed(const QString& key, const QString& file);
    /// Drafts that no open document uses any more are given up. `used` are the parts of the others.
    void DropUnused(const std::vector<std::shared_ptr<const document::ComponentPart>>& used);

private:
    /// Whether the part takes its new sizes. Asked before the assembly keeps anything.
    [[nodiscard]] document::CommandResult Try(const document::PartEdit& edit);
    document::CommandResult Apply(const std::vector<document::PartChange>& changes);

    document::ICommandSession& session_;
    document::ComponentLibrary& library_;
    Host host_;
    QWidget* window_;
    bool isRunning_ = false;
    bool isWaiting_ = false;
    std::map<QString, std::string> wanted_;  // By document: the numbers of the last time
    std::map<QString, QString> contents_; // By tab: what the draft of its part holds
};

} // namespace spark3d::ui::desktop
