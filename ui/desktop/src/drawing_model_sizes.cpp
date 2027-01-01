// The sizes that a part was made with, on its drawing.

#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/mbd/sketch_sizes.hpp"
#include "drawing_item_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;

void DrawingItemCommands::OnRetrieveDimensions() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto views = workspace_.ViewsToChange();
    if (views.empty()) {
        workspace_.Refuse(tr("Add a base view first."));
        return;
    }
    if (!workspace_.WaitUntilDrawn()) {
        return;
    }
    struct Found {
        std::string id;
        bool isSketch;
        std::string feature;
    };
    std::vector<Found> found;
    std::vector<std::string> names; // Of sketches and features, in the order of the model
    const auto& shown = workspace_.drawingCanvas_->CurrentSheet();
    bool hasSizes = false;
    for (const int id : views) {
        const auto& view = *drawing::FindView(shown, id);
        const auto geometry = workspace_.drawingCanvas_->CurrentModel().Geometry(shown, view);
        hasSizes = hasSizes || !geometry->sizes.empty();
        for (const auto* size : drawing::SizesToRetrieve(shown, view, *geometry)) {
            found.push_back({size->id, mbd::OriginOfSize(size->id).constraint > 0, size->feature});
            if (std::find(names.begin(), names.end(), size->feature) == names.end()) {
                names.push_back(size->feature);
            }
        }
    }
    if (found.empty()) {
        workspace_.Refuse(hasSizes ? tr("The sheet has all sizes that these views can show.")
                                   : tr("These views show no sizes of sketches or features. Parts of an assembly have them in their own drawings."));
        return;
    }
    ParameterDialog panel(tr("Retrieve Model Dimensions"), &workspace_);
    auto* sketches = panel.AddCheck(QStringLiteral("sketches"), tr("Dimensions of sketches"), true);
    auto* features = panel.AddCheck(QStringLiteral("features"), tr("Sizes of features"), true);
    QStringList choices{tr("All")};
    for (const auto& name : names) {
        choices << QString::fromStdString(name);
    }
    auto* of = panel.AddChoice(QStringLiteral("of"), tr("From:"), choices);
    panel.AddNote(QStringLiteral("retrieveNote"))->setText(tr("Delete the ones that you do not need. Double-click one later to change the part."));
    int added = 0;
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        std::set<std::string> wanted;
        for (const auto& each : found) {
            const bool isChosen = of->currentIndex() <= 0 || each.feature == names[static_cast<std::size_t>(of->currentIndex() - 1)];
            if (isChosen && (each.isSketch ? sketches : features)->isChecked()) {
                wanted.insert(each.id);
            }
        }
        added = wanted.empty() ? 0 : drawing::RetrieveSizes(drawing, sheet, views, workspace_.drawingCanvas_->CurrentModel(), wanted, workspace_.DrawingInfo().unit);
    };
    panel.SetCheck([&]() { return added > 0 ? QString() : tr("There are no such sizes in these views."); });
    if (workspace_.RunDrawingPanel(panel, tr("Retrieve Model Dimensions"), change)) {
        emit workspace_.StatusMessage(tr("Added %n dimension(s). Double-click one to change the part.", nullptr, added));
    }
}

QString DrawingItemCommands::WithDrawnDocument(int source, const std::function<void()>& use) {
    if (!workspace_.drawingFile_) {
        use();
        return {};
    }
    const auto drawn = workspace_.drawingFile_->models.find(source);
    if (drawn == workspace_.drawingFile_->models.end()) {
        return tr("The drawing does not know this model any more.");
    }
    const QString file = drawn->second.file;
    const auto open = workspace_.DocumentAt(file);
    if (!open) {
        return tr("Open %1 to change this size in the part.").arg(QFileInfo(file).fileName());
    }
    workspace_.WithDocument(*open, use);
    return {};
}

DrawingItemCommands::SizeInPart DrawingItemCommands::SizeOfPart(const std::string& id) const {
    const auto origin = mbd::OriginOfSize(id);
    SizeInPart out;
    const auto feature = workspace_.session_.GetFeature(origin.feature);
    if (!feature) {
        out.problem = tr("The part no longer has this size.");
        return out;
    }
    out.feature = QString::fromStdString(feature->name);
    if (workspace_.session_.EditedFeatureId() != "") {
        out.problem = tr("Finish the open command in the part first.");
        return out;
    }
    if (origin.constraint == 0) {
        const auto value = feature->parameters.find(origin.parameter);
        if (value == feature->parameters.end()) {
            out.problem = tr("The part no longer has this size.");
            return out;
        }
        out.value = value->second;
        const auto formula = feature->formulas.find(origin.parameter);
        out.formula = formula == feature->formulas.end() ? QString() : QString::fromStdString(formula->second);
        return out;
    }
    const auto* constraint = [&]() -> const document::SketchConstraint* {
        if (!feature->sketch) {
            return nullptr;
        }
        const auto& all = feature->sketch->constraints;
        const auto at = std::find_if(all.begin(), all.end(), [&](const auto& each) { return each.id == origin.constraint; });
        return at == all.end() ? nullptr : &*at;
    }();
    if (!constraint) {
        out.problem = tr("The part no longer has this size.");
    } else if (constraint->driven) {
        out.problem = tr("This size follows from others in %1, so change those.").arg(out.feature);
    } else if (!feature->sourceId.empty()) {
        out.problem = tr("%1 comes from another file. Change it there.").arg(out.feature);
    } else {
        out.value = constraint->value;
        out.formula = QString::fromStdString(constraint->formula);
    }
    return out;
}

bool DrawingItemCommands::ChangeSizeOfPart(int source, const std::string& id, double value, const QString& formula) {
    const auto origin = mbd::OriginOfSize(id);
    document::CommandResult result;
    QString failed;
    QString name;
    const auto change = [&](document::LaterFailures later) {
        const QString problem = WithDrawnDocument(source, [&]() {
            auto feature = workspace_.session_.GetFeature(origin.feature);
            if (!feature) {
                result.ok = false;
                result.error = tr("The part no longer has this size.").toStdString();
                return;
            }
            name = QString::fromStdString(feature->name);
            if (origin.constraint > 0) {
                result.error = workspace_.ResizeSketch(*feature, origin.constraint, value, formula.toStdString());
                result.ok = result.error.empty();
                if (!result.ok) {
                    return;
                }
            } else {
                feature->parameters[origin.parameter] = value;
                feature->formulas.erase(origin.parameter);
                if (!formula.isEmpty()) {
                    feature->formulas[origin.parameter] = formula.toStdString();
                }
            }
            result = workspace_.session_.UpdateFeature(*feature, later);
            failed = workspace_.NamesOf(result.failedFeatureIds);
        });
        if (!problem.isEmpty()) {
            result = {};
            result.ok = false;
            result.error = problem.toStdString();
        }
    };
    change(document::LaterFailures::Refuse);
    if (!result.ok && !result.failedFeatureIds.empty()) {
        const auto answer = QMessageBox::question(&workspace_, tr("Later Features Fail"),
                                                  tr("After this change, these features of the part no longer work: %1.\n\nKeep the change anyway? They stay in "
                                                     "the history, marked with the reason, until you fix them.")
                                                      .arg(failed),
                                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes) {
            emit workspace_.StatusMessage(tr("The part was not changed."));
            return false;
        }
        change(document::LaterFailures::Keep);
    }
    // Also when another document changed, because the sheet follows it.
    return workspace_.Report(result, tr("Changed %1 in the part. To take it back, use Undo in the part.").arg(name));
}

} // namespace spark3d::ui::desktop
