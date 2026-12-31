#include "spark3d/document/copy_names.hpp"

#include "spark3d/document/component.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace spark3d::document {

namespace {

/// "Coupler" of "Coupler:1"
std::string WithoutNumber(const std::string& name) {
    const auto colon = name.rfind(':');
    const bool isNumbered = colon != std::string::npos && colon > 0 && colon + 1 < name.size() &&
                            std::all_of(name.begin() + static_cast<std::ptrdiff_t>(colon) + 1, name.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    return isNumbered ? name.substr(0, colon) : name;
}

} // namespace

std::map<std::string, std::string> NamesOfCopies(std::span<const FeatureNode> features, const std::vector<std::string>& bodies) {
    std::set<std::string> taken;
    for (const auto& f : features) {
        taken.insert(f.name);
    }
    std::map<std::string, std::string> out;
    std::map<std::string, int> last; // The number that a part with this name got last
    for (const auto& body : bodies) {
        const auto placed = ComponentOfBody(features, body);
        if (!placed.component || !placed.pattern || placed.component->name.empty()) {
            continue;
        }
        const std::string part = WithoutNumber(placed.component->name);
        int& number = last.try_emplace(part, 1).first->second;
        std::string name;
        do {
            name = part + ":" + std::to_string(++number);
        } while (taken.contains(name));
        out.emplace(body, std::move(name));
    }
    return out;
}

} // namespace spark3d::document
