#pragma once

#include "spark3d/document/representations.hpp"
#include "spark3d/io/io_types.hpp"

#include <map>
#include <vector>

namespace spark3d::mbd {

/// Puts the design views that have a camera into a file, with their annotations and a flat section. `places` are those of
/// the annotations in the file, by their IDs. Every view also has those at the places `always`.
void AddViewsToFile(const document::Representations& representations, const std::map<int, std::size_t>& places, const std::vector<std::size_t>& always,
                    io::AssemblyDocument& file);

/// Adds the views of a file. `ids` are those that its annotations have got, or 0. The view that is active stays active.
/// Returns how many there are.
int TakeViewsFromFile(const io::AssemblyDocument& file, const std::vector<int>& ids, document::Representations& representations);

} // namespace spark3d::mbd
