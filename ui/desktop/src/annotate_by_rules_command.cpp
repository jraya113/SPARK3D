#include "annotation_commands.hpp"
#include "annotation_model.hpp"
#include "annotation_rule_store.hpp"
#include "annotation_rules_dialog.hpp"
#include "parameter_dialog.hpp"
#include "sign_form.hpp"
#include "spark3d/mbd/annotation_rules.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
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
        list_ = panel_.AddList(QStringLiteral("suggestions"), tr("They ask for:"), false);
        list_->setWordWrap(true);
        list_->setFixedHeight(280);
        if (workspace_.viewport_) {
            sight_ = SightOf(workspace_.viewport_->CaptureCameraState());
        }
        QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Look(); });
        QObject::connect(&panel_, &ParameterDialog::FieldActivated, &panel_, [this]() { workspace_.ShowPickField(*panel_.ActiveField()); });
        // A check mark changes what is added, and not the suggestions. They would all be checked again.
        QObject::disconnect(list_, &QListWidget::itemChanged, &panel_, &ParameterDialog::ValueChanged);
        QObject::connect(list_, &QListWidget::itemChanged, &panel_, [this]() { Show(); });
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
        if (!set_.rules.empty() && names_->findText(QString::fromStdString(set_.rules)) < 0) {
            panel_.SetHint(tr("The rules of this document, %1, are not on this computer.").arg(QString::fromStdString(set_.rules)));
        }
    }

    [[nodiscard]] const mbd::RuleSet& Rules() const { return known_[static_cast<std::size_t>(std::max(0, names_->currentIndex()))]; }

    void Edit() {
        AnnotationRulesDialog dialog(Rules().name, &panel_);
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
    /// The set with what is checked in the list
    [[nodiscard]] mbd::AnnotationSet Chosen() const {
        auto out = Base();
        for (int i = 0; i < list_->count(); ++i) {
            if (list_->item(i)->checkState() == Qt::Checked) {
                auto item = advice_[static_cast<std::size_t>(i)].item;
                item.id = out.nextId++;
                out.items.push_back(std::move(item));
                out.rules = Rules().name;
            }
        }
        return out;
    }

    void Look() {
        const auto base = Base();
        advice_ = body_->items.empty() ? std::vector<mbd::Advice>{} : mbd::AnnotateByRules(base, model_->part, body_->BodyId(), Rules(), sight_);
        {
            const QSignalBlocker quiet(list_);
            list_->clear();
            for (const auto& each : advice_) {
                const auto* sign = std::get_if<drawing::Sign>(&each.item.content);
                const auto* tolerance = sign ? std::get_if<drawing::GeometricTolerance>(sign) : nullptr;
                const QString kind = tolerance ? CharacteristicTitle(tolerance->characteristic, base.standard) : sign ? SignTitle(*sign)
                                                                                                                      : tr("Size");
                const QString text = QString::fromStdString(mbd::Describe(each.item, model_->part, base.standard)).simplified();
                auto* row = new QListWidgetItem(tr("%1 %2. %3").arg(kind, text, QString::fromStdString(each.reason)), list_);
                row->setCheckState(Qt::Checked);
            }
        }
        panel_.SetMessage(advice_.empty() && !body_->items.empty() ? tr("This part has all that these rules ask for.") : QString());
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
        const bool isNew = result.items.size() > set_.items.size();
        if (!isNew && (!settings_->isChecked() || mbd::Serialize(result) == mbd::Serialize(model_->set))) {
            return;
        }
        const auto count = static_cast<int>(result.items.size() - set_.items.size());
        commands_.StoreAnnotations(result, count == 0   ? tr("Changed the settings of the annotations.")
                                           : count == 1 ? tr("Added one annotation.")
                                                        : tr("Added %1 annotations.").arg(count));
    }

    AnnotationCommands& commands_;
    DesktopWorkspace& workspace_;
    std::shared_ptr<AnnotationModel> model_; // Stays while the panel is open.
    mbd::AnnotationSet set_;
    std::vector<mbd::RuleSet> known_;
    std::vector<mbd::Advice> advice_;
    mbd::Sight sight_;
    ParameterDialog panel_{tr("Annotate by Rules"), &workspace_};
    PickField* body_ = nullptr;
    QComboBox* names_ = nullptr;
    QCheckBox* settings_ = nullptr;
    QListWidget* list_ = nullptr;
};

void AnnotationCommands::OnAnnotateByRules() {
    if (MayAnnotate() && workspace_.RequireBodies()) {
        RulesPanel(*this).Run();
    }
}

} // namespace spark3d::ui::desktop
