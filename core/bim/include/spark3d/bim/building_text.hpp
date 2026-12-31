#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <memory>
#include <string>

namespace spark3d::bim {

/// Writes a building as the text of an IFC4 file again and again. It keeps the text of each part, so that after a small
/// change in a large building only little has to be written.
class BuildingText {
public:
    BuildingText();
    ~BuildingText();
    BuildingText(BuildingText&&) noexcept;
    BuildingText& operator=(BuildingText&&) noexcept;

    [[nodiscard]] std::string Write(const IfcDocument& building);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::bim
