#include "spark3d/simulation/weld_check.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::simulation {

const char* TitleOf(WeldCode code) {
    return code == WeldCode::Aisc ? "AISC 360" : "EN 1993-1-8";
}

bool PartsAtWelds(StudyKind kind) {
    return ChecksWelds(kind) || kind == StudyKind::Fatigue || kind == StudyKind::Vibration || kind == StudyKind::Buckling;
}

bool ChecksWelds(StudyKind kind) {
    return kind == StudyKind::Stress || kind == StudyKind::HeatStress;
}

std::optional<double> FillerStrength(std::string_view name) {
    const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
    const auto start = name.find('E');
    if (start == std::string_view::npos) {
        return std::nullopt;
    }
    name.remove_prefix(start + 1);
    if (name.starts_with('R')) {
        name.remove_prefix(1);
    }
    const auto end = std::ranges::find_if_not(name, isDigit);
    std::string digits(name.begin(), end);
    // Electrodes have two more digits for the position and the coating, as in E7018 and E11018.
    if (digits.size() > 3) {
        digits.resize(digits.size() - 2);
    }
    if (digits.size() < 2 || digits.size() > 3) {
        return std::nullopt;
    }
    const int ksi = std::stoi(digits);
    constexpr double kMPa = 6.894757;
    // AISC rounds E70 to 482 MPa. Other countries have names with E for the yield strength in MPa / 10, such as E 42.
    return ksi < 60 || ksi > 120 ? std::nullopt : std::optional(std::floor(ksi * kMPa));
}

std::string UseText(const WeldForce& weld) {
    return weld.allowed > 0.0 ? NumberText(std::ceil(100.0 * weld.use - 1.0e-6)) + " % of its strength" : std::string();
}

std::string NameOfPart(const StudyResult& result, const std::string& bodyId) {
    const auto part = std::ranges::find(result.parts, bodyId, &MeshPart::bodyId);
    return part == result.parts.end() ? bodyId : part->name;
}

std::string CrackPlaceText(const StudyResult& result, const WeldLife& life) {
    if (!life.isKnown) {
        return "Not known";
    }
    return life.isAtRoot ? "In the weld, from its root" : "Beside the weld, on " + NameOfPart(result, life.partId);
}

const WeldForce* MostUsedWeld(const StudyResult& result) {
    const auto most = std::ranges::max_element(result.welds, {}, &WeldForce::use);
    return most == result.welds.end() || most->allowed <= 0.0 ? nullptr : &*most;
}

} // namespace spark3d::simulation
