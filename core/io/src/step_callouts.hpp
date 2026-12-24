#pragma once

#include <Interface_InterfaceModel.hxx>

#include <map>
#include <string>

namespace spark3d::io {

/// What a picture on the model stands for. Many programs draw an annotation apart from its data, and
/// Open CASCADE then reads them as two things that know nothing of each other.
struct Callout {
    enum class Kind { Unknown,
                      Datum,
                      Size,
                      Tolerance,
                      Text };
    Kind kind = Kind::Unknown;
    std::string text; // The letter of a datum, or the lines of a text
};

/// By the names of the pictures. A name that stands for several things is Unknown.
[[nodiscard]] std::map<std::string, Callout> ReadCallouts(const opencascade::handle<Interface_InterfaceModel>& file);

} // namespace spark3d::io
