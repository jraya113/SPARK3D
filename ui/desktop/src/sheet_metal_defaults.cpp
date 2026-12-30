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

void DesktopWorkspace::OnSheetMetalDefaults() {
    const auto inPart = document::SheetMetalStyleOf(session_);
    const auto common = document::CommonSheetMetalStyles();
    auto own = Kept(kOwnRules);

    ParameterDialog panel(tr("Sheet Metal Defaults"), this);
    std::array<ValueBox*, document::kSheetMetalParameters.size()> boxes{};
    panel.SetEvaluator({[this, &boxes](const QString& typed) {
        // The parameters may not be in the document yet, and here they have the values of the panel.
        std::string formula = typed.toStdString();
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i]) {
                formula = document::RenameInFormula(formula, document::kSheetMetalParameters[i],
                                                    "(" + QString::number(boxes[i]->value(), 'g', 12).toStdString() + ")");
            }
        }
        return FormulaEvaluator()(QString::fromStdString(formula));
    }, [others = FormulaEvaluator()](std::string_view name) {
        return name == document::kSheetKFactor ? document::ValueKind::Number : others.KindOf()(name);
    }});

    auto* rule = panel.AddChoice(QStringLiteral("rule"), tr("Rule:"), {});
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name:"), {});
    auto* material = panel.AddChoice(QStringLiteral("material"), tr("Material:"), {tr("Any")});
    material->setToolTip(tr("The part gets this material together with the rule"));
    constexpr double kReach = 1.0e5;
    boxes[0] = panel.AddLength(QStringLiteral("thickness"), tr("Thickness:"), 2.0, 0.001, kReach);
    boxes[1] = panel.AddLength(QStringLiteral("bendRadius"), tr("Bend radius:"), 2.0, 0.0, kReach);
    boxes[2] = panel.AddRatio(QStringLiteral("kFactor"), tr("K-factor:"), 0.44, 0.0, 1.0);
    auto* relief = panel.AddChoice(QStringLiteral("relief"), tr("Relief:"), {tr("None"), tr("Straight"), tr("Round")});
    boxes[3] = panel.AddLength(QStringLiteral("reliefWidth"), tr("Relief width:"), 2.0, 0.001, kReach);
    boxes[4] = panel.AddLength(QStringLiteral("reliefDepth"), tr("Relief depth:"), 3.0, 0.001, kReach);
    auto* corner = panel.AddChoice(QStringLiteral("cornerRelief"), tr("Corner relief:"), {tr("None"), tr("Round"), tr("Square")});
    boxes[5] = panel.AddLength(QStringLiteral("cornerSize"), tr("Corner size:"), 8.0, 0.001, kReach);
    boxes[6] = panel.AddLength(QStringLiteral("gap"), tr("Gap:"), 0.5, 0.001, kReach);
    boxes[6]->setToolTip(tr("Between walls at a corner, and at rips and seams"));

    const auto offer = [material](const QString& text) {
        if (!text.isEmpty() && material->findText(text) < 0) {
            material->addItem(text);
        }
    };
    offer(activeMaterialName_);
    std::vector<SheetMetalStyle> listed; // The rules in the list
    const auto fill = [&](const std::string& chosen) {
        const QSignalBlocker quiet(rule);
        rule->clear();
        listed.clear();
        bool isFound = false;
        const auto add = [&](const SheetMetalStyle& style, const QString& label) {
            listed.push_back(style);
            rule->addItem(label);
            offer(QString::fromStdString(style.material));
            if (style.name == chosen && !std::exchange(isFound, true)) {
                rule->setCurrentIndex(rule->count() - 1);
            }
        };
        if (inPart) {
            add(*inPart, tr("%1 (in this part)").arg(QString::fromStdString(inPart->name)));
        }
        for (const auto& style : own) {
            add(style, tr("%1 (own)").arg(QString::fromStdString(style.name)));
        }
        for (const auto& style : common) {
            add(style, QString::fromStdString(style.name));
        }
    };
    const auto show = [&](const SheetMetalStyle& style) {
        name->setText(QString::fromStdString(style.name));
        material->setCurrentIndex(style.material.empty() ? 0 : material->findText(QString::fromStdString(style.material)));
        relief->setCurrentIndex(style.relief);
        corner->setCurrentIndex(style.cornerRelief);
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            const auto formula = QString::fromStdString(style.values.at(document::kSheetMetalParameters[i]));
            bool isNumber = false;
            if (const double number = formula.toDouble(&isNumber); isNumber) {
                boxes[i]->setValue(number);
            } else {
                boxes[i]->SetFormula(formula);
            }
        }
    };
    const auto read = [&]() {
        SheetMetalStyle style;
        style.name = name->text().trimmed().toStdString();
        style.material = material->currentIndex() > 0 ? material->currentText().toStdString() : std::string();
        style.relief = relief->currentIndex();
        style.cornerRelief = corner->currentIndex();
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            const auto formula = boxes[i]->Formula();
            style.values[document::kSheetMetalParameters[i]] =
                (formula.isEmpty() ? QString::number(boxes[i]->value(), 'g', 12) : formula).toStdString();
        }
        return style;
    };
    fill(inPart ? inPart->name : common.front().name);
    show(listed.at(static_cast<std::size_t>(rule->currentIndex())));

    auto* save = panel.AddButton(QStringLiteral("saveRule"), tr("Keep as Own Rule"));
    save->setToolTip(tr("Offers this rule in every part"));
    auto* remove = panel.AddButton(QStringLiteral("removeRule"), tr("Remove Own Rule"));
    const auto others = document::SheetsWithoutStyle(session_);
    auto* all = panel.AddCheck(QStringLiteral("allSheets"), tr("Also change the sheets that have own values"), true);
    panel.SetShown(all, !others.empty());
    const auto forNew = Kept(kRuleOfNewParts);
    const bool wasAlways = inPart && !forNew.empty() && forNew.front().name == inPart->name;
    auto* always = panel.AddCheck(QStringLiteral("newParts"), tr("Also for new parts"), wasAlways);

    const auto indexOfOwn = [&]() {
        const auto it = std::find_if(own.begin(), own.end(), [&](const auto& s) { return QString::fromStdString(s.name) == name->text().trimmed(); });
        return static_cast<std::size_t>(it - own.begin());
    };
    const auto refresh = [&]() {
        save->setEnabled(!name->text().trimmed().isEmpty());
        panel.SetShown(remove, indexOfOwn() < own.size());
        panel.SetShown(boxes[3], relief->currentIndex() > 0);
        panel.SetShown(boxes[4], relief->currentIndex() > 0);
        panel.SetShown(boxes[5], corner->currentIndex() > 0);
    };
    connect(rule, &QComboBox::activated, &panel, [&](int index) {
        show(listed.at(static_cast<std::size_t>(index)));
        refresh();
    });
    connect(save, &QPushButton::clicked, &panel, [&]() {
        const auto style = read();
        if (const auto at = indexOfOwn(); at < own.size()) {
            own[at] = style;
        } else {
            own.push_back(style);
        }
        Keep(kOwnRules, own);
        fill(style.name);
        rule->setCurrentIndex(static_cast<int>((inPart ? 1 : 0) + indexOfOwn()));
        refresh();
    });
    connect(remove, &QPushButton::clicked, &panel, [&]() {
        if (const auto at = indexOfOwn(); at < own.size()) {
            own.erase(own.begin() + static_cast<std::ptrdiff_t>(at));
            Keep(kOwnRules, own);
            fill(name->text().trimmed().toStdString());
            refresh();
        }
    });
    bool isBusy = false;
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        if (isBusy) {
            return;
        }
        isBusy = true;
        for (auto* box : boxes) {
            // The values that follow another one
            if (const auto formula = box->hasFocus() ? QString() : box->Formula(); !formula.isEmpty()) {
                box->SetFormula(formula);
            }
        }
        refresh();
        isBusy = false;
    });
    refresh();
    if (!panel.Run()) {
        return;
    }
    const auto style = read();
    if (always->isChecked()) {
        Keep(kRuleOfNewParts, {style});
    } else if (wasAlways) {
        Keep(kRuleOfNewParts, {});
    }
    const auto done = tr("New sheets follow the rule %1 now.").arg(QString::fromStdString(style.name));
    if (!Report(document::UseSheetMetalStyle(session_, style, !others.empty() && all->isChecked()), done)) {
        return;
    }
    if (const auto wanted = QString::fromStdString(style.material); !wanted.isEmpty() && wanted != activeMaterialName_) {
        SetMaterial(MaterialNamed(style.material));
        KeepMaterialInConfiguration();
        emit StatusMessage(done);
    }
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
