#pragma once

#include "spark3d/bim/room_envelope.hpp"

#include <filesystem>
#include <string>

namespace spark3d::bim {

/// The rooms of a building with the surfaces around them, their windows and their U-values, for programs that calculate
/// the energy of a whole year, such as OpenStudio or DesignBuilder. The surfaces are the inner sides of the parts. gbXML 7.03
class GbXmlWriter {
public:
    [[nodiscard]] static std::string Text(const IfcDocument& building, const Envelopes& envelopes);
    /// Fails without rooms.
    static Result<bool> Write(const IfcDocument& building, const std::filesystem::path& file);
};

} // namespace spark3d::bim
