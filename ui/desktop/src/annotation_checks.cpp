#include "annotation_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/mbd/advice.hpp"

#include "annotation_model.hpp"
#include "parameter_dialog.hpp"
#include "sign_form.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>

#include <algorithm>
#include <utility>

// Checks tolerances and suggests them.
namespace spark3d::ui::desktop {

using viewport::SelectionInfo;

void AnnotationCommands::OnCheckAnnotations() {
    if (!MayAnnotate()) {
        return;
    }
    const auto model = annotations_; // Stays while the panel is open.
    const auto findings = mbd::Check(model->set, model->part);
    if (findings.empty()) {
        emit workspace_.StatusMessage(tr("The annotations are complete and agree with each other."));
        return;
    }
    using Level = mbd::Finding::Level;
    const auto count = [&](Level level) {
        return static_cast<int>(std::count_if(findings.begin(), findings.end(), [level](const auto& each) { return each.level == level; }));
    };
    ParameterDialog panel(tr("Check Annotations"), &workspace_);
    panel.SetSection(ParameterDialog::Section::Output);
    panel.AddNote(QStringLiteral("summary"))
        ->setText(tr("Errors: %1. Warnings: %2. Hints: %3.").arg(count(Level::Error)).arg(count(Level::Warning)).arg(count(Level::Hint)));
    auto* list = panel.AddList(QStringLiteral("findings"), tr("Click one to see where it is:"), false);
    list->setWordWrap(true);
    list->setFixedHeight(260);
    {
        const QSignalBlocker quiet(list);
        for (const auto& finding : findings) {
            const QString level = finding.level == Level::Error ? tr("Error") : finding.level == Level::Warning ? tr("Warning") : tr("Hint");
            list->addItem(tr("%1: %2").arg(level, QString::fromStdString(finding.text)));
        }
    }
    connect(list, &QListWidget::currentRowChanged, &panel, [&](int row) {
        if (row < 0 || row >= static_cast<int>(findings.size())) {
            return;
        }
        const auto& finding = findings[static_cast<std::size_t>(row)];
        if (finding.annotation != 0) {
            SelectAnnotation(finding.annotation);
        } else if (workspace_.viewport_) {
            std::vector<SelectionInfo> items;
            for (const auto& face : finding.faces) {
                items.push_back(ItemOf(face));
            }
            workspace_.viewport_->SetSelectedItems(items);
        }
    });
    static_cast<void>(panel.Run());
}

void AnnotationCommands::OnSuggestTolerances() {
    if (!MayAnnotate() || !workspace_.RequireBodies()) {
        return;
    }
    const auto model = annotations_; // Stays while the panel is open.
    auto set = model->set;
    if (set.items.empty()) {
        set.textHeight = mbd::SuggestTextHeight(model->part.Box());
    }
    set.shown = true;
    ParameterDialog panel(tr("Suggest Tolerances"), &workspace_);
    auto* body = workspace_.AddCheckedBody(panel);
    auto* accuracy = panel.AddChoice(QStringLiteral("accuracy"), tr("How exact:"), {tr("Fine"), tr("Medium"), tr("Coarse")});
    accuracy->setCurrentIndex(1);
    auto* datums = panel.AddCheck(QStringLiteral("datums"), tr("Datums to measure from"), true);
    auto* holes = panel.AddCheck(QStringLiteral("holes"), tr("Where the holes are"), true);
    auto* faces = panel.AddCheck(QStringLiteral("faces"), tr("Form and direction of the main faces"), true);
    auto* list = panel.AddList(QStringLiteral("suggestions"), tr("Suggestions:"), false);
    list->setWordWrap(true);
    list->setFixedHeight(260);
    const auto sight = workspace_.viewport_ ? SightOf(workspace_.viewport_->CaptureCameraState()) : mbd::Sight{};
    std::vector<mbd::Advice> advice;
    // The set with what is checked in the list
    const auto chosen = [&]() {
        auto out = set;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked) {
                auto item = advice[static_cast<std::size_t>(i)].item;
                item.id = out.nextId++;
                out.items.push_back(std::move(item));
            }
        }
        return out;
    };
    const auto show = [&]() {
        if (workspace_.viewport_) {
            ShowOnModel(mbd::Shown(chosen(), model->part), 0);
        }
    };
    const auto suggest = [&]() {
        mbd::AdviceOptions options;
        options.accuracy = static_cast<mbd::AdviceOptions::Accuracy>(std::max(0, accuracy->currentIndex()));
        options.datums = datums->isChecked();
        options.holes = holes->isChecked();
        options.faces = faces->isChecked();
        options.sight = sight;
        advice = body->items.empty() ? std::vector<mbd::Advice>{} : mbd::SuggestTolerances(set, model->part, body->BodyId(), options);
        {
            const QSignalBlocker quiet(list);
            list->clear();
            for (const auto& each : advice) {
                const auto& sign = std::get<drawing::Sign>(each.item.content);
                const auto* tolerance = std::get_if<drawing::GeometricTolerance>(&sign);
                const QString kind = tolerance ? CharacteristicTitle(tolerance->characteristic, set.standard) : SignTitle(sign);
                auto* row = new QListWidgetItem(tr("%1 %2. %3").arg(kind, QString::fromStdString(mbd::Describe(each.item, model->part, set.standard)).simplified(), QString::fromStdString(each.reason)), list);
                row->setCheckState(Qt::Checked);
            }
        }
        panel.SetMessage(advice.empty() && !body->items.empty() ? tr("Nothing to add here.") : QString());
        show();
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, suggest);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    // A check mark changes what is added, and not the suggestions. They would all be checked again.
    disconnect(list, &QListWidget::itemChanged, &panel, &ParameterDialog::ValueChanged);
    connect(list, &QListWidget::itemChanged, &panel, show);
    suggest();
    const bool accepted = panel.Run();
    workspace_.ResetPicking();
    if (const auto result = chosen(); accepted && result.items.size() > set.items.size()) {
        const auto count = static_cast<int>(result.items.size() - set.items.size());
        StoreAnnotations(result, count == 1 ? tr("Added one annotation.") : tr("Added %1 annotations.").arg(count));
    }
    RefreshAnnotations();
}

} // namespace spark3d::ui::desktop
