#include "spark3d/generators/library.hpp"

#include "library_tables.hpp"
#include "modeled_threads.hpp"
#include "spark3d/generators/bearings.hpp"
#include "spark3d/generators/bolts.hpp"
#include "spark3d/generators/frames.hpp"
#include "spark3d/generators/profiles.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iomanip>
#include <iterator>
#include <locale>
#include <sstream>
#include <utility>

namespace spark3d::generators {

namespace {

using kernel::Result;
using kernel::Shape;
using tables::Families;

constexpr std::string_view kScheme = "library:";
constexpr std::string_view kSize = "?size=";
constexpr std::string_view kLength = "&length=";
constexpr std::string_view kMaterial = "&material=";
constexpr std::string_view kModeledThread = "&thread=modeled";
constexpr double kInch = 25.4;

/// Reads all of `text` as a number. Android and iPad have no std::from_chars for double.
std::optional<double> Number(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double value = 0.0;
    if (!(in >> std::noskipws >> value) || in.peek() != std::istringstream::traits_type::eof() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

/// The shortest text that reads back as the same number.
std::string Text(double value) {
    std::string text;
    for (const int digits : {6, 15, 17}) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::setprecision(digits) << value;
        text = out.str();
        if (Number(text) == value) {
            break;
        }
    }
    return text;
}

std::string InchText(double value) {
    const auto parts = std::lround(value * 64.0);
    if (std::abs(static_cast<double>(parts) - value * 64.0) > 1.0e-6) {
        return Text(value);
    }
    const auto whole = parts / 64;
    auto over = parts % 64;
    auto under = 64L;
    while (over != 0 && over % 2 == 0) {
        over /= 2;
        under /= 2;
    }
    const std::string fraction = over == 0 ? "" : std::to_string(over) + "/" + std::to_string(under);
    return whole == 0 && over != 0 ? fraction : std::to_string(whole) + (over == 0 ? "" : "-" + fraction);
}

struct Steel {
    ProfileFamily family;
    const char* id;
    const char* standard;
    bool inch;
};
constexpr std::array kSteel{
    Steel{ProfileFamily::Ipe, "steel-ipe", "EN 10365", false},
    Steel{ProfileFamily::Hea, "steel-hea", "EN 10365", false},
    Steel{ProfileFamily::Heb, "steel-heb", "EN 10365", false},
    Steel{ProfileFamily::Hem, "steel-hem", "EN 10365", false},
    Steel{ProfileFamily::Ipn, "steel-ipn", "EN 10365", false},
    Steel{ProfileFamily::Upe, "steel-upe", "EN 10365", false},
    Steel{ProfileFamily::Upn, "steel-upn", "EN 10365", false},
    Steel{ProfileFamily::Tee, "steel-tee", "EN 10055", false},
    Steel{ProfileFamily::EqualAngle, "steel-angle", "EN 10056", false},
    Steel{ProfileFamily::UnequalAngle, "steel-unequal-angle", "EN 10056", false},
    Steel{ProfileFamily::SquareTube, "steel-square-tube", "EN 10219", false},
    Steel{ProfileFamily::RectangularTube, "steel-rectangular-tube", "EN 10219", false},
    Steel{ProfileFamily::RoundTube, "steel-round-tube", "EN 10219", false},
    Steel{ProfileFamily::FlatBar, "steel-flat-bar", "EN 10058", false},
    Steel{ProfileFamily::RoundBar, "steel-round-bar", "EN 10060", false},
    Steel{ProfileFamily::SquareBar, "steel-square-bar", "EN 10059", false},
    Steel{ProfileFamily::WideFlangeUs, "steel-us-w", "ASTM A6", true},
    Steel{ProfileFamily::StandardBeamUs, "steel-us-s", "ASTM A6", true},
    Steel{ProfileFamily::BearingPileUs, "steel-us-hp", "ASTM A6", true},
    Steel{ProfileFamily::ChannelUs, "steel-us-c", "ASTM A6", true},
    Steel{ProfileFamily::MiscChannelUs, "steel-us-mc", "ASTM A6", true},
    Steel{ProfileFamily::TeeUs, "steel-us-wt", "ASTM A6", true},
    Steel{ProfileFamily::AngleUs, "steel-us-angle", "ASTM A6", true},
    Steel{ProfileFamily::UnequalAngleUs, "steel-us-unequal-angle", "ASTM A6", true},
    Steel{ProfileFamily::SquareTubeUs, "steel-us-square-tube", "ASTM A500", true},
    Steel{ProfileFamily::RectangularTubeUs, "steel-us-rectangular-tube", "ASTM A500", true},
    Steel{ProfileFamily::PipeUs, "steel-us-pipe", "ASME B36.10", true},
    Steel{ProfileFamily::FlatBarUs, "steel-us-flat-bar", "ASTM A6", true},
    Steel{ProfileFamily::RoundBarUs, "steel-us-round-bar", "ASTM A6", true},
    Steel{ProfileFamily::SquareBarUs, "steel-us-square-bar", "ASTM A6", true},
};
constexpr std::array kExtrusions{
    Steel{ProfileFamily::TSlot, "extrusion-t-slot", "Metric", false},
    Steel{ProfileFamily::VSlot, "extrusion-v-slot", "Metric", false},
    Steel{ProfileFamily::TSlotUs, "extrusion-t-slot-us", "Inch", true},
};
static_assert(kSteel.size() + kExtrusions.size() == kProfileFamilies);

LibraryFamily SteelFamily(const Steel& steel) {
    const auto group = IsExtrusion(steel.family) ? LibraryGroup::Extrusions : LibraryGroup::Steel;
    LibraryFamily out{steel.id, ProfileFamilyName(steel.family), steel.standard, group, steel.inch, true, {}, {}, {}};
    const std::vector<double> lengths = steel.inch ? std::vector<double>{12, 24, 36, 48, 72, 96, 120, 240}
                                                   : std::vector<double>{250, 500, 1000, 1500, 2000, 3000, 6000, 12000};
    for (const std::size_t place : SizesInOrder(steel.family)) {
        out.sizes.push_back({ProfileSizes(steel.family)[place].name, {static_cast<double>(place)}, lengths});
    }
    out.make = [family = steel.family](const std::vector<double>& values, double length) {
        FrameSpec spec;
        spec.family = family;
        spec.size = ProfileSizes(family)[static_cast<std::size_t>(values.front())];
        const auto made = MakeFrame({{{}, {0.0, 0.0, length}, {0.0, 1.0, 0.0}, false, {}, {}}}, spec);
        return made ? Result<Shape>::Success(made.value.front().shape) : Result<Shape>::Failure(made.error);
    };
    return out;
}

LibraryFamily BearingFamily(BearingSeries series, std::string id, std::string name, std::string standard) {
    LibraryFamily out{std::move(id), std::move(name), std::move(standard), LibraryGroup::Bearings, false, false, {}, {}, {}};
    for (const auto& size : BearingSizes(series)) {
        out.sizes.push_back({BearingName(series, size.bore), {size.bore}, {},
                             Text(size.bore) + " x " + Text(size.outer) + " x " + Text(size.width) + " mm"});
    }
    out.make = [series](const std::vector<double>& values, double) { return MakeBearing(series, values.front()); };
    return out;
}

Families AllFamilies() {
    Families all = tables::MetricFasteners();
    auto inch = tables::InchFasteners();
    std::move(inch.begin(), inch.end(), std::back_inserter(all));
    tables::AddRingSizes(all);
    std::transform(kSteel.begin(), kSteel.end(), std::back_inserter(all), SteelFamily);
    all.push_back(BearingFamily(BearingSeries::Ball60, "bearing-60", "Ball bearing, light", "ISO 15"));
    all.push_back(BearingFamily(BearingSeries::Ball62, "bearing-62", "Ball bearing, medium", "ISO 15"));
    all.push_back(BearingFamily(BearingSeries::Ball63, "bearing-63", "Ball bearing, heavy", "ISO 15"));
    all.push_back(BearingFamily(BearingSeries::Roller2, "bearing-roller-2", "Roller bearing, medium", "ISO 15"));
    all.push_back(BearingFamily(BearingSeries::Roller3, "bearing-roller-3", "Roller bearing, heavy", "ISO 15"));
    all.push_back(BearingFamily(BearingSeries::Thrust511, "bearing-511", "Thrust ball bearing", "ISO 104"));
    std::transform(kExtrusions.begin(), kExtrusions.end(), std::back_inserter(all), SteelFamily);
    for (auto more : {tables::RollingBearings(), tables::OtherBearings(), tables::LinearMotion(), tables::ExtrusionHardware(),
                      tables::PinsAndRings(), tables::KeysAndSeals(), tables::Lumber(), tables::HobbyParts()}) {
        std::move(more.begin(), more.end(), std::back_inserter(all));
    }
    for (auto& family : all) {
        family.materials = tables::MaterialsFor(family);
    }
    return all;
}

const LibrarySize* FindSize(const LibraryFamily& family, std::string_view name) {
    const auto found = std::find_if(family.sizes.begin(), family.sizes.end(), [&](const auto& s) { return s.name == name; });
    return found == family.sizes.end() ? nullptr : &*found;
}

/// Shoulder screws and lag screws go by their diameter. The others have their diameter and pitch first.
bool IsNamedByThread(const LibrarySize& size) {
    return size.values.size() >= 2 && (size.name.starts_with('M') || size.name.find(" UN") != std::string::npos);
}

} // namespace

std::string LibraryGroupName(LibraryGroup group) {
    switch (group) {
    case LibraryGroup::Bolts: return "Bolts and screws";
    case LibraryGroup::SetScrews: return "Set screws and rods";
    case LibraryGroup::Nuts: return "Nuts";
    case LibraryGroup::Washers: return "Washers";
    case LibraryGroup::Pins: return "Pins";
    case LibraryGroup::Rivets: return "Rivets";
    case LibraryGroup::Rings: return "Retaining rings";
    case LibraryGroup::Steel: return "Structural steel";
    case LibraryGroup::Bearings: return "Bearings";
    case LibraryGroup::Extrusions: return "Aluminum extrusions";
    case LibraryGroup::ExtrusionHardware: return "Extrusion hardware";
    case LibraryGroup::Keys: return "Keys";
    case LibraryGroup::Seals: return "O-rings";
    case LibraryGroup::LinearMotion: return "Linear motion";
    case LibraryGroup::Lumber: return "Construction lumber";
    case LibraryGroup::HobbyMotors: return "Hobby motors";
    case LibraryGroup::HobbyServos: return "Hobby servos";
    case LibraryGroup::HobbyPower: return "Hobby batteries and speed controllers";
    case LibraryGroup::HobbyElectronics: return "Hobby electronics";
    case LibraryGroup::HobbyAirframe: return "Hobby propellers and tubes";
    }
    return {};
}

const std::vector<LibraryFamily>& LibraryFamilies() {
    static const Families kAll = AllFamilies();
    return kAll;
}

const LibraryFamily* FindLibraryFamily(std::string_view id) {
    const auto& all = LibraryFamilies();
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& family) { return family.id == id; });
    return found == all.end() ? nullptr : &*found;
}

const LibrarySize* FindLibrarySize(const LibraryItem& item) {
    const auto* family = FindLibraryFamily(item.family);
    return family ? FindSize(*family, item.size) : nullptr;
}

double WeightFromMaker(const LibraryItem& item) {
    const auto* size = FindLibrarySize(item);
    return size && size->bought ? size->bought->weightKg + size->bought->weightPerMeterKg * 1.0e-3 * item.length : 0.0;
}

std::string LibraryKey(const LibraryItem& item) {
    std::string key = std::string(kScheme) + item.family + std::string(kSize) + item.size;
    key += item.length > 0.0 ? std::string(kLength) + Text(item.length) : std::string();
    if (const auto* family = item.material.empty() ? nullptr : FindLibraryFamily(item.family);
        !item.material.empty() && !(family && !family->materials.empty() && family->materials.front() == item.material)) {
        key += std::string(kMaterial) + item.material;
    }
    return item.modeledThread ? key + std::string(kModeledThread) : key;
}

bool IsLibraryKey(std::string_view text) {
    return text.starts_with(kScheme);
}

std::optional<LibraryItem> ReadLibraryKey(std::string_view key) {
    const auto size = key.find(kSize);
    if (!IsLibraryKey(key) || size == std::string_view::npos) {
        return std::nullopt;
    }
    LibraryItem item;
    if (key.ends_with(kModeledThread)) {
        item.modeledThread = true;
        key.remove_suffix(kModeledThread.size());
    }
    if (const auto material = key.rfind(kMaterial); material != std::string_view::npos && material > size) {
        item.material = key.substr(material + kMaterial.size());
        key = key.substr(0, material);
    }
    item.family = key.substr(kScheme.size(), size - kScheme.size());
    const auto rest = key.substr(size + kSize.size());
    const auto length = rest.find(kLength);
    item.size = rest.substr(0, length);
    if (length != std::string_view::npos) {
        const auto read = Number(std::string(rest.substr(length + kLength.size())));
        if (!read) {
            return std::nullopt;
        }
        item.length = *read;
    }
    return item;
}

std::string OrderKey(std::string_view key) {
    return std::string(IsLibraryKey(key) && key.ends_with(kModeledThread) ? key.substr(0, key.size() - kModeledThread.size()) : key);
}

std::string MaterialOfPart(const LibraryItem& item) {
    const auto* family = item.material.empty() ? FindLibraryFamily(item.family) : nullptr;
    return family && !family->materials.empty() ? family->materials.front() : item.material;
}

std::string LibraryLengthText(const LibraryFamily& family, double length) {
    return family.inch ? InchText(length) + " in" : Text(length) + " mm";
}

std::string LibraryPartName(const LibraryItem& item) {
    const auto* family = FindLibraryFamily(item.family);
    std::string name = family ? family->name + " " + family->standard : item.family;
    // Sizes of steel and extrusions already name the family: "IPE 100".
    name = family && (family->group == LibraryGroup::Steel || family->group == LibraryGroup::Extrusions) ? item.size : name + " " + item.size;
    if (item.length > 0.0) {
        name += " x " + (family && family->inch ? InchText(item.length) + " in" : Text(item.length));
    }
    return name;
}

std::optional<PartThread> ThreadOfPart(const LibraryItem& item) {
    const auto* family = FindLibraryFamily(item.family);
    const auto* size = family ? FindSize(*family, item.size) : nullptr;
    if (!size || (family->group != LibraryGroup::Bolts && family->group != LibraryGroup::SetScrews)) {
        return std::nullopt;
    }
    const auto& values = size->values;
    const double length = item.length * (family->inch ? kInch : 1.0);
    const auto isOne = [&](std::initializer_list<std::string_view> ids) { return std::find(ids.begin(), ids.end(), family->id) != ids.end(); };
    if (isOne({"iso-7379", "asme-b18.3-shoulder"})) {
        return PartThread{values[4], values[5], 0.0, family->inch}; // Below the shoulder
    }
    if (isOne({"din-571", "asme-b18.2.1-lag"})) {
        const double point = 1.5 * values[0];
        return PartThread{values[0], 0.4 * values[0], std::max(0.6 * length - point, 0.1 * length), family->inch, true};
    }
    if (!IsNamedByThread(*size)) {
        return std::nullopt;
    }
    PartThread out{values[0], values[1], 0.0, family->inch};
    double threaded = length;
    if (isOne({"iso-4762", "asme-b18.3-socket"})) {
        threaded = ThreadLength(out.diameter, length, out.inch, true);
    } else if (isOne({"iso-4014", "iso-8765", "din-603", "asme-b18.2.1-hex", "asme-b18.5"})) {
        threaded = ThreadLength(out.diameter, length, out.inch, false);
    } else if (isOne({"en-14399-4", "astm-f3125"})) {
        // Structural bolts have short threads: diameter and length of each
        constexpr std::array kMetric{std::pair{12.0, 23.0}, std::pair{16.0, 28.0}, std::pair{20.0, 33.0}, std::pair{22.0, 34.0},
                                     std::pair{24.0, 39.0}, std::pair{27.0, 41.0}, std::pair{30.0, 44.0}, std::pair{36.0, 52.0}};
        constexpr std::array kInches{std::pair{0.5, 1.0}, std::pair{0.625, 1.25}, std::pair{0.75, 1.375}, std::pair{0.875, 1.5}, std::pair{1.0, 1.75},
                                     std::pair{1.125, 2.0}, std::pair{1.25, 2.0}, std::pair{1.375, 2.25}, std::pair{1.5, 2.25}};
        const double unit = out.inch ? kInch : 1.0;
        const auto find = [&](const auto& rows) {
            for (const auto& [diameter, thread] : rows) {
                if (std::abs(diameter * unit - out.diameter) < 1.0e-6) {
                    threaded = std::min(length, thread * unit);
                }
            }
        };
        out.inch ? find(kInches) : find(kMetric);
    }
    out.length = threaded < length ? threaded - 0.6 * out.pitch : 0.0;
    return out;
}

std::optional<PartThread> ThreadOfNut(const LibraryItem& item) {
    const auto* family = FindLibraryFamily(item.family);
    const auto* size = family && family->group == LibraryGroup::Nuts ? FindSize(*family, item.size) : nullptr;
    return size && IsNamedByThread(*size) ? std::optional(PartThread{size->values[0], size->values[1], 0.0, family->inch}) : std::nullopt;
}

bool CanCutThread(const LibraryItem& item) {
    const auto onShank = ThreadOfPart(item);
    return onShank ? !onShank->forWood : ThreadOfNut(item).has_value();
}

Result<Shape> MakeLibraryPart(const LibraryItem& item, kernel::TopologyHistory* cut) {
    const auto* family = FindLibraryFamily(item.family);
    if (!family) {
        return Result<Shape>::Failure("The library has no \"" + item.family + "\"");
    }
    const auto* size = FindSize(*family, item.size);
    if (!size) {
        return Result<Shape>::Failure(family->name + " " + family->standard + " has no size " + item.size);
    }
    const double length = item.length * (family->inch ? kInch : 1.0);
    if (!size->lengths.empty() && (length <= 0.0 || length > 50'000.0)) {
        return Result<Shape>::Failure(LibraryPartName(item) + " needs a length up to 50 m");
    }
    auto onShank = item.modeledThread ? ThreadOfPart(item) : std::nullopt;
    if (onShank && onShank->forWood) {
        onShank.reset();
    }
    const auto inNut = item.modeledThread ? ThreadOfNut(item) : std::nullopt;
    auto values = size->values;
    if (inNut) {
        values[0] = CoreOfNut(inNut->diameter, inNut->pitch); // The size of its hole
    }
    auto made = family->make(values, length);
    if (made && inNut) {
        made = CutNutThread(made.value, *inNut, cut);
    } else if (made && onShank) {
        made = CutShankThread(made.value, *onShank, cut);
    }
    return made ? made : Result<Shape>::Failure(LibraryPartName(item) + ": " + made.error);
}

} // namespace spark3d::generators
