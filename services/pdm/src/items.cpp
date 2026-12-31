// The list that the workshop makes and buys by: the design, and what the company knows and changed.
#include "spark3d/services/pdm/items.hpp"

#include "workspace_files.hpp"

#include <QLocale>
#include <QString>

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace spark3d::services::pdm {

using files::KeyOf;

namespace {

using Kind = ManufacturingLink::Kind;
constexpr double kUnknown = static_cast<double>(kNotCounted);

std::string PropertyOf(const StructureItem& item, const char* name) {
    const auto found = item.properties.find(name);
    return found == item.properties.end() ? std::string() : found->second;
}

std::string NumberOf(const StructureItem& item) { return item.file == 0 ? item.path : PropertyOf(item, kNumberProperty); }

double Times(double a, double b) { return a == kUnknown || b == kUnknown ? kUnknown : a * b; }
double Plus(double a, double b) { return a == kUnknown || b == kUnknown ? kUnknown : a + b; }

/// Puts the list together.
class Maker {
public:
    Maker(const Structure& design, const ItemBook& book) : design_(design) {
        for (const auto& item : book.items) {
            records_.emplace(KeyOf(item.number), &item);
        }
        for (const auto& change : book.changes) {
            changes_[KeyOf(change.parent)].emplace(KeyOf(change.part), &change);
        }
    }

    ManufacturingList Make() {
        for (const auto& item : design_.items) {
            list_.items.push_back(FromDesign(item));
        }
        if (list_.items.empty()) {
            return std::move(list_);
        }
        std::vector<std::vector<const StructureLink*>> below(design_.items.size());
        for (const auto& link : design_.links) {
            below[static_cast<std::size_t>(link.parent)].push_back(&link);
        }
        std::vector<bool> seen(design_.items.size(), false);
        for (std::vector<int> open{0}; !open.empty();) {
            const int at = open.back();
            open.pop_back();
            const auto place = static_cast<std::size_t>(at);
            if (seen[place] || (at != 0 && list_.items[place].item.source == Source::Bought)) {
                continue;
            }
            seen[place] = true;
            for (const int part : AddLinks(at, below[place])) {
                open.push_back(part);
            }
        }
        Count();
        AddCosts();
        return std::move(list_);
    }

private:
    [[nodiscard]] const Item* RecordOf(const std::string& number) const {
        const auto found = number.empty() ? records_.end() : records_.find(KeyOf(number));
        return found == records_.end() ? nullptr : found->second;
    }

    [[nodiscard]] ManufacturingItem FromDesign(const StructureItem& from) const {
        ManufacturingItem made;
        made.file = from.file;
        made.version = from.version;
        made.state = from.state;
        made.revision = from.revision;
        made.isStandard = from.file == 0;
        made.name = from.file == 0 ? from.path : from.path.substr(from.path.rfind('/') + 1);
        const std::string number = NumberOf(from);
        if (const Item* record = RecordOf(number)) {
            made.item = *record;
            made.hasRecord = true;
        }
        made.item.number = number;
        if (!made.hasRecord && made.isStandard) {
            made.item.source = Source::Bought;
        }
        const auto fill = [&from](std::string& text, const char* property) {
            if (text.empty()) {
                text = PropertyOf(from, property);
            }
        };
        fill(made.item.description, "Description");
        fill(made.item.description, "Title");
        fill(made.item.supplier, "Vendor");
        if (made.item.cost.empty() && CostOf(PropertyOf(from, "Cost"))) {
            made.item.cost = PropertyOf(from, "Cost");
        }
        return made;
    }

    /// The parts that one of these holds, as the workshop wants them. Returns those of the design to open next.
    std::vector<int> AddLinks(int parent, const std::vector<const StructureLink*>& links) {
        const std::string number = list_.items[static_cast<std::size_t>(parent)].item.number;
        const auto found = number.empty() ? changes_.end() : changes_.find(KeyOf(number));
        std::set<std::string> done;
        std::vector<int> open;
        for (const StructureLink* link : links) {
            const std::string part = list_.items[static_cast<std::size_t>(link->part)].item.number;
            const ListChange* change = nullptr;
            if (found != changes_.end() && !part.empty()) {
                if (const auto own = found->second.find(KeyOf(part)); own != found->second.end()) {
                    change = own->second;
                }
            }
            if (change == nullptr) {
                if (link->quantity != 0) { // A suppressed part, or a table
                    list_.links.push_back({parent, link->part, static_cast<double>(link->quantity), Kind::AsDesigned});
                    open.push_back(link->part);
                }
                continue;
            }
            if (!done.insert(KeyOf(part)).second) {
                continue; // Two files with this number. The change is about both.
            }
            const bool isOut = change->kind == ListChange::Kind::LeaveOut;
            list_.links.push_back({parent, link->part, isOut ? 0.0 : change->quantity, isOut ? Kind::LeftOut : Kind::Changed});
            if (!isOut) {
                open.push_back(link->part);
            }
        }
        if (found != changes_.end()) {
            for (const auto& [part, change] : found->second) {
                if (!done.contains(part) && change->kind == ListChange::Kind::Add) {
                    list_.links.push_back({parent, Added(change->part), change->quantity, Kind::Added});
                }
            }
        }
        return open;
    }

    /// A part that the design does not have in this place. What it is made of is not in the list.
    int Added(const std::string& number) {
        const auto [place, isNew] = added_.try_emplace(KeyOf(number), static_cast<int>(list_.items.size()));
        if (isNew) {
            ManufacturingItem made;
            if (const Item* record = RecordOf(number)) {
                made.item = *record;
                made.hasRecord = true;
            }
            made.item.number = number;
            made.name = number;
            list_.items.push_back(std::move(made));
        }
        return place->second;
    }

    void Count() {
        std::vector<int> waiting(list_.items.size(), 0); // Links into it that are not counted yet
        std::vector<std::vector<const ManufacturingLink*>> below(list_.items.size());
        for (const auto& link : list_.links) {
            ++waiting[static_cast<std::size_t>(link.part)];
            below[static_cast<std::size_t>(link.parent)].push_back(&link);
            list_.isCounted = list_.isCounted && link.quantity != kUnknown;
        }
        list_.items.front().total = 1.0;
        for (std::vector<int> open{0}; !open.empty();) {
            const auto at = static_cast<std::size_t>(open.back());
            open.pop_back();
            for (const ManufacturingLink* link : below[at]) {
                auto& part = list_.items[static_cast<std::size_t>(link->part)];
                part.total = Plus(part.total, Times(list_.items[at].total, link->quantity));
                if (--waiting[static_cast<std::size_t>(link->part)] == 0) {
                    open.push_back(link->part);
                }
            }
        }
    }

    void AddCosts() {
        for (const auto& item : list_.items) {
            if (item.total <= 0.0) {
                continue; // Not in the list, or nobody knows how many
            }
            if (const auto cost = CostOf(item.item.cost)) {
                list_.costs[item.item.currency] += *cost * item.total;
            } else if (item.item.source == Source::Bought) {
                ++list_.withoutCost;
            }
        }
    }

    const Structure& design_;
    ManufacturingList list_;
    std::map<std::string, const Item*> records_;
    std::map<std::string, std::map<std::string, const ListChange*>> changes_; // By assembly and part
    std::map<std::string, int> added_;                                        // Places in the list
};

} // namespace

bool IsSameNumber(const std::string& a, const std::string& b) {
    return KeyOf(a) == KeyOf(b);
}

std::optional<double> CostOf(const std::string& text) {
    QLocale plain = QLocale::c();
    plain.setNumberOptions(QLocale::RejectGroupSeparator);
    bool isNumber = false;
    const double cost = plain.toDouble(QString::fromStdString(text), &isNumber);
    return isNumber && std::isfinite(cost) && cost >= 0.0 ? std::optional(cost) : std::nullopt;
}

std::vector<std::string> NumbersIn(const Structure& design) {
    std::set<std::string> numbers;
    for (const auto& item : design.items) {
        numbers.insert(NumberOf(item));
    }
    if (numbers.empty()) {
        numbers.insert(std::string());
    }
    return {numbers.begin(), numbers.end()};
}

ManufacturingList Manufacture(const Structure& design, const ItemBook& book) {
    return Maker(design, book).Make();
}

std::vector<ManufacturingItem> TotalsOf(const ManufacturingList& list) {
    std::vector<ManufacturingItem> totals;
    std::map<std::string, std::size_t> places; // By number
    for (std::size_t i = 1; i < list.items.size(); ++i) {
        const auto& item = list.items[i];
        if (item.total == 0.0) {
            continue;
        }
        if (!item.item.number.empty()) {
            const auto [place, isNew] = places.try_emplace(KeyOf(item.item.number), totals.size());
            if (!isNew) {
                auto& same = totals[place->second];
                const double total = Plus(same.total, item.total);
                if (same.file == 0 && item.file != 0) {
                    same = item; // It says more than an added part.
                }
                same.total = total;
                continue;
            }
        }
        totals.push_back(item);
    }
    std::ranges::stable_sort(totals, {}, [](const ManufacturingItem& item) { return KeyOf(item.item.number.empty() ? item.name : item.item.number); });
    return totals;
}

std::vector<Difference> CompareLists(const Structure& before, const Structure& after) {
    std::map<std::pair<Id, std::string>, Difference> all;
    const auto add = [&all](const Structure& list, std::optional<StructureItem> Difference::*side) {
        for (std::size_t i = 1; i < list.items.size(); ++i) {
            if (const auto& item = list.items[i]; item.total != 0) {
                all[{item.file, item.file == 0 ? item.path : std::string()}].*side = item;
            }
        }
    };
    add(before, &Difference::before);
    add(after, &Difference::after);
    std::vector<Difference> differences;
    for (auto& [key, one] : all) {
        if (!one.before || !one.after || one.before->total != one.after->total || one.before->version != one.after->version) {
            differences.push_back(std::move(one));
        }
    }
    std::ranges::stable_sort(differences, {}, [](const Difference& one) { return KeyOf((one.after ? one.after : one.before)->path); });
    return differences;
}

} // namespace spark3d::services::pdm
