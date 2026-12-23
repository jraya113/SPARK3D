// Checks the screws of an assembly.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

namespace spark3d::ui::desktop {

namespace {

using document::FastenerStack;
using Kind = document::StackNote::Kind;

enum Column { Screw,
              Holds,
              Grip,
              Thread,
              SticksOut,
              Better,
              Result,
              Columns };

} // namespace

void DesktopWorkspace::OnFastenerStacks() {
    auto stacks = document::AnalyzeFasteners(session_);
    if (stacks.empty()) {
        Refuse(tr("Place a screw or bolt from the Content Center first."));
        return;
    }
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("fastenerStackDialog"));
    dialog.setWindowTitle(tr("Fastener Stacks"));
    dialog.resize(1040, 230);
    if (viewport_) { // At the lower edge, so that the model stays in sight
        dialog.move(viewport_->mapToGlobal(QPoint((viewport_->width() - dialog.width()) / 2, viewport_->height() - dialog.height() - 40)));
    }
    auto* column = new QVBoxLayout(&dialog);
    auto* summary = new QLabel(&dialog);
    summary->setObjectName(QStringLiteral("fastenerStackSummary"));
    column->addWidget(summary);
    auto* table = new QTreeWidget(&dialog);
    table->setObjectName(QStringLiteral("fastenerStackTable"));
    table->setHeaderLabels({tr("Screw"), tr("Holds"), tr("Grip"), tr("Thread"), tr("Sticks Out"), tr("Better Length"), tr("Result")});
    table->setRootIsDecorated(false);
    table->setAlternatingRowColors(true);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    column->addWidget(table);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* use = buttons->addButton(tr("Use Better Length"), QDialogButtonBox::ActionRole);
    use->setObjectName(QStringLiteral("fastenerStackUse"));
    column->addWidget(buttons);

    const auto nameOf = [&](const std::string& body) {
        const auto features = session_.ListFeatures(); // The answer points into it
        const auto placed = document::ComponentOfBody(features, body);
        return placed.pattern ? tr("%1 (copy)").arg(NameOfPart(placed.component->outputBodyId)) : NameOfPart(body);
    };
    const auto size = [this](double mm) { return viewport::LengthText(mm, Unit()); };
    const auto textOf = [&](const document::StackNote& note) {
        const QString part = note.part.empty() ? QString() : nameOf(note.part);
        switch (note.kind) {
        case Kind::TooShortForNut: return tr("Too short by %1 to go through %2").arg(size(note.value), part);
        case Kind::BarelyThroughNut: return tr("Less than one thread comes out of %1").arg(part);
        case Kind::ShortThread: return tr("Only %1 of thread hold in %2").arg(size(note.value), part);
        case Kind::HitsBottom: return tr("Too long by %1 for %2").arg(size(note.value), part);
        case Kind::NoHole: return tr("%1 has no hole for it").arg(part);
        case Kind::NothingHolds: return tr("No nut or threaded hole holds it");
        case Kind::Gap: return tr("Gap of %1 before %2").arg(size(note.value), part);
        case Kind::OtherNut: return tr("%1 has another thread").arg(part);
        case Kind::OtherWasher: return tr("%1 is for another size").arg(part);
        }
        return QString();
    };
    const auto show = [&]() {
        table->clear();
        int wrong = 0;
        for (const auto& stack : stacks) {
            QStringList held;
            for (const auto& id : stack.held) {
                held << nameOf(id);
            }
            if (!stack.threadedPart.empty()) {
                held << nameOf(stack.threadedPart);
            }
            QStringList notes;
            for (const auto& note : stack.notes) {
                notes << textOf(note);
            }
            wrong += notes.isEmpty() ? 0 : 1;
            auto* row = new QTreeWidgetItem(table);
            row->setText(Screw, nameOf(stack.bodyId));
            row->setText(Holds, held.join(QStringLiteral(", ")));
            row->setText(Grip, size(stack.grip));
            row->setText(Thread, size(stack.engagement));
            row->setText(SticksOut, stack.protrusion ? size(*stack.protrusion) : QString());
            row->setText(Better, stack.betterLength ? size(*stack.betterLength) : QString());
            row->setText(Result, notes.isEmpty() ? tr("OK") : notes.join(QStringLiteral(". ")));
            row->setToolTip(Holds, row->text(Holds));
            row->setToolTip(Result, row->text(Result));
            for (const int c : {Grip, Thread, SticksOut, Better}) {
                row->setTextAlignment(c, Qt::AlignRight | Qt::AlignVCenter);
            }
        }
        for (int c = 0; c < Columns; ++c) {
            table->resizeColumnToContents(c);
        }
        table->setColumnWidth(Holds, std::min(table->columnWidth(Holds), 240));
        summary->setText(wrong == 0 ? tr("Screws: %1. Nothing is wrong.").arg(stacks.size())
                                    : tr("Screws: %1. To look at: %2.").arg(stacks.size()).arg(wrong));
        use->setEnabled(false);
    };
    connect(table, &QTreeWidget::itemSelectionChanged, &dialog, [&]() {
        bool canChange = false;
        bool first = true;
        for (int i = 0; i < table->topLevelItemCount(); ++i) {
            if (table->topLevelItem(i)->isSelected()) {
                const auto& stack = stacks[static_cast<std::size_t>(i)];
                Select({viewport::SelectionKind::Body, stack.bodyId, {}, -1, {}}, !first);
                first = false;
                canChange = canChange || stack.betterLength;
            }
        }
        use->setEnabled(canChange);
    });
    connect(use, &QPushButton::clicked, &dialog, [&]() {
        // Screws with the same new length change in one step.
        std::map<std::string, std::vector<std::string>> changes;
        for (int i = 0; i < table->topLevelItemCount(); ++i) {
            const auto& stack = stacks[static_cast<std::size_t>(i)];
            if (table->topLevelItem(i)->isSelected() && stack.betterLength) {
                auto& ids = changes[stack.betterKey];
                if (std::find(ids.begin(), ids.end(), stack.featureId) == ids.end()) {
                    ids.push_back(stack.featureId);
                }
            }
        }
        for (const auto& [key, ids] : changes) {
            const auto part = components_.Load(key);
            if (!Report(session_.ReplaceComponents(ids, part), tr("Changed to %1.").arg(QString::fromStdString(part->name)))) {
                break;
            }
        }
        stacks = document::AnalyzeFasteners(session_);
        show();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    show();
    dialog.exec();
}

} // namespace spark3d::ui::desktop
