// The sheet metal rule of a part, and the rules that the user keeps for other parts.
#include "parameter_dialog.hpp"
#include "settings.hpp"
#include "spark3d/document/parameter_table.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/document/sheet_metal_style.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using document::SheetMetalStyle;

namespace {

constexpr auto kOwnRules = "sheetMetalRules";
constexpr auto kRuleOfNewParts = "sheetMetalRuleOfNewParts";

std::vector<SheetMetalStyle> Kept(const char* key) {
    return document::ReadSheetMetalStyles(Settings().value(QLatin1String(key)).toString().toStdString());
}

void Keep(const char* key, const std::vector<SheetMetalStyle>& styles) {
    auto settings = Settings();
    settings.setValue(QLatin1String(key), QString::fromStdString(document::WriteSheetMetalStyles(styles)));
}

} // namespace

/// The panel for the rule of sheet metal
class SheetMetalDefaults {
public:
    SheetMetalDefaults(DesktopWorkspace& workspace, const std::optional<document::SheetMetalStyle>& inPart,
                       const std::vector<document::SheetMetalStyle>& common, std::vector<document::SheetMetalStyle>& own)
        : workspace_(workspace), inPart_(inPart), common_(common), own_(own) {}

    void Run();

private:
    void BuildPanel();
    void Offer(const QString& text);
    void Fill(const std::string& chosen);
    void Show(const SheetMetalStyle& style);
    document::SheetMetalStyle ReadStyle();
    void BuildButtons();
    std::size_t IndexOfOwn();
    void Refresh();
    void OnSave();
    void Finish();

    DesktopWorkspace& workspace_;
    const std::optional<document::SheetMetalStyle>& inPart_;
    const std::vector<document::SheetMetalStyle>& common_;
    std::vector<document::SheetMetalStyle>& own_;
    ParameterDialog panel_{DesktopWorkspace::tr("Sheet Metal Defaults"), &workspace_};
    std::array<ValueBox*, document::kSheetMetalParameters.size()> boxes_{};
    QComboBox* rule_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* material_ = nullptr;
    QComboBox* relief_ = nullptr;
    QComboBox* corner_ = nullptr;
    std::vector<SheetMetalStyle> listed_; // The rules in the list
    QPushButton* save_ = nullptr;
    QPushButton* remove_ = nullptr;
    std::vector<document::FeatureNode> others_;
    QCheckBox* all_ = nullptr;
    bool wasAlways_ = false;
    QCheckBox* always_ = nullptr;
};

void SheetMetalDefaults::Run() {
    panel_.SetEvaluator({[this](const QString& typed) {
        // The parameters may not be in the document yet, and here they have the values of the panel.
                             std::string formula = typed.toStdString();
                             for (std::size_t i = 0; i < boxes_.size(); ++i) {
                                 if (boxes_[i]) {
                                     formula = document::RenameInFormula(formula, document::kSheetMetalParameters[i],
                                                                         "(" + QString::number(boxes_[i]->value(), 'g', 12).toStdString() + ")");
                                 }
                             }
                             return workspace_.FormulaEvaluator()(QString::fromStdString(formula));
                         },
                         [this, others = workspace_.FormulaEvaluator()](std::string_view name) {
                             return name == document::kSheetKFactor ? document::ValueKind::Number : others.KindOf()(name);
                         }});

    BuildPanel();

    Offer(workspace_.activeMaterialName_);
    Fill(inPart_ ? inPart_->name : common_.front().name);
    Show(listed_.at(static_cast<std::size_t>(rule_->currentIndex())));

    BuildButtons();

    QObject::connect(rule_, &QComboBox::activated, &panel_, [&](int index) {
        Show(listed_.at(static_cast<std::size_t>(index)));
        Refresh();
    });
    QObject::connect(save_, &QPushButton::clicked, &panel_, [this] { OnSave(); });
    QObject::connect(remove_, &QPushButton::clicked, &panel_, [&]() {
        if (const auto at = IndexOfOwn(); at < own_.size()) {
            own_.erase(own_.begin() + static_cast<std::ptrdiff_t>(at));
            Keep(kOwnRules, own_);
            Fill(name_->text().trimmed().toStdString());
            Refresh();
        }
    });
    bool isBusy = false;
    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [&]() {
        if (isBusy) {
            return;
        }
        isBusy = true;
        for (auto* box : boxes_) {
            // The values that follow another one
            if (const auto formula = box->hasFocus() ? QString() : box->Formula(); !formula.isEmpty()) {
                box->SetFormula(formula);
            }
        }
        Refresh();
        isBusy = false;
    });
    Finish();
}

void SheetMetalDefaults::BuildPanel() {
    rule_ = panel_.AddChoice(QStringLiteral("rule"), DesktopWorkspace::tr("Rule:"), {});
    name_ = panel_.AddText(QStringLiteral("name"), DesktopWorkspace::tr("Name:"), {});
    material_ = panel_.AddChoice(QStringLiteral("material"), DesktopWorkspace::tr("Material:"), {DesktopWorkspace::tr("Any")});
    material_->setToolTip(DesktopWorkspace::tr("The part gets this material together with the rule"));
    constexpr double kReach = 1.0e5;
    boxes_[0] = panel_.AddLength(QStringLiteral("thickness"), DesktopWorkspace::tr("Thickness:"), 2.0, 0.001, kReach);
    boxes_[1] = panel_.AddLength(QStringLiteral("bendRadius"), DesktopWorkspace::tr("Bend radius:"), 2.0, 0.0, kReach);
    boxes_[2] = panel_.AddRatio(QStringLiteral("kFactor"), DesktopWorkspace::tr("K-factor:"), 0.44, 0.0, 1.0);
    relief_ = panel_.AddChoice(QStringLiteral("relief"), DesktopWorkspace::tr("Relief:"),
                               {DesktopWorkspace::tr("None"), DesktopWorkspace::tr("Straight"), DesktopWorkspace::tr("Round")});
    boxes_[3] = panel_.AddLength(QStringLiteral("reliefWidth"), DesktopWorkspace::tr("Relief width:"), 2.0, 0.001, kReach);
    boxes_[4] = panel_.AddLength(QStringLiteral("reliefDepth"), DesktopWorkspace::tr("Relief depth:"), 3.0, 0.001, kReach);
    corner_ = panel_.AddChoice(QStringLiteral("cornerRelief"), DesktopWorkspace::tr("Corner relief:"),
                               {DesktopWorkspace::tr("None"), DesktopWorkspace::tr("Round"), DesktopWorkspace::tr("Square")});
    boxes_[5] = panel_.AddLength(QStringLiteral("cornerSize"), DesktopWorkspace::tr("Corner size:"), 8.0, 0.001, kReach);
    boxes_[6] = panel_.AddLength(QStringLiteral("gap"), DesktopWorkspace::tr("Gap:"), 0.5, 0.001, kReach);
    boxes_[6]->setToolTip(DesktopWorkspace::tr("Between walls at a corner, and at rips and seams"));
}

void SheetMetalDefaults::Offer(const QString& text) {
    if (!text.isEmpty() && material_->findText(text) < 0) {
        material_->addItem(text);
    }
}

void SheetMetalDefaults::Fill(const std::string& chosen) {
    const QSignalBlocker quiet(rule_);
    rule_->clear();
    listed_.clear();
    bool isFound = false;
    const auto add = [&](const SheetMetalStyle& style, const QString& label) {
        listed_.push_back(style);
        rule_->addItem(label);
        Offer(QString::fromStdString(style.material));
        if (style.name == chosen && !std::exchange(isFound, true)) {
            rule_->setCurrentIndex(rule_->count() - 1);
        }
    };
    if (inPart_) {
        add(*inPart_, DesktopWorkspace::tr("%1 (in this part)").arg(QString::fromStdString(inPart_->name)));
    }
    for (const auto& style : own_) {
        add(style, DesktopWorkspace::tr("%1 (own)").arg(QString::fromStdString(style.name)));
    }
    for (const auto& style : common_) {
        add(style, QString::fromStdString(style.name));
    }
}

void SheetMetalDefaults::Show(const SheetMetalStyle& style) {
    name_->setText(QString::fromStdString(style.name));
    material_->setCurrentIndex(style.material.empty() ? 0 : material_->findText(QString::fromStdString(style.material)));
    relief_->setCurrentIndex(style.relief);
    corner_->setCurrentIndex(style.cornerRelief);
    for (std::size_t i = 0; i < boxes_.size(); ++i) {
        const auto formula = QString::fromStdString(style.values.at(document::kSheetMetalParameters[i]));
        bool isNumber = false;
        if (const double number = formula.toDouble(&isNumber); isNumber) {
            boxes_[i]->setValue(number);
        } else {
            boxes_[i]->SetFormula(formula);
        }
    }
}

document::SheetMetalStyle SheetMetalDefaults::ReadStyle() {
    SheetMetalStyle style;
    style.name = name_->text().trimmed().toStdString();
    style.material = material_->currentIndex() > 0 ? material_->currentText().toStdString() : std::string();
    style.relief = relief_->currentIndex();
    style.cornerRelief = corner_->currentIndex();
    for (std::size_t i = 0; i < boxes_.size(); ++i) {
        const auto formula = boxes_[i]->Formula();
        style.values[document::kSheetMetalParameters[i]] =
            (formula.isEmpty() ? QString::number(boxes_[i]->value(), 'g', 12) : formula).toStdString();
    }
    return style;
}

void SheetMetalDefaults::BuildButtons() {
    save_ = panel_.AddButton(QStringLiteral("saveRule"), DesktopWorkspace::tr("Keep as Own Rule"));
    save_->setToolTip(DesktopWorkspace::tr("Offers this rule in every part"));
    remove_ = panel_.AddButton(QStringLiteral("removeRule"), DesktopWorkspace::tr("Remove Own Rule"));
    others_ = document::SheetsWithoutStyle(workspace_.session_);
    all_ = panel_.AddCheck(QStringLiteral("allSheets"), DesktopWorkspace::tr("Also change the sheets that have own values"), true);
    panel_.SetShown(all_, !others_.empty());
    const auto forNew = Kept(kRuleOfNewParts);
    wasAlways_ = inPart_ && !forNew.empty() && forNew.front().name == inPart_->name;
    always_ = panel_.AddCheck(QStringLiteral("newParts"), DesktopWorkspace::tr("Also for new parts"), wasAlways_);
}

std::size_t SheetMetalDefaults::IndexOfOwn() {
    const auto it = std::find_if(own_.begin(), own_.end(), [&](const auto& s) { return QString::fromStdString(s.name) == name_->text().trimmed(); });
    return static_cast<std::size_t>(it - own_.begin());
}

void SheetMetalDefaults::Refresh() {
    save_->setEnabled(!name_->text().trimmed().isEmpty());
    panel_.SetShown(remove_, IndexOfOwn() < own_.size());
    panel_.SetShown(boxes_[3], relief_->currentIndex() > 0);
    panel_.SetShown(boxes_[4], relief_->currentIndex() > 0);
    panel_.SetShown(boxes_[5], corner_->currentIndex() > 0);
}

void SheetMetalDefaults::OnSave() {
    const auto style = ReadStyle();
    if (const auto at = IndexOfOwn(); at < own_.size()) {
        own_[at] = style;
    } else {
        own_.push_back(style);
    }
    Keep(kOwnRules, own_);
    Fill(style.name);
    rule_->setCurrentIndex(static_cast<int>((inPart_ ? 1 : 0) + IndexOfOwn()));
    Refresh();
}

void SheetMetalDefaults::Finish() {
    Refresh();
    if (!panel_.Run()) {
        return;
    }
    const auto style = ReadStyle();
    if (always_->isChecked()) {
        Keep(kRuleOfNewParts, {style});
    } else if (wasAlways_) {
        Keep(kRuleOfNewParts, {});
    }
    const auto done = DesktopWorkspace::tr("New sheets follow the rule %1 now.").arg(QString::fromStdString(style.name));
    if (!workspace_.Report(document::UseSheetMetalStyle(workspace_.session_, style, !others_.empty() && all_->isChecked()), done)) {
        return;
    }
    if (const auto wanted = QString::fromStdString(style.material); !wanted.isEmpty() && wanted != workspace_.activeMaterialName_) {
        workspace_.SetMaterial(workspace_.MaterialNamed(style.material));
        workspace_.KeepMaterialInConfiguration();
        emit workspace_.StatusMessage(done);
    }
}

void DesktopWorkspace::OnSheetMetalDefaults() {
    const auto inPart = document::SheetMetalStyleOf(session_);
    const auto common = document::CommonSheetMetalStyles();
    auto own = Kept(kOwnRules);
    SheetMetalDefaults(*this, inPart, common, own).Run();
}

void DesktopWorkspace::UseRuleOfNewParts() {
    const auto features = session_.ListFeatures();
    const bool hasSheet = std::any_of(features.begin(), features.end(), [&](const auto& f) {
        return document::SheetMakerOf(features, f.outputBodyId) != nullptr;
    });
    if (hasSheet || document::SheetMetalStyleOf(session_)) {
        return;
    }
    if (const auto kept = Kept(kRuleOfNewParts); !kept.empty()) {
        Report(document::UseSheetMetalStyle(session_, kept.front(), false),
               tr("This part uses the sheet metal rule %1.").arg(QString::fromStdString(kept.front().name)));
    }
}

} // namespace spark3d::ui::desktop
