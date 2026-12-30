#include "simulation_browser.hpp"

#include "parameter_dialog.hpp"
#include "result_probes.hpp"
#include "simulation.hpp"
#include "study_badge.hpp"
#include "theme.hpp"

#include <QComboBox>
#include <QLocale>
#include <QMenu>
#include <QSignalBlocker>
#include <QTabBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

using simulation::StudyKind;

namespace {

constexpr int kRoleStudy = Qt::UserRole + 20; // The study of a row in the browser
constexpr int kRoleItem = Qt::UserRole + 21;  // The support, load or local size of the study
constexpr int kRoleKey = Qt::UserRole + 22;   // Of a study or a group that can be open or closed
constexpr int kItemContacts = -4;              // Rows that stand for no support or load
constexpr int kItemSurroundings = -5;
constexpr int kItemMesh = -6;
constexpr int kItemNothing = -7;                // A group
constexpr int kItemFirstPart = -100;           // The material of the second body. The ones after it count down
constexpr int kItemFirstQuantity = -1000000;   // What the colors can show, counting down

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

} // namespace

SimulationBrowser::SimulationBrowser(Simulation& simulation)
    : QObject(&simulation),
      simulation_(simulation) {}

void SimulationBrowser::AddTo(QTreeWidgetItem* root, const AddRow& add) {
    const auto& book = simulation_.editor_.Get();
    const auto row = [&](QTreeWidgetItem* parent, const QString& text, const QString& icon, int study, int item) {
        auto* added = add(parent, text, icon);
        added->setData(0, kRoleStudy, study);
        added->setData(0, kRoleItem, item);
        return added;
    };
    const auto warn = [](QTreeWidgetItem* item, const QString& reason) {
        item->setForeground(0, CurrentTheme().error);
        item->setToolTip(0, reason);
    };
    const auto mark = [&warn](QTreeWidgetItem* item, simulation::ItemStatus status) {
        item->setIcon(0, WithBadge(item->icon(0), BadgeOf(status)));
        if (status == simulation::ItemStatus::Suppressed) {
            MarkSuppressed(*item);
        } else if (status == simulation::ItemStatus::BrokenLink) {
            warn(item, tr("A face of this no longer exists. Double-click and pick the faces again."));
        }
    };
    const bool grouped = IsPageOpen();
    for (const auto& study : book.studies) {
        auto* top = row(root, Text(study.name), QStringLiteral("new-study"), study.id, 0);
        top->setToolTip(0, tr("%1 study of %2").arg(tr(simulation::TitleOf(study.kind)),
                                                    study.rocketId.empty() ? simulation_.NamesOf(study) : tr("the whole rocket")));
        if (study.id == book.active) {
            QFont font = top->font(0);
            font.setBold(true);
            top->setFont(0, font);
        }
        // On its own page, a study is divided into groups. In the model, its rows are in one list.
        std::map<Group, QTreeWidgetItem*> groups;
        const auto below = [&](Group group) {
            if (!grouped) {
                return top;
            }
            auto& own = groups[group];
            if (!own) {
                const auto [title, icon] = LookOf(group, study.kind);
                own = row(top, title, icon, study.id, group == Group::Mesh ? kItemMesh : kItemNothing);
                own->setData(0, kRoleKey, QStringLiteral("%1/%2").arg(study.id).arg(static_cast<int>(group)));
            }
            return own;
        };
        if (grouped) { // In the order in which a study is made, also those that are still empty
            top->setData(0, kRoleKey, QString::number(study.id));
            below(Group::Materials);
            if (study.kind != StudyKind::Cooling) {
                below(Group::Mesh);
            }
            if (simulation::Accepts(study.kind, simulation::SupportKind::Fixed)) {
                below(Group::Supports);
            }
            below(Group::Loads);
        }
        const auto around = simulation_.AroundOf(study);
        const auto readiness = simulation::ReadinessOf(study, around);
        top->setIcon(0, WithBadge(top->icon(0), BadgeOf(readiness.status)));
        top->setToolTip(0, top->toolTip(0) + QLatin1Char('\n') + TextOf(readiness));
        if (!simulation_.HasShape(study)) {
            warn(top, study.others.empty() ? tr("The body of this study no longer exists. Right-click and choose Edit Study.")
                                           : tr("A body of this study no longer exists. Right-click and choose Edit Study."));
        }
        if (study.kind == StudyKind::Flow) {
            row(below(Group::Materials), Text(study.fluid.name), QStringLiteral("flow-fluid"), study.id, -1);
        } else {
            const auto bodies = simulation::BodiesOf(study);
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                const auto& material = simulation::MaterialOf(study, i).name;
                const QString name = material.empty() ? tr("No material") : Text(material);
                row(below(Group::Materials), bodies.size() == 1 ? name : tr("%1: %2").arg(simulation_.workspace_.NameOfPart(bodies[i]), name), QStringLiteral("study-material"), study.id,
                    i == 0 ? -1 : kItemFirstPart + 1 - static_cast<int>(i));
            }
        }
        const auto solved = simulation_.results_.find(study.id);
        const bool isNew = solved != simulation_.results_.end() && !simulation_.IsOutOfDate(study.id);
        if (study.kind == StudyKind::Cooling) {
            row(below(Group::Materials), tr("Air at %1 °C").arg(Text(simulation::NumberText(study.air.celsius))), QStringLiteral("flow-fluid"), study.id, kItemSurroundings);
        }
        if (!study.others.empty() && study.kind != StudyKind::Cooling) {
            const auto pair = [this](const std::array<std::string, 2>& bodies) {
                return tr("%1 and %2").arg(simulation_.workspace_.NameOfPart(bodies[0]), simulation_.workspace_.NameOfPart(bodies[1]));
            };
            auto* usual = row(below(Group::Contacts), tr("Where parts touch: %1").arg(tr(simulation::TitleOf(study.contact))), QStringLiteral("study-contacts"), study.id, kItemContacts);
            std::vector<QTreeWidgetItem*> own;
            for (const auto& contact : study.contacts) {
                own.push_back(row(below(Group::Contacts), tr("%1: %2").arg(pair(contact.bodyIds), tr(simulation::TitleOf(contact.kind))), QStringLiteral("study-contacts"), study.id, contact.id));
                own.back()->setToolTip(0, Text(simulation::Describe(contact)));
            }
            if (isNew) {
                for (const auto& contact : solved->second.result.contacts) {
                    const double force = std::hypot(contact.force.x, contact.force.y, contact.force.z);
                    const auto same = std::ranges::find_if(study.contacts, [&contact](const simulation::Contact& c) {
                        return c.bodyIds == contact.bodyIds || (c.bodyIds[0] == contact.bodyIds[1] && c.bodyIds[1] == contact.bodyIds[0]);
                    });
                    const bool usually = same == study.contacts.end();
                    row(usually ? usual : own[static_cast<std::size_t>(same - study.contacts.begin())],
                        tr("%1: %2 N").arg(pair(contact.bodyIds), Text(simulation::NumberText(force))), QStringLiteral("load-force"), study.id,
                        usually ? kItemContacts : same->id)
                        ->setToolTip(0, tr("The force that passes from one part to the other"));
                }
            }
        }
        if (study.printing.on && simulation::UsesPrinting(study.kind)) {
            row(below(Group::Materials), study.printing.IsSolid() ? tr("3D printed, solid") : (study.printing.denser.IsEmpty() ? tr("3D printed, %1 % infill") : tr("3D printed, %1 % infill and more")).arg(Text(simulation::NumberText(100.0 * study.printing.infill))),
                QStringLiteral("study-printing"), study.id, -3)
                ->setToolTip(0, Text(simulation::Describe(study.printing)));
        }
        for (const auto& s : study.supports) {
            auto* item = row(below(Group::Supports), Text(s.name), simulation_.IconOf(s.kind), study.id, s.id);
            item->setToolTip(0, Text(simulation::Describe(s)));
            mark(item, simulation::StatusOf(s, around));
        }
        for (const auto& l : study.loads) {
            QString name = Text(l.name);
            if (isNew) {
                const auto& spots = solved->second.result.spots;
                if (const auto spot = std::ranges::find(spots, l.id, &simulation::SpotTemperature::loadId); spot != spots.end()) {
                    name = tr("%1: %2 °C").arg(name, QLocale().toString(spot->celsius, 'f', 1));
                }
            }
            auto* item = row(below(Group::Loads), name, simulation_.IconOf(l.kind), study.id, l.id);
            item->setToolTip(0, Text(simulation::Describe(l)));
            mark(item, simulation::StatusOf(l, around));
        }
        for (const auto& size : study.localSizes) {
            auto* item = row(below(Group::Mesh), tr("Elements of %1 mm").arg(Text(simulation::NumberText(size.size))), QStringLiteral("mesh-local"), study.id, size.id);
            mark(item, simulation::StatusOf(size, around));
        }
        if (simulation_.results_.contains(study.id)) {
            const bool old = simulation_.IsOutOfDate(study.id);
            auto* item = row(top, old ? tr("Results (out of date)") : tr("Results"), QStringLiteral("results-show"), study.id, -2);
            if (const auto drag = simulation::DragOf(simulation_.results_.at(study.id).result); drag && !study.rocketId.empty()) {
                item->setText(0, tr("%1: %2 N of drag").arg(item->text(0), Text(simulation::NumberText(drag->force))));
            }
            if (old) {
                warn(item, tr("The study or the body has changed. Press Simulate again."));
            }
            if (grouped) {
                AddResults(*item, study, add);
            }
        }
        if (grouped) {
            if (auto* mesh = groups[Group::Mesh]) {
                mesh->setToolTip(0, study.elementSize > 0.0 ? tr("Elements of up to %1 mm").arg(Text(simulation::NumberText(study.elementSize)))
                                                            : tr("SPARK3D chooses the size of the elements"));
                if (isNew && !solved->second.result.mesh.elements.empty()) {
                    mesh->setToolTip(0, mesh->toolTip(0) + QLatin1Char('\n') +
                                            tr("%1 nodes, %2 elements").arg(solved->second.result.mesh.nodes.size()).arg(solved->second.result.mesh.elements.size()));
                }
            }
        }
        for (const auto& p : study.probes) {
            const QString value = study.id == book.active && isNew ? simulation_.probes_->ValueOf(p) : QString();
            row(below(Group::Probes), value.isEmpty() ? Text(p.name) : tr("%1: %2").arg(Text(p.name), value), QStringLiteral("results-probe"), study.id, p.id);
        }
    }
    if (grouped) {
        OpenGroups(*root);
    }
}

void SimulationBrowser::AddResults(QTreeWidgetItem& below, const Study& study, const AddRow& add) const {
    const auto& result = simulation_.results_.at(study.id).result;
    if (result.steps.empty() || study.kind == StudyKind::Vibration || study.kind == StudyKind::Buckling) {
        return;
    }
    below.setData(0, kRoleKey, QStringLiteral("%1/results").arg(study.id));
    for (const auto quantity : simulation::QuantitiesOf(result, 0)) {
        auto* item = add(&below, tr(simulation::TitleOf(quantity)), QStringLiteral("results-show"));
        item->setData(0, kRoleStudy, study.id);
        item->setData(0, kRoleItem, kItemFirstQuantity - static_cast<int>(quantity));
        const auto values = simulation::ValuesOf(result, 0, quantity);
        if (!values.empty()) {
            const auto range = simulation::RangeOf(values);
            item->setToolTip(0, tr("From %1 to %2 %3").arg(Text(simulation::NumberText(range.low.value)), Text(simulation::NumberText(range.high.value)),
                                                            QString::fromUtf8(simulation::UnitOf(quantity))).trimmed());
        }
    }
}

// --- The page of the studies ---

std::pair<QString, QString> SimulationBrowser::LookOf(Group group, StudyKind kind) {
    switch (group) {
    case Group::Materials: return {kind == StudyKind::Flow ? tr("Fluid") : tr("Materials"), kind == StudyKind::Flow ? QStringLiteral("flow-fluid") : QStringLiteral("study-material")};
    case Group::Mesh: return {tr("Mesh"), QStringLiteral("mesh-settings")};
    case Group::Supports: return {tr("Supports"), QStringLiteral("support-fixed")};
    case Group::Loads: return {kind == StudyKind::Flow ? tr("Flow Conditions") : tr("Loads"), kind == StudyKind::Flow ? QStringLiteral("flow-wind") : QStringLiteral("load-force")};
    case Group::Contacts: return {tr("Contacts"), QStringLiteral("study-contacts")};
    case Group::Probes: return {tr("Probes"), QStringLiteral("results-probe")};
    }
    return {};
}

void SimulationBrowser::OpenGroups(QTreeWidgetItem& root) {
    const int active = simulation_.editor_.Get().active;
    root.setExpanded(true);
    for (QTreeWidgetItemIterator it(root.treeWidget()); *it; ++it) {
        if (const QString key = (*it)->data(0, kRoleKey).toString(); !key.isEmpty()) {
            const auto known = open_.find(key);
            const bool usual = !key.endsWith(QLatin1String("results")) && (key.contains(QLatin1Char('/')) || key.toInt() == active);
            (*it)->setExpanded(known == open_.end() ? usual : known->second);
        }
    }
}

QTabBar* SimulationBrowser::Pages() {
    auto* tree = simulation_.BrowserTree();
    if (pages_ || !tree) {
        return pages_;
    }
    pages_ = new QTabBar(tree->parentWidget());
    pages_->setObjectName(QStringLiteral("browserPages"));
    pages_->setDrawBase(false);
    pages_->setExpanding(false);
    pages_->addTab(tr("Model"));
    pages_->addTab(tr("Simulation"));
    pages_->setTabToolTip(1, tr("The studies, with everything they need in the order in which it is set up"));
    pages_->hide();
    auto* column = qobject_cast<QVBoxLayout*>(tree->parentWidget()->layout());
    column->insertWidget(column->indexOf(tree), pages_);
    connect(pages_, &QTabBar::currentChanged, this, [this]() { simulation_.RefreshRows(); });
    const auto remember = [this](const QTreeWidgetItem* item, bool open) {
        if (const QString key = item->data(0, kRoleKey).toString(); !key.isEmpty()) {
            open_[key] = open;
        }
    };
    connect(tree, &QTreeWidget::itemExpanded, this, [remember](QTreeWidgetItem* item) { remember(item, true); });
    connect(tree, &QTreeWidget::itemCollapsed, this, [remember](QTreeWidgetItem* item) { remember(item, false); });
    return pages_;
}

bool SimulationBrowser::IsPageOpen() {
    auto* pages = Pages();
    if (!pages) {
        return false;
    }
    pages->setVisible(tabOpen_ || !simulation_.editor_.Get().studies.empty());
    if (pages->isHidden() && pages->currentIndex() != 0) {
        const QSignalBlocker quiet(pages);
        pages->setCurrentIndex(0);
    }
    return pages->currentIndex() == 1;
}

void SimulationBrowser::OnTab(bool open) {
    tabOpen_ = open;
    if (auto* pages = Pages()) {
        pages->setCurrentIndex(open ? 1 : 0); // Fills the browser again when it changes.
        static_cast<void>(IsPageOpen());
    }
}


bool SimulationBrowser::Open(const QTreeWidgetItem* item) {
    if (!item || !item->data(0, kRoleStudy).isValid()) {
        return false;
    }
    const int study = item->data(0, kRoleStudy).toInt();
    const int part = item->data(0, kRoleItem).toInt();
    // The tree must not be rebuilt while it reports the click.
    QMetaObject::invokeMethod(this, [this, study, part]() {
        simulation_.SelectTab();
        simulation_.SetActive(study);
        if (IsProbe(study, part)) {
            simulation_.show_->setChecked(true);
        } else if (part <= kItemFirstQuantity) {
            simulation_.show_->setChecked(true);
            const int index = simulation_.quantity_->findData(kItemFirstQuantity - part);
            simulation_.quantity_->setCurrentIndex(std::max(0, index));
            emit simulation_.quantity_->activated(index);
        } else if (part == kItemMesh) {
            ParameterDialog::RunCommand(&simulation_.workspace_, [this]() { simulation_.OnMeshSettings(); });
        } else if (part > 0) {
            ParameterDialog::RunCommand(&simulation_.workspace_, [this, study, part]() { simulation_.EditItem(study, part); });
        } else if (part == -1) {
            const auto* opened = simulation_.Find(study);
            const bool flows = opened && opened->kind == StudyKind::Flow;
            ParameterDialog::RunCommand(&simulation_.workspace_, [this, flows]() { flows ? simulation_.OnFluid() : simulation_.OnMaterial(); });
        } else if (part == kItemContacts) {
            ParameterDialog::RunCommand(&simulation_.workspace_, [this]() { simulation_.OnContacts(); });
        } else if (part == kItemSurroundings) {
            ParameterDialog::RunCommand(&simulation_.workspace_, [this]() { simulation_.OnSurroundings(); });
        } else if (part <= kItemFirstPart) {
            ParameterDialog::RunCommand(&simulation_.workspace_, [this, part]() { simulation_.OnMaterial(kItemFirstPart + 1 - part); });
        } else if (part == -3) {
            ParameterDialog::RunCommand(&simulation_.workspace_, [this]() { simulation_.OnPrinting(); });
        } else if (part == -2) {
            simulation_.show_->setChecked(true);
        }
    }, Qt::QueuedConnection);
    return true;
}

bool SimulationBrowser::Delete(const QTreeWidgetItem* item) {
    if (!item || !item->data(0, kRoleStudy).isValid()) {
        return false;
    }
    const int study = item->data(0, kRoleStudy).toInt();
    const int part = item->data(0, kRoleItem).toInt();
    if (part >= 0) {
        ParameterDialog::RunCommand(&simulation_.workspace_, [this, study, part]() { part > 0 ? simulation_.DeleteItem(study, part) : simulation_.OnDeleteStudy(study); });
    }
    return true;
}

bool SimulationBrowser::IsProbe(int studyId, int itemId) const {
    const auto* study = simulation_.Find(studyId);
    return study && std::ranges::find(study->probes, itemId, &simulation::Probe::id) != study->probes.end();
}

bool SimulationBrowser::HasFaces(int studyId, int itemId) const {
    const auto* study = simulation_.Find(studyId);
    const auto has = [itemId](const auto& items) {
        return std::ranges::any_of(items, [itemId](const auto& item) { return item.id == itemId && !item.faceIds.empty(); });
    };
    return study && (has(study->supports) || has(study->loads) || has(study->localSizes));
}

std::optional<bool> SimulationBrowser::IsSuppressed(int studyId, int itemId) const {
    const auto* study = simulation_.Find(studyId);
    if (!study) {
        return std::nullopt;
    }
    if (const auto it = std::ranges::find(study->supports, itemId, &simulation::Support::id); it != study->supports.end()) {
        return it->suppressed;
    }
    const auto it = std::ranges::find(study->loads, itemId, &simulation::Load::id);
    return it == study->loads.end() ? std::nullopt : std::optional(it->suppressed);
}

bool SimulationBrowser::ShowMenu(const QTreeWidgetItem* item, const QPoint& at) {
    if (!item || !item->data(0, kRoleStudy).isValid()) {
        return false;
    }
    const int study = item->data(0, kRoleStudy).toInt();
    const int part = item->data(0, kRoleItem).toInt();
    const auto run = [this](auto command) {
        return [this, command]() { ParameterDialog::RunCommand(&simulation_.workspace_, command); };
    };
    if (part == kItemNothing) {
        return true;
    }
    QMenu menu(&simulation_.workspace_);
    if (part == 0) {
        const auto* own = simulation_.Find(study);
        auto* solve = menu.addAction(tr("Simulate"), this, run([this, study]() {
            simulation_.SetActive(study);
            simulation_.OnSolve();
        }));
        solve->setEnabled(own && simulation_.ReadinessOf(*own).CanSolve());
        menu.addSeparator();
        menu.addAction(tr("Show Study"), this, [this, item]() { Open(item); });
        menu.addAction(tr("Edit Study"), this, run([this, study]() {
            simulation_.SetActive(study);
            simulation_.OnEditStudy();
        }));
        menu.addAction(tr("Copy Study"), this, run([this, study]() {
            simulation_.SetActive(study);
            simulation_.OnCopyStudy();
        }));
        menu.addSeparator();
        menu.addAction(tr("Save Input"), this, run([this, study]() {
            simulation_.SetActive(study);
            simulation_.OnSaveInput();
        }));
        const bool solved = simulation_.results_.contains(study);
        menu.addAction(tr("Report"), this, run([this, study]() {
            simulation_.SetActive(study);
            simulation_.OnReport();
        }))->setEnabled(solved);
        menu.addAction(tr("Delete Results"), this, run([this, study]() { simulation_.DeleteResults(study); }))->setEnabled(solved);
        menu.addSeparator();
        menu.addAction(tr("Delete"), this, run([this, study]() { simulation_.OnDeleteStudy(study); }));
    } else {
        menu.addAction(part == -2 || part <= kItemFirstQuantity || IsProbe(study, part) ? tr("Show") : tr("Edit"), this, [this, item]() { Open(item); });
        if (part == kItemMesh) {
            menu.addAction(simulation_.mesh_->isChecked() ? tr("Hide Mesh Lines") : tr("Show Mesh Lines"), simulation_.mesh_, &QToolButton::click)
                ->setEnabled(simulation_.mesh_->isEnabled());
        }
        if (HasFaces(study, part)) {
            menu.addAction(tr("Zoom To Face"), this, [this, study, part]() { simulation_.ZoomToItem(study, part); });
        }
        if (const auto off = IsSuppressed(study, part)) {
            menu.addAction(*off ? tr("Unsuppress") : tr("Suppress"), this, run([this, study, part, off]() { simulation_.SuppressItem(study, part, !*off); }));
        }
        if (part > 0) {
            menu.addAction(tr("Delete"), this, run([this, study, part]() { simulation_.DeleteItem(study, part); }));
        }
    }
    menu.exec(at);
    return true;
}

} // namespace spark3d::ui::desktop
