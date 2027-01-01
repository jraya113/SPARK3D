#include "library_picker.hpp"

#include "choice_search.hpp"
#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/materials/material_library.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace spark3d::ui::desktop {

using generators::LibraryFamily;
using generators::LibraryGroup;
using generators::LibraryItem;
using generators::LibrarySize;

namespace {

constexpr double kInch = 25.4;
constexpr int kCustomGroup = 1000; // Beside those of LibraryGroup

using Entries = std::vector<std::pair<QString, QVariant>>;

QString Q(const std::string& text) {
    return QString::fromStdString(text);
}

const LibrarySize* SizeOf(const LibraryFamily& family, const std::string& name) {
    const auto found = std::find_if(family.sizes.begin(), family.sizes.end(), [&](const auto& s) { return s.name == name; });
    return found == family.sizes.end() ? nullptr : &*found;
}

/// Whether the first value of each size is the hole or shaft that the part is for.
bool GoesByDiameter(const LibraryFamily& family) {
    return family.group <= LibraryGroup::Rings || family.group == LibraryGroup::Bearings || family.group == LibraryGroup::Seals ||
           family.id.starts_with("linear-bearing") || family.id.starts_with("linear-shaft") || family.id.starts_with("linear-support");
}

/// The largest size that goes into a hole or on a shaft of this diameter. The coarse thread comes first.
const LibrarySize* SizeFor(const LibraryFamily& family, double diameter) {
    const LibrarySize* best = nullptr;
    for (const auto& size : family.sizes) {
        const double d = size.values.front();
        if (d <= diameter + 0.02 && (!best || d > best->values.front() + 1.0e-6)) {
            best = &size;
        }
    }
    return best;
}

/// These go through a hole or around a thread. The others can also fit the outside of a shaft.
bool IsFastener(LibraryGroup group) {
    return group == LibraryGroup::Bolts || group == LibraryGroup::SetScrews || group == LibraryGroup::Nuts ||
           group == LibraryGroup::Washers || group == LibraryGroup::Rivets;
}

/// The usual length closest to `wanted`.
double Nearest(const std::vector<double>& lengths, double wanted) {
    return *std::min_element(lengths.begin(), lengths.end(),
                             [&](double a, double b) { return std::abs(a - wanted) < std::abs(b - wanted); });
}

/// Puts another list into a choice and selects the entry with `data`, or else the first one.
void Refill(QComboBox* choice, const Entries& entries, const QVariant& data) {
    choice->clear();
    for (const auto& [text, value] : entries) {
        choice->addItem(text, value);
    }
    choice->setCurrentIndex(std::max(0, choice->findData(data)));
}

void Choose(QComboBox* choice, const QVariant& data) {
    if (const int index = choice->findData(data); index >= 0) {
        choice->setCurrentIndex(index);
    }
}

/// Parts that people buy by their model are the same in every country.
bool IsShownIn(const LibraryFamily& family, bool inch) {
    return family.inch == inch || (!family.sizes.empty() && family.sizes.front().bought);
}

/// Those that people look for by the name of their model, such as "RP4TD".
std::vector<std::pair<const LibraryFamily*, const LibrarySize*>> BoughtParts() {
    std::vector<std::pair<const LibraryFamily*, const LibrarySize*>> out;
    for (const auto& family : generators::LibraryFamilies()) {
        for (const auto& size : family.sizes) {
            if (size.bought) {
                out.emplace_back(&family, &size);
            }
        }
    }
    return out;
}

/// "Mass: 31.6 g"
QString MassText(double kg) {
    return kg < 0.1 ? LibraryPicker::tr("Mass: %1 g").arg(NumberText(std::round(kg * 1.0e5) / 100.0))
                    : LibraryPicker::tr("Mass: %1 kg").arg(NumberText(std::round(kg * 1000.0) / 1000.0));
}

QStringList FactsOf(const generators::BoughtPart& part, double weighedKg, double estimatedKg) {
    QStringList lines{Q(part.about)};
    lines << (weighedKg > 0.0 ? LibraryPicker::tr("%1, as its maker says").arg(MassText(weighedKg))
                              : LibraryPicker::tr("%1, estimated from its shape. The maker does not publish it.").arg(MassText(estimatedKg)));
    if (!part.drawnAsUsual.empty()) {
        lines << LibraryPicker::tr("Not published and only drawn in the usual form: %1. Measure these before you make parts that must fit.").arg(Q(part.drawnAsUsual));
    }
    lines << LibraryPicker::tr("Source: %1").arg(Q(part.link));
    return lines;
}

QString TitleOf(const LibraryFamily& family) {
    return Q(family.name + ", " + family.standard);
}

} // namespace

LibraryPicker::LibraryPicker(ParameterDialog& panel, const LibraryItem& start, Custom custom, QObject* parent)
    : QObject(parent), panel_(panel), start_(start), custom_(std::move(custom)) {
    const auto* known = generators::FindLibraryFamily(start_.family);
    if (!known) { // Made by a newer version
        start_ = {"iso-4017", "M8", 30.0};
        known = generators::FindLibraryFamily(start_.family);
    }
    AddFind();
    units_ = panel_.AddChoice(QStringLiteral("units"), tr("Units:"), {tr("Metric"), tr("Inch")});
    units_->setCurrentIndex(known->inch ? 1 : 0);
    group_ = panel_.AddChoice(QStringLiteral("group"), tr("Category:"), {});
    family_ = panel_.AddChoice(QStringLiteral("family"), tr("Type:"), {});
    size_ = panel_.AddChoice(QStringLiteral("size"), tr("Size:"), {});
    length_ = panel_.AddChoice(QStringLiteral("length"), tr("Length:"), {});
    const double mm = start_.length * (known->inch ? kInch : 1.0);
    cut_ = panel_.AddLength(QStringLiteral("cutLength"), tr("Length:"), mm > 0.0 ? mm : 1000.0, 1.0, 50'000.0);
    material_ = panel_.AddChoice(QStringLiteral("partMaterial"), tr("Material:"), {});
    facts_ = panel_.AddNote(QStringLiteral("partFacts"));
    facts_->setTextFormat(Qt::PlainText); // Custom parts bring texts of their own.
    connect(length_, &QComboBox::activated, this, [this]() { lengthChosen_ = true; });
}

void LibraryPicker::AddThread(bool isCut) {
    modeled_ = panel_.AddCheck(QStringLiteral("modeled"), tr("Cut the thread into the solid"), isCut);
}

void LibraryPicker::AddFind() {
    find_ = panel_.AddText(QStringLiteral("findPart"), tr("Find:"), QString());
    find_->setPlaceholderText(tr("Type a name or a standard"));
    find_->setClearButtonEnabled(true);
    QStringList all;
    for (const auto& family : generators::LibraryFamilies()) {
        const bool both = IsShownIn(family, true) && IsShownIn(family, false);
        all << (both ? QStringLiteral("%1") : family.inch ? tr("%1 (inch)")
                                                          : tr("%1 (metric)"))
                   .arg(TitleOf(family));
    }
    for (const auto& part : custom_.parts) {
        all << tr("%1 (custom, %2)").arg(Q(part.name), Q(part.process));
    }
    for (const auto& [family, size] : BoughtParts()) {
        all << Q(family->name + " " + family->standard + " " + size->name);
    }
    SearchWhileTyping(*find_, all, [this](int entry) { Find(static_cast<std::size_t>(entry)); });
}

void LibraryPicker::Find(std::size_t at) {
    const auto& families = generators::LibraryFamilies();
    if (at < families.size()) {
        if (!IsShownIn(families[at], units_->currentIndex() == 1)) {
            units_->setCurrentIndex(families[at].inch ? 1 : 0);
        }
        Choose(group_, static_cast<int>(families[at].group));
        Choose(family_, Q(families[at].id));
    } else if (at - families.size() < custom_.parts.size()) {
        const auto custom = at - families.size();
        Choose(group_, kCustomGroup);
        Choose(family_, Q(custom_.parts[custom].process));
        Choose(size_, Q(custom_.files[custom]));
    } else if (const auto bought = BoughtParts(); at - families.size() - custom_.parts.size() < bought.size()) {
        const auto& [family, size] = bought[at - families.size() - custom_.parts.size()];
        Choose(group_, static_cast<int>(family->group)); // With the units as they are
        Choose(family_, Q(family->id));
        Choose(size_, Q(size->name));
    }
    find_->clear();
}

bool LibraryPicker::IsCustom() const {
    return group_->currentData().toInt() == kCustomGroup;
}

const LibraryFamily* LibraryPicker::Family() const {
    return generators::FindLibraryFamily(family_->currentData().toString().toStdString());
}

void LibraryPicker::FillGroups() {
    const bool isFirst = shownUnits_ < 0;
    shownUnits_ = units_->currentIndex();
    const bool inch = shownUnits_ == 1;
    Entries groups;
    for (int i = 0; i < generators::kLibraryGroups; ++i) {
        const auto& all = generators::LibraryFamilies();
        const auto kind = static_cast<LibraryGroup>(i);
        if (std::any_of(all.begin(), all.end(), [&](const auto& f) { return f.group == kind && IsShownIn(f, inch); })) {
            groups.emplace_back(Q(generators::LibraryGroupName(kind)), i);
        }
    }
    if (!custom_.parts.empty()) {
        groups.emplace_back(tr("Custom parts"), kCustomGroup);
    }
    const int first = custom_.start.empty() ? static_cast<int>(generators::FindLibraryFamily(start_.family)->group) : kCustomGroup;
    Refill(group_, groups, isFirst ? first : shownGroup_);
    shownGroup_ = -1;
}

void LibraryPicker::FillFamilies() {
    shownGroup_ = group_->currentData().toInt();
    Entries families;
    if (IsCustom()) {
        QString first;
        for (std::size_t i = 0; i < custom_.parts.size(); ++i) { // Sorted by process
            const QString process = Q(custom_.parts[i].process);
            if (families.empty() || families.back().first != process) {
                families.emplace_back(process, process);
            }
            if (custom_.files[i] == custom_.start) {
                first = process;
            }
        }
        shownProcess_.clear();
        Refill(family_, families, first);
        return;
    }
    for (const auto& f : generators::LibraryFamilies()) {
        if (static_cast<int>(f.group) == shownGroup_ && IsShownIn(f, shownUnits_ == 1)) {
            families.emplace_back(TitleOf(f), Q(f.id));
        }
    }
    Refill(family_, families, Q(shownFamily_.empty() ? start_.family : shownFamily_));
}

void LibraryPicker::FillSizes(const LibraryFamily& now) {
    Entries sizes;
    for (const auto& s : now.sizes) {
        sizes.emplace_back(s.note.empty() ? Q(s.name) : tr("%1 (%2)").arg(Q(s.name), Q(s.note)), Q(s.name));
    }
    Refill(size_, sizes, Q(shownSize_.empty() ? start_.size : shownSize_));
}

void LibraryPicker::FillMaterials(const LibraryFamily& now) {
    // A material that the user chose stays when the next kind of part is made of it too.
    const bool isFirst = shownFamily_.empty() && material_->count() == 0;
    const QVariant wanted = isFirst ? QVariant(Q(start_.material)) : material_->currentIndex() > 0 ? material_->currentData() : QVariant();
    Entries all;
    for (const auto& id : now.materials) {
        const auto* material = materials::Find(id);
        all.emplace_back(material ? Q(material->name) : Q(id), Q(id));
    }
    Refill(material_, all, wanted);
}

void LibraryPicker::FillLengths(const LibraryFamily& now, const LibrarySize& row) {
    const auto* last = generators::FindLibraryFamily(shownFamily_);
    double before = length_->count() > 0 ? length_->currentData().toDouble() : start_.length;
    if (last && last->inch != now.inch) {
        before *= last->inch ? kInch : 1.0 / kInch;
    }
    Entries lengths;
    for (const double l : row.lengths) {
        lengths.emplace_back(Q(generators::LibraryLengthText(now, l)), l);
    }
    Refill(length_, lengths, {});
    if (!row.lengths.empty()) {
        length_->setCurrentIndex(length_->findData(Nearest(row.lengths, before)));
    }
}

void LibraryPicker::ShowCustom() {
    const auto process = family_->currentData().toString().toStdString();
    if (shownProcess_ != process || !shownFamily_.empty()) {
        shownProcess_ = process;
        Entries parts;
        for (std::size_t i = 0; i < custom_.parts.size(); ++i) {
            if (custom_.parts[i].process == process) {
                const auto& number = custom_.parts[i].number;
                const QString name = Q(custom_.parts[i].name);
                parts.emplace_back(number.empty() ? name : tr("%1 (%2)").arg(name, Q(number)), Q(custom_.files[i]));
            }
        }
        Refill(size_, parts, Q(custom_.start));
    }
    // Everything is filled again when a standard part follows.
    shownFamily_.clear();
    shownSize_.clear();
    for (QWidget* input : std::initializer_list<QWidget*>{units_, length_, cut_, material_, modeled_}) {
        panel_.SetShown(input, false);
    }
    panel_.SetLabel(family_, tr("Process:"));
    panel_.SetLabel(size_, tr("Part:"));
}

void LibraryPicker::Refresh(const Place& place, const LengthFor& lengthFor) {
    if (shownUnits_ != units_->currentIndex()) {
        FillGroups();
    }
    if (shownGroup_ != group_->currentData().toInt()) {
        FillFamilies();
    }
    const bool isMoved = shownPlace_ != place.at;
    shownPlace_ = place.at;
    const bool isOtherHole = std::exchange(shownHole_, place.hole) != place.hole;
    if (IsCustom()) {
        ShowCustom();
        return;
    }
    const auto& now = *Family();
    const auto* last = generators::FindLibraryFamily(shownFamily_);
    const bool other = shownFamily_ != now.id;
    if (other) {
        FillSizes(now);
        FillMaterials(now);
    }
    // A new hole, or another kind of part for it, asks for the size that fits.
    if (place.seat && place.seat->diameter > 0.0 && GoesByDiameter(now) && (isOtherHole || other)) {
        if (const auto* fits = SizeFor(now, IsFastener(now.group) ? place.seat->innerDiameter : place.seat->diameter)) {
            Choose(size_, Q(fits->name));
        }
    }
    const std::string name = size_->currentData().toString().toStdString();
    const auto& row = *SizeOf(now, name);
    const bool isNewSize = other || shownSize_ != name;
    if (isNewSize) {
        FillLengths(now, row);
    }
    // A new screw starts with the length that the parts under its head need.
    if (lengthFor && !lengthChosen_ && (isMoved || isNewSize)) {
        if (const auto fits = lengthFor({now.id, name, 0.0})) {
            Choose(length_, *fits);
        }
    }
    // What is cut to length starts with one that suits it, unless the last part had one too.
    if (now.anyLength && last && other && (!last->anyLength || last->inch != now.inch)) {
        cut_->setValue(row.lengths[row.lengths.size() / 3] * (now.inch ? kInch : 1.0));
    }
    shownFamily_ = now.id;
    shownSize_ = name;
    panel_.SetLabel(family_, tr("Type:"));
    panel_.SetLabel(size_, tr("Size:"));
    panel_.SetShown(units_, true);
    panel_.SetShown(material_, true);
    panel_.SetShown(length_, !row.lengths.empty() && !now.anyLength);
    panel_.SetShown(cut_, now.anyLength);
    panel_.SetShown(modeled_, generators::CanCutThread({now.id, name, 1.0}));
}

std::string LibraryPicker::File() const {
    const auto size = size_->currentData().toString().toStdString();
    if (IsCustom()) {
        return size;
    }
    const auto& now = *Family();
    LibraryItem item{now.id, size, 0.0};
    if (now.anyLength) {
        item.length = cut_->value() / (now.inch ? kInch : 1.0);
    } else if (length_->count() > 0) {
        item.length = length_->currentData().toDouble();
    }
    item.material = material_->currentData().toString().toStdString();
    item.modeledThread = modeled_->isChecked() && generators::CanCutThread(item);
    return generators::LibraryKey(item);
}

void LibraryPicker::ShowFacts(const document::ComponentPart& part) {
    QStringList lines;
    if (IsCustom()) {
        const auto at = std::find(custom_.files.begin(), custom_.files.end(), part.file);
        if (at != custom_.files.end()) {
            const auto& own = custom_.parts[static_cast<std::size_t>(at - custom_.files.begin())];
            if (!own.supplier.empty()) {
                lines << tr("Supplier: %1").arg(Q(own.supplier));
            }
            if (!own.notes.empty()) {
                lines << Q(own.notes);
            }
        }
    }
    const auto material = MaterialOf(part.properties);
    const auto item = generators::ReadLibraryKey(part.file);
    const auto* size = item ? generators::FindLibrarySize(*item) : nullptr;
    if (size && size->bought) { // The strength of one material says nothing about these.
        lines << FactsOf(*size->bought, part.weighedKg, material ? part.ownVolume * 1.0e-9 * material->density : 0.0);
    } else if (material) {
        if (IsCustom()) {
            lines << tr("Material: %1").arg(Q(material->name));
        }
        QStringList values{tr("Density %1 kg/m³").arg(NumberText(material->density))};
        if (material->youngsModulus) {
            values << tr("stiffness %1 GPa").arg(NumberText(*material->youngsModulus / 1000.0));
        }
        if (material->yieldStrength) {
            values << tr("yield %1 MPa").arg(NumberText(*material->yieldStrength));
        }
        if (material->tensileStrength) {
            values << tr("tensile %1 MPa").arg(NumberText(*material->tensileStrength));
        }
        if (material->bendingStrength && !material->tensileStrength) {
            values << tr("bending %1 MPa").arg(NumberText(*material->bendingStrength));
        }
        lines << values.join(QStringLiteral(", "));
        if (part.children.empty() && part.otherMaterials.empty() && part.ownVolume > 0.0) {
            lines << MassText(part.ownVolume * 1.0e-9 * material->density);
        }
    }
    facts_->setText(lines.join(QLatin1Char('\n')));
}

} // namespace spark3d::ui::desktop
