#pragma once

#include "spark3d/mbd/annotations.hpp"

#include <variant>

// Private to core/mbd
namespace spark3d::mbd {

/// The sign of this kind that an annotation is, such as a datum or a geometric tolerance. Null when it is something else
template <typename T>
const T* SignOf(const Annotation& item) {
    const auto* sign = std::get_if<drawing::Sign>(&item.content);
    return sign ? std::get_if<T>(sign) : nullptr;
}

} // namespace spark3d::mbd
