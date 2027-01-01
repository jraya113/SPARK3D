// Change Orders of the Spark Vault tab: files that are reviewed, approved and released together.
#include "pdm_orders.hpp"

#include "own_files.hpp"
#include "pdm_model_compare.hpp"
#include "pdm_order_checks.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "theme.hpp"

#include <QCheckBox>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>

#include <algorithm>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

QString Q(const std::string& text) { return QString::fromStdString(text); }

QString When(std::int64_t time) { return QLocale().toString(QDateTime::fromSecsSinceEpoch(time), QLocale::ShortFormat); }

QString StateText(OrderState state) {
    switch (state) {
    case OrderState::Draft: return QObject::tr("Draft");
    case OrderState::InReview: return QObject::tr("In Review");
    case OrderState::Approved: return QObject::tr("Approved");
    case OrderState::Released: return QObject::tr("Released");
    case OrderState::Obsolete: return QObject::tr("Obsolete");
    case OrderState::Cancelled: return QObject::tr("Cancelled");
    }
    return {};
}

QString EffectText(Effect effect) {
    switch (effect) {
    case Effect::Included: return QObject::tr("In this order too");
    case Effect::Follows: return QObject::tr("Takes the new version");
    case Effect::Open: return QObject::tr("Holds the old version: decide");
    case Effect::Keeps: return QObject::tr("Keeps the old version");
    case Effect::Blocks: return QObject::tr("Still uses the obsolete part");
    }
    return {};
}

QString VersionText(int version, const std::string& revision) {
    return version == 0 ? QString() : QObject::tr("%1 (revision %2)").arg(version).arg(Q(revision));
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Title and reason

PdmOrderTextDialog::PdmOrderTextDialog(const QString& title, const QString& reason, bool isNew, QWidget* parent)
    : PdmDialog("pdmOrderTextDialog", isNew ? tr("New Change Order") : tr("Change Order"), isNew ? tr("Create") : tr("Save"), parent) {
    title_ = new QLineEdit(title, this);
    title_->setObjectName(QStringLiteral("pdmOrderTitle"));
    title_->setMaxLength(100);
    form_->addRow(tr("Title"), title_);
    reason_ = new QPlainTextEdit(reason, this);
    reason_->setObjectName(QStringLiteral("pdmOrderReason"));
    reason_->setTabChangesFocus(true);
    reason_->setMaximumHeight(100);
    form_->addRow(tr("Reason"), reason_);
    files_ = new QCheckBox(this);
    files_->setObjectName(QStringLiteral("pdmOrderTakesFiles"));
    files_->hide();
    form_->addRow(files_);
    Finish();
}

void PdmOrderTextDialog::OfferFiles(std::size_t count) {
    files_->setText(tr("Add the selected files (%1)").arg(count));
    files_->setChecked(true);
    files_->show();
    Fit();
}

bool PdmOrderTextDialog::TakesFiles() const { return files_->isChecked(); }

QString PdmOrderTextDialog::Title() const { return title_->text().trimmed(); }
QString PdmOrderTextDialog::Reason() const { return reason_->toPlainText().trimmed(); }
QString PdmOrderTextDialog::Problem() const { return Title().isEmpty() ? tr("Enter a title.") : QString(); }

// ---------------------------------------------------------------------------------------------
// The orders

PdmOrdersDialog::PdmOrdersDialog(PdmSession& session, Role role, std::vector<FileInfo> selected, QWidget* parent, Id first)
    : PdmListDialog("pdmOrdersDialog", tr("Change Orders"), session, parent), session_(session), role_(role), selected_(std::move(selected)) {
    orders_ = AddTable("pdmOrders", {tr("Number"), tr("Title"), tr("State"), tr("Files"), tr("Author"), tr("Last change")});
    orders_->setSelectionMode(QAbstractItemView::SingleSelection);
    orders_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    orders_->setFixedHeight(150);
    form_->addRow(orders_);
    connect(orders_, &QTableWidget::itemSelectionChanged, this, [this]() {
        if (const auto chosen = Chosen(*orders_); !chosen.empty() && (!shown_ || shown_->order.id != chosen.front())) {
            Run([order = chosen.front()](PdmSession::Access&) { return order; }, {});
        }
    });
    about_ = new QLabel(this);
    about_->setObjectName(QStringLiteral("pdmOrderAbout"));
    about_->setTextFormat(Qt::PlainText);
    about_->setWordWrap(true);
    form_->addRow(about_);
    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("pdmOrderTabs"));
    files_ = AddTable("pdmOrderFiles", {tr("File"), tr("Change"), tr("Released before"), tr("Version"), tr("State")});
    impact_ = AddTable("pdmOrderImpact", {tr("Assembly"), tr("Version"), tr("Uses"), tr("Levels above"), tr("Top level"), tr("What happens")});
    record_ = AddTable("pdmOrderRecord", {tr("Time"), tr("User"), tr("Action"), tr("Reason"), tr("Files")});
    tabs_->addTab(files_, tr("Files"));
    tabs_->addTab(impact_, tr("Affected Assemblies"));
    tabs_->addTab(record_, tr("Record"));
    checks_ = new PdmOrderChecks(session, this);
    tabs_->addTab(checks_, tr("Checks"));
    connect(tabs_, &QTabWidget::currentChanged, this, [this]() {
        if (tabs_->currentWidget() == checks_) {
            checks_->Start();
        }
    });
    for (auto* table : {files_, impact_}) {
        table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    }
    for (const int column : {3, 4}) { // Reasons and lists of files can be long, so they share the room and go over several lines.
        record_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Stretch);
    }
    // The column gets its width only when the tab is on show.
    connect(record_->horizontalHeader(), &QHeaderView::sectionResized, record_, &QTableWidget::resizeRowsToContents, Qt::QueuedConnection);
    tabs_->setMinimumHeight(220);
    form_->addRow(tabs_);
    AddFileButtons();
    AddStateButtons();
    AddState("pdmOrderState");
    Finish();
    resize(900, 640);
    Run([first](PdmSession::Access&) { return first; }, {});
}

void PdmOrdersDialog::AddFileButtons() {
    auto* row = new QHBoxLayout;
    const auto mayEdit = [this]() { return role_ >= Role::Editor; };
    const auto isDraft = [this, mayEdit]() { return mayEdit() && IsShown(OrderState::Draft); };
    AddButton(*row, "pdmOrderNew", tr("New..."), mayEdit, [this]() { Start(); });
    AddButton(*row, "pdmOrderEdit", tr("Edit..."), isDraft, [this]() {
        PdmOrderTextDialog dialog(Q(shown_->order.title), Q(shown_->order.reason), false, this);
        if (dialog.exec() == QDialog::Accepted) {
            Run([order = shown_->order.id, title = dialog.Title().toStdString(), reason = dialog.Reason().toStdString()](PdmSession::Access& access) {
                access.client->RewriteOrder(order, title, reason);
                return order;
            }, tr("Saved."));
        }
    });
    const auto canAdd = [this, isDraft]() { return isDraft() && !selected_.empty(); };
    AddButton(*row, "pdmOrderAdd", tr("Add Selected Files"), canAdd, [this]() { AddSelected(OrderAction::Release); });
    AddButton(*row, "pdmOrderAddObsolete", tr("Make Selected Files Obsolete"), canAdd, [this]() { AddSelected(OrderAction::MakeObsolete); });
    row->addStretch();
    form_->addRow(row);
    row = new QHBoxLayout;
    AddButton(*row, "pdmOrderTakeOut", tr("Take Out"), [this, isDraft]() { return isDraft() && !Chosen(*files_).empty(); }, [this]() {
        Run([order = shown_->order.id, files = Chosen(*files_)](PdmSession::Access& access) {
            access.client->TakeFromOrder(order, files);
            return order;
        }, tr("Took the files out."));
    });
    AddButton(*row, "pdmOrderChanged", tr("What Changed..."), [this]() { return ChangedModel() != nullptr; }, [this]() {
        const auto file = *ChangedModel();
        FileInfo info;
        info.id = file.file;
        info.path = file.path;
        info.name = file.path.substr(file.path.rfind('/') + 1);
        info.version = file.version;
        PdmModelCompareDialog dialog(session_, info, this, file.before, file.version);
        dialog.exec();
    });
    AddButton(*row, "pdmOrderKeep", tr("Keep Old Version..."),
              [this, mayEdit]() {
                  const auto chosen = Chosen(*impact_);
                  return mayEdit() && (IsShown(OrderState::Draft) || IsShown(OrderState::InReview)) &&
                         std::ranges::any_of(shown_->impact, [&](const OrderImpact& line) {
                             return line.effect == Effect::Open && std::ranges::find(chosen, line.file) != chosen.end();
                         });
              },
              [this]() {
                  bool ok = false;
                  const QString reason = QInputDialog::getText(this, tr("Keep Old Version"), tr("Why can they keep the old version?"), QLineEdit::Normal, {}, &ok);
                  if (ok) {
                      Run([order = shown_->order.id, files = Chosen(*impact_), text = reason.trimmed().toStdString()](PdmSession::Access& access) {
                          access.client->KeepOldVersion(order, files, text);
                          return order;
                      }, tr("Stored the decision."));
                  }
              });
    row->addStretch();
    form_->addRow(row);
}

void PdmOrdersDialog::Start() {
    PdmOrderTextDialog dialog({}, {}, true, this);
    if (!selected_.empty() && std::ranges::all_of(selected_, [](const FileInfo& file) { return file.state == State::InWork; })) {
        dialog.OfferFiles(selected_.size());
    }
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    // One after the other, so that the order stays when a file cannot be added.
    std::function<void()> then;
    if (dialog.TakesFiles()) {
        then = [this]() { AddSelected(OrderAction::Release); };
    }
    Run([title = dialog.Title().toStdString(), reason = dialog.Reason().toStdString()](
            PdmSession::Access& access) { return access.client->AddOrder(title, reason); },
        tr("Made the change order."), std::move(then));
}

void PdmOrdersDialog::AddStateButtons() {
    auto* row = new QHBoxLayout;
    const auto add = [&](const char* name, const QString& text, OrderState to, const QString& question) {
        AddButton(*row, name, text, [this, to]() { return shown_ && Vault::MayMove(shown_->order.state, to, role_); }, [this, to, question]() { Move(to, question); });
    };
    add("pdmOrderToReview", tr("Send to Review"), OrderState::InReview, tr("What should the reviewers know?"));
    add("pdmOrderApprove", tr("Approve"), OrderState::Approved, tr("Why is the change right?"));
    add("pdmOrderRelease", tr("Release"), OrderState::Released, tr("Comment for the release"));
    add("pdmOrderToDraft", tr("Back to Draft"), OrderState::Draft, tr("What has to change?"));
    add("pdmOrderCancel", tr("Cancel Order"), OrderState::Cancelled, tr("Why is the order not needed? This cannot be undone."));
    add("pdmOrderObsolete", tr("Mark as Obsolete"), OrderState::Obsolete, tr("Why does the order no longer count? Its files stay as they are."));
    row->addStretch();
    form_->addRow(row);
}

void PdmOrdersDialog::Run(std::function<Id(PdmSession::Access&)> work, const QString& done, std::function<void()> then) {
    Load<Contents>(
        [work = std::move(work)](PdmSession::Access& access) {
            Id order = work ? work(access) : 0;
            Contents contents{access.client->Orders(), std::nullopt};
            if (order == 0 && !contents.orders.empty()) {
                order = contents.orders.front().id;
            }
            if (order != 0) {
                contents.shown = access.client->Order(order);
            }
            return contents;
        },
        [this, then = std::move(then)](const Contents& contents) {
            Show(contents);
            if (then) {
                then();
            }
        },
        done);
}

void PdmOrdersDialog::AddSelected(OrderAction action) {
    std::vector<Id> files;
    for (const auto& file : selected_) {
        files.push_back(file.id);
    }
    Run([order = shown_->order.id, files, action](PdmSession::Access& access) {
        access.client->AddToOrder(order, files, action);
        return order;
    }, tr("Added the files."));
}

void PdmOrdersDialog::Move(OrderState to, const QString& question) {
    const bool isForward = to == OrderState::InReview || to == OrderState::Approved || to == OrderState::Released;
    const QString checked = isForward ? checks_->Said() : QString();
    bool ok = false;
    const QString reason = QInputDialog::getText(this, tr("Change Order %1").arg(shown_->order.id), checked.isEmpty() ? question : checked + QStringLiteral("\n\n") + question, QLineEdit::Normal, {}, &ok);
    if (ok) {
        Run([order = shown_->order.id, to, text = reason.trimmed().toStdString()](PdmSession::Access& access) {
            access.client->MoveOrder(order, to, text);
            return order;
        }, tr("The change order is now: %1.").arg(StateText(to)));
    }
}

void PdmOrdersDialog::Show(const Contents& contents) {
    shown_ = contents.shown;
    const QSignalBlocker quiet(orders_);
    orders_->setRowCount(0);
    for (const auto& order : contents.orders) {
        AddLine(*orders_, {QString::number(order.id), Q(order.title), StateText(order.state), QString::number(order.files), Q(order.author), When(order.changed)},
                order.id);
        if (shown_ && shown_->order.id == order.id) {
            orders_->selectRow(orders_->rowCount() - 1);
        }
    }
    FitColumns(*orders_);
    ShowDetails();
}

void PdmOrdersDialog::ShowDetails() {
    for (auto* table : {files_, impact_, record_}) {
        table->setRowCount(0);
    }
    checks_->SetFiles(shown_ ? shown_->files : std::vector<OrderFile>{});
    if (!shown_) {
        about_->setText(tr("A change order releases several files together, after someone has reviewed and approved them. Click New to start one."));
        return;
    }
    about_->setText(shown_->order.reason.empty() ? tr("No reason was given.") : tr("Reason: %1").arg(Q(shown_->order.reason)));
    for (const auto& file : shown_->files) {
        AddLine(*files_, {Q(file.path), file.action == OrderAction::Release ? tr("Release") : tr("Make obsolete"), VersionText(file.before, file.beforeRevision),
                          VersionText(file.version, file.revision), Q(NameOf(file.state))}, file.file);
    }
    for (const auto& line : shown_->impact) {
        AddLine(*impact_, {Q(line.path), VersionText(line.version, line.revision), Q(line.part), QString::number(line.distance), line.isTop ? tr("Yes") : QString(),
                           EffectText(line.effect)}, line.file);
        if (line.effect == Effect::Open || line.effect == Effect::Blocks) {
            impact_->item(impact_->rowCount() - 1, impact_->columnCount() - 1)->setForeground(CurrentTheme().error);
        }
    }
    for (const auto& line : shown_->record) {
        AddLine(*record_, {When(line.time), Q(line.user), Q(line.action), Q(line.reason), Q(line.files)}, line.id);
    }
    for (auto* table : {files_, impact_, record_}) {
        FitColumns(*table);
    }
    record_->resizeRowsToContents();
    if (!shown_->isIntact) {
        about_->setText(about_->text() + QLatin1Char('\n') + tr("Warning: someone changed the record of this vault outside Spark Designer."));
    }
}

const OrderFile* PdmOrdersDialog::ChangedModel() const {
    const auto chosen = Chosen(*files_);
    if (!shown_ || chosen.size() != 1) {
        return nullptr;
    }
    const auto file = std::ranges::find(shown_->files, chosen.front(), &OrderFile::file);
    const bool hasBoth = file != shown_->files.end() && file->version > 1 && package::IsModel(OwnFileOf(Q(file->path)));
    return hasBoth ? &*file : nullptr;
}

bool PdmOrdersDialog::IsShown(OrderState state) const { return shown_ && shown_->order.state == state; }

} // namespace spark3d::ui::desktop
