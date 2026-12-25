#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "settings.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/recognition/shape_signature.hpp"
#include "theme.hpp"
#ifdef SPARK3D_HAS_PDM
#include "pdm_page.hpp"
#endif

#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using recognition::ShapeSignature;

namespace {

constexpr const char* kFolderSetting = "findSimilar/folder";
constexpr uint kStackSize = 64 * 1024 * 1024; // Reading a model can go deep.
const char* const kNoShape = "shape1 none";   // For a file that cannot be compared, such as an assembly

struct Candidate {
    QString place;             // The path to show
    std::int64_t vaultFile = 0;
    ShapeSignature signature;
};

/// The kinds of files that have exact shapes, in small letters.
QStringList Endings() {
    return {QStringLiteral(".spark"), QStringLiteral(".sparks"), QStringLiteral(".spark3d"), QStringLiteral(".step"), QStringLiteral(".stp"), QStringLiteral(".iges"), QStringLiteral(".igs"), QStringLiteral(".brep")};
}

/// Runs on a thread of its own. Reads nothing but this file.
std::string DescribeFile(const std::filesystem::path& path) {
    kernel::Result<kernel::Shape> shape;
    const QString name = QString::fromStdU16String(path.filename().u16string());
    if (IsModelFile(name)) {
        shape = document::ReadPartShape(path);
    } else if (const auto read = io::ReadExactFile(path)) {
        std::vector<kernel::Shape> parts;
        for (const auto& part : read.value.roots) {
            parts.push_back(part.shape);
        }
        shape = kernel::MakeCompound(parts);
    }
    if (!shape) {
        return kNoShape;
    }
    const auto made = recognition::DescribeShape(shape.value);
    return made ? recognition::ToText(made.value) : std::string(kNoShape);
}

class SimilarDialog final : public QDialog {
public:
    SimilarDialog(ShapeSignature wanted, const QString& what, QString own, QWidget* parent)
        : QDialog(parent), wanted_(std::move(wanted)), own_(std::move(own)) {
        setObjectName(QStringLiteral("findSimilarDialog"));
        setWindowTitle(tr("Find Similar"));
        resize(680, 520);
        auto* column = new QVBoxLayout(this);
        auto* form = new QFormLayout;
        column->addLayout(form);
        form->addRow(tr("Shape"), new QLabel(what, this));
        where_ = new QComboBox(this);
        where_->setObjectName(QStringLiteral("similarWhere"));
        form->addRow(tr("Search in"), where_);
        folderRow_ = new QWidget(this);
        auto* line = new QHBoxLayout(folderRow_);
        line->setContentsMargins(0, 0, 0, 0);
        folder_ = new QLineEdit(QDir::toNativeSeparators(Settings().value(kFolderSetting, QDir::homePath()).toString()), folderRow_);
        folder_->setObjectName(QStringLiteral("similarFolder"));
        line->addWidget(folder_, 1);
        auto* browse = new QPushButton(tr("Browse..."), folderRow_);
        browse->setAutoDefault(false);
        line->addWidget(browse);
        form->addRow(tr("Folder"), folderRow_);
        least_ = new QSpinBox(this);
        least_->setObjectName(QStringLiteral("similarLeast"));
        least_->setRange(30, 100);
        least_->setValue(75);
        least_->setSuffix(QStringLiteral(" %"));
        form->addRow(tr("Show from"), least_);

        table_ = new QTableWidget(0, 4, this);
        table_->setObjectName(QStringLiteral("similarFiles"));
        table_->setHorizontalHeaderLabels({tr("Similar"), tr("File"), tr("Size"), tr("Folder")});
        table_->verticalHeader()->hide();
        table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
        table_->setColumnWidth(0, 70);
        table_->setColumnWidth(1, 200);
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::SingleSelection);
        table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        column->addWidget(table_, 1);
        state_ = new QLabel(tr("Finds parts of the same form, also when they are larger, smaller or mirrored."), this);
        state_->setObjectName(QStringLiteral("similarState"));
        state_->setTextFormat(Qt::PlainText);
        state_->setWordWrap(true);
        column->addWidget(state_);
        auto* row = new QHBoxLayout;
        search_ = new QPushButton(tr("Search"), this);
        search_->setObjectName(QStringLiteral("similarSearch"));
        search_->setDefault(true);
        search_->ensurePolished();
        search_->setMinimumWidth(search_->sizeHint().width()); // Stop is shorter, and the button must not jump.
        open_ = new QPushButton(tr("Open"), this);
        open_->setObjectName(QStringLiteral("similarOpen"));
        open_->setAutoDefault(false);
        auto* close = new QPushButton(tr("Close"), this);
        close->setAutoDefault(false);
        row->addWidget(search_);
        row->addStretch();
        row->addWidget(open_);
        row->addWidget(close);
        column->addLayout(row);

        connect(browse, &QPushButton::clicked, this, [this]() {
            const QString folder = files::ExistingDirectory(this, tr("Search in"), folder_->text());
            if (!folder.isEmpty()) {
                folder_->setText(QDir::toNativeSeparators(folder));
            }
        });
        connect(where_, &QComboBox::currentIndexChanged, this, [this]() { folderRow_->setEnabled(!InVault()); });
        connect(least_, &QSpinBox::valueChanged, this, [this]() { Show(); });
        connect(search_, &QPushButton::clicked, this, [this]() { running_ ? Stop() : Start(); });
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        connect(open_, &QPushButton::clicked, this, &QDialog::accept);
        connect(table_, &QTableWidget::cellDoubleClicked, this, &QDialog::accept);
        connect(table_, &QTableWidget::itemSelectionChanged, this, &SimilarDialog::Update);
        where_->addItem(tr("A folder on this computer"));
        Update();
    }

    ~SimilarDialog() override {
        stop_ = true;
        if (thread_) {
            thread_->wait();
        }
    }

#ifdef SPARK3D_HAS_PDM
    void AddVault(PdmPage& page) {
        page_ = &page;
        where_->insertItem(0, tr("The vault %1").arg(page.VaultName()));
        where_->setCurrentIndex(0);
        connect(page_, &PdmPage::ShapeProgress, this, &SimilarDialog::Tell);
    }
#endif

    void accept() override {
        const int line = table_->currentRow();
        if (line >= 0) {
            chosen_ = shown_[static_cast<std::size_t>(line)];
            reject(); // Also stops a search that still runs
        }
    }

    void reject() override {
        if (running_) {
            Stop();
        }
        QDialog::reject();
    }

    [[nodiscard]] const std::optional<Candidate>& Chosen() const { return chosen_; }

private:
    [[nodiscard]] bool InVault() const { return where_->count() == 2 && where_->currentIndex() == 0; }

    void Update() {
        search_->setText(running_ ? tr("Stop") : tr("Search"));
        open_->setEnabled(table_->currentRow() >= 0);
        where_->setEnabled(!running_);
        folderRow_->setEnabled(!running_ && !InVault());
    }

    void Say(const QString& text, bool problem = false) {
        state_->setText(text);
        state_->setStyleSheet(problem ? QStringLiteral("color: %1").arg(CurrentTheme().error.name()) : QString());
    }

    void Tell(int done, int all) {
        if (running_) {
            Say(tr("Looking at the shapes: %1 of %2").arg(done).arg(all));
        }
    }

    void Start() {
        found_.clear();
        others_ = 0;
        Show();
        const QString folder = QDir::fromNativeSeparators(folder_->text());
        if (!InVault() && (!QDir::isAbsolutePath(folder) || !QFileInfo(folder).isDir())) {
            Say(tr("There is no such folder."), true);
            return;
        }
        running_ = true;
        stop_ = false;
        Say(tr("Looking for files..."));
        Update();
        if (InVault()) {
            SearchVault();
        } else {
            Settings().setValue(kFolderSetting, folder);
            SearchFolder(folder);
        }
    }

    void Stop() {
        stop_ = true;
#ifdef SPARK3D_HAS_PDM
        if (page_ && InVault()) {
            page_->CancelShapes();
        }
#endif
    }

    void Take(const QString& place, std::int64_t vaultFile, const std::string& text) {
        if (const auto signature = recognition::SignatureFrom(text)) {
            found_.push_back({place, vaultFile, *signature});
        } else {
            ++others_;
        }
    }

    void Finish() {
        running_ = false;
        Show();
        QString text = stop_ ? tr("Stopped. Looked at %1 files.").arg(found_.size() + others_) : tr("Looked at %1 files.").arg(found_.size() + others_);
        if (others_ > 0) {
            text += QLatin1Char(' ') + tr("%1 of them are assemblies or cannot be compared.").arg(others_);
        }
        if (table_->rowCount() == 0) {
            text += QLatin1Char(' ') + tr("None is similar enough.");
        }
        Say(text);
    }

    void SearchFolder(const QString& folder) {
        struct Work {
            std::vector<std::pair<QString, std::string>> found;
        };
        const auto work = std::make_shared<Work>();
        thread_.reset(QThread::create([this, folder, work]() {
            QStringList files;
            const QStringList endings = Endings();
            for (QDirIterator it(folder, QDir::Files | QDir::Readable, QDirIterator::Subdirectories); it.hasNext() && !stop_;) {
                const QString file = it.next();
                if (std::ranges::any_of(endings, [&](const QString& ending) { return file.endsWith(ending, Qt::CaseInsensitive); })) {
                    files.push_back(file);
                }
            }
            for (qsizetype i = 0; i < files.size() && !stop_; ++i) {
                QMetaObject::invokeMethod(this, [this, done = static_cast<int>(i), all = static_cast<int>(files.size())]() { Tell(done, all); }, Qt::QueuedConnection);
                work->found.emplace_back(files[i], DescribeFile(ToPath(files[i])));
            }
        }));
        thread_->setStackSize(kStackSize);
        connect(thread_.get(), &QThread::finished, this, [this, work]() {
            for (const auto& [file, text] : work->found) {
                if (own_.isEmpty() || QFileInfo(file) != QFileInfo(own_)) {
                    Take(file, 0, text);
                }
            }
            Finish();
        });
        thread_->start(QThread::LowPriority);
    }

    void SearchVault() {
#ifdef SPARK3D_HAS_PDM
        std::vector<std::string> endings;
        for (const auto& ending : Endings()) {
            endings.push_back(ending.toStdString());
        }
        const auto isKnown = [](const std::string& text) { return text == kNoShape || recognition::SignatureFrom(text).has_value(); };
        const QPointer<SimilarDialog> self(this);
        page_->DescribeShapes(endings, DescribeFile, isKnown,
                              [self](const std::vector<services::pdm::ShapeInfo>& shapes) {
                                  if (!self) {
                                      return;
                                  }
                                  for (const auto& shape : shapes) {
                                      const QString path = QString::fromStdString(shape.path);
                                      if (self->own_.isEmpty() || QFileInfo(self->page_->Root() + QLatin1Char('/') + path) != QFileInfo(self->own_)) {
                                          self->Take(path, shape.file, shape.shape);
                                      }
                                  }
                                  self->Finish();
                              },
                              [self](const QString& problem) {
                                  if (self && self->stop_) {
                                      self->Finish();
                                  } else if (self) {
                                      self->running_ = false;
                                      self->Update();
                                      self->Say(problem, true);
                                  }
                              });
#endif
    }

    void Show() {
        std::vector<std::pair<double, const Candidate*>> sorted;
        for (const auto& candidate : found_) {
            const double likeness = recognition::Similarity(wanted_, candidate.signature);
            if (std::floor(likeness * 100.0 + 0.5) >= least_->value()) {
                sorted.emplace_back(likeness, &candidate);
            }
        }
        std::ranges::stable_sort(sorted, std::greater{}, &std::pair<double, const Candidate*>::first);
        shown_.clear();
        table_->setRowCount(0);
        table_->setRowCount(static_cast<int>(sorted.size()));
        for (int i = 0; i < table_->rowCount(); ++i) {
            const auto& [likeness, candidate] = sorted[static_cast<std::size_t>(i)];
            shown_.push_back(*candidate);
            const QFileInfo file(candidate->place);
            const double ratio = recognition::SizeRatio(wanted_, candidate->signature);
            const QString size = std::abs(ratio - 1.0) < 0.002 ? tr("Same") : tr("%1 times").arg(QLocale().toString(ratio, 'g', 3));
            const QString folder = candidate->vaultFile != 0 ? file.path() == QLatin1String(".") ? QString() : file.path() : QDir::toNativeSeparators(file.path());
            const QStringList texts{QStringLiteral("%1 %").arg(static_cast<int>(std::floor(likeness * 100.0 + 0.5))), file.fileName(), size, folder};
            for (int c = 0; c < texts.size(); ++c) {
                auto* item = new QTableWidgetItem(texts[c]);
                item->setToolTip(texts[c].toHtmlEscaped());
                table_->setItem(i, c, item);
            }
        }
        Update();
    }

    ShapeSignature wanted_;
    QString own_; // The open document, which is left out
    std::vector<Candidate> found_;
    std::vector<Candidate> shown_; // By row of the table
    std::size_t others_ = 0;
    std::optional<Candidate> chosen_;
    bool running_ = false;
    std::atomic<bool> stop_{false};
    std::unique_ptr<QThread> thread_;
#ifdef SPARK3D_HAS_PDM
    PdmPage* page_ = nullptr;
#endif
    QComboBox* where_ = nullptr;
    QWidget* folderRow_ = nullptr;
    QLineEdit* folder_ = nullptr;
    QSpinBox* least_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* state_ = nullptr;
    QPushButton* search_ = nullptr;
    QPushButton* open_ = nullptr;
};

} // namespace

void DesktopWorkspace::OnFindSimilar() {
    if (!RequireBodies()) {
        return;
    }
    auto bodies = SelectedBodies();
    const bool isPart = bodies.empty();
    if (isPart) {
        for (const auto& body : session_.ListBodies()) {
            bodies.push_back(body.id);
        }
    }
    std::vector<kernel::Shape> shapes;
    for (const auto& body : bodies) {
        if (auto shape = session_.GetBodyShape(body)) {
            shapes.push_back(std::move(shape.value));
        }
    }
    const auto group = kernel::MakeCompound(shapes);
    const auto signature = group ? recognition::DescribeShape(group.value) : kernel::Result<ShapeSignature>::Failure(group.error);
    if (!signature) {
        Refuse(tr("The shape cannot be compared. %1.").arg(QString::fromStdString(signature.error)));
        return;
    }
    SimilarDialog dialog(signature.value, isPart ? tr("Everything in this document") : bodies.size() == 1 ? tr("The selected body") : tr("The selected bodies"),
                         isPart ? documentPath_ : QString(), this);
#ifdef SPARK3D_HAS_PDM
    if (pdmPage_ && pdmPage_->IsConnected()) {
        dialog.AddVault(*pdmPage_);
    }
#endif
    dialog.exec();
    if (const auto& chosen = dialog.Chosen()) {
#ifdef SPARK3D_HAS_PDM
        if (chosen->vaultFile != 0) {
            pdmPage_->OpenFromVault(chosen->vaultFile, chosen->place);
            return;
        }
#endif
        OpenInTab(chosen->place);
    }
}

} // namespace spark3d::ui::desktop
