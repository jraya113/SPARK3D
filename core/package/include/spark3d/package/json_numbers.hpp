#pragma once

#include <algorithm>
#include <concepts>
#include <limits>
#include <string>
#include <vector>

namespace spark3d::package {

/// The most that a file may give for a whole number of this type. It leaves room to count on from there, because many
/// of these numbers are IDs and the next ID is one more. Numbers above 2^53 are not exact in every JSON program.
template <std::integral Whole>
inline constexpr double kMostWhole = std::min(sizeof(Whole) < 8 ? 2.0e9 : 9007199254740992.0, static_cast<double>(std::numeric_limits<Whole>::max()));

/// Reads a whole number from a JSON value. nlohmann's `get<int>()` turns a number such as 1e300 into an int all the same,
/// which C++ does not define. This throws the library's own exception instead, as for a text in place of a number.
/// Digits after the point are left out, as `get` does.
template <std::integral Whole = int, class Json>
[[nodiscard]] Whole WholeNumber(const Json& value) {
    const auto number = value.template get<double>();
    const double least = std::max(-kMostWhole<Whole>, static_cast<double>(std::numeric_limits<Whole>::lowest()));
    if (!(number >= least && number <= kMostWhole<Whole>)) {
        throw Json::out_of_range::create(406, "the number is out of range", &value);
    }
    return static_cast<Whole>(number);
}

/// The same for an entry of a JSON object that may be missing
template <class Json>
[[nodiscard]] int WholeNumber(const Json& object, const char* name, int otherwise) {
    const auto found = object.find(name);
    return found == object.end() ? otherwise : WholeNumber(*found);
}

/// The version that a document says it has. 1 when it has none, or one that no program writes.
template <std::integral Whole = int, class Json>
[[nodiscard]] Whole VersionIn(const Json& document) {
    const auto found = document.find("version");
    const bool isWhole = found != document.end() && found->is_number_integer();
    const double version = isWhole ? found->template get<double>() : 1.0;
    return version >= 0.0 && version <= kMostWhole<Whole> ? static_cast<Whole>(version) : Whole{1};
}

/// The same for a list
template <class Json>
[[nodiscard]] std::vector<int> WholeNumbers(const Json& list) {
    if (!list.is_array()) {
        throw Json::type_error::create(302, std::string("type must be array, but is ") + list.type_name(), &list);
    }
    std::vector<int> out;
    out.reserve(list.size());
    for (const auto& value : list) {
        out.push_back(WholeNumber(value));
    }
    return out;
}

} // namespace spark3d::package
