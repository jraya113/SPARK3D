// The Building tab: linked buildings, design options, and what the view shows of them
#include "building_coordination.hpp"

#include "building_fields.hpp"
#include "building_table.hpp"
#include "file_dialogs.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/bim/building_issues.hpp"

#include <QFileInfo>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kId = Qt::UserRole;

QString TextFrom(const std::string& text) {
    return QString::fromStdString(text);
}

QString FileNameOf(const bim::LinkedBuilding& link) {
    return QFileInfo(TextFrom(link.file)).fileName();
}

/// The place and the angle of the link that is chosen in the list
struct PlaceOfLink {
    explicit PlaceOfLink(ParameterDialog& panel)
        : x(panel.AddLength(QStringLiteral("linkX"), BuildingCoordination::tr("Move along X:"), 0.0, -kFar, kFar)),
          y(panel.AddLength(QStringLiteral("linkY"), BuildingCoordination::tr("Move along Y:"), 0.0, -kFar, kFar)),
          z(panel.AddLength(QStringLiteral("linkZ"), BuildingCoordination::tr("Move up:"), 0.0, -kFar, kFar)),
          angle(panel.AddAngle(QStringLiteral("linkAngle"), BuildingCoordination::tr("Turned, counterclockwise:"), 0.0, -360.0, 360.0)) {}

    void Show(const bim::LinkedBuilding* link) const {
        const std::pair<ValueBox*, double> values[] = {
            {x, link ? link->move.x * kMm : 0.0}, {y, link ? link->move.y * kMm : 0.0}, {z, link ? link->move.z * kMm : 0.0}, {angle, link ? link->degrees : 0.0}};
        for (const auto& [box, value] : values) {
            const QSignalBlocker quiet(box);
            box->setValue(value);
            box->setEnabled(link != nullptr);
        }
    }
    void Read(bim::LinkedBuilding& link) const {
        link.move = {Meters(x), Meters(y), Meters(z)};
        link.degrees = angle->value();
    }

    ValueBox* x;
    ValueBox* y;
    ValueBox* z;
    ValueBox* angle;
};

} // namespace

BuildingCoordination::BuildingCoordination(Host host, QObject* parent) : QObject(parent), host_(std::move(host)), links_(host_.dwgProgram, this) {
    connect(&links_, &LinkedBuildings::Changed, this, [this]() { host_.redraw(); });
}

bim::Coordination BuildingCoordination::Known() const {
    return bim::ReadCoordination(host_.record());
}

bool BuildingCoordination::Keep(const bim::Coordination& all, const QString& message) {
    return host_.setRecord(bim::WriteCoordination(all), message);
}

void BuildingCoordination::AddLinks(bim::IfcDocument& building) {
    links_.SetDocument(host_.document());
    for (const auto& link : tried_ ? *tried_ : Known().links) {
        if (link.isShown) {
            links_.AddTo(building, link);
        }
    }
}

bim::IfcDocument BuildingCoordination::Counted(const bim::IfcDocument& whole) const {
    return bim::HasOtherOptions(whole) ? bim::WithOptions(whole, chosen_) : whole;
}

bim::IfcDocument BuildingCoordination::Shown(const bim::IfcDocument& whole) {
    shown_ = host_.record();
    auto shown = Counted(whole);
    if (phase_ != bim::PhaseView::Everything) {
        shown = bim::InPhase(shown, phase_);
    }
    AddLinks(shown);
    return shown;
}

std::vector<std::pair<std::string, std::string>> BuildingCoordination::OpenCollisions(const bim::IfcDocument& shown) const {
    std::vector<std::pair<std::string, std::string>> open;
    for (const auto& each : bim::FindCollisions(shown, Known())) {
        if (!each.isAccepted) {
            open.emplace_back(each.issue.elementAGlobalId, each.issue.elementBGlobalId);
        }
    }
    return open;
}

QString BuildingCoordination::FileOf(const std::string& part) const {
    for (const auto& link : Known().links) {
        if (part.find(link.id) != std::string::npos) {
            return FileNameOf(link);
        }
    }
    return {};
}

QString BuildingCoordination::AskFile(const QString& title) const {
    const QString plans = host_.dwgProgram().empty() ? QStringLiteral("*.dxf") : QStringLiteral("*.dxf *.dwg");
    return files::OpenFileName(ParameterDialog::HostOr(host_.window), title, {}, tr("Buildings (*.ifc %1 %2)").arg(ModelPatterns(), plans));
}

void BuildingCoordination::ShowLinks() {
    ParameterDialog panel(tr("Linked Buildings"), ParameterDialog::HostOr(host_.window));
    panel.SetEvaluator(host_.evaluator());
    auto* table = AddTable(panel, "linkedBuildings", {tr("File"), tr("Parts")});
    auto* add = panel.AddButton(QStringLiteral("addLink"), tr("Add File..."));
    auto* remove = panel.AddButton(QStringLiteral("removeLink"), tr("Remove"));
    auto* again = panel.AddButton(QStringLiteral("readLinks"), tr("Read Again"));
    const PlaceOfLink place(panel);
    links_.SetDocument(host_.document());
    tried_ = Known().links;
    auto& all = *tried_;
    std::string current = all.empty() ? std::string() : all.front().id;
    const auto chosen = [&]() {
        const auto found = std::find_if(all.begin(), all.end(), [&](const auto& each) { return each.id == current; });
        return found == all.end() ? nullptr : &*found;
    };
    const auto list = [&]() {
        const QSignalBlocker quiet(table);
        table->clear();
        for (const auto& link : all) {
            const auto& known = links_.Get(link.file);
            const QString state = !links_.IsThere(link.file) ? tr("The file is not there") : known.building ? QString::number(known.building->Elements().size()) : known.isReading ? tr("Reading…") : known.error;
            auto* row = new QTreeWidgetItem(table, {FileNameOf(link), state});
            row->setToolTip(0, TextFrom(link.file));
            row->setToolTip(1, state);
            row->setCheckState(0, link.isShown ? Qt::Checked : Qt::Unchecked);
            if (link.id == current) {
                table->setCurrentItem(row);
            }
        }
        FitColumns(table);
        remove->setEnabled(chosen() != nullptr);
    };
    const auto change = [&]() {
        list();
        host_.redraw();
    };
    connect(&links_, &LinkedBuildings::Changed, &panel, list);
    connect(table, &QTreeWidget::currentItemChanged, &panel, [&](QTreeWidgetItem* row) {
        const int at = row ? table->indexOfTopLevelItem(row) : -1;
        current = at < 0 ? std::string() : all.at(static_cast<std::size_t>(at)).id;
        place.Show(chosen());
        remove->setEnabled(at >= 0);
    });
    connect(table, &QTreeWidget::itemChanged, &panel, [&](QTreeWidgetItem* row) {
        all.at(static_cast<std::size_t>(table->indexOfTopLevelItem(row))).isShown = row->checkState(0) == Qt::Checked;
        host_.redraw();
    });
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        if (auto* link = chosen()) {
            place.Read(*link);
            host_.redraw();
        }
    });
    connect(add, &QPushButton::clicked, &panel, [&]() {
        const QString file = AskFile(tr("Link Building"));
        const auto linked = file.isEmpty() ? kernel::Result<QString>::Failure({}) : FileToLink(file);
        panel.SetMessage(TextFrom(linked.error));
        if (linked) {
            all.push_back({bim::NewIssueId(), links_.NameOf(linked.value)});
            current = all.back().id;
            place.Show(chosen());
            change();
        }
    });
    connect(remove, &QPushButton::clicked, &panel, [&]() {
        std::erase_if(all, [&](const auto& each) { return each.id == current; });
        current = all.empty() ? std::string() : all.front().id;
        place.Show(chosen());
        change();
    });
    connect(again, &QPushButton::clicked, &panel, [&]() {
        links_.Forget();
        change();
    });
    place.Show(chosen());
    list();
    panel.SetHint(tr("Linked buildings are shown and checked for collisions, but only their own file can change them."));
    const bool isAccepted = panel.Run();
    auto known = Known();
    const auto wanted = *std::exchange(tried_, std::nullopt);
    if (isAccepted && known.links != wanted) {
        known.links = wanted;
        Keep(known, tr("Changed the linked buildings."));
    }
    host_.redraw();
}

void BuildingCoordination::ShowOptions() {
    ParameterDialog panel(tr("Design Options"), ParameterDialog::HostOr(host_.window));
    auto* table = AddTable(panel, "designOptions", {tr("Place"), tr("Option"), tr("Parts"), tr("Main")});
    auto* show = panel.AddButton(QStringLiteral("showOption"), tr("Show"));
    auto* main = panel.AddButton(QStringLiteral("mainOption"), tr("Make Main"));
    auto* put = panel.AddButton(QStringLiteral("putIntoOption"), tr("Put Selected Parts In"));
    auto* take = panel.AddButton(QStringLiteral("takeFromOption"), tr("Always Show Selected Parts"));
    auto* remove = panel.AddButton(QStringLiteral("deleteOption"), tr("Delete with Its Parts"));
    auto* set = panel.AddText(QStringLiteral("optionSet"), tr("Place of a new option:"), {});
    set->setPlaceholderText(tr("Such as Kitchen"));
    auto* name = panel.AddText(QStringLiteral("optionName"), tr("Its name:"), {});
    name->setPlaceholderText(tr("Such as With island"));
    auto* add = panel.AddButton(QStringLiteral("addOption"), tr("Add Option"));
    std::string current;
    const auto list = [&]() {
        const QSignalBlocker quiet(table);
        table->clear();
        const auto& building = *host_.building();
        std::map<std::string, int> counts;
        for (const auto& part : building.Elements()) {
            ++counts[bim::OptionOf(building, part)];
        }
        const auto options = bim::DesignOptionsOf(building);
        for (const auto& option : options) {
            auto* row = new QTreeWidgetItem(table, {TextFrom(option.set), TextFrom(option.name), QString::number(counts[option.id]), option.isMain ? tr("Yes") : QString()});
            const auto wanted = chosen_.find(option.set);
            const bool isKnown = wanted != chosen_.end() && std::any_of(options.begin(), options.end(), [&](const auto& each) { return each.id == wanted->second && each.set == option.set; });
            auto font = row->font(1);
            font.setBold(isKnown ? wanted->second == option.id : option.isMain); // Those that are shown
            row->setFont(1, font);
            row->setData(0, kId, TextFrom(option.id));
            if (option.id == current) {
                table->setCurrentItem(row);
            }
        }
        FitColumns(table);
        const bool isAny = table->currentItem() != nullptr;
        for (auto* button : {show, main, put, remove}) {
            button->setEnabled(isAny);
        }
        panel.SetHint(options.empty() ? tr("Options are different solutions for one place, such as two plans of a kitchen. Add two of them, then put parts into each.")
                                      : tr("The options in bold are shown. Drawings use the main ones."));
    };
    const auto change = [&](const auto& how, const QString& message) {
        auto building = *host_.building();
        const auto done = how(building);
        panel.SetMessage(done ? QString() : TextFrom(done.error));
        if (done && host_.store(std::move(building), message)) {
            list();
        }
    };
    connect(table, &QTreeWidget::currentItemChanged, &panel, [&](QTreeWidgetItem* row) {
        current = row ? row->data(0, kId).toString().toStdString() : std::string();
        for (auto* button : {show, main, put, remove}) {
            button->setEnabled(row != nullptr);
        }
    });
    connect(show, &QPushButton::clicked, &panel, [&]() {
        for (const auto& option : bim::DesignOptionsOf(*host_.building())) {
            if (option.id == current) {
                chosen_[option.set] = option.id;
            }
        }
        list();
        host_.redraw();
    });
    connect(main, &QPushButton::clicked, &panel, [&]() {
        change([&](auto& building) { return bim::MakeMainOption(building, current); }, tr("Changed the main option."));
    });
    const auto move = [&](const std::string& to) {
        if (const auto parts = host_.selected(); parts.empty()) {
            panel.SetMessage(tr("Select parts of the building first."));
        } else {
            change([&](auto& building) { return bim::PutIntoOption(building, parts, to); }, tr("Changed the option of %1 parts.").arg(parts.size()));
        }
    };
    connect(put, &QPushButton::clicked, &panel, [&]() { move(current); });
    connect(take, &QPushButton::clicked, &panel, [&]() { move({}); });
    connect(remove, &QPushButton::clicked, &panel, [&]() {
        change([&](auto& building) { return bim::RemoveDesignOption(building, current); }, tr("Deleted the option. Undo brings it back."));
    });
    connect(add, &QPushButton::clicked, &panel, [&]() {
        change([&](auto& building) {
            auto made = bim::AddDesignOption(building, TextOf(set), TextOf(name));
            current = made ? made.value : current;
            return made;
        }, tr("Added an option."));
    });
    list();
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

} // namespace spark3d::ui::desktop
