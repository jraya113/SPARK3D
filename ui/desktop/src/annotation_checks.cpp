#include "annotation_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/mbd/advice.hpp"

#include "advice_list.hpp"
#include "annotation_model.hpp"
#include "annotation_rule_store.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>

#include <algorithm>
#include <optional>
#include <utility>

// Checks tolerances and suggests them.
namespace spark3d::ui::desktop {

using viewport::SelectionInfo;

void AnnotationCommands::OnCheckAnnotations() {
    if (!MayAnnotate()) {
        return;
    }
    const auto model = annotations_; // Stays while the panel is open.
    auto findings = mbd::Check(model->set, model->part);
    if (const auto news = NewsOfRules(model->set); !news.isEmpty()) {
        findings.push_back({mbd::Finding::Level::Hint, 0, news.toStdString(), {}});
    }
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
    std::optional<AdviceList> list;
    const auto show = [&]() {
        if (workspace_.viewport_) {
            ShowOnModel(mbd::Shown(list->With(set), model->part), 0);
        }
    };
    list.emplace(panel, tr("Suggestions:"), 260, show);
    const auto sight = workspace_.viewport_ ? SightOf(workspace_.viewport_->CaptureCameraState()) : mbd::Sight{};
    const auto suggest = [&]() {
        mbd::AdviceOptions options;
        options.accuracy = static_cast<mbd::AdviceOptions::Accuracy>(std::max(0, accuracy->currentIndex()));
        options.datums = datums->isChecked();
        options.holes = holes->isChecked();
        options.faces = faces->isChecked();
        options.sight = sight;
        list->Fill(body->items.empty() ? std::vector<mbd::Advice>{} : mbd::SuggestTolerances(set, model->part, body->BodyId(), options), model->part, set.standard);
        panel.SetMessage(list->IsEmpty() && !body->items.empty() ? tr("Nothing to add here.") : QString());
        show();
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, suggest);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    suggest();
    const bool accepted = panel.Run();
    workspace_.ResetPicking();
    if (const auto result = list->With(set); accepted && result.items.size() > set.items.size()) {
        const auto count = static_cast<int>(result.items.size() - set.items.size());
        StoreAnnotations(result, count == 1 ? tr("Added one annotation.") : tr("Added %1 annotations.").arg(count));
    }
    RefreshAnnotations();
}

} // namespace spark3d::ui::desktop
