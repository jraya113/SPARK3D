#include "pdm_views.hpp"

#include "spark3d/services/pdm/branches.hpp"
#include "theme.hpp"

#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSysInfo>
#include <QTableWidget>
#include <QUrl>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

QString When(std::int64_t time) {
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(time), QLocale::ShortFormat);
}

QTableWidgetItem* Cell(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setToolTip(text.toHtmlEscaped());
    return item;
}

QTableWidget* MakeTable(const char* name, const QStringList& headers, int wide, QWidget* parent) {
    auto* table = new QTableWidget(0, static_cast<int>(headers.size()), parent);
    table->setObjectName(QString::fromLatin1(name));
    table->setHorizontalHeaderLabels(headers);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(wide, QHeaderView::Stretch);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    return table;
}

} // namespace

QString LinkOf(const PdmSession::Login& login, const SharedView& view) {
    QUrl link;
    link.setScheme(QStringLiteral("https"));
    link.setHost(!login.local ? login.address.host : login.local->network ? QSysInfo::machineHostName() : QStringLiteral("localhost"));
    link.setPort(login.local ? login.local->port : login.address.port);
    link.setPath(QStringLiteral("/view/") + QString::fromStdString(view.token));
    return link.toString();
}

PdmShareDialog::PdmShareDialog(const QString& name, bool onlyHere, QWidget* parent)
    : PdmDialog("pdmShareDialog", tr("Share This View"), tr("Share"), parent) {
    name_ = new QLineEdit(name, this);
    name_->setObjectName(QStringLiteral("pdmViewName"));
    name_->setMaxLength(200);
    form_->addRow(tr("Name"), name_);
    days_ = new QComboBox(this);
    days_->setObjectName(QStringLiteral("pdmViewDays"));
    days_->addItem(tr("7 days"), 7);
    days_->addItem(tr("30 days"), 30);
    days_->addItem(tr("90 days"), 90);
    days_->addItem(tr("Until I delete it"), 0);
    days_->setCurrentIndex(1);
    form_->addRow(tr("Shared for"), days_);
    QString text = tr("Everyone who has the link and reaches the server can see the shape, turn it and write comments, without a password. "
                      "Sizes, materials and the features stay here, but shapes can be measured from the picture.");
    text += QStringLiteral("\n\n") + tr("%1 days after the link has ended, the server deletes the view and its comments for good. The files in the vault stay.").arg(kDaysAfterEnd);
    if (onlyHere) {
        text += QStringLiteral("\n\n") + tr("Your server works for this computer only. For others to open the link, set it up for the network.");
    }
    auto* note = new QLabel(text, this);
    note->setWordWrap(true);
    form_->addRow(note);
    Finish();
    name_->selectAll();
}

QString NameWithBranch(const QString& root, const QString& file, const QString& name) {
    const QString branches = QDir::cleanPath(root + QLatin1Char('/') + QString::fromLatin1(kBranchFolder)) + QLatin1Char('/');
    const QString place = QDir::cleanPath(file);
    if (root.isEmpty() || !place.startsWith(branches, Qt::CaseInsensitive)) {
        return name;
    }
    return QObject::tr("%1 (branch %2)").arg(name, place.mid(branches.size()).section(QLatin1Char('/'), 0, 0));
}

QString PdmShareDialog::Name() const { return name_->text().simplified(); }
int PdmShareDialog::Days() const { return days_->currentData().toInt(); }
QString PdmShareDialog::Problem() const { return Name().isEmpty() ? tr("Give the view a name.") : QString(); }

PdmViewsDialog::PdmViewsDialog(PdmSession& session, const PdmSession::Login& login, Id select, QWidget* parent)
    : PdmDialog("pdmViewsDialog", tr("Shared Views"), {}, parent), session_(session), login_(login), select_(select) {
    resize(720, 560);
    table_ = MakeTable("pdmViews", {tr("View"), tr("Shared by"), tr("Shared"), tr("Ends"), tr("Comments")}, 0, this);
    table_->setColumnWidth(2, 140);
    table_->setColumnWidth(3, 170);
    form_->addRow(table_);
    auto* row = new QHBoxLayout;
    link_ = new QLineEdit(this);
    link_->setObjectName(QStringLiteral("pdmViewLink"));
    link_->setReadOnly(true);
    link_->setPlaceholderText(tr("Select a view to see its link"));
    row->addWidget(link_, 1);
    const auto button = [&](const char* name, const QString& text, auto run) {
        auto* made = new QPushButton(text, this);
        made->setObjectName(QString::fromLatin1(name));
        made->setAutoDefault(false);
        connect(made, &QPushButton::clicked, this, [this, run]() {
            if (const auto* view = Selected()) {
                run(*view);
            } else {
                Say(tr("Select a view first."), true);
            }
        });
        row->addWidget(made);
        return made;
    };
    linkButtons_ << button("pdmCopyLink", tr("Copy Link"), [this](const SharedView& view) {
        QGuiApplication::clipboard()->setText(LinkOf(login_, view));
        Say(tr("Copied the link. The browser warns about the certificate of the server at the first visit, because the server made it itself."), false);
    });
    linkButtons_ << button("pdmOpenView", tr("Open in Browser"), [this](const SharedView& view) { QDesktopServices::openUrl(QUrl(LinkOf(login_, view))); });
    button("pdmDeleteView", tr("Delete"), [this](const SharedView& view) {
        const QString name = QString::fromStdString(view.name);
        QMessageBox box(QMessageBox::Question, tr("Delete Shared View"), tr("Delete %1 for good?").arg(name), QMessageBox::Yes | QMessageBox::No, this);
        const QString what = tr("Its model and all comments (%1) are removed from the server. This cannot be undone. Backups of the vault that were made before still have them.")
                                 .arg(view.comments.size());
        box.setInformativeText(view.token.empty() ? what : tr("Its link stops working.") + QLatin1Char(' ') + what);
        box.setDefaultButton(QMessageBox::No);
        box.setTextFormat(Qt::PlainText);
        if (box.exec() == QMessageBox::Yes) {
            Send([id = view.id](PdmSession::Access& access) { access.client->DeleteSharedView(id); }, tr("Deleted %1 for good.").arg(name));
        }
    });
    form_->addRow(row);
    comments_ = MakeTable("pdmViewComments", {tr("Name"), tr("Date"), tr("Comment")}, 2, this);
    comments_->setColumnWidth(0, 130);
    comments_->setColumnWidth(1, 140);
    comments_->setWordWrap(true);
    form_->addRow(comments_);
    row = new QHBoxLayout;
    button("pdmDeleteComment", tr("Delete Comment"), [this](const SharedView& view) {
        const int line = comments_->currentRow();
        if (line < 0 || static_cast<std::size_t>(line) >= view.comments.size()) {
            Say(tr("Select a comment first."), true);
            return;
        }
        Send([id = view.comments[static_cast<std::size_t>(line)].id](PdmSession::Access& access) { access.client->DeleteViewComment(id); },
             tr("Deleted the comment."));
    });
    row->addStretch();
    form_->addRow(row);
    state_ = new QLabel(tr("What people drew shows in the browser. Click a comment there to see the view that it is about."), this);
    state_->setObjectName(QStringLiteral("pdmViewsState"));
    state_->setTextFormat(Qt::PlainText);
    state_->setWordWrap(true);
    form_->addRow(state_);
    connect(table_, &QTableWidget::itemSelectionChanged, this, &PdmViewsDialog::ShowComments);
    Finish();
    Load();
}

const SharedView* PdmViewsDialog::Selected() const {
    const int line = table_->currentRow();
    return line >= 0 && static_cast<std::size_t>(line) < views_.size() ? &views_[static_cast<std::size_t>(line)] : nullptr;
}

void PdmViewsDialog::Say(const QString& text, bool problem) {
    state_->setText(text);
    state_->setStyleSheet(problem ? QStringLiteral("color: %1").arg(CurrentTheme().error.name()) : QString());
}

void PdmViewsDialog::Load() {
    const QPointer<PdmViewsDialog> self(this);
    session_.Run<std::vector<SharedView>>(
        {}, [](PdmSession::Access& access) { return access.client->SharedViews(); },
        [self](const std::vector<SharedView>& views) {
            if (self) {
                self->Show(views);
            }
        },
        [self](const PdmSession::Problem& problem) {
            if (self) {
                self->Say(QString::fromUtf8(problem.what()), true);
            }
        });
}

void PdmViewsDialog::Send(std::function<void(PdmSession::Access&)> work, const QString& done) {
    const QPointer<PdmViewsDialog> self(this);
    session_.Run<bool>(
        {}, [work = std::move(work)](PdmSession::Access& access) { work(access); return true; },
        [self, done](bool) {
            if (self) {
                self->Say(done, false);
                self->Load();
            }
        },
        [self](const PdmSession::Problem& problem) {
            if (self) {
                self->Say(QString::fromUtf8(problem.what()), true);
                self->Load();
            }
        });
}

void PdmViewsDialog::Show(const std::vector<SharedView>& views) {
    if (const auto* view = Selected()) {
        select_ = view->id;
    }
    {
        const QSignalBlocker quiet(table_);
        views_ = views;
        table_->setRowCount(0);
        table_->setRowCount(static_cast<int>(views_.size()));
        int line = views_.empty() ? -1 : 0;
        for (int i = 0; i < table_->rowCount(); ++i) {
            const auto& view = views_[static_cast<std::size_t>(i)];
            table_->setItem(i, 0, Cell(QString::fromStdString(view.name)));
            table_->setItem(i, 1, Cell(QString::fromStdString(view.author)));
            table_->setItem(i, 2, Cell(When(view.time)));
            table_->setItem(i, 3, Cell(view.token.empty() ? tr("Ended %1").arg(When(view.expires)) : view.expires == 0 ? tr("Never") : When(view.expires)));
            table_->setItem(i, 4, Cell(QString::number(view.comments.size())));
            line = view.id == select_ ? i : line;
        }
        table_->setCurrentCell(line, 0);
    }
    ShowComments();
}

void PdmViewsDialog::ShowComments() {
    const auto* view = Selected();
    const bool hasEnded = view && view->token.empty();
    link_->setText(view && !hasEnded ? LinkOf(login_, *view) : QString());
    link_->setPlaceholderText(hasEnded ? tr("Ended. The server deletes it after %1").arg(When(view->expires + std::int64_t{86400} * kDaysAfterEnd)) : tr("Select a view to see its link"));
    for (auto* button : linkButtons_) {
        button->setEnabled(!hasEnded);
    }
    link_->setCursorPosition(0);
    comments_->setRowCount(0);
    if (!view) {
        return;
    }
    comments_->setRowCount(static_cast<int>(view->comments.size()));
    for (int i = 0; i < comments_->rowCount(); ++i) {
        const auto& comment = view->comments[static_cast<std::size_t>(i)];
        comments_->setItem(i, 0, Cell(QString::fromStdString(comment.name)));
        comments_->setItem(i, 1, Cell(When(comment.time)));
        comments_->setItem(i, 2, Cell(comment.text.empty() ? tr("(a drawing)") : QString::fromStdString(comment.text)));
    }
    comments_->resizeRowsToContents();
}

} // namespace spark3d::ui::desktop
