// Opens a large assembly with only some of its parts, and loads the others later.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"

#include <QFileDialog>
#include <QGuiApplication>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using document::FeatureNode;
using document::FeatureType;

/// The placed parts that are there, or would be if they were loaded.
std::vector<FeatureNode> PlacedParts(const std::vector<FeatureNode>& features) {
    std::vector<FeatureNode> parts;
    std::copy_if(features.begin(), features.end(), std::back_inserter(parts), [](const FeatureNode& f) {
        return f.type == FeatureType::Component && !f.rolledBack && (!f.suppressed || f.notLoaded);
    });
    return parts;
}

/// Asks which of these parts to load. Returns the ones to leave out, or nothing when the user changed their mind.
std::optional<std::set<std::string>> AskPartsToLeaveOut(QWidget* parent, const QString& title, const std::vector<FeatureNode>& parts) {
    ParameterDialog panel(title, parent);
    auto* list = panel.AddList(QStringLiteral("loadedParts"), ParameterDialog::tr("Load:"), false);
    for (const auto& part : parts) {
        auto* row = new QListWidgetItem(QString::fromStdString(part.name.empty() ? part.id : part.name), list);
        row->setData(Qt::UserRole, QString::fromStdString(part.id));
        row->setToolTip(QString::fromStdString(part.componentFile));
        row->setCheckState(part.notLoaded ? Qt::Unchecked : Qt::Checked);
    }
    auto* all = panel.AddButton(QStringLiteral("loadAll"), ParameterDialog::tr("Check All"));
    auto* none = panel.AddButton(QStringLiteral("loadNone"), ParameterDialog::tr("Uncheck All"));
    auto* note = panel.AddNote(QStringLiteral("loadNote"));
    const auto leftOut = [list]() {
        std::set<std::string> ids;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() != Qt::Checked) {
                ids.insert(list->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
        return ids;
    };
    const auto describe = [&]() {
        const auto out = static_cast<int>(leftOut().size());
        note->setText(ParameterDialog::tr("%1 of %2 parts will be loaded.").arg(list->count() - out).arg(list->count()));
    };
    const auto check = [&](Qt::CheckState state) {
        const QSignalBlocker quiet(list); // One count is enough.
        for (int i = 0; i < list->count(); ++i) {
            list->item(i)->setCheckState(state);
        }
        describe();
    };
    QObject::connect(all, &QPushButton::clicked, &panel, [&]() { check(Qt::Checked); });
    QObject::connect(none, &QPushButton::clicked, &panel, [&]() { check(Qt::Unchecked); });
    QObject::connect(list, &QListWidget::itemChanged, &panel, describe);
    describe();
    return panel.Run() ? std::optional(leftOut()) : std::nullopt;
}

} // namespace

void DesktopWorkspace::OnOpenPartly() {
    const QString file = files::OpenFileName(this, tr("Open Partly"), QString(), ModelFilter());
    if (!file.isEmpty()) {
        OpenPartly(file);
    }
}

bool DesktopWorkspace::OpenPartly(const QString& file) {
    if (DocumentAt(file)) {
        return OpenInTab(file) && ChooseLoadedParts();
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto state = document::LoadDocumentWithoutParts(ToPath(file), components_);
    QGuiApplication::restoreOverrideCursor();
    const auto parts = state ? PlacedParts(state.value.features) : std::vector<FeatureNode>{};
    if (parts.empty()) {
        return OpenInTab(file); // It says what is wrong, or opens a document without placed parts.
    }
    const auto leftOut = AskPartsToLeaveOut(this, tr("Open Partly"), parts);
    if (!leftOut) {
        return false;
    }
    leaveOutOnOpen_ = *leftOut;
    const bool opened = OpenInTab(file);
    leaveOutOnOpen_.clear();
    return opened;
}

void DesktopWorkspace::OnLoadParts() {
    static_cast<void>(ChooseLoadedParts());
}

bool DesktopWorkspace::ChooseLoadedParts() {
    const auto parts = PlacedParts(session_.ListFeatures());
    if (parts.empty()) {
        Refuse(tr("There are no placed parts in this document."));
        return false;
    }
    const auto leftOut = AskPartsToLeaveOut(this, tr("Load Parts"), parts);
    if (!leftOut) {
        return false;
    }
    std::vector<std::string> load;
    std::vector<std::string> unload;
    for (const auto& part : parts) {
        if (leftOut->contains(part.id) != part.notLoaded) {
            (part.notLoaded ? load : unload).push_back(part.id);
        }
    }
    return (load.empty() || SetPartsLoaded(load, true)) && (unload.empty() || SetPartsLoaded(unload, false));
}

bool DesktopWorkspace::SetPartsLoaded(const std::vector<std::string>& featureIds, bool loaded) {
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto result = session_.SetPartsLoaded(featureIds, loaded, components_);
    QGuiApplication::restoreOverrideCursor();
    const int count = static_cast<int>(featureIds.size());
    const QString done = loaded ? (count == 1 ? tr("Loaded the part.") : tr("Loaded %1 parts.").arg(count))
                                : (count == 1 ? tr("The part is not loaded now.") : tr("%1 parts are not loaded now.").arg(count));
    if (!Report(result, done)) {
        return false;
    }
    if (loaded && !result.failedFeatureIds.empty()) {
        Refuse(tr("These cannot be used: %1. Point at one in the browser to see why.").arg(NamesOf(result.failedFeatureIds)));
    }
    return true;
}

} // namespace spark3d::ui::desktop
