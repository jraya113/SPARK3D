#include "step_annotation_parts.hpp"

#include <TopExp.hxx>

#include <algorithm>
#include <string_view>

namespace spark3d::io {

namespace {

struct Zone {
    std::string_view name;
    XCAFDimTolObjects_DimensionFormVariance value;
};
constexpr std::array kZones{
    Zone{"A", XCAFDimTolObjects_DimensionFormVariance_A}, Zone{"B", XCAFDimTolObjects_DimensionFormVariance_B},
    Zone{"C", XCAFDimTolObjects_DimensionFormVariance_C}, Zone{"CD", XCAFDimTolObjects_DimensionFormVariance_CD},
    Zone{"D", XCAFDimTolObjects_DimensionFormVariance_D}, Zone{"E", XCAFDimTolObjects_DimensionFormVariance_E},
    Zone{"EF", XCAFDimTolObjects_DimensionFormVariance_EF}, Zone{"F", XCAFDimTolObjects_DimensionFormVariance_F},
    Zone{"FG", XCAFDimTolObjects_DimensionFormVariance_FG}, Zone{"G", XCAFDimTolObjects_DimensionFormVariance_G},
    Zone{"H", XCAFDimTolObjects_DimensionFormVariance_H}, Zone{"JS", XCAFDimTolObjects_DimensionFormVariance_JS},
    Zone{"J", XCAFDimTolObjects_DimensionFormVariance_J}, Zone{"K", XCAFDimTolObjects_DimensionFormVariance_K},
    Zone{"M", XCAFDimTolObjects_DimensionFormVariance_M}, Zone{"N", XCAFDimTolObjects_DimensionFormVariance_N},
    Zone{"P", XCAFDimTolObjects_DimensionFormVariance_P}, Zone{"R", XCAFDimTolObjects_DimensionFormVariance_R},
    Zone{"S", XCAFDimTolObjects_DimensionFormVariance_S}, Zone{"T", XCAFDimTolObjects_DimensionFormVariance_T},
    Zone{"U", XCAFDimTolObjects_DimensionFormVariance_U}, Zone{"V", XCAFDimTolObjects_DimensionFormVariance_V},
    Zone{"X", XCAFDimTolObjects_DimensionFormVariance_X}, Zone{"Y", XCAFDimTolObjects_DimensionFormVariance_Y},
    Zone{"Z", XCAFDimTolObjects_DimensionFormVariance_Z}, Zone{"ZA", XCAFDimTolObjects_DimensionFormVariance_ZA},
    Zone{"ZB", XCAFDimTolObjects_DimensionFormVariance_ZB}, Zone{"ZC", XCAFDimTolObjects_DimensionFormVariance_ZC}};
constexpr std::array<std::string_view, 20> kGrades{"01", "0", "1", "2", "3", "4", "5", "6", "7", "8",
                                                   "9", "10", "11", "12", "13", "14", "15", "16", "17", "18"};

char Capital(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }
char Small(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

} // namespace

bool SetFit(XCAFDimTolObjects_DimensionObject& to, const std::string& fit) {
    const auto digits = std::min(fit.find_first_of("0123456789"), fit.size());
    std::string letters = fit.substr(0, digits);
    const bool isHole = !letters.empty() && letters[0] == Capital(letters[0]);
    std::transform(letters.begin(), letters.end(), letters.begin(), Capital);
    const auto zone = std::find_if(kZones.begin(), kZones.end(), [&](const Zone& z) { return z.name == letters; });
    const auto grade = std::find(kGrades.begin(), kGrades.end(), fit.substr(digits));
    if (zone == kZones.end() || grade == kGrades.end()) {
        return false;
    }
    to.SetClassOfTolerance(isHole, zone->value, static_cast<XCAFDimTolObjects_DimensionGrade>(grade - kGrades.begin()));
    return true;
}

std::string FitOf(const XCAFDimTolObjects_DimensionObject& from) {
    bool isHole = false;
    XCAFDimTolObjects_DimensionFormVariance variance{};
    XCAFDimTolObjects_DimensionGrade grade{};
    if (!from.GetClassOfTolerance(isHole, variance, grade)) {
        return {};
    }
    const auto zone = std::find_if(kZones.begin(), kZones.end(), [&](const Zone& z) { return z.value == variance; });
    const auto index = static_cast<std::size_t>(grade);
    if (zone == kZones.end() || index >= kGrades.size()) {
        return {};
    }
    std::string out(zone->name);
    if (!isHole) {
        std::transform(out.begin(), out.end(), out.begin(), Small);
    }
    return out.append(kGrades[index]);
}

Topology::Topology(const std::vector<PartInFile>& parts) {
    for (const auto& part : parts) {
        auto& maps = maps_.emplace_back();
        maps.part = &part;
        TopExp::MapShapes(kernel::OcctShape(part.shape), maps.outside);
        TopExp::MapShapes(part.inFile, maps.inside);
    }
}

TDF_Label Topology::LabelOf(const kernel::Shape& item, XCAFDoc_ShapeTool& tool) const {
    for (const auto& maps : maps_) {
        const int index = item.IsNull() ? 0 : maps.outside.FindIndex(kernel::OcctShape(item));
        if (index > 0 && index <= maps.inside.Extent()) {
            return tool.AddSubShape(maps.part->label, maps.inside(index));
        }
    }
    return {};
}

Topology::Found Topology::ItemOf(const TopoDS_Shape& inFile) const {
    for (const auto& maps : maps_) {
        const int index = maps.inside.FindIndex(inFile);
        if (index > 0 && index <= maps.outside.Extent()) {
            return {kernel::FromOcctShape(maps.outside(index)), maps.part};
        }
    }
    return {};
}

std::vector<kernel::Shape> Topology::AnyFace() const {
    for (int i = 1; !maps_.empty() && i <= maps_.front().outside.Extent(); ++i) {
        if (maps_.front().outside(i).ShapeType() == TopAbs_FACE) {
            return {kernel::FromOcctShape(maps_.front().outside(i))};
        }
    }
    return {};
}

} // namespace spark3d::io
