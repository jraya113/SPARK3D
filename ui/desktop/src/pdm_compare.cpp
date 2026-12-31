// Compare Versions in the parts list of the Spark Vault tab.
#include "pdm_compare.hpp"

#include "pdm_export.hpp"
#include "pdm_structure.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

enum Column { kName, kChange, kQuantityBefore, kQuantityAfter, kVersionBefore, kVersionAfter, kNumber, kColumns };

QString Q(const std::string& text) { return QString::fromStdString(text); }

QString ChangeOf(const Difference& one) {
    if (!one.before) {
        return QObject::tr("New");
    }
    if (!one.after) {
        return QObject::tr("Gone");
    }
    if (one.before->total == one.after->total) {
        return QObject::tr("Other version");
    }
    return one.before->version == one.after->version ? QObject::tr("Other quantity") : QObject::tr("Other quantity and version");
}

} // namespace

PdmCompareList::PdmCompareList(PdmSession& session, Id assembly, bool mayStore, QWidget* parent)
    : QWidget(parent), session_(session), assembly_(assembly), mayStore_(mayStore) {
    auto* column = new QVBoxLayout(this);
    auto* choices = new QHBoxLayout;
    const auto add = [&](const char* name, const QString& label) {
        auto* box = new QComboBox(this);
        box->setObjectName(QString::fromLatin1(name));
        auto* text = new QLabel(label, this);
        text->setBuddy(box);
        choices->addWidget(text);
        choices->addWidget(box, 1);
        connect(box, &QComboBox::currentIndexChanged, this, &PdmCompareList::Compare);
        return box;
    };
    before_ = add("pdmCompareBefore", tr("From"));
    after_ = add("pdmCompareAfter", tr("To"));
    column->addLayout(choices);
    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("pdmCompareList"));
    list_->setHeaderLabels({tr("Name"), tr("Change"), tr("Quantity before"), tr("Quantity after"), tr("Version before"), tr("Version after"), tr("Part number")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    column->addWidget(list_, 1);
    auto* row = new QHBoxLayout;
    export_ = new QPushButton(tr("Export..."), this);
    export_->setObjectName(QStringLiteral("pdmCompareExport"));
    export_->setAutoDefault(false);
    export_->setEnabled(false);
    connect(export_, &QPushButton::clicked, this, &PdmCompareList::Export);
    row->addWidget(export_);
    state_ = new QLabel(this);
    state_->setObjectName(QStringLiteral("pdmCompareState"));
    state_->setTextFormat(Qt::PlainText);
    state_->setWordWrap(true);
    row->addWidget(state_, 1);
    column->addLayout(row);
}

void PdmCompareList::Start() {
    if (isStarted_) {
        return;
    }
    isStarted_ = true;
    state_->setText(tr("Reading the vault..."));
    const QPointer<PdmCompareList> self(this);
    session_.Run<std::vector<VersionInfo>>(
        {}, [assembly = assembly_](PdmSession::Access& access) { return access.client->Details(assembly).versions; },
        [self](const std::vector<VersionInfo>& versions) {
            if (self) {
                self->Offer(versions);
            }
        },
        [self](const PdmSession::Problem& problem) {
            if (self) {
                self->isStarted_ = false;
                self->Fail(problem);
            }
        });
}

void PdmCompareList::Offer(const std::vector<VersionInfo>& versions) {
    {
        const QSignalBlocker quietBefore(before_);
        const QSignalBlocker quietAfter(after_);
        for (const auto& version : versions) {
            const QString text = (version.released ? tr("Version %1, revision %2, released") : tr("Version %1, revision %2")).arg(version.number).arg(Q(version.revision));
            before_->addItem(text, version.number);
            after_->addItem(text, version.number);
        }
        int before = std::min(1, before_->count() - 1);
        for (int i = 1; i < static_cast<int>(versions.size()); ++i) {
            if (versions[static_cast<std::size_t>(i)].released) { // The last one that was approved says more than the one before.
                before = i;
                break;
            }
        }
        before_->setCurrentIndex(before);
        after_->setCurrentIndex(0);
    }
    Compare();
}

void PdmCompareList::Compare() {
    list_->clear();
    export_->setEnabled(false);
    state_->setText(tr("Reading the vault..."));
    const QPointer<PdmCompareList> self(this);
    const int visit = ++visit_;
    session_.Run<std::vector<Difference>>(
        {},
        [assembly = assembly_, mayStore = mayStore_, before = before_->currentData().toInt(), after = after_->currentData().toInt()](PdmSession::Access& access) {
            return CompareLists(access.files->PartsList(assembly, before, mayStore), access.files->PartsList(assembly, after, mayStore));
        },
        [self, visit](const std::vector<Difference>& differences) {
            if (self && visit == self->visit_) {
                self->Show(differences);
            }
        },
        [self, visit](const PdmSession::Problem& problem) {
            if (self && visit == self->visit_) {
                self->Fail(problem);
            }
        });
}

void PdmCompareList::Show(const std::vector<Difference>& differences) {
    for (const auto& one : differences) {
        const auto& shown = one.after ? *one.after : *one.before;
        auto* line = new QTreeWidgetItem(list_);
        line->setText(kName, shown.file == 0 ? StandardPartName(shown.path) : Q(shown.path).section(QLatin1Char('/'), -1));
        line->setToolTip(kName, Q(shown.path));
        line->setText(kChange, ChangeOf(one));
        if (one.before) {
            line->setText(kQuantityBefore, QuantityText(one.before->total));
        }
        if (one.after) {
            line->setText(kQuantityAfter, QuantityText(one.after->total));
        }
        if (shown.file != 0) {
            line->setText(kVersionBefore, one.before ? QString::number(one.before->version) : QString());
            line->setText(kVersionAfter, one.after ? QString::number(one.after->version) : QString());
        }
        if (const auto number = shown.properties.find(kNumberProperty); number != shown.properties.end()) {
            line->setText(kNumber, Q(number->second));
        }
    }
    for (int column = 0; column < kColumns; ++column) {
        list_->resizeColumnToContents(column);
    }
    export_->setEnabled(!differences.empty());
    state_->setText(differences.empty() ? tr("Both versions have the same parts.") : tr("Quantities are those in the whole assembly. Parts that are the same are not listed."));
}

void PdmCompareList::Fail(const PdmSession::Problem& problem) {
    state_->setText(QString::fromUtf8(problem.what()));
}

void PdmCompareList::Export() {
    if (const QString said = SaveTable(*this, tr("Changed parts"), RowsOf(*list_), {kQuantityBefore, kQuantityAfter, kVersionBefore, kVersionAfter}); !said.isEmpty()) {
        state_->setText(said);
    }
}

} // namespace spark3d::ui::desktop
