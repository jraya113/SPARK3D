#include "simulation_browser.hpp"

#include "parameter_dialog.hpp"
#include "simulation.hpp"
#include "study_badge.hpp"
#include "theme.hpp"

#include <QLocale>
#include <QMenu>
#include <QToolButton>
#include <QTreeWidgetItem>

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
constexpr int kItemContacts = -4;              // Rows that stand for no support or load
constexpr int kItemSurroundings = -5;
constexpr int kItemFirstPart = -100;           // The material of the second body. The ones after it count down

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
    for (const auto& study : book.studies) {
        auto* top = row(root, Text(study.name), QStringLiteral("new-study"), study.id, 0);
        top->setToolTip(0, tr("%1 study of %2").arg(tr(simulation::TitleOf(study.kind)),
                                                    study.rocketId.empty() ? simulation_.NamesOf(study) : tr("the whole rocket")));
        if (study.id == book.active) {
            QFont font = top->font(0);
            font.setBold(true);
            top->setFont(0, font);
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
            row(top, Text(study.fluid.name), QStringLiteral("flow-fluid"), study.id, -1);
        } else {
            const auto bodies = simulation::BodiesOf(study);
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                const auto& material = simulation::MaterialOf(study, i).name;
                const QString name = material.empty() ? tr("No material") : Text(material);
                row(top, bodies.size() == 1 ? name : tr("%1: %2").arg(simulation_.workspace_.NameOfPart(bodies[i]), name), QStringLiteral("study-material"), study.id,
                    i == 0 ? -1 : kItemFirstPart + 1 - static_cast<int>(i));
            }
        }
        const auto solved = simulation_.results_.find(study.id);
        const bool isNew = solved != simulation_.results_.end() && !simulation_.IsOutOfDate(study.id);
        if (study.kind == StudyKind::Cooling) {
            row(top, tr("Air at %1 °C").arg(Text(simulation::NumberText(study.air.celsius))), QStringLiteral("flow-fluid"), study.id, kItemSurroundings);
        }
        if (!study.others.empty() && study.kind != StudyKind::Cooling) {
            const auto pair = [this](const std::array<std::string, 2>& bodies) {
                return tr("%1 and %2").arg(simulation_.workspace_.NameOfPart(bodies[0]), simulation_.workspace_.NameOfPart(bodies[1]));
            };
            auto* usual = row(top, tr("Where parts touch: %1").arg(tr(simulation::TitleOf(study.contact))), QStringLiteral("study-contacts"), study.id, kItemContacts);
            std::vector<QTreeWidgetItem*> own;
            for (const auto& contact : study.contacts) {
                own.push_back(row(top, tr("%1: %2").arg(pair(contact.bodyIds), tr(simulation::TitleOf(contact.kind))), QStringLiteral("study-contacts"), study.id, contact.id));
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
            row(top, study.printing.IsSolid() ? tr("3D printed, solid") : (study.printing.denser.IsEmpty() ? tr("3D printed, %1 % infill") : tr("3D printed, %1 % infill and more")).arg(Text(simulation::NumberText(100.0 * study.printing.infill))),
                QStringLiteral("study-printing"), study.id, -3)
                ->setToolTip(0, Text(simulation::Describe(study.printing)));
        }
        for (const auto& s : study.supports) {
            auto* item = row(top, Text(s.name), simulation_.IconOf(s.kind), study.id, s.id);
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
            auto* item = row(top, name, simulation_.IconOf(l.kind), study.id, l.id);
            item->setToolTip(0, Text(simulation::Describe(l)));
            mark(item, simulation::StatusOf(l, around));
        }
        for (const auto& size : study.localSizes) {
            auto* item = row(top, tr("Elements of %1 mm").arg(Text(simulation::NumberText(size.size))), QStringLiteral("mesh-local"), study.id, size.id);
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
        }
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
        if (part > 0) {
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
        menu.addAction(part == -2 ? tr("Show") : tr("Edit"), this, [this, item]() { Open(item); });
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
