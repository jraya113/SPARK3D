// Same Shape of the Spark Vault tab: finds parts that are in the vault already, before someone draws them again.
#include "pdm_same_shape.hpp"

#include "pdm_page.hpp"
#include "shape_file.hpp"
#include "spark3d/services/pdm/branches.hpp"
#include "theme.hpp"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <set>

namespace spark3d::ui::desktop {

using namespace services::pdm;
using recognition::ShapeSignature;

namespace {

constexpr int kIdRole = Qt::UserRole + 1;
constexpr double kSame = 0.99;      // Small differences come from the way that shapes are described.
constexpr double kSameSize = 0.002; // Of a length

int Percent(double likeness) { return static_cast<int>(std::floor(likeness * 100.0 + 0.5)); }

QString Q(const std::string& text) { return QString::fromStdString(text); }

} // namespace

std::vector<std::vector<std::size_t>> RepeatedShapes(const std::vector<ShapeSignature>& shapes) {
    std::vector<std::size_t> order(shapes.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::stable_sort(order, {}, [&](std::size_t i) { return shapes[i].area; });
    std::vector<bool> isTaken(shapes.size());
    std::vector<std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto& first = shapes[order[i]];
        std::vector<std::size_t> group{order[i]};
        // Only those of nearly the same area can have the same size.
        for (std::size_t j = i + 1; !isTaken[order[i]] && j < order.size() && shapes[order[j]].area <= first.area * (1.0 + 4.0 * kSameSize); ++j) {
            const auto& other = shapes[order[j]];
            if (!isTaken[order[j]] && std::abs(recognition::SizeRatio(first, other) - 1.0) <= kSameSize && recognition::Similarity(first, other) >= kSame) {
                isTaken[order[j]] = true;
                group.push_back(order[j]);
            }
        }
        if (group.size() > 1) {
            groups.push_back(std::move(group));
        }
    }
    std::ranges::stable_sort(groups, std::greater{}, [](const auto& group) { return group.size(); });
    return groups;
}

PdmSameShapeDialog::PdmSameShapeDialog(PdmPage& page, std::optional<FileInfo> wanted, QWidget* parent)
    : QDialog(parent), page_(page), wanted_(std::move(wanted)) {
    setObjectName(QStringLiteral("pdmSameShapeDialog"));
    setWindowTitle(tr("Same Shape"));
    resize(760, 520);
    Build();
    connect(&page_, &PdmPage::ShapeProgress, this, [this](int done, int all) {
        if (running_) {
            Say(tr("Looking at the shapes: %1 of %2").arg(done).arg(all));
        }
    });
    QTimer::singleShot(0, this, &PdmSameShapeDialog::Start);
}

void PdmSameShapeDialog::Build() {
    auto* column = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    column->addLayout(form);
    if (wanted_) {
        auto* name = new QLabel(Q(wanted_->path), this);
        name->setTextFormat(Qt::PlainText);
        form->addRow(tr("Shape of"), name);
        least_ = new QSpinBox(this);
        least_->setObjectName(QStringLiteral("pdmSameShapeLeast"));
        least_->setRange(30, 100);
        least_->setValue(90);
        least_->setSuffix(QStringLiteral(" %"));
        form->addRow(tr("Show from"), least_);
        connect(least_, &QSpinBox::valueChanged, this, &PdmSameShapeDialog::Show);
    } else {
        form->addRow(new QLabel(tr("Parts that are in the vault more than once, in the same size, also turned or mirrored."), this));
    }
    files_ = new QTableWidget(0, 4, this);
    files_->setObjectName(QStringLiteral("pdmSameShapeFiles"));
    files_->setHorizontalHeaderLabels({wanted_ ? tr("Similar") : tr("Group"), tr("File"), tr("Size"), tr("Folder")});
    files_->verticalHeader()->hide();
    files_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    files_->setColumnWidth(0, 80);
    files_->setColumnWidth(1, 240);
    files_->setWordWrap(false);
    files_->setSelectionBehavior(QAbstractItemView::SelectRows);
    files_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    column->addWidget(files_, 1);
    connect(files_, &QTableWidget::cellDoubleClicked, this, &QDialog::accept);
    state_ = new QLabel(this);
    state_->setObjectName(QStringLiteral("pdmSameShapeState"));
    state_->setTextFormat(Qt::PlainText);
    state_->setWordWrap(true);
    column->addWidget(state_);
    auto* row = new QHBoxLayout;
    row->addStretch();
    show_ = new QPushButton(tr("Show in the List"), this);
    show_->setObjectName(QStringLiteral("pdmSameShapeShow"));
    show_->setToolTip(tr("Shows the selected files, or all of them, in the list of the vault"));
    show_->setEnabled(false);
    auto* close = new QPushButton(tr("Close"), this);
    close->setAutoDefault(false);
    row->addWidget(show_);
    row->addWidget(close);
    column->addLayout(row);
    connect(show_, &QPushButton::clicked, this, &QDialog::accept);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
}

void PdmSameShapeDialog::Say(const QString& text, bool problem) {
    state_->setText(text);
    state_->setStyleSheet(problem ? QStringLiteral("color: %1").arg(CurrentTheme().error.name()) : QString());
}

void PdmSameShapeDialog::Start() {
    std::vector<std::string> endings;
    for (const auto& ending : ShapeFileEndings()) {
        endings.push_back(ending.toStdString());
    }
    running_ = true;
    Say(tr("Looking for files..."));
    const auto isKnown = [](const std::string& text) { return text == kNoShape || recognition::SignatureFrom(text).has_value(); };
    const QPointer<PdmSameShapeDialog> self(this);
    page_.DescribeShapes(endings, DescribeShapeFile, isKnown,
                         [self](const std::vector<ShapeInfo>& shapes) {
                             if (self) {
                                 self->running_ = false;
                                 self->Take(shapes);
                             }
                         },
                         [self](const QString& problem) {
                             if (self) {
                                 self->running_ = false;
                                 self->Say(problem, true);
                             }
                         });
}

void PdmSameShapeDialog::Take(const std::vector<ShapeInfo>& shapes) {
    for (const auto& file : shapes) {
        const bool isWanted = wanted_ && file.file == wanted_->id;
        if (!isWanted && file.path.starts_with(std::string(kBranchFolder) + "/")) {
            continue; // The files of a branch are the same as those of the main version on purpose.
        }
        if (const auto shape = recognition::SignatureFrom(file.shape)) {
            known_.push_back({file, *shape});
        } else {
            ++others_;
        }
    }
    Show();
}

void PdmSameShapeDialog::Show() {
    if (running_) {
        return;
    }
    files_->setRowCount(0);
    if (wanted_) {
        const auto own = std::ranges::find(known_, wanted_->id, [](const Known& each) { return each.file.file; });
        if (own == known_.end()) {
            Say(tr("%1 has no shape that can be compared. Choose a part.").arg(Q(wanted_->name)), true);
            return;
        }
        ShowLike(*own);
    } else {
        ShowRepeated();
    }
    show_->setEnabled(files_->rowCount() > 0);
    QString text = files_->rowCount() == 0 ? wanted_ ? tr("No other file is similar enough.") : tr("No part is there twice.") : tr("%1 files.").arg(files_->rowCount());
    if (others_ > 0) {
        text += QLatin1Char(' ') + tr("%1 files are assemblies or cannot be compared.").arg(others_);
    }
    Say(text);
}

void PdmSameShapeDialog::ShowLike(const Known& wanted) {
    std::vector<std::pair<double, const Known*>> sorted;
    for (const auto& each : known_) {
        const double likeness = recognition::Similarity(wanted.shape, each.shape);
        if (each.file.file != wanted.file.file && Percent(likeness) >= least_->value()) {
            sorted.emplace_back(likeness, &each);
        }
    }
    std::ranges::stable_sort(sorted, std::greater{}, &std::pair<double, const Known*>::first);
    for (const auto& [likeness, each] : sorted) {
        const double ratio = recognition::SizeRatio(wanted.shape, each->shape);
        Add(QStringLiteral("%1 %").arg(Percent(likeness)), *each, std::abs(ratio - 1.0) < kSameSize ? tr("Same") : tr("%1 times").arg(QLocale().toString(ratio, 'g', 3)));
    }
}

void PdmSameShapeDialog::ShowRepeated() {
    std::vector<ShapeSignature> shapes;
    for (const auto& each : known_) {
        shapes.push_back(each.shape);
    }
    int number = 0;
    for (const auto& group : RepeatedShapes(shapes)) {
        ++number;
        for (const std::size_t place : group) {
            Add(QString::number(number), known_[place], tr("Same"));
        }
    }
}

void PdmSameShapeDialog::Add(const QString& first, const Known& each, const QString& size) {
    const QString path = Q(each.file.path);
    const int row = files_->rowCount();
    files_->insertRow(row);
    const QStringList cells{first, path.section(u'/', -1), size, path.section(u'/', 0, -2)};
    for (int column = 0; column < cells.size(); ++column) {
        auto* cell = new QTableWidgetItem(cells[column]);
        cell->setData(kIdRole, QVariant::fromValue<qlonglong>(each.file.file));
        files_->setItem(row, column, cell);
    }
}

void PdmSameShapeDialog::accept() {
    std::set<Id> chosen;
    for (const auto* item : files_->selectedItems()) {
        chosen.insert(item->data(kIdRole).toLongLong());
    }
    if (chosen.empty()) {
        for (int row = 0; row < files_->rowCount(); ++row) {
            chosen.insert(files_->item(row, 0)->data(kIdRole).toLongLong());
        }
    }
    if (!chosen.empty()) {
        found_.assign(chosen.begin(), chosen.end());
        QDialog::accept();
    }
}

void PdmSameShapeDialog::reject() {
    if (running_) {
        page_.CancelShapes();
    }
    QDialog::reject();
}

} // namespace spark3d::ui::desktop
