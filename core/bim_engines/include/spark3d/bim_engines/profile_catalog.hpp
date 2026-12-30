#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <cstddef>
#include <string>
#include <vector>

/// The standard sections of the Content Center for the beams and columns of a building
namespace spark3d::bim_engines {

struct ProfileFamilyInfo {
    std::string name; // Such as "IPE"
    int family = 0;   // For SectionOf
    std::vector<std::string> sizes{}; // From the smallest to the largest
};
/// Without the aluminum extrusions for machines
[[nodiscard]] const std::vector<ProfileFamilyInfo>& ProfileCatalog();

/// `size`: the place in the sizes of the family. Empty when there is none.
[[nodiscard]] bim::SteelSection SectionOf(int family, std::size_t size);
/// By its name, such as "IPE 200". Capital letters and spaces make no difference. Empty when it is not known.
[[nodiscard]] bim::SteelSection SectionNamed(const std::string& name);

} // namespace spark3d::bim_engines
