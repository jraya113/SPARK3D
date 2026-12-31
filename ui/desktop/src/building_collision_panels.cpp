// The Building tab: the list of collisions, and the rules that say what must not meet
#include "building_coordination.hpp"

#include "building_fields.hpp"
#include "building_forms.hpp"
#include "building_table.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/bim/building_edit.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

using bim::IfcDiscipline;
using bim::IfcElementType;

namespace {

constexpr IfcDiscipline kTrades[] = {IfcDiscipline::Architecture, IfcDiscipline::Structure, IfcDiscipline::MEP, IfcDiscipline::Site};
constexpr IfcElementType kKinds[] = {IfcElementType::Wall, IfcElementType::Slab, IfcElementType::Roof, IfcElementType::Column, IfcElementType::Beam,
                                     IfcElementType::Footing, IfcElementType::Stair, IfcElementType::Railing, IfcElementType::Door, IfcElementType::Window,
                                     IfcElementType::Ramp, IfcElementType::Ceiling, IfcElementType::CurtainWall, IfcElementType::Duct, IfcElementType::Pipe};
constexpr double kSpare = 0.05; // Meters between a duct that was lowered and the other part

QString TextFrom(const std::string& text) {
    return QString::fromStdString(text);
}

/// One side of a rule: every part, a trade, or a kind of part
class SideChoice {
public:
    SideChoice(ParameterDialog& panel, const QString& name, const QString& label) {
        QStringList names{BuildingCoordination::tr("Every part")};
        choices_.emplace_back();
        for (const auto trade : kTrades) {
            names << BuildingForms::TradeName(trade);
            choices_.push_back({trade, {}});
        }
        for (const auto kind : kKinds) {
            names << BuildingForms::Tr(bim::KindName(kind));
            choices_.push_back({{}, kind});
        }
        box_ = panel.AddChoice(name, label, names);
    }
    void Show(const bim::PartChoice& side) {
        auto known = std::find(choices_.begin(), choices_.end(), side);
        if (known == choices_.end()) { // A trade and a kind at once, from a file
            choices_.push_back(side);
            box_->addItem(BuildingCoordination::tr("As before"));
            known = choices_.end() - 1;
        }
        box_->setCurrentIndex(static_cast<int>(known - choices_.begin()));
    }
    [[nodiscard]] bim::PartChoice Get() const { return choices_.at(static_cast<std::size_t>(std::max(0, box_->currentIndex()))); }
    [[nodiscard]] QComboBox* Box() const { return box_; }

private:
    std::vector<bim::PartChoice> choices_;
    QComboBox* box_ = nullptr;
};

QString DepthText(const bim::FoundCollision& found) {
    const QString size = QString::number(std::abs(found.depth) * kMm, 'f', 0);
    return found.depth < 0.0 ? BuildingCoordination::tr("%1 mm apart").arg(size) : BuildingCoordination::tr("%1 mm deep").arg(size);
}

} // namespace

bool BuildingCoordination::ListCollisions() {
    ParameterDialog panel(tr("Collisions"), ParameterDialog::HostOr(host_.window));
    auto* table = AddTable(panel, "collisions", {tr("Part"), tr("Meets"), tr("How far"), tr("Rule"), tr("State")});
    auto* all = panel.AddCheck(QStringLiteral("acceptedToo"), tr("Show accepted ones too"), false);
    auto* note = panel.AddText(QStringLiteral("acceptNote"), tr("Why it is all right:"), {});
    note->setPlaceholderText(tr("Such as: sleeve is planned"));
    auto* accept = panel.AddButton(QStringLiteral("acceptCollision"), tr("Accept"));
    auto* fix = panel.AddButton(QStringLiteral("goAround"), tr("Lead It Below"));
    fix->setToolTip(tr("Lowers the duct or the pipe until it is free"));
    auto* issue = panel.AddButton(QStringLiteral("collisionIssue"), tr("Make Issue"));
    auto* rules = panel.AddButton(QStringLiteral("collisionRules"), tr("Rules..."));
    bim::IfcDocument seen;
    std::vector<bim::FoundCollision> found;
    const auto chosen = [&]() -> const bim::FoundCollision* {
        const auto at = static_cast<std::size_t>(std::max(0, table->indexOfTopLevelItem(table->currentItem())));
        return at < found.size() ? &found[at] : nullptr;
    };
    const auto update = [&]() {
        const auto* each = chosen();
        accept->setText(each && each->isAccepted ? tr("Open Again") : tr("Accept"));
        for (auto* button : {accept, fix, issue}) {
            button->setEnabled(each != nullptr);
        }
    };
    const auto list = [&]() {
        const QSignalBlocker quiet(table);
        table->clear();
        seen = Counted(*host_.building());
        AddLinks(seen);
        found = bim::FindCollisions(seen, Known());
        const auto accepted = std::count_if(found.begin(), found.end(), [](const auto& each) { return each.isAccepted; });
        if (!all->isChecked()) {
            std::erase_if(found, [](const auto& each) { return each.isAccepted; });
        }
        for (const auto& each : found) {
            auto* row = new QTreeWidgetItem(table, {TextFrom(each.issue.elementAName), TextFrom(each.issue.elementBName), DepthText(each), TextFrom(each.rule),
                                                    each.isAccepted ? tr("Accepted") : tr("Open")});
            row->setToolTip(4, TextFrom(each.note));
        }
        FitColumns(table);
        panel.SetMessage({});
        panel.SetHint((found.empty() ? tr("Nothing collides.") : QString()) +
                      (accepted > 0 && !all->isChecked() ? QLatin1Char(' ') + tr("%1 were accepted.").arg(accepted) : QString()));
        update();
    };
    connect(all, &QCheckBox::toggled, &panel, list);
    connect(&links_, &LinkedBuildings::Changed, &panel, list);
    connect(table, &QTreeWidget::currentItemChanged, &panel, [&](QTreeWidgetItem* row) {
        update();
        if (const auto* each = row ? chosen() : nullptr) {
            host_.select({each->issue.elementAGlobalId, each->issue.elementBGlobalId});
        }
    });
    connect(accept, &QPushButton::clicked, &panel, [&]() {
        auto known = Known();
        const auto each = *chosen();
        if (each.isAccepted) {
            bim::Reopen(known, each);
        } else {
            bim::Accept(known, each, TextOf(note));
        }
        if (Keep(known, each.isAccepted ? tr("The collision is open again.") : tr("Accepted the collision. It comes back when it gets worse."))) {
            note->clear();
            host_.redraw();
            list();
        }
    });
    connect(fix, &QPushButton::clicked, &panel, [&]() {
        const auto each = *chosen();
        const auto first = seen.FindElement(each.issue.elementAGlobalId);
        const auto second = seen.FindElement(each.issue.elementBGlobalId);
        auto building = *host_.building();
        if (!first || !second || !bim::LeadBelow(building, *first, *second, std::max(kSpare, each.clearance))) {
            panel.SetMessage(tr("This one has to be solved by hand: no duct or pipe fits below the other part."));
        } else if (host_.store(std::move(building), tr("Led the part below."))) {
            list();
        }
    });
    connect(issue, &QPushButton::clicked, &panel, [&]() {
        const auto& each = *chosen();
        const QString title = (each.depth < 0.0 ? tr("%1 is too close to %2") : tr("%1 runs through %2")).arg(TextFrom(each.issue.elementAName), TextFrom(each.issue.elementBName));
        if (host_.addIssue(title, DepthText(each), {each.issue.elementAGlobalId, each.issue.elementBGlobalId})) {
            panel.SetHint(tr("Made an issue. Issues shows them all."));
        }
    });
    bool wantsRules = false;
    connect(rules, &QPushButton::clicked, &panel, [&]() {
        wantsRules = true;
        panel.accept();
    });
    list();
    panel.OnlyClose();
    static_cast<void>(panel.Run());
    return wantsRules;
}

void BuildingCoordination::EditRules() {
    ParameterDialog panel(tr("Rules for Collisions"), ParameterDialog::HostOr(host_.window));
    panel.SetEvaluator(host_.evaluator());
    auto* table = AddTable(panel, "rules", {tr("Rule"), tr("Least distance")});
    auto* add = panel.AddButton(QStringLiteral("addRule"), tr("Add Rule"));
    auto* remove = panel.AddButton(QStringLiteral("deleteRule"), tr("Delete"));
    auto* name = panel.AddText(QStringLiteral("ruleName"), tr("Name:"), {});
    SideChoice first(panel, QStringLiteral("ruleFirst"), tr("Between:"));
    SideChoice second(panel, QStringLiteral("ruleSecond"), tr("And:"));
    auto* clearance = panel.AddLength(QStringLiteral("ruleClearance"), tr("Least distance:"), 0.0, 0.0, 10000.0);
    auto* same = panel.AddCheck(QStringLiteral("ruleSameTrade"), tr("Also between parts of one trade"), false);
    auto known = Known();
    auto& rules = known.rules;
    std::size_t at = 0;
    bool isFilling = false; // The fields change because another rule is chosen.
    const auto label = [&](QTreeWidgetItem* row, const bim::CollisionRule& rule) {
        row->setText(0, TextFrom(rule.name));
        row->setText(1, rule.clearance > 0.0 ? tr("%1 mm").arg(rule.clearance * kMm, 0, 'f', 0) : tr("Must not touch"));
        row->setCheckState(0, rule.isOn ? Qt::Checked : Qt::Unchecked);
    };
    const auto fill = [&]() {
        isFilling = true;
        const bim::CollisionRule rule = at < rules.size() ? rules[at] : bim::CollisionRule{};
        name->setText(TextFrom(rule.name));
        first.Show(rule.first);
        second.Show(rule.second);
        clearance->setValue(rule.clearance * kMm);
        same->setChecked(rule.sameTradeToo);
        for (QWidget* field : {static_cast<QWidget*>(name), static_cast<QWidget*>(first.Box()), static_cast<QWidget*>(second.Box()), static_cast<QWidget*>(clearance),
                               static_cast<QWidget*>(same), static_cast<QWidget*>(remove)}) {
            field->setEnabled(at < rules.size());
        }
        isFilling = false;
    };
    const auto list = [&]() {
        const QSignalBlocker quiet(table);
        table->clear();
        for (const auto& rule : rules) {
            label(new QTreeWidgetItem(table), rule);
        }
        table->setCurrentItem(table->topLevelItem(static_cast<int>(at)));
        FitColumns(table);
        table->setColumnWidth(0, std::max(table->columnWidth(0), 220));
        fill();
    };
    const auto read = [&]() {
        if (isFilling || at >= rules.size()) {
            return;
        }
        rules[at] = {TextOf(name), first.Get(), second.Get(), Meters(clearance), same->isChecked(), rules[at].isOn};
        const QSignalBlocker quiet(table);
        label(table->topLevelItem(static_cast<int>(at)), rules[at]);
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, read);
    connect(name, &QLineEdit::textChanged, &panel, read);
    connect(same, &QCheckBox::toggled, &panel, read);
    connect(table, &QTreeWidget::currentItemChanged, &panel, [&](QTreeWidgetItem* row) {
        at = row ? static_cast<std::size_t>(table->indexOfTopLevelItem(row)) : rules.size();
        fill();
    });
    connect(table, &QTreeWidget::itemChanged, &panel, [&](QTreeWidgetItem* row) {
        rules.at(static_cast<std::size_t>(table->indexOfTopLevelItem(row))).isOn = row->checkState(0) == Qt::Checked;
    });
    connect(add, &QPushButton::clicked, &panel, [&]() {
        rules.push_back({tr("New rule").toStdString()});
        at = rules.size() - 1;
        list();
        name->setFocus();
        name->selectAll();
    });
    connect(remove, &QPushButton::clicked, &panel, [&]() {
        rules.erase(rules.begin() + static_cast<std::ptrdiff_t>(at));
        at = std::min(at, rules.empty() ? 0 : rules.size() - 1);
        list();
    });
    list();
    panel.SetHint(tr("A distance of 0 finds only parts that run into each other. When several rules are about two parts, the largest distance counts."));
    if (panel.Run() && !(known == Known())) {
        Keep(known, tr("Changed the rules for collisions."));
        host_.redraw();
    }
}

void BuildingCoordination::ShowCollisions() {
    while (ListCollisions()) {
        EditRules();
    }
}

} // namespace spark3d::ui::desktop
