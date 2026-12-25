// Simplify: saves one light part made from an assembly.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/simplify.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>

#include <optional>

namespace spark3d::ui::desktop {

void DesktopWorkspace::OnSimplify() {
    std::vector<std::string> bodies;
    for (const auto& body : session_.ListBodies()) {
        if (!hiddenBodies_.contains(body.id)) {
            bodies.push_back(body.id);
        }
    }
    if (bodies.empty()) {
        Refuse(tr("There is nothing to simplify. Show the parts that should be in it."));
        return;
    }
    LeaveExplodedView();
    ParameterDialog panel(tr("Simplify"), this);
    const auto* unseen = panel.AddCheck(QStringLiteral("unseen"), tr("Leave out parts that cannot be seen"), true);
    const auto* smallest = panel.AddLength(QStringLiteral("smallest"), tr("Leave out parts smaller than:"), 0.0, 0.0, 1.0e5);
    const auto* holes = panel.AddLength(QStringLiteral("holes"), tr("Fill holes up to:"), 0.0, 0.0, 1.0e4);
    const auto* voids = panel.AddCheck(QStringLiteral("voids"), tr("Fill closed spaces inside"), true);
    const auto* result = panel.AddChoice(QStringLiteral("result"), tr("Result:"), {tr("One body"), tr("A body for each part")});
    auto* kept = panel.AddNote(QStringLiteral("kept"));
    const auto optionsNow = [&]() {
        return document::SimplifyOptions{unseen->isChecked(), smallest->value(), holes->value(), voids->isChecked(), result->currentIndex() == 0};
    };
    std::optional<std::set<std::string>> seen; // Takes a moment, so it is only found once
    std::set<std::string> leftOut;
    const auto preview = [&]() {
        const auto options = optionsNow();
        if (options.withoutHiddenParts && !seen) {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            const auto found = document::BodiesSeenFromOutside(session_, bodies);
            QApplication::restoreOverrideCursor();
            seen = found ? found.value : std::set<std::string>(bodies.begin(), bodies.end());
        }
        leftOut = document::LeftOut(session_, bodies, seen.value_or(std::set<std::string>{}), options);
        if (viewport_) {
            std::vector<std::string> hidden(hiddenBodies_.begin(), hiddenBodies_.end());
            hidden.insert(hidden.end(), leftOut.begin(), leftOut.end());
            viewport_->SetHiddenBodies(hidden);
        }
        kept->setText(tr("Keeps %1 of %2 parts.").arg(bodies.size() - leftOut.size()).arg(bodies.size()));
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    preview();
    const bool goesOn = panel.Run();
    ShowHiddenBodies();
    if (!goesOn) {
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    auto made = document::Simplify(session_, bodies, leftOut, optionsNow());
    QApplication::restoreOverrideCursor();
    if (!made) {
        Refuse(QString::fromStdString(made.error));
        return;
    }
    const QString folder = documentPath_.isEmpty() ? QDir::homePath() : QFileInfo(documentPath_).absolutePath();
    const QString suggestion = QDir(folder).filePath(tr("%1 simplified").arg(documentName_) + QStringLiteral(".spark3d"));
    files::Dialog dialog(this, tr("Simplify"), suggestion, tr("SPARK3D Documents (*.spark3d)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(QStringLiteral("spark3d"));
    dialog.selectFile(suggestion);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return;
    }
    const QString file = dialog.selectedFiles().front();
    if (DocumentAt(file)) {
        Refuse(tr("%1 is open. Close it first, or choose another name.").arg(QFileInfo(file).fileName()));
        return;
    }
    auto& light = made.value;
    light.part.properties[kMaterialKey] = activeMaterial_.name;
    light.part.properties[kMaterialDataKey] = materials::WriteCsv(std::vector<materials::Material>{activeMaterial_});
    light.part.properties[document::kAppearanceColumn] = activeAppearanceId_.toStdString();
    if (const auto saved = document::SaveDocument(light.part, ToPath(file)); !saved) {
        Refuse(QString::fromStdString(saved.error));
        return;
    }
    if (OpenInTab(file)) {
        QString done = tr("Made one light part: %1 faces instead of %2.").arg(light.faces).arg(light.facesBefore);
        if (!light.note.empty()) {
            done += QLatin1Char(' ') + QString::fromStdString(light.note);
        }
        emit StatusMessage(done);
    }
}

} // namespace spark3d::ui::desktop
