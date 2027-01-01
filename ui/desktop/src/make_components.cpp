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
#include <optional>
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

/// Makes a part of each body
class ComponentMaking {
public:
    ComponentMaking(DesktopWorkspace& workspace, const std::shared_ptr<const document::ComponentPart>& source,
                    const std::vector<std::string>& selected, std::vector<std::pair<std::string, QString>>& wanted,
                    document::LinkedPart& shared, QString& assembly)
        : workspace_(workspace), source_(source), selected_(selected), wanted_(wanted), shared_(shared), assembly_(assembly) {}

    void Run();

private:
    void BuildPanel();
    void ReadAnswers();
    void WriteParts();
    std::string Save(kernel::Result<document::DocumentState> state, const QString& name);
    void WriteAssembly();

    DesktopWorkspace& workspace_;
    const std::shared_ptr<const document::ComponentPart>& source_;
    const std::vector<std::string>& selected_;
    std::vector<std::pair<std::string, QString>>& wanted_;
    document::LinkedPart& shared_;
    QString& assembly_;
    std::optional<ParameterDialog> panel_;
    QListWidget* bodies_ = nullptr;
    QListWidget* sketches_ = nullptr;
    QListWidget* parameters_ = nullptr;
    QCheckBox* makes_ = nullptr;
    QLineEdit* name_ = nullptr;
    QStringList written_;
    std::string error_;
    std::vector<std::shared_ptr<const document::ComponentPart>> parts_;
};

void ComponentMaking::Run() {
    {
        BuildPanel();
        panel_->SetCheck([&]() {
            ReadAnswers();
            if (wanted_.empty()) {
                return DesktopWorkspace::tr("Tick the bodies that become parts.");
            }
            std::set<QString> names;
            QStringList given;
            for (const auto& each : wanted_) {
                given << each.second;
            }
            if (makes_->isChecked()) {
                given << assembly_;
            }
            for (const auto& each : given) {
                if (const QString problem = ProblemOfName(each, workspace_.documentPath_); !problem.isEmpty()) {
                    return problem;
                }
                if (!names.insert(each.toLower()).second) {
                    return DesktopWorkspace::tr("Two parts would be named %1. Double-click one to change its name.").arg(each);
                }
            }
            return QString();
        });
        if (!panel_->Run()) {
            return;
        }
        ReadAnswers();
        panel_.reset();
    }

    WriteParts();
    WriteAssembly();
}

void ComponentMaking::BuildPanel() {
    panel_.emplace(DesktopWorkspace::tr("Make Components"), &workspace_);
    bodies_ = panel_->AddList(QStringLiteral("bodies"), DesktopWorkspace::tr("Bodies:"), false);
    for (const auto& body : source_->bodies) {
        const bool on = selected_.empty() || std::find(selected_.begin(), selected_.end(), body.id) != selected_.end();
        auto* item = AddRow(bodies_, body.id, workspace_.NameOfPart(body.id), on);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    }
    bodies_->setToolTip(DesktopWorkspace::tr("Double-click a body to give its part another name"));
    auto* all = panel_->AddCheck(QStringLiteral("allBodies"), DesktopWorkspace::tr("All bodies"), selected_.empty());
    QObject::connect(all, &QCheckBox::toggled, bodies_, [this, bodies = bodies_](bool on) {
        for (int i = 0; i < bodies->count(); ++i) {
            bodies->item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        }
    });
    sketches_ = panel_->AddList(QStringLiteral("sketches"), DesktopWorkspace::tr("Sketches:"), false);
    for (const auto& sketch : source_->sketches) {
        AddRow(sketches_, sketch.id, QString::fromStdString(sketch.name.empty() ? sketch.id : sketch.name), false);
    }
    panel_->SetShown(sketches_, sketches_->count() > 0);
    parameters_ = panel_->AddList(QStringLiteral("parameters"), DesktopWorkspace::tr("Parameters:"), false);
    for (const auto& [name, value] : source_->parameters) {
        AddRow(parameters_, name, QStringLiteral("%1 = %2").arg(QString::fromStdString(name), QString::number(value, 'g', 8)), false);
    }
    panel_->SetShown(parameters_, parameters_->count() > 0);
    makes_ = panel_->AddCheck(QStringLiteral("makeAssembly"), DesktopWorkspace::tr("Make an assembly"), true);
    name_ = panel_->AddText(QStringLiteral("assemblyName"), DesktopWorkspace::tr("Assembly:"),
                            QFileInfo(workspace_.documentPath_).completeBaseName() + QLatin1Char(' ') + DesktopWorkspace::tr("Assembly"));
    QObject::connect(makes_, &QCheckBox::toggled, name_, &QWidget::setEnabled);
}

void ComponentMaking::ReadAnswers() {
    wanted_.clear();
    for (int i = 0; i < bodies_->count(); ++i) {
        if (const auto* item = bodies_->item(i); item->checkState() == Qt::Checked) {
            wanted_.emplace_back(item->data(Qt::UserRole).toString().toStdString(), item->text().trimmed());
        }
    }
    shared_.sketchIds = TickedIds(sketches_);
    shared_.parameters = TickedIds(parameters_);
    assembly_ = makes_->isChecked() ? name_->text().trimmed() : QString();
}

void ComponentMaking::WriteParts() {
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    for (const auto& [body, name] : wanted_) {
        auto part = shared_;
        part.bodyIds = {body};
        auto state = document::MakeLinkedPart(source_, part, workspace_.Unit());
        if (state) {
            const auto material = workspace_.MaterialOfBody(body);
            auto& properties = state.value.properties;
            properties[kMaterialKey] = material.name;
            properties[kMaterialDataKey] = materials::WriteCsv(std::vector<materials::Material>{material});
            if (material.name == workspace_.activeMaterial_.name) {
                properties[document::kAppearanceColumn] = workspace_.activeAppearanceId_.toStdString();
            }
        }
        error_ = Save(std::move(state), name);
        if (!error_.empty()) {
            break;
        }
        parts_.push_back(workspace_.components_.Load(document::ComponentFileName(ToPath(written_.back()))));
    }
}

std::string ComponentMaking::Save(kernel::Result<document::DocumentState> state, const QString& name) {
    if (!state) {
        return state.error;
    }
    const QString file = NewPlaceIn(workspace_.documentPath_, document::KindOf(state.value), name);
    if (const auto saved = WritePickedFile(file, [&](const auto& path) { return document::SaveDocument(state.value, path); }); !saved) {
        return saved.error;
    }
    written_ << file;
    return {};
}

void ComponentMaking::WriteAssembly() {
    if (error_.empty() && !assembly_.isEmpty()) {
        auto state = document::AssembleInPlace(parts_, workspace_.Unit());
        state.value.properties[kAssembly] = "1";
        error_ = Save(std::move(state), assembly_);
    }
    QGuiApplication::restoreOverrideCursor();
    if (!error_.empty()) {
        while (!written_.isEmpty()) { // None of them was there before. The assembly goes first, because it uses the others.
            static_cast<void>(DesktopWorkspace::FileContents(workspace_).Remove(written_.takeLast()));
        }
        workspace_.Refuse(QString::fromStdString(error_));
        return;
    }
    const QString done = DesktopWorkspace::tr("Made %n part(s) that follow this one.", nullptr, static_cast<int>(parts_.size()));
    if (assembly_.isEmpty() || workspace_.OpenInTab(written_.back())) {
        emit workspace_.StatusMessage(done);
    }
}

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
    ComponentMaking(*this, source, selected, wanted, shared, assembly).Run();
}

} // namespace spark3d::ui::desktop
