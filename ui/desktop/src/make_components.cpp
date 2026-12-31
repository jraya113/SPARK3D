// Turns the bodies of a part into parts of their own that follow it, and an assembly of them.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "file_contents.hpp"
#include "file_path.hpp"
#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "part_files.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/linked_parts.hpp"

#include <QCheckBox>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLineEdit>
#include <QListWidget>

#include <algorithm>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

QListWidgetItem* AddRow(QListWidget* list, const std::string& id, const QString& text, bool on) {
    auto* item = new QListWidgetItem(text, list);
    item->setData(Qt::UserRole, QString::fromStdString(id));
    item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    return item;
}

std::vector<std::string> TickedIds(const QListWidget* list) {
    std::vector<std::string> out;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            out.push_back(list->item(i)->data(Qt::UserRole).toString().toStdString());
        }
    }
    return out;
}

} // namespace

void DesktopWorkspace::OnMakeComponents() {
    if (session_.ListBodies().empty()) {
        Refuse(tr("This document has no bodies yet."));
        return;
    }
    // The new parts read what they need from the file, so everything must be in it.
    if ((documentPath_.isEmpty() || IsModified()) && !OnSave()) {
        return;
    }
    const auto source = components_.Load(CoreName(documentPath_));
    if (!document::IsUsable(*source)) {
        Refuse(QString::fromStdString(source->error));
        return;
    }
    if (!FileContents(*this).MayChange(documentPath_)) {
        return;
    }
    const auto selected = SelectedBodies();

    std::vector<std::pair<std::string, QString>> wanted; // Bodies and the names of their parts
    document::LinkedPart shared;
    QString assembly; // Empty: none
    {
        ParameterDialog panel(tr("Make Components"), this);
        auto* bodies = panel.AddList(QStringLiteral("bodies"), tr("Bodies:"), false);
        for (const auto& body : source->bodies) {
            const bool on = selected.empty() || std::find(selected.begin(), selected.end(), body.id) != selected.end();
            auto* item = AddRow(bodies, body.id, NameOfPart(body.id), on);
            item->setFlags(item->flags() | Qt::ItemIsEditable);
        }
        bodies->setToolTip(tr("Double-click a body to give its part another name"));
        auto* all = panel.AddCheck(QStringLiteral("allBodies"), tr("All bodies"), selected.empty());
        connect(all, &QCheckBox::toggled, bodies, [bodies](bool on) {
            for (int i = 0; i < bodies->count(); ++i) {
                bodies->item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
            }
        });
        auto* sketches = panel.AddList(QStringLiteral("sketches"), tr("Sketches:"), false);
        for (const auto& sketch : source->sketches) {
            AddRow(sketches, sketch.id, QString::fromStdString(sketch.name.empty() ? sketch.id : sketch.name), false);
        }
        panel.SetShown(sketches, sketches->count() > 0);
        auto* parameters = panel.AddList(QStringLiteral("parameters"), tr("Parameters:"), false);
        for (const auto& [name, value] : source->parameters) {
            AddRow(parameters, name, QStringLiteral("%1 = %2").arg(QString::fromStdString(name), QString::number(value, 'g', 8)), false);
        }
        panel.SetShown(parameters, parameters->count() > 0);
        auto* makes = panel.AddCheck(QStringLiteral("makeAssembly"), tr("Make an assembly"), true);
        auto* name = panel.AddText(QStringLiteral("assemblyName"), tr("Assembly:"),
                                   QFileInfo(documentPath_).completeBaseName() + QLatin1Char(' ') + tr("Assembly"));
        connect(makes, &QCheckBox::toggled, name, &QWidget::setEnabled);
        const auto read = [&]() {
            wanted.clear();
            for (int i = 0; i < bodies->count(); ++i) {
                if (const auto* item = bodies->item(i); item->checkState() == Qt::Checked) {
                    wanted.emplace_back(item->data(Qt::UserRole).toString().toStdString(), item->text().trimmed());
                }
            }
            shared.sketchIds = TickedIds(sketches);
            shared.parameters = TickedIds(parameters);
            assembly = makes->isChecked() ? name->text().trimmed() : QString();
        };
        panel.SetCheck([&]() {
            read();
            if (wanted.empty()) {
                return tr("Tick the bodies that become parts.");
            }
            std::set<QString> names;
            QStringList given;
            for (const auto& each : wanted) {
                given << each.second;
            }
            if (makes->isChecked()) {
                given << assembly;
            }
            for (const auto& each : given) {
                if (const QString problem = ProblemOfName(each, documentPath_); !problem.isEmpty()) {
                    return problem;
                }
                if (!names.insert(each.toLower()).second) {
                    return tr("Two parts would be named %1. Double-click one to change its name.").arg(each);
                }
            }
            return QString();
        });
        if (!panel.Run()) {
            return;
        }
        read();
    }

    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    QStringList written;
    const auto save = [&](kernel::Result<document::DocumentState> state, const QString& name) -> std::string {
        if (!state) {
            return state.error;
        }
        const QString file = NewPlaceIn(documentPath_, document::KindOf(state.value), name);
        if (const auto saved = WritePickedFile(file, [&](const auto& path) { return document::SaveDocument(state.value, path); }); !saved) {
            return saved.error;
        }
        written << file;
        return {};
    };
    std::string error;
    std::vector<std::shared_ptr<const document::ComponentPart>> parts;
    for (const auto& [body, name] : wanted) {
        auto part = shared;
        part.bodyIds = {body};
        auto state = document::MakeLinkedPart(source, part, Unit());
        if (state) {
            const auto material = MaterialOfBody(body);
            auto& properties = state.value.properties;
            properties[kMaterialKey] = material.name;
            properties[kMaterialDataKey] = materials::WriteCsv(std::vector<materials::Material>{material});
            if (material.name == activeMaterial_.name) {
                properties[document::kAppearanceColumn] = activeAppearanceId_.toStdString();
            }
        }
        error = save(std::move(state), name);
        if (!error.empty()) {
            break;
        }
        parts.push_back(components_.Load(document::ComponentFileName(ToPath(written.back()))));
    }
    if (error.empty() && !assembly.isEmpty()) {
        auto state = document::AssembleInPlace(parts, Unit());
        state.value.properties[kAssembly] = "1";
        error = save(std::move(state), assembly);
    }
    QGuiApplication::restoreOverrideCursor();
    if (!error.empty()) {
        while (!written.isEmpty()) { // None of them was there before. The assembly goes first, because it uses the others.
            static_cast<void>(FileContents(*this).Remove(written.takeLast()));
        }
        Refuse(QString::fromStdString(error));
        return;
    }
    const QString done = tr("Made %n part(s) that follow this one.", nullptr, static_cast<int>(parts.size()));
    if (assembly.isEmpty() || OpenInTab(written.back())) {
        emit StatusMessage(done);
    }
}

} // namespace spark3d::ui::desktop
