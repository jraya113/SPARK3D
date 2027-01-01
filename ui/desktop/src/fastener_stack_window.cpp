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
#include <optional>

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

/// The window with the fasteners and what they hold
class StackWindow {
public:
    explicit StackWindow(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    bool BuildWindow();
    QString NameOf(const std::string& body);
    QString Size(double mm);
    QString TextOf(const document::StackNote& note);
    void Show();
    void OnTableItemSelectionChanged();
    void OnUse();

    DesktopWorkspace& workspace_;
    std::vector<document::FastenerStack> stacks_;
    std::optional<QDialog> dialog_;
    QLabel* summary_ = nullptr;
    QTreeWidget* table_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
    QPushButton* use_ = nullptr;
};

void StackWindow::Run() {
    if (!BuildWindow()) {
        return;
    }

    QObject::connect(table_, &QTreeWidget::itemSelectionChanged, &(*dialog_), [this] { OnTableItemSelectionChanged(); });
    QObject::connect(use_, &QPushButton::clicked, &(*dialog_), [this] { OnUse(); });
    QObject::connect(buttons_, &QDialogButtonBox::rejected, &(*dialog_), &QDialog::reject);
    Show();
    dialog_->exec();
}

bool StackWindow::BuildWindow() {
    stacks_ = document::AnalyzeFasteners(workspace_.session_);
    if (stacks_.empty()) {
        workspace_.Refuse(DesktopWorkspace::tr("Place a screw or bolt from the Content Center first."));
        return false;
    }
    dialog_.emplace(&workspace_);
    dialog_->setObjectName(QStringLiteral("fastenerStackDialog"));
    dialog_->setWindowTitle(DesktopWorkspace::tr("Fastener Stacks"));
    dialog_->resize(1040, 230);
    if (workspace_.viewport_) { // At the lower edge, so that the model stays in sight
        dialog_->move(workspace_.viewport_->mapToGlobal(QPoint((workspace_.viewport_->width() - dialog_->width()) / 2,
                                                               workspace_.viewport_->height() - dialog_->height() - 40)));
    }
    auto* column = new QVBoxLayout(&(*dialog_));
    summary_ = new QLabel(&(*dialog_));
    summary_->setObjectName(QStringLiteral("fastenerStackSummary"));
    column->addWidget(summary_);
    table_ = new QTreeWidget(&(*dialog_));
    table_->setObjectName(QStringLiteral("fastenerStackTable"));
    table_->setHeaderLabels({DesktopWorkspace::tr("Screw"), DesktopWorkspace::tr("Holds"), DesktopWorkspace::tr("Grip"),
                             DesktopWorkspace::tr("Thread"), DesktopWorkspace::tr("Sticks Out"),
                             DesktopWorkspace::tr("Better Length"), DesktopWorkspace::tr("Result")});
    table_->setRootIsDecorated(false);
    table_->setAlternatingRowColors(true);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    column->addWidget(table_);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Close, &(*dialog_));
    use_ = buttons_->addButton(DesktopWorkspace::tr("Use Better Length"), QDialogButtonBox::ActionRole);
    use_->setObjectName(QStringLiteral("fastenerStackUse"));
    column->addWidget(buttons_);
    return true;
}

QString StackWindow::NameOf(const std::string& body) {
    const auto features = workspace_.session_.ListFeatures(); // The answer points into it
    const auto placed = document::ComponentOfBody(features, body);
    return placed.pattern ? DesktopWorkspace::tr("%1 (copy)").arg(workspace_.NameOfPart(placed.component->outputBodyId))
                          : workspace_.NameOfPart(body);
}

QString StackWindow::Size(double mm) {
    return viewport::LengthText(mm, workspace_.Unit());
}

QString StackWindow::TextOf(const document::StackNote& note) {
    const QString part = note.part.empty() ? QString() : NameOf(note.part);
    switch (note.kind) {
    case Kind::TooShortForNut: return DesktopWorkspace::tr("Too short by %1 to go through %2").arg(Size(note.value), part);
    case Kind::BarelyThroughNut: return DesktopWorkspace::tr("Less than one thread comes out of %1").arg(part);
    case Kind::ShortThread: return DesktopWorkspace::tr("Only %1 of thread hold in %2").arg(Size(note.value), part);
    case Kind::HitsBottom: return DesktopWorkspace::tr("Too long by %1 for %2").arg(Size(note.value), part);
    case Kind::NoHole: return DesktopWorkspace::tr("%1 has no hole for it").arg(part);
    case Kind::NothingHolds: return DesktopWorkspace::tr("No nut or threaded hole holds it");
    case Kind::Gap: return DesktopWorkspace::tr("Gap of %1 before %2").arg(Size(note.value), part);
    case Kind::OtherNut: return DesktopWorkspace::tr("%1 has another thread").arg(part);
    case Kind::OtherWasher: return DesktopWorkspace::tr("%1 is for another size").arg(part);
    }
    return QString();
}

void StackWindow::Show() {
    table_->clear();
    int wrong = 0;
    for (const auto& stack : stacks_) {
        QStringList held;
        for (const auto& id : stack.held) {
            held << NameOf(id);
        }
        if (!stack.threadedPart.empty()) {
            held << NameOf(stack.threadedPart);
        }
        QStringList notes;
        for (const auto& note : stack.notes) {
            notes << TextOf(note);
        }
        wrong += notes.isEmpty() ? 0 : 1;
        auto* row = new QTreeWidgetItem(table_);
        row->setText(Screw, NameOf(stack.bodyId));
        row->setText(Holds, held.join(QStringLiteral(", ")));
        row->setText(Grip, Size(stack.grip));
        row->setText(Thread, Size(stack.engagement));
        row->setText(SticksOut, stack.protrusion ? Size(*stack.protrusion) : QString());
        row->setText(Better, stack.betterLength ? Size(*stack.betterLength) : QString());
        row->setText(Result, notes.isEmpty() ? DesktopWorkspace::tr("OK") : notes.join(QStringLiteral(". ")));
        row->setToolTip(Holds, row->text(Holds));
        row->setToolTip(Result, row->text(Result));
        for (const int c : {Grip, Thread, SticksOut, Better}) {
            row->setTextAlignment(c, Qt::AlignRight | Qt::AlignVCenter);
        }
    }
    for (int c = 0; c < Columns; ++c) {
        table_->resizeColumnToContents(c);
    }
    table_->setColumnWidth(Holds, std::min(table_->columnWidth(Holds), 240));
    summary_->setText(wrong == 0 ? DesktopWorkspace::tr("Screws: %1. Nothing is wrong.").arg(stacks_.size())
                                 : DesktopWorkspace::tr("Screws: %1. To look at: %2.").arg(stacks_.size()).arg(wrong));
    use_->setEnabled(false);
}

void StackWindow::OnTableItemSelectionChanged() {
    bool canChange = false;
    bool first = true;
    for (int i = 0; i < table_->topLevelItemCount(); ++i) {
        if (table_->topLevelItem(i)->isSelected()) {
            const auto& stack = stacks_[static_cast<std::size_t>(i)];
            workspace_.Select({viewport::SelectionKind::Body, stack.bodyId, {}, -1, {}}, !first);
            first = false;
            canChange = canChange || stack.betterLength;
        }
    }
    use_->setEnabled(canChange);
}

void StackWindow::OnUse() {
    // Screws with the same new length change in one step.
    std::map<std::string, std::vector<std::string>> changes;
    for (int i = 0; i < table_->topLevelItemCount(); ++i) {
        const auto& stack = stacks_[static_cast<std::size_t>(i)];
        if (table_->topLevelItem(i)->isSelected() && stack.betterLength) {
            auto& ids = changes[stack.betterKey];
            if (std::find(ids.begin(), ids.end(), stack.featureId) == ids.end()) {
                ids.push_back(stack.featureId);
            }
        }
    }
    for (const auto& [key, ids] : changes) {
        const auto part = workspace_.components_.Load(key);
        if (!workspace_.Report(workspace_.session_.ReplaceComponents(ids, part),
                               DesktopWorkspace::tr("Changed to %1.").arg(QString::fromStdString(part->name)))) {
            break;
        }
    }
    stacks_ = document::AnalyzeFasteners(workspace_.session_);
    Show();
}

void DesktopWorkspace::OnFastenerStacks() {
    StackWindow(*this).Run();
}

} // namespace spark3d::ui::desktop
