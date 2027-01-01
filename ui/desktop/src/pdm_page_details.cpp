// What the page of Spark Vault shows about the selected file.
#include "pdm_page.hpp"

#include "file_preview.hpp"
#include "pdm_copies.hpp"
#include "pdm_instructions.hpp"
#include "pdm_page_parts.hpp"
#include "pdm_structure.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QLocale>
#include <QMouseEvent>
#include <QTableWidget>
#include <QTimer>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using namespace services::pdm;

namespace {

constexpr std::int64_t kMostForPreview = 100 * 1024 * 1024; // Bytes, of a file and all its parts

QString SizeText(std::int64_t bytes) { return QLocale().formattedDataSize(bytes); }

} // namespace

void PdmPage::ClearDetails() {
    details_.reset();
    instructions_->Clear();
    for (auto* table : {properties_, versions_, uses_, usedIn_, history_}) {
        table->setRowCount(0);
    }
}

void PdmPage::ShowDetails() {
    const auto selected = Selected();
    const int number = ++asked_;
    if (selected.size() != 1) {
        ClearDetails();
        return;
    }
    session_.Run<FileDetails>(
        {}, [id = selected.front()->file.id](PdmSession::Access& access) { return access.client->Details(id); },
        [this, number](const FileDetails& details) {
            if (number == asked_) {
                Show(details);
            }
        },
        [this, number](const Problem& problem) {
            if (number == asked_) {
                ClearDetails();
                Fail(problem);
            }
        });
}

bool PdmPage::eventFilter(QObject* watched, QEvent* event) {
    if (watched == table_->viewport() && table_->viewport()->hasMouseTracking() &&
        (event->type() == QEvent::MouseMove || event->type() == QEvent::Leave)) {
        Id now = 0;
        if (event->type() == QEvent::MouseMove) {
            const auto* mouse = static_cast<const QMouseEvent*>(event);
            const auto at = table_->indexAt(mouse->position().toPoint());
            now = mouse->buttons() == Qt::NoButton && at.isValid() ? at.siblingAtColumn(kName).data(kIdRole).toLongLong() : Id{0};
        }
        if (now != pointed_) {
            pointed_ = now;
            resting_->start();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void PdmPage::ShowPreview(Id file) {
    const auto selected = Selected();
    const Id wanted = file != 0 ? file : selected.size() == 1 ? selected.front()->file.id : Id{0};
    const auto row = std::ranges::find_if(rows_, [wanted](const Row& other) { return other.file.id == wanted; });
    const int number = ++previewed_;
    if (wanted == 0 || row == rows_.end()) {
        previewOf_ = 0;
        preview_->Say({}, rows_.empty() ? QString() : tr("Select a file to see it here."));
        return;
    }
    const QString name = Q(row->file.name);
    const bool isNew = wanted != previewOf_;
    previewOf_ = wanted;
    if (row->file.deleted) {
        preview_->Say(name, tr("Restore the file to see it."));
        return;
    }
    if (!HasPreview(name)) {
        preview_->Say(name, tr("There is no preview for this kind of file."));
        return;
    }
    if (isNew) {
        preview_->Say(name, tr("Getting the file..."));
    }
    struct Found {
        QString key;
        std::vector<FetchItem> list;
        std::int64_t size = 0;
    };
    const auto fail = [this, number, name](const Problem& problem) {
        if (number == previewed_) {
            preview_->Say(name, tr("No preview. %1").arg(QString::fromUtf8(problem.what())));
        }
    };
    session_.Run<Found>(
        {},
        [wanted](PdmSession::Access& access) {
            Found found;
            found.list = access.client->FetchList({wanted});
            QCryptographicHash all(QCryptographicHash::Sha256);
            for (const auto& item : found.list) {
                all.addData(QByteArray::fromStdString(item.path + '\n' + item.content + '\n'));
                found.size += item.size;
            }
            found.key = QString::fromLatin1(all.result().toHex());
            return found;
        },
        [this, number, name, fail](const Found& found) {
            if (number != previewed_ || preview_->ShowKnown(name, found.key)) {
                return;
            }
            if (found.list.empty() || found.size > kMostForPreview) {
                preview_->Say(name, tr("This is too large for a preview. Open it to see it."));
                return;
            }
            session_.Run<PdmCopies>(
                {},
                [list = found.list](PdmSession::Access& access) { return CopyAside(*access.files, list); },
                [this, number, name, key = found.key](const PdmCopies& copies) {
                    if (number == previewed_) {
                        preview_->Make(name, key, copies);
                    }
                },
                fail);
        },
        fail);
}

void PdmPage::Show(const FileDetails& details) {
    const auto fill = [](QTableWidget* table, std::size_t count, const auto& row) {
        table->setRowCount(static_cast<int>(count));
        for (int i = 0; i < table->rowCount(); ++i) {
            int column = 0;
            for (auto* item : row(static_cast<std::size_t>(i))) {
                table->setItem(i, column++, item);
            }
        }
    };
    using Cells = std::vector<QTableWidgetItem*>;
    const int shown = versions_->currentRow() >= 0 && details_ && details_->file.id == details.file.id
                          ? versions_->item(versions_->currentRow(), 0)->data(Qt::DisplayRole).toInt()
                          : 0;
    details_ = details;
    instructions_->Show(details);
    const auto& file = details_->file;
    std::vector<std::pair<QString, QString>> facts{{tr("Path in the vault"), Q(file.path)}};
    const auto here = [this](const std::string& path) {
        const QString copy = HerePath(path);
        const QString place = QDir::toNativeSeparators(copy);
        return QFileInfo::exists(copy) ? place : tr("%1 (not on this device yet)").arg(place);
    };
    facts.emplace_back(tr("File on this device"), here(file.path));
    facts.emplace_back(tr("Size"), SizeText(file.size));
    for (const auto& [name, value] : file.properties) {
        facts.emplace_back(Q(name), Q(value));
    }
    if (!details_->releases.empty()) { // The newest comes first.
        const auto& release = details_->releases.front();
        QStringList names;
        for (const auto& made : release.files) {
            names << Q(made.name);
        }
        facts.emplace_back(tr("Files for production"), names.isEmpty() ? tr("None for revision %1").arg(Q(release.revision)) : names.join(QStringLiteral(", ")));
    }
    for (const auto& part : details_->uses) {
        facts.emplace_back(tr("Uses %1").arg(Q(part.path).section(QLatin1Char('/'), -1)), here(part.path));
    }
    fill(properties_, facts.size(), [&](std::size_t i) {
        Cells cells{Cell(facts[i].first), Cell(facts[i].second)};
        cells[0]->setToolTip(facts[i].first);
        cells[1]->setToolTip(facts[i].second); // Paths can be longer than the column.
        return cells;
    });
    fill(versions_, details_->versions.size(), [&](std::size_t i) {
        const auto& version = details_->versions[i];
        return Cells{Number(version.number), Cell(Q(version.revision) + (version.released ? tr(" (released)") : QString())), Cell(When(version.time)),
                     Cell(Q(version.author)), Cell(SizeText(version.size)), Cell(Q(version.comment))};
    });
    for (int i = 0; i < versions_->rowCount(); ++i) {
        if (versions_->item(i, 0)->data(Qt::DisplayRole).toInt() == shown) {
            versions_->selectRow(i);
        }
    }
    for (auto [table, links] : {std::pair{uses_, &details_->uses}, std::pair{usedIn_, &details_->usedIn}}) {
        fill(table, links->size(), [&, list = links](std::size_t i) {
            const auto& link = (*list)[i];
            Cells cells{Cell(Q(link.path)), Number(link.version), Number(link.latest), Cell(Q(link.revision)), Cell(StateText(link.state)),
                        Cell(QuantityText(link.quantity))};
            if (list == &details_->uses) {
                cells.push_back(Cell(FollowText(link)));
            }
            return cells;
        });
    }
    fill(history_, details_->history.size(), [&](std::size_t i) {
        const auto& event = details_->history[i];
        return Cells{Cell(When(event.time)), Cell(Q(event.user)), Cell(Q(event.action)), Cell(Q(event.detail))};
    });
    emit StateChanged();
}

} // namespace spark3d::ui::desktop
