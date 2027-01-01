#include "building_team.hpp"

#include "building_table.hpp"
#include "building_vault.hpp"
#include "parameter_dialog.hpp"
#include "pdm_page.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcDocument;

namespace {

constexpr int kId = Qt::UserRole;
constexpr int kTries = 5; // When someone else is faster

QString TextFrom(const std::string& text) {
    return QString::fromStdString(text);
}

} // namespace

BuildingTeam::BuildingTeam(Host host, QObject* parent) : QObject(parent), host_(std::move(host)) {
}

std::optional<bim::SharedPlace> BuildingTeam::Place() const {
    const auto* building = host_.building();
    return building ? bim::SharedPlaceOf(*building) : std::nullopt;
}

void BuildingTeam::Show() {
    auto& vault = host_.vault();
    if (!vault.IsConnected()) {
        vault.ConnectFor([this]() { ParameterDialog::RunCommand(this, [this]() { Show(); }); });
        return;
    }
    const auto place = Place();
    if (!place) {
        ShowStart();
    } else if (place->vault != vault.VaultId()) {
        host_.refuse(tr("This building is shared in another vault. Connect to that one first."));
    } else {
        ShowAreas();
    }
}

void BuildingTeam::ShowStart() {
    std::vector<services::pdm::FileInfo> files;
    if (host_.vault().Wait(tr("Looking for buildings"), [&](PdmSession::Access& access) { files = building_vault::List(access); })) {
        return; // The page of the vault has said why.
    }
    const auto* building = host_.building();
    ParameterDialog panel(tr("Work Together"), ParameterDialog::HostOr(host_.window));
    auto* way = panel.AddChoice(QStringLiteral("teamWay"), tr("Start with:"), {tr("Share this building"), tr("Join a building in the vault")});
    auto* name = panel.AddText(QStringLiteral("teamName"), tr("Its name in the vault:"), building ? TextFrom(building->ProjectName()) : QString());
    auto* table = AddTable(panel, "teamBuildings", {tr("Building"), tr("Changed by")});
    for (const auto& file : files) {
        auto* row = new QTreeWidgetItem(table, {TextFrom(file.path), TextFrom(file.changedBy)});
        row->setData(0, kId, QVariant::fromValue<qlonglong>(file.id));
    }
    table->setCurrentItem(table->topLevelItem(0));
    FitColumns(table);
    panel.SetEntryShown(way, 0, building != nullptr);
    const auto show = [&]() {
        const bool shares = way->currentIndex() == 0;
        panel.SetShown(name, shares);
        table->setVisible(!shares);
        panel.SetHint(shares ? tr("Everyone who may change files in the vault can join it then.")
                             : tr("The building comes into this document. You work in your own copy, and Synchronize joins the changes."));
        panel.FitSoon();
    };
    connect(way, &QComboBox::currentIndexChanged, &panel, show);
    way->setCurrentIndex(building ? 0 : 1);
    show();
    panel.SetCheck([&]() {
        const bool shares = way->currentIndex() == 0;
        return shares ? (name->text().trimmed().isEmpty() ? tr("Type a name.") : QString()) : (table->currentItem() ? QString() : tr("There is no building in the vault yet."));
    });
    if (!panel.Run()) {
        return;
    }
    const bool shares = way->currentIndex() == 0;
    if (!shares && building &&
        QMessageBox::question(ParameterDialog::HostOr(host_.window), tr("Work Together"),
                              tr("This takes the place of the building in this document. Undo brings it back.")) != QMessageBox::Yes) {
        return;
    }
    if (shares ? Share(name->text().trimmed()) : Join(table->currentItem()->data(0, kId).toLongLong())) {
        ParameterDialog::RunCommand(this, [this]() { Show(); }); // Goes on with the levels.
    }
}

bool BuildingTeam::Share(const QString& name) {
    auto& vault = host_.vault();
    auto building = *host_.building();
    services::pdm::FileInfo added;
    if (vault.Wait(tr("Sharing the building"), [&](PdmSession::Access& access) { added = building_vault::Add(access, name.toStdString(), building); })) {
        return false;
    }
    bim::SetSharedPlace(building, bim::SharedPlace{vault.VaultId(), added.id, added.version, vault.UserName()});
    vault.ReloadSoon();
    return host_.storeFromVault(std::move(building), tr("Shared the building as %1.").arg(TextFrom(added.path)));
}

bool BuildingTeam::Join(std::int64_t file) {
    auto& vault = host_.vault();
    building_vault::Newest newest;
    if (vault.Wait(tr("Getting the building"), [&](PdmSession::Access& access) { newest = building_vault::Fetch(access, file, 0); })) {
        return false;
    }
    bim::SetSharedPlace(newest.theirs, bim::SharedPlace{vault.VaultId(), file, newest.version, vault.UserName()});
    return host_.storeFromVault(std::move(newest.theirs), tr("Joined the building."));
}

BuildingTeam::Outcome BuildingTeam::Synchronize(const Edit& edit) {
    auto& vault = host_.vault();
    const auto place = Place();
    if (!place) {
        return {{}, tr("This copy is no longer shared.")};
    }
    const auto mine = *host_.building();
    std::set<std::string> takeTheirs;
    std::set<std::string> decided;
    for (int i = 0; i < kTries; ++i) {
        building_vault::Newest newest;
        if (const auto problem = vault.Wait(tr("Getting the changes"), [&](PdmSession::Access& access) { newest = building_vault::Fetch(access, place->file, place->version); })) {
            return {{}, *problem};
        }
        // Where this copy came from is not a change.
        const auto own = bim::WithoutTeam(mine, false);
        auto merged = bim::MergeBuildings(newest.base, own, newest.theirs, takeTheirs);
        std::vector<bim::MergeConflict> open;
        std::copy_if(merged.conflicts.begin(), merged.conflicts.end(), std::back_inserter(open), [&](const auto& each) { return !decided.contains(each.id); });
        if (!open.empty()) {
            if (!Decide(open, takeTheirs)) {
                return {tr("Nothing has changed."), {}};
            }
            for (const auto& each : open) {
                decided.insert(each.id);
            }
            merged = bim::MergeBuildings(newest.base, own, newest.theirs, takeTheirs);
        }
        QString refusal;
        bool isEdited = false;
        if (edit) {
            const auto done = edit(merged.building);
            isEdited = done.ok;
            refusal = TextFrom(done.error);
        }
        int version = newest.version;
        if (merged.sent > 0 || isEdited) {
            const std::string comment = isEdited && merged.sent == 0 ? "Work areas" : std::to_string(merged.sent) + (merged.sent == 1 ? " change" : " changes");
            if (const auto problem = vault.Wait(tr("Sending the changes"), [&](PdmSession::Access& access) { version = building_vault::Store(access, place->file, newest.version, merged.building, comment); })) {
                return {{}, *problem};
            }
            if (version == 0) {
                continue; // Someone was faster, and their changes come first.
            }
            vault.ReloadSoon();
        }
        bim::SetSharedPlace(merged.building, bim::SharedPlace{place->vault, place->file, version, vault.UserName()});
        const bool isAny = merged.received + merged.sent > 0;
        const QString came = merged.received == 1 ? tr("1 change came from the others, and %2 went to them.") : tr("%1 changes came from the others, and %2 went to them.").arg(merged.received);
        const QString message = isAny ? came.arg(merged.sent)
                                      : isEdited ? tr("The others can see this now.") : tr("Everything is up to date.");
        if (!isAny && !isEdited && version == place->version && vault.UserName() == place->person) {
            return {message, refusal};
        }
        if (!host_.storeFromVault(std::move(merged.building), message)) {
            return {{}, tr("The document could not take the changes.")};
        }
        return {message, refusal};
    }
    return {{}, tr("Others are storing changes all the time. Try again in a minute.")};
}

bool BuildingTeam::Decide(const std::vector<bim::MergeConflict>& conflicts, std::set<std::string>& takeTheirs) const {
    QDialog dialog(ParameterDialog::HostOr(host_.window));
    dialog.setObjectName(QStringLiteral("teamConflicts"));
    dialog.setWindowTitle(tr("Both Have Changed This"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = new QLabel(tr("You and someone else have changed the same things in different ways. Check those where the version of the others counts. Yours stays for the rest."), &dialog);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* table = new QTreeWidget(&dialog);
    table->setObjectName(QStringLiteral("conflicts"));
    table->setHeaderLabels({tr("Take theirs"), tr("What"), tr("Yours"), tr("Theirs")});
    table->setMinimumSize(640, 260);
    layout->addWidget(table);
    // One decision for all that is different in a part
    std::map<std::string, QTreeWidgetItem*> parts;
    for (const auto& each : conflicts) {
        auto*& part = parts[each.id];
        if (!part) {
            part = new QTreeWidgetItem(table, {TextFrom(each.name)});
            part->setFirstColumnSpanned(true); // The whole name
            part->setCheckState(0, Qt::Unchecked);
            part->setData(0, kId, TextFrom(each.id));
        }
        new QTreeWidgetItem(part, {QString(), tr(each.what.c_str()), tr(each.mine.c_str()), tr(each.theirs.c_str())});
    }
    table->expandAll();
    FitColumns(table);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    for (const auto& [id, part] : parts) {
        if (part->checkState(0) == Qt::Checked) {
            takeTheirs.insert(id);
        }
    }
    return true;
}

/// The panel for the areas of the people who work together
class AreaPanel {
public:
    explicit AreaPanel(BuildingTeam& team) : team_(team) {}

    void Run();

private:
    void BuildPanel();
    void Update();
    void List();
    /// Others have to know at once who has taken what.
    void Exchange(const BuildingTeam::Edit& edit);
    void Change(const BuildingTeam::Edit& edit, const QString& message);

    BuildingTeam& team_;
    ParameterDialog panel_{BuildingTeam::tr("Work Together"), ParameterDialog::HostOr(team_.host_.window)};
    QPushButton* synchronize_ = nullptr;
    QTreeWidget* table_ = nullptr;
    QPushButton* take_ = nullptr;
    QPushButton* giveBack_ = nullptr;
    QPushButton* put_ = nullptr;
    QPushButton* remove_ = nullptr;
    QLineEdit* name_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* leave_ = nullptr;
    std::string me_;
    std::string current_;
    QString told_; // What the last exchange did
    std::vector<bim::WorkArea> areas_;
};

void AreaPanel::Run() {
    BuildPanel();
    QObject::connect(table_, &QTreeWidget::currentItemChanged, &panel_, [&](QTreeWidgetItem* row) {
        current_ = row ? row->data(0, kId).toString().toStdString() : std::string();
        Update();
    });
    QObject::connect(synchronize_, &QPushButton::clicked, &panel_, [&]() { Exchange({}); });
    QObject::connect(take_, &QPushButton::clicked, &panel_,
                     [&]() { Exchange([&](IfcDocument& building) { return bim::TakeWorkArea(building, current_, me_); }); });
    QObject::connect(giveBack_, &QPushButton::clicked, &panel_, [&]() {
        const auto area = std::find_if(areas_.begin(), areas_.end(), [&](const auto& each) { return each.id == current_; });
        if (area->takenBy != me_ &&
            QMessageBox::question(&panel_, BuildingTeam::tr("Give Back"),
                                  BuildingTeam::tr("%1 has taken this and may still be working on it. Give it back all the same?")
                                      .arg(TextFrom(area->takenBy))) != QMessageBox::Yes) {
            return;
        }
        Exchange([&](IfcDocument& building) { return bim::TakeWorkArea(building, current_, {}); });
    });
    QObject::connect(put_, &QPushButton::clicked, &panel_, [&]() {
        if (const auto parts = team_.host_.selected(); parts.empty()) {
            panel_.SetMessage(BuildingTeam::tr("Select parts of the building first."));
        } else {
            Change([&](IfcDocument& building) { return bim::PutIntoWorkArea(building, parts, current_); },
                   BuildingTeam::tr("Changed the work area of %1 parts.").arg(parts.size()));
        }
    });
    QObject::connect(remove_, &QPushButton::clicked, &panel_, [&]() {
        Change([&](IfcDocument& building) { return bim::RemoveWorkArea(building, current_); },
               BuildingTeam::tr("Deleted the work area. Its parts stay."));
    });
    QObject::connect(add_, &QPushButton::clicked, &panel_, [&]() {
        Change([&](IfcDocument& building) {
            const auto made = bim::AddWorkArea(building, name_->text().trimmed().toStdString());
            current_ = made ? made.value : current_;
            return made ? bim::Result<bool>::Success(true) : bim::Result<bool>::Failure(made.error);
        },
               BuildingTeam::tr("Added a work area."));
    });
    QObject::connect(leave_, &QPushButton::clicked, &panel_, [&]() {
        if (team_.host_.storeFromVault(bim::WithoutTeam(*team_.host_.building(), true),
                                       BuildingTeam::tr("This copy is no longer shared. Undo brings that back."))) {
            panel_.reject();
        }
    });
    List();
    panel_.OnlyClose();
    static_cast<void>(panel_.Run());
}

void AreaPanel::BuildPanel() {
    synchronize_ = panel_.AddButton(QStringLiteral("synchronize"), BuildingTeam::tr("Synchronize"));
    table_ = AddTable(panel_, "workAreas", {BuildingTeam::tr("Level or work area"), BuildingTeam::tr("Parts"), BuildingTeam::tr("Taken by")});
    take_ = panel_.AddButton(QStringLiteral("takeArea"), BuildingTeam::tr("Take"));
    giveBack_ = panel_.AddButton(QStringLiteral("giveBackArea"), BuildingTeam::tr("Give Back"));
    put_ = panel_.AddButton(QStringLiteral("putIntoArea"), BuildingTeam::tr("Put Selected Parts In"));
    remove_ = panel_.AddButton(QStringLiteral("deleteArea"), BuildingTeam::tr("Delete Work Area"));
    name_ = panel_.AddText(QStringLiteral("areaName"), BuildingTeam::tr("New work area:"), {});
    name_->setPlaceholderText(BuildingTeam::tr("Such as Facade"));
    add_ = panel_.AddButton(QStringLiteral("addArea"), BuildingTeam::tr("Add Work Area"));
    leave_ = panel_.AddButton(QStringLiteral("stopSharing"), BuildingTeam::tr("Stop Sharing Here"));
    me_ = team_.host_.vault().UserName();
}

void AreaPanel::Update() {
    const auto area = std::find_if(areas_.begin(), areas_.end(), [&](const auto& each) { return each.id == current_; });
    const bool isAny = area != areas_.end();
    take_->setEnabled(isAny && area->takenBy.empty());
    giveBack_->setEnabled(isAny && !area->takenBy.empty());
    put_->setEnabled(isAny && !area->isLevel);
    remove_->setEnabled(isAny && !area->isLevel && area->takenBy.empty());
}

void AreaPanel::List() {
    {
        const QSignalBlocker quiet(table_);
        table_->clear();
        areas_ = bim::WorkAreasOf(*team_.host_.building());
        for (const auto& area : areas_) {
            auto* row = new QTreeWidgetItem(
                table_, {TextFrom(area.name), QString::number(area.parts),
                         area.takenBy == me_ && !me_.empty() ? BuildingTeam::tr("You") : TextFrom(area.takenBy)});
            row->setData(0, kId, TextFrom(area.id));
            if (area.id == current_) {
                table_->setCurrentItem(row);
            }
        }
    }
    FitColumns(table_);
    const auto place = team_.Place();
    const QString version =
        place ? BuildingTeam::tr("You have version %1. Others see your changes after Synchronize.").arg(place->version)
              : QString();
    panel_.SetHint(told_.isEmpty() ? version : told_ + QLatin1Char('\n') + version);
    Update();
}

void AreaPanel::Exchange(const BuildingTeam::Edit& edit) {
    panel_.setEnabled(false);
    const auto outcome = team_.Synchronize(edit);
    panel_.setEnabled(true);
    panel_.SetMessage(outcome.problem);
    told_ = outcome.told;
    if (team_.Place()) {
        List();
    }
}

void AreaPanel::Change(const BuildingTeam::Edit& edit, const QString& message) {
    auto building = *team_.host_.building();
    const auto done = edit(building);
    panel_.SetMessage(done ? QString() : TextFrom(done.error));
    if (done && team_.host_.store(std::move(building), message)) {
        List();
    }
}

void BuildingTeam::ShowAreas() {
    AreaPanel(*this).Run();
}

} // namespace spark3d::ui::desktop
