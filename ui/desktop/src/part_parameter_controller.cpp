#include "part_parameter_controller.hpp"

#include "part_parameter_page.hpp"

#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QStringList>
#include <QTabWidget>

#include <algorithm>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using document::CommandResult;

namespace {

constexpr const char* kCommand = "PartParameters";

QString Text(const std::string& text) { return QString::fromStdString(text); }
QString NameOf(const std::string& file) { return QFileInfo(Text(file)).completeBaseName(); }

std::string CannotHave(const std::string& file, const std::string& why) {
    return PartParameterController::tr("%1 cannot have this size. %2").arg(NameOf(file), Text(why)).toStdString();
}

/// The numbers that the assembly wants, as one text
std::string WantedBy(const std::vector<document::PlacedParameter>& all) {
    std::string out;
    for (const auto& p : all) {
        if (!p.driver.empty()) {
            out += p.name + '=' + std::to_string(p.value) + ';';
        }
    }
    return out;
}

class WaitCursor {
public:
    WaitCursor() { QGuiApplication::setOverrideCursor(Qt::WaitCursor); }
    ~WaitCursor() { QGuiApplication::restoreOverrideCursor(); }
    WaitCursor(const WaitCursor&) = delete;
    WaitCursor& operator=(const WaitCursor&) = delete;
};

} // namespace

PartParameterController::PartParameterController(document::ICommandSession& session, document::ComponentLibrary& library, Host host, QWidget* window)
    : QObject(window), session_(session), library_(library), host_(std::move(host)), window_(window) {}

void PartParameterController::AddPage(QTabWidget& pages, const QLineEdit& search, const std::function<void(const CommandResult&)>& show) {
    const auto features = session_.ListFeatures();
    if (std::none_of(features.begin(), features.end(), [](const auto& f) { return f.type == document::FeatureType::Component; })) {
        return;
    }
    const auto set = [this, show](const std::string& name, const std::string& formula) { show(Set(name, formula)); };
    auto* page = new PartParameterPage(session_, library_, search, set, &pages);
    pages.addTab(page, tr("Parts"));
    connect(&pages, &QTabWidget::currentChanged, page, [page, &pages]() {
        if (pages.currentWidget() == page) {
            page->Fill(); // The other pages can have changed the parameters of the assembly.
        }
    });
}

CommandResult PartParameterController::Set(const std::string& name, const std::string& formula) {
    const auto plan = document::PlanPartEdit(session_, library_, name, formula);
    if (!plan) {
        return CommandResult::Failure(kCommand, plan.error);
    }
    if (const auto tried = Try(plan.value); !tried.ok) {
        return tried;
    }
    if (plan.value.drivers != document::ReadPartDrivers(session_)) {
        if (const auto kept = document::WritePartDrivers(session_, library_, plan.value.drivers); !kept.ok) {
            return kept;
        }
    }
    if (plan.value.change) {
        if (const auto done = Apply({*plan.value.change}); !done.ok) {
            return done;
        }
    }
    return Follow(true); // Other parts can follow this one.
}

CommandResult PartParameterController::Try(const document::PartEdit& edit) {
    const WaitCursor wait;
    std::vector<document::PartChange> changes;
    if (edit.change) {
        changes.push_back(*edit.change);
    } else {
        const auto trial = session_.Copy();
        if (const auto kept = document::WritePartDrivers(*trial, library_, edit.drivers); !kept.ok) {
            return kept;
        }
        auto all = document::ChangesFromDrivers(*trial, library_);
        if (!all) {
            return CommandResult::Failure(kCommand, all.error);
        }
        changes = std::move(all.value);
    }
    for (const auto& change : changes) {
        if (change.file != edit.file) {
            continue; // Not what the user changes here
        }
        if (const auto why = document::WhyRefused(change, library_)) {
            return CommandResult::Failure(kCommand, CannotHave(change.file, *why));
        }
    }
    return CommandResult::Success(kCommand);
}

CommandResult PartParameterController::Follow(bool always) {
    if (session_.Record(document::kPartParametersRecord).empty()) {
        wanted_.erase(host_.documentKey());
        return CommandResult::Success(kCommand);
    }
    const auto all = document::PlacedParameters(session_, library_);
    if (!all) {
        return CommandResult::Failure(kCommand, "The formulas for the parts have no result. " + all.error);
    }
    const std::string wanted = WantedBy(all.value);
    const auto [last, isNew] = wanted_.try_emplace(host_.documentKey(), wanted);
    const bool isSame = last->second == wanted;
    last->second = wanted;
    if (const auto missing = document::SizesNotReached(all.value); !always && isNew && !missing.empty()) {
        return CommandResult::Failure(kCommand, tr("These sizes are not what the assembly wants: %1. See the page Parts in Parameters.").arg(Text(missing)).toStdString());
    }
    if (!always && (isNew || isSame)) {
        return CommandResult::Success(kCommand);
    }
    const auto changes = document::ChangesFromDrivers(session_, library_);
    return changes ? Apply(changes.value) : CommandResult::Failure(kCommand, changes.error);
}

CommandResult PartParameterController::Apply(const std::vector<document::PartChange>& changes) {
    if (changes.empty()) {
        return CommandResult::Success(kCommand);
    }
    for (const auto& change : changes) { // Either all of them change or none.
        if (const QString why = host_.whyNotWritable(Text(change.file)); !why.isEmpty()) {
            return CommandResult::Failure(kCommand, why.toStdString());
        }
    }
    isRunning_ = true;
    CommandResult out = CommandResult::Success(kCommand);
    QStringList names;
    {
        const WaitCursor wait;
        for (const auto& change : changes) {
            const QString file = Text(change.file);
            if (host_.isOpen(file)) {
                out = host_.changeOpen(file, change);
            } else if (const auto done = document::ChangeDraft(change, library_); !done) {
                out = CommandResult::Failure(kCommand, done.error);
            }
            if (!out.ok) {
                out.error = CannotHave(change.file, out.error);
                break;
            }
            names << NameOf(change.file);
        }
        // Also what was changed before a problem
        if (const auto loaded = session_.ReloadComponents(library_); out.ok) {
            out = loaded;
        }
    }
    host_.changed();
    isRunning_ = false;
    if (out.ok) {
        host_.tell(tr("Changed %1. The part is saved with the assembly.").arg(names.join(QStringLiteral(", "))));
    }
    return out;
}

void PartParameterController::FollowLater() {
    if (isRunning_ || std::exchange(isWaiting_, true)) {
        return;
    }
    QMetaObject::invokeMethod(
        this,
        [this]() {
            isWaiting_ = false;
            if (isRunning_ || host_.isBusy()) {
                return; // The end of the command tells about its change.
            }
            if (const auto done = Follow(false); !done.ok) {
                host_.refuse(Text(done.error));
            }
        },
        Qt::QueuedConnection);
}

bool PartParameterController::SaveParts() {
    const auto drafts = document::DraftsUsedBy(session_, library_);
    std::vector<QString> open;
    QStringList names;
    for (const auto& file : drafts) {
        if (host_.isOpen(Text(file))) {
            open.push_back(Text(file));
            names << NameOf(file);
        }
    }
    if (!open.empty()) {
        QMessageBox box(QMessageBox::Question, tr("Save"), tr("The assembly shows changes that are not saved in: %1. Save these parts too?").arg(names.join(QStringLiteral(", "))),
                        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, window_);
        box.setObjectName(QStringLiteral("savePartsQuestion"));
        box.setTextFormat(Qt::PlainText);
        box.setDefaultButton(QMessageBox::Yes);
        const int answer = box.exec();
        if (answer == QMessageBox::Cancel) {
            return false;
        }
        if (answer == QMessageBox::No) {
            open.clear();
        }
    }
    for (const auto& file : drafts) {
        if (!host_.isOpen(Text(file)) && library_.Drafts().HasFileChanged(file) && !host_.mayReplace(Text(file))) {
            return false;
        }
    }
    isRunning_ = true;
    QString problem;
    for (const auto& file : drafts) {
        const QString name = Text(file);
        if (host_.isOpen(name)) {
            if (std::find(open.begin(), open.end(), name) != open.end() && !host_.saveOpen(name)) {
                problem = tr("%1 was not saved.").arg(NameOf(file));
            }
        } else if (const auto draft = library_.Drafts().Find(file)) {
            problem = host_.write(name, *draft);
            if (problem.isEmpty()) {
                library_.DraftWasSaved(file);
            }
        }
        if (!problem.isEmpty()) {
            break;
        }
    }
    // The assembly keeps copies of its parts, and takes them only from files that it knows.
    library_.ReadSavedDrafts();
    if (const auto loaded = session_.ReloadComponents(library_); !loaded.ok && problem.isEmpty()) {
        problem = Text(loaded.error);
    }
    isRunning_ = false;
    if (!problem.isEmpty()) {
        host_.refuse(problem);
        QMessageBox::critical(window_, tr("Save"), problem);
    }
    return problem.isEmpty();
}

void PartParameterController::TabLeft(const QString& key, const QString& file, bool isModified, const QString& content,
                                      const std::function<document::DocumentState()>& state) {
    if (file.isEmpty()) {
        return;
    }
    const std::string name = document::ComponentFileName(document::ComponentPath(file.toStdString()));
    if (!isModified) {
        contents_.erase(key);
        library_.Drafts().Drop(name);
        return;
    }
    const auto known = contents_.find(key);
    if (known != contents_.end() && known->second == content && library_.Drafts().Find(name)) {
        return; // Whoever only looks at a part makes no assembly out of date.
    }
    contents_[key] = content;
    library_.Drafts().Put(name, state());
}

void PartParameterController::TabClosed(const QString& key, const QString& file) {
    contents_.erase(key);
    wanted_.erase(key);
    if (!file.isEmpty()) {
        library_.Drafts().Drop(document::ComponentFileName(document::ComponentPath(file.toStdString())));
    }
}

void PartParameterController::DropUnused(const std::vector<std::shared_ptr<const document::ComponentPart>>& used) {
    for (const auto& file : library_.Drafts().Files()) {
        const auto path = document::ComponentPath(file);
        const bool isUsed = std::any_of(used.begin(), used.end(), [&](const auto& part) { return part && document::UsesFile(*part, path); });
        if (!isUsed && !host_.isOpen(Text(file))) {
            library_.Drafts().Drop(file);
        }
    }
}

} // namespace spark3d::ui::desktop
