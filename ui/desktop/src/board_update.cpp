#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"

#include "spark3d/document/linked_file.hpp"
#include "spark3d/electronics/circuit.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using electronics::BoardChange;
using electronics::BoardSource;

constexpr const char* kBoardRecord = "circuitBoard";
constexpr const char* kBoardName = "Board"; // As ImportKicadDevice calls it

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

QString Tr(const char* text) {
    return DesktopWorkspace::tr(text);
}

/// Finds the shapes of a board that was opened before documents kept a list of them. They are named
/// "R1 (10k)".
std::map<std::string, std::string> FindShapes(const std::vector<document::FeatureNode>& features, const electronics::Device& device) {
    std::set<std::string> references{kBoardName};
    for (const auto& component : device.components) {
        references.insert(component.reference);
    }
    std::map<std::string, std::string> out;
    for (const auto& f : features) {
        const auto name = f.name.substr(0, f.name.find(" ("));
        if (f.type == document::FeatureType::ImportedBody && !name.empty() && references.contains(name)) {
            out.emplace(name, f.id);
        }
    }
    return out;
}

bool IsSameShape(const std::string& a, const std::string& b) {
    if (a == b) {
        return true;
    }
    using kernel::KernelAdapter;
    const auto left = KernelAdapter::DeserializeBrep(a);
    const auto right = KernelAdapter::DeserializeBrep(b);
    if (!left || !right || KernelAdapter::EnumerateFaces(left.value).size() != KernelAdapter::EnumerateFaces(right.value).size()) {
        return false;
    }
    const auto leftVolume = KernelAdapter::ComputeVolume(left.value);
    const auto rightVolume = KernelAdapter::ComputeVolume(right.value);
    const auto leftBox = KernelAdapter::ComputeBoundingBox(left.value);
    const auto rightBox = KernelAdapter::ComputeBoundingBox(right.value);
    const auto isNear = [](double x, double y) { return std::abs(x - y) <= 1e-6 * std::max({1.0, std::abs(x), std::abs(y)}); };
    const auto same = [&isNear](const kernel::Vec3& p, const kernel::Vec3& q) { return isNear(p.x, q.x) && isNear(p.y, q.y) && isNear(p.z, q.z); };
    return leftVolume && rightVolume && leftBox && rightBox && isNear(leftVolume.value, rightVolume.value) &&
           same(leftBox.value.min, rightBox.value.min) && same(leftBox.value.max, rightBox.value.max);
}

/// What an update does to the features of the document.
struct Plan {
    std::vector<document::FeatureNode> changed;
    std::vector<std::string> removed;             // Features
    std::vector<std::string> removedReferences;
    std::vector<document::FeatureNode> added;
    std::vector<std::string> addedReferences;
    std::map<std::string, std::string> features;  // Those that stay, for BoardSource
    std::set<std::string> newShapes;              // References of `changed`
    QStringList edited; // Names of shapes that are left alone, because they are no longer the ones from KiCad

    [[nodiscard]] bool Empty() const { return changed.empty() && removed.empty() && added.empty(); }
};

/// `moved` are the references whose place or package is another one, even if the shape looks the same.
Plan MakePlan(const document::ICommandSession& session, const std::map<std::string, std::string>& known, const electronics::Device& before,
              const std::vector<document::FeatureNode>& shapes, const std::vector<std::string>& references, const std::set<std::string>& moved) {
    Plan plan;
    std::map<std::string, std::string> oldNames{{kBoardName, kBoardName}};
    for (const auto& component : before.components) {
        oldNames.emplace(component.reference, component.value.empty() ? component.reference : component.reference + " (" + component.value + ")");
    }
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        const auto& reference = references[i];
        const auto old = known.find(reference);
        if (old == known.end()) {
            plan.added.push_back(shapes[i]);
            plan.addedReferences.push_back(reference);
            continue;
        }
        plan.features.emplace(reference, old->second);
        auto feature = session.GetFeature(old->second);
        if (!feature) {
            continue; // The user deleted this shape.
        }
        if (feature->type != document::FeatureType::ImportedBody || !feature->importedBrep) {
            plan.edited << Text(feature->name);
            continue;
        }
        const bool isNew = moved.contains(reference) ? *feature->importedBrep != *shapes[i].importedBrep
                                                     : !IsSameShape(*feature->importedBrep, *shapes[i].importedBrep);
        const auto oldName = oldNames.find(reference);
        const bool isRenamed = oldName != oldNames.end() && feature->name == oldName->second && feature->name != shapes[i].name;
        if (isNew) {
            feature->importedBrep = shapes[i].importedBrep;
            plan.newShapes.insert(reference);
        }
        if (isRenamed) {
            feature->name = shapes[i].name;
        }
        if (isNew || isRenamed) {
            plan.changed.push_back(std::move(*feature));
        }
    }
    for (const auto& [reference, feature] : known) {
        if (!plan.features.contains(reference) && session.GetFeature(feature)) {
            plan.removed.push_back(feature);
            plan.removedReferences.push_back(reference);
        }
    }
    return plan;
}

QString Describe(const BoardChange& change, document::LengthUnit unit) {
    using Kind = BoardChange::Kind;
    const QString before = change.before.empty() ? QStringLiteral("-") : Text(change.before);
    const QString after = change.after.empty() ? QStringLiteral("-") : Text(change.after);
    switch (change.kind) {
    case Kind::Added: return change.after.empty() ? Tr("New") : Tr("New, %1").arg(after);
    case Kind::Removed: return Tr("Removed");
    case Kind::Moved:
        if (change.distance <= 0.0) {
            return Tr("Turned");
        }
        return (change.turned ? Tr("Moved by %1 and turned") : Tr("Moved by %1")).arg(viewport::LengthText(change.distance, unit, 2));
    case Kind::Value: return Tr("Value: %1 instead of %2").arg(after, before);
    case Kind::Package: return Tr("Package: %1 instead of %2").arg(after, before);
    case Kind::Connections: return Tr("Connections: %1 instead of %2").arg(after, before);
    case Kind::Size: return Tr("Other size");
    }
    return {};
}

/// Lists the changes and asks whether to take them over.
bool AskToUpdate(const std::vector<std::pair<QString, QString>>& rows, const QString& note, QWidget* parent) {
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("boardChanges"));
    dialog.setWindowTitle(Tr("Update Board"));
    dialog.resize(560, 400);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(rows.size() == 1 ? DesktopWorkspace::tr("One change in KiCad:") : DesktopWorkspace::tr("%1 changes in KiCad:").arg(rows.size()), &dialog));
    auto* list = new QTreeWidget(&dialog);
    list->setObjectName(QStringLiteral("boardChangeList"));
    list->setHeaderLabels({Tr("Component"), Tr("Change")});
    list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list->setRootIsDecorated(false);
    list->setAlternatingRowColors(true);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    for (const auto& [reference, change] : rows) {
        auto* row = new QTreeWidgetItem(list, {reference, change});
        row->setToolTip(1, change);
    }
    layout->addWidget(list);
    if (!note.isEmpty()) {
        auto* text = new QLabel(note, &dialog);
        text->setObjectName(QStringLiteral("boardChangeNote"));
        text->setTextFormat(Qt::PlainText);
        text->setWordWrap(true);
        layout->addWidget(text);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* update = buttons->addButton(Tr("Update"), QDialogButtonBox::AcceptRole);
    update->setObjectName(QStringLiteral("updateBoard"));
    update->setDefault(true);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    return dialog.exec() == QDialog::Accepted;
}

/// Changes a copy, so that all of it is one step of the history.
document::CommandResult Apply(document::ICommandSession& session, const Plan& plan, BoardSource source, const electronics::Device& device) {
    const auto copy = session.Copy();
    for (const auto& feature : plan.changed) {
        if (auto done = copy->UpdateFeature(feature, document::LaterFailures::Keep); !done.ok) {
            return done;
        }
    }
    for (const auto& feature : plan.removed) {
        if (!copy->GetFeature(feature)) {
            continue; // It went with another one.
        }
        if (auto done = copy->RemoveFeature(feature, true); !done.ok) {
            return done;
        }
    }
    source.features = plan.features;
    if (!plan.added.empty()) {
        std::set<std::string> known;
        for (const auto& f : copy->ListFeatures()) {
            known.insert(f.id);
        }
        if (auto done = copy->AddFeatures(plan.added); !done.ok) {
            return done;
        }
        auto reference = plan.addedReferences.begin();
        for (const auto& f : copy->ListFeatures()) {
            if (!known.contains(f.id) && reference != plan.addedReferences.end()) {
                source.features.emplace(*reference++, f.id);
            }
        }
    }
    if (auto done = copy->SetRecord(kBoardRecord, electronics::Serialize({std::move(source), device})); !done.ok) {
        return done;
    }
    return session.Adopt("Update Board", *copy);
}

} // namespace

void DesktopWorkspace::RecordBoard(document::DocumentState& state, const electronics::Device& device, const ImportedParts* parts,
                                   const QString& document) {
    electronics::BoardRecord record;
    if (parts) {
        record.source = parts->board;
        for (std::size_t i = 0; i < std::min(parts->references.size(), state.features.size()); ++i) {
            record.source.features.emplace(parts->references[i], state.features[i].id);
        }
    } else if (const auto saved = state.records.find(kBoardRecord); saved != state.records.end()) {
        record = electronics::ParseBoardRecord(saved->second);
        const QString file = Text(record.source.file);
        // Only names the file. Nothing looks for it before the user wants an update.
        if (!file.isEmpty() && QDir::isRelativePath(file) && !document.isEmpty()) {
            record.source.file = QDir::cleanPath(QDir(FolderWith(document)).absoluteFilePath(file)).toStdString();
        }
    }
    record.device = device;
    state.records[kBoardRecord] = electronics::Serialize(record);
}

void DesktopWorkspace::FollowBoard() {
    std::string text = session_.Record(kBoardRecord);
    if (text == boardRecord_) {
        return;
    }
    boardRecord_ = std::move(text);
    if (auto record = electronics::ParseBoardRecord(boardRecord_); record.device) {
        device_ = std::move(record.device);
    }
}

void DesktopWorkspace::OnUpdateBoard() {
    if (!device_) {
        Refuse(tr("This document is not a circuit board. Open one with Open Board first."));
        return;
    }
    auto source = electronics::ParseBoardRecord(boardRecord_).source;
    if (source.file.empty() && std::ranges::any_of(electronics::FindProgrammable(*device_), [](const auto& chip) { return chip.chip == "plc"; })) {
        Refuse(tr("This PLC was not made from a KiCad board."));
        return;
    }
    // The document may come from someone else, so a file on another computer needs a yes first.
    // One that is not saved yet, such as a recovered one, has no folder of its own.
    const auto document = ToPath(documentPath_.isEmpty() ? QDir::home().filePath(QStringLiteral("unsaved.SPARK")) : documentPath_);
    QString file = source.file.empty() ? QString() : Text(document::LinkedFile(document, source.file));
    if (file.isEmpty() || !QFileInfo::exists(file)) {
        const QString folder = documentPath_.isEmpty() ? QString() : FolderWith(documentPath_) + QLatin1Char('/');
        file = files::OpenFileName(this, tr("Find the Board of This Device"), folder + (file.isEmpty() ? QString() : QFileInfo(file).fileName()),
                                   tr("KiCad Boards (*.kicad_pcb)"));
        if (file.isEmpty()) {
            return;
        }
    }
    const auto parts = ImportKicadBoard(file, true);
    if (!parts) {
        const QString reason = tr("%1 was not updated. %2").arg(QFileInfo(file).fileName(), Text(parts.error));
        Refuse(reason);
        QMessageBox::critical(this, tr("Update Board"), reason);
        return;
    }
    if (source.features.empty()) {
        source.features = FindShapes(session_.ListFeatures(), *device_);
    }
    const auto& now = *parts.value.device;
    std::vector<std::pair<QString, QString>> rows;
    std::set<std::string> named;
    std::set<std::string> moved;
    for (const auto& change : electronics::CompareBoards(*device_, now)) {
        rows.emplace_back(change.reference.empty() ? tr("Board") : Text(change.reference), Describe(change, Unit()));
        named.insert(change.reference.empty() ? std::string(kBoardName) : change.reference);
        if (change.kind == BoardChange::Kind::Moved || change.kind == BoardChange::Kind::Package) {
            moved.insert(change.reference);
        }
    }
    const auto plan = MakePlan(session_, source.features, *device_, parts.value.features, parts.value.references, moved);
    for (const auto& reference : plan.removedReferences) {
        if (!named.contains(reference)) {
            rows.emplace_back(Text(reference), tr("Has no 3D shape any more"));
        }
    }
    for (const auto& reference : plan.newShapes) {
        if (!named.contains(reference)) {
            rows.emplace_back(reference == kBoardName ? tr("Board") : Text(reference), tr("Other 3D shape"));
        }
    }
    for (std::size_t i = 0; i < plan.added.size(); ++i) {
        if (!named.contains(plan.addedReferences[i])) {
            rows.emplace_back(Text(plan.addedReferences[i]), tr("Has a 3D shape now"));
        }
    }
    source.file = parts.value.board.file;
    source.middle = parts.value.board.middle;
    if (rows.empty() && plan.Empty()) {
        ClearError();
        emit StatusMessage(tr("%1 has not changed since it was opened.").arg(QFileInfo(file).fileName()));
        return;
    }
    QStringList notes;
    if (!plan.edited.isEmpty()) {
        notes << tr("These shapes were changed here and stay as they are: %1.").arg(plan.edited.join(QStringLiteral(", ")));
    }
    if (!parts.value.note.isEmpty()) {
        notes << parts.value.note;
    }
    if (!AskToUpdate(rows, notes.join(QLatin1Char('\n')), this)) {
        return;
    }
    if (const auto done = Apply(session_, plan, source, now); !done.ok) {
        const QString reason = tr("%1 was not updated. %2").arg(QFileInfo(file).fileName(), Text(done.error));
        Refuse(reason);
        QMessageBox::critical(this, tr("Update Board"), reason);
        return;
    }
    ClearError();
    emit DocumentMutated();
    emit StatusMessage(tr("Updated the board from %1.").arg(QFileInfo(file).fileName()));
}

} // namespace spark3d::ui::desktop
