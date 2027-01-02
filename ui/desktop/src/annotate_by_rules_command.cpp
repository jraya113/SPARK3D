#include "advice_list.hpp"
#include "annotation_commands.hpp"
#include "annotation_model.hpp"
#include "annotation_rule_store.hpp"
#include "annotation_rules_dialog.hpp"
#include "company_rules.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/mbd/annotation_rules.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <optional>
#include <utility>

// Writes annotations by the rules of the company.
namespace spark3d::ui::desktop {

/// The panel of Annotate by Rules
class RulesPanel {
public:
    explicit RulesPanel(AnnotationCommands& commands)
        : commands_(commands), workspace_(commands.workspace_), model_(commands.annotations_), set_(model_->set) {
        if (set_.items.empty()) {
            set_.textHeight = mbd::SuggestTextHeight(model_->part.Box());
        }
        set_.shown = true;
    }

    void Run() {
        BuildInputs();
        FillNames(UsualName());
        Look();
        const bool isAccepted = panel_.Run();
        workspace_.ResetPicking();
        if (isAccepted) {
            Store();
        }
        commands_.RefreshAnnotations();
    }

private:
    static QString tr(const char* text) { return AnnotationCommands::tr(text); }

    void BuildInputs() {
        body_ = workspace_.AddCheckedBody(panel_);
        names_ = panel_.AddChoice(QStringLiteral("rules"), tr("Rules:"), {});
        auto* edit = panel_.AddButton(QStringLiteral("editRules"), tr("Edit Rules..."));
        edit->setToolTip(tr("Shows the table of rules, and makes rules of your own"));
        settings_ = panel_.AddCheck(QStringLiteral("rulesSettings"), tr("Also set standard, general tolerance and notes"), true);
        list_.emplace(panel_, tr("They ask for:"), 280, [this]() { Show(); });
        if (workspace_.viewport_) {
            sight_ = SightOf(workspace_.viewport_->CaptureCameraState());
        }
        QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Look(); });
        QObject::connect(&panel_, &ParameterDialog::FieldActivated, &panel_, [this]() { workspace_.ShowPickField(*panel_.ActiveField()); });
        QObject::connect(edit, &QPushButton::clicked, &panel_, [this]() { Edit(); });
    }

    /// Those that the document has, or the last ones, or those of the document's standard
    [[nodiscard]] QString UsualName() const {
        if (!set_.rules.empty()) {
            return QString::fromStdString(set_.rules);
        }
        if (const auto last = LastRules(); set_.items.empty() && !last.isEmpty()) {
            return last;
        }
        const auto& all = mbd::BuiltInRules();
        const auto it = std::find_if(all.begin(), all.end(), [this](const auto& each) { return each.standard == set_.standard; });
        return QString::fromStdString((it == all.end() ? all.front() : *it).name);
    }

    void FillNames(const QString& chosen) {
        known_ = KnownRules();
        const QSignalBlocker quiet(names_);
        names_->clear();
        for (const auto& each : known_) {
            names_->addItem(QString::fromStdString(each.name));
        }
        names_->setCurrentIndex(std::max(0, names_->findText(chosen)));
        if (const auto news = NewsOfRules(set_); !news.isEmpty()) {
            panel_.SetHint(news);
        }
    }

    [[nodiscard]] const mbd::RuleSet& Rules() const { return known_[static_cast<std::size_t>(std::max(0, names_->currentIndex()))]; }

    void Edit() {
        AnnotationRulesDialog dialog(Rules().name, SharingWith(workspace_.pdmPage_), &panel_);
        if (dialog.exec() == QDialog::Accepted) {
            FillNames(QString::fromStdString(dialog.Name()));
            Look();
        }
    }

    /// The set without the new annotations
    [[nodiscard]] mbd::AnnotationSet Base() const {
        auto out = set_;
        if (settings_->isChecked()) {
            mbd::ApplySettings(out, Rules());
        }
        return out;
    }
    /// The rules that have written the annotations have changed, and ask for nothing else now.
    [[nodiscard]] bool IsConfirmed() const { return !body_->items.empty() && list_->IsEmpty() && mbd::IsOutOfDate(set_, Rules()); }
    /// The set with what is checked in the list
    [[nodiscard]] mbd::AnnotationSet Chosen() const {
        auto out = list_->With(Base());
        if (list_->Count() > 0 || IsConfirmed()) {
            mbd::NameRules(out, Rules());
        }
        return out;
    }

    void Look() {
        const auto base = Base();
        list_->Fill(body_->items.empty() ? std::vector<mbd::Advice>{} : mbd::UpdateByRules(base, model_->part, body_->BodyId(), Rules(), sight_), model_->part, base.standard);
        QString message;
        if (!body_->items.empty() && list_->IsEmpty()) {
            message = tr("This part has all that these rules ask for.");
        } else if (list_->HasOnlyByHand()) {
            message = tr("Only annotations that were written by hand differ from these rules. Check those that should follow them.");
        }
        panel_.SetMessage(message);
        Show();
    }

    void Show() {
        if (workspace_.viewport_) {
            commands_.ShowOnModel(mbd::Shown(Chosen(), model_->part), 0);
        }
    }

    void Store() {
        const auto result = Chosen();
        SetLastRules(Rules().name);
        const int count = list_->Count();
        if (count == 0 && ((!settings_->isChecked() && !IsConfirmed()) || mbd::Serialize(result) == mbd::Serialize(model_->set))) {
            return;
        }
        commands_.StoreAnnotations(result, count == 0   ? tr("Changed the settings of the annotations.")
                                           : count == 1 ? tr("Updated one annotation by the rules.")
                                                        : tr("Updated %1 annotations by the rules.").arg(count));
    }

    AnnotationCommands& commands_;
    DesktopWorkspace& workspace_;
    std::shared_ptr<AnnotationModel> model_; // Stays while the panel is open.
    mbd::AnnotationSet set_;
    std::vector<mbd::RuleSet> known_;
    mbd::Sight sight_;
    ParameterDialog panel_{tr("Annotate by Rules"), &workspace_};
    PickField* body_ = nullptr;
    QComboBox* names_ = nullptr;
    QCheckBox* settings_ = nullptr;
    std::optional<AdviceList> list_;
};

void AnnotationCommands::OnAnnotateByRules() {
    if (MayAnnotate() && workspace_.RequireBodies()) {
        RulesPanel(*this).Run();
    }
}

} // namespace spark3d::ui::desktop
