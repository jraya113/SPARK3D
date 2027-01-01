#include "pdm_comments.hpp"

#include "file_path.hpp"
#include "file_preview.hpp"
#include "pdm_copies.hpp"
#include "pdm_marks.hpp"
#include "pdm_model_compare.hpp"

#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTemporaryDir>

#include <algorithm>
#include <exception>
#include <utility>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr int kSize = 1000;                              // Pixels
constexpr std::int64_t kMostToFetch = 100 * 1024 * 1024; // Bytes, of a file and all its parts
constexpr uint kStackSize = 64 * 1024 * 1024;            // Reading a model can go deep.

QString Q(const std::string& text) { return QString::fromStdString(text); }
QString When(std::int64_t time) { return QLocale().toString(QDateTime::fromSecsSinceEpoch(time), QLocale::ShortFormat); }

} // namespace

PdmCommentsDialog::PdmCommentsDialog(PdmSession& session, FileInfo file, QWidget* parent)
    : PdmListDialog("pdmCommentsDialog", tr("Comments on %1").arg(Q(file.name)), session, parent), session_(session), file_(std::move(file)) {
    painter_.setMaxThreadCount(1);
    painter_.setStackSize(kStackSize);
    const bool isNarrow = screen()->availableGeometry().width() < 700; // A phone
    auto* sides = new QSplitter(isNarrow ? Qt::Vertical : Qt::Horizontal, this);
    sides->setChildrenCollapsible(false);
    sides->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    sides->addWidget(PictureSide());
    sides->addWidget(CommentSide());
    sides->setSizes({500, 440});
    form_->addRow(sides);
    AddState("pdmCommentsState");
    Finish();
    resize(960, 640);
    Read({}, {});
    ShowVersion(file_.version);
}

PdmCommentsDialog::~PdmCommentsDialog() {
    ++asked_;
    painter_.clear();
    painter_.waitForDone();
}

QWidget* PdmCommentsDialog::PictureSide() {
    auto* side = new QWidget(this);
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(0, 0, 0, 0);
    auto* top = new QHBoxLayout;
    versions_ = new QComboBox(side);
    versions_->setObjectName(QStringLiteral("pdmCommentsVersion"));
    for (int version = file_.version; version > 0; --version) {
        versions_->addItem(version == file_.version ? tr("Version %1, the latest").arg(version) : tr("Version %1").arg(version), version);
    }
    pages_ = new QComboBox(side);
    pages_->setObjectName(QStringLiteral("pdmCommentsPage"));
    top->addWidget(versions_, 1);
    top->addWidget(pages_, 1);
    column->addLayout(top);
    picture_ = new PdmMarkedPicture(side);
    column->addWidget(picture_, 1);
    auto* tools = new QHBoxLayout;
    AddButton(*tools, "pdmCommentsDraw", tr("Draw"), [this]() { return picture_->HasPicture(); }, [this]() {
        if (draws_->isChecked() && Selected()) {
            table_->clearSelection(); // The drawing goes with a new comment.
        }
        picture_->SetDrawing(draws_->isChecked());
    });
    draws_ = side->window()->findChild<QPushButton*>(QStringLiteral("pdmCommentsDraw"));
    draws_->setCheckable(true);
    AddButton(*tools, "pdmCommentsTakeBack", tr("Take Back Line"), [this]() { return !Selected() && !picture_->Marks().lines.empty(); },
              [this]() { picture_->TakeBack(); });
    tools->addStretch();
    AddButton(*tools, "pdmCommentsChanged", tr("What Changed..."), [this]() { return Version() > 1 && PdmModelCompareDialog::Takes(file_); }, [this]() {
        PdmModelCompareDialog dialog(session_, file_, this, 0, Version());
        dialog.exec();
    });
    column->addLayout(tools);
    connect(versions_, &QComboBox::activated, this, [this]() {
        table_->clearSelection();
        ShowVersion(Version());
    });
    connect(pages_, &QComboBox::activated, this, [this]() {
        table_->clearSelection();
        picture_->SetMarks({pages_->currentIndex(), {}});
        Paint();
    });
    connect(picture_, &PdmMarkedPicture::Drawn, this, [this]() { UpdateButtons(); });
    return side;
}

QWidget* PdmCommentsDialog::CommentSide() {
    auto* side = new QWidget(this);
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(0, 0, 0, 0);
    table_ = AddTable("pdmComments", {tr("Comment"), tr("By"), tr("Version"), tr("State")});
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    connect(table_, &QTableWidget::itemSelectionChanged, this, &PdmCommentsDialog::Choose);
    connect(table_->horizontalHeader(), &QHeaderView::sectionResized, table_, &QTableWidget::resizeRowsToContents, Qt::QueuedConnection);
    column->addWidget(table_, 1);
    auto* row = new QHBoxLayout;
    const auto finish = [this](bool done) {
        Read([note = Selected()->id, done](PdmSession::Access& access) { access.client->FinishNote(note, done); }, done ? tr("Marked as done.") : tr("The comment is open again."));
    };
    AddButton(*row, "pdmCommentsDone", tr("Mark as Done"), [this]() { return Selected() && Selected()->doneBy.empty(); }, [finish]() { finish(true); });
    AddButton(*row, "pdmCommentsOpen", tr("Open Again"), [this]() { return Selected() && !Selected()->doneBy.empty(); }, [finish]() { finish(false); });
    row->addStretch();
    column->addLayout(row);
    text_ = new QPlainTextEdit(side);
    text_->setObjectName(QStringLiteral("pdmCommentsText"));
    text_->setPlaceholderText(tr("Write a comment on the version at the left, and draw on its picture if that helps"));
    text_->setTabChangesFocus(true);
    text_->setFixedHeight(80);
    connect(text_, &QPlainTextEdit::textChanged, this, [this]() { UpdateButtons(); });
    column->addWidget(text_);
    row = new QHBoxLayout;
    row->addStretch();
    AddButton(*row, "pdmCommentsAdd", tr("Add Comment"), [this]() { return HasNewComment(); }, [this]() { Add(); });
    column->addLayout(row);
    return side;
}

void PdmCommentsDialog::Read(std::function<void(PdmSession::Access&)> work, const QString& done) {
    Load<std::vector<Note>>(
        [work = std::move(work), file = file_.id](PdmSession::Access& access) {
            if (work) {
                work(access);
            }
            return access.client->Notes({file});
        },
        [this](const std::vector<Note>& notes) { Show(notes); }, done);
}

void PdmCommentsDialog::Show(const std::vector<Note>& notes) {
    const Id selected = Selected() ? Selected()->id : 0;
    notes_ = notes;
    {
        const QSignalBlocker quiet(table_);
        table_->setRowCount(0);
        for (const auto& note : notes_) {
            const QString text = note.text.empty() ? tr("(Drawing)") : Q(note.text);
            AddLine(*table_, {text, Q(note.author) + QLatin1Char('\n') + When(note.time), QString::number(note.version),
                              note.doneBy.empty() ? tr("Open") : tr("Done by %1").arg(Q(note.doneBy))}, note.id);
            if (note.id == selected) {
                table_->selectRow(table_->rowCount() - 1);
            }
        }
    }
    FitColumns(*table_);
    table_->resizeRowsToContents();
}

const Note* PdmCommentsDialog::Selected() const {
    const auto chosen = table_ ? Chosen(*table_) : std::vector<Id>{};
    const auto note = chosen.empty() ? notes_.end() : std::ranges::find(notes_, chosen.front(), &Note::id);
    return note == notes_.end() ? nullptr : &*note;
}

int PdmCommentsDialog::Version() const { return versions_->currentData().toInt(); }

void PdmCommentsDialog::Choose() {
    const Note* note = Selected();
    if (!note) {
        picture_->SetMarks({std::max(0, pages_->currentIndex()), {}});
        UpdateButtons();
        return;
    }
    draws_->setChecked(false);
    picture_->SetDrawing(false);
    auto marks = MarksFrom(note->marks);
    const bool samePage = marks.lines.empty() || marks.page == pages_->currentIndex();
    if (marks.lines.empty()) {
        marks.page = std::max(0, pages_->currentIndex());
    }
    picture_->SetMarks(marks);
    if (note->version != Version()) {
        versions_->setCurrentIndex(versions_->findData(note->version));
        ShowVersion(note->version);
    } else if (!samePage) {
        pages_->setCurrentIndex(marks.page);
        Paint();
    }
    UpdateButtons();
}

void PdmCommentsDialog::ShowVersion(int version) {
    copies_ = {};
    picture_->Show({}, tr("Getting version %1...").arg(version));
    if (!Selected()) {
        picture_->SetMarks({});
    }
    if (!HasPreview(Q(file_.name))) {
        picture_->Show({}, tr("There is no picture of this kind of file."));
        return;
    }
    const int number = ++asked_;
    const QPointer<PdmCommentsDialog> self(this);
    session_.Run<PdmCopies>(
        {},
        [id = file_.id, version](PdmSession::Access& access) {
            const auto list = FetchVersion(*access.client, id, version);
            std::int64_t size = 0;
            for (const auto& item : list) {
                size += item.size;
            }
            return list.empty() || size > kMostToFetch ? PdmCopies{} : CopyAside(*access.files, list);
        },
        [self, number](const PdmCopies& copies) {
            if (!self || number != self->asked_) {
                return;
            }
            if (!copies.folder) {
                self->picture_->Show({}, tr("This file is too large for a picture."));
                return;
            }
            self->copies_ = copies;
            self->Paint();
        },
        [self, number](const PdmSession::Problem& problem) {
            if (self && number == self->asked_) {
                self->picture_->Show({}, QString::fromUtf8(problem.what()));
            }
        });
}

void PdmCommentsDialog::Paint() {
    if (!copies_.folder) {
        return; // It comes when the files are here.
    }
    picture_->Show({}, tr("Making the picture..."));
    painter_.clear();
    painter_.start([this, number = ++asked_, copies = copies_, page = picture_->Marks().page]() {
        QString problem;
        QImage picture;
        QStringList pages;
        try {
            pages = PreviewPages(copies.file);
            picture = PreviewOf(copies.file, kSize, problem, page, ToPath(copies.folder->path()));
        } catch (const std::exception& error) {
            problem = QString::fromUtf8(error.what());
        }
        QMetaObject::invokeMethod(this, [this, number, page, picture, problem, pages]() {
            if (number != asked_) {
                return;
            }
            if (pages.size() != pages_->count()) {
                pages_->clear();
                pages_->addItems(pages);
            }
            pages_->setCurrentIndex(page);
            pages_->setVisible(pages.size() > 1);
            picture_->Show(picture, tr("No picture. %1").arg(problem));
            UpdateButtons();
        }, Qt::QueuedConnection);
    });
}

bool PdmCommentsDialog::HasNewComment() const {
    // The lines of a selected comment are in the vault already.
    return !text_->toPlainText().trimmed().isEmpty() || (!Selected() && !picture_->Marks().lines.empty());
}

void PdmCommentsDialog::reject() {
    if (HasNewComment() && QMessageBox::question(this, windowTitle(), tr("Close without adding your comment?"),
                                                 QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard) {
        return;
    }
    PdmListDialog::reject();
}

void PdmCommentsDialog::Add() {
    const auto marks = Selected() ? std::string() : ToText(picture_->Marks()); // Of someone else, if a comment is selected
    const auto text = text_->toPlainText().trimmed().toStdString();
    Load<std::vector<Note>>(
        [file = file_.id, version = Version(), text, marks](PdmSession::Access& access) {
            access.client->AddNote(file, version, text, marks);
            return access.client->Notes({file});
        },
        [this](const std::vector<Note>& notes) {
            text_->clear(); // Only now, so that nothing is lost when the vault cannot be reached
            draws_->setChecked(false);
            picture_->SetDrawing(false);
            table_->clearSelection();
            picture_->SetMarks({picture_->Marks().page, {}});
            Show(notes);
        },
        tr("Added the comment."));
}

} // namespace spark3d::ui::desktop
