#pragma once

#include "spark3d/bim/exchange_types.hpp"
#include "step_file.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace spark3d::bim {

/// The colors in an IFC file
class IfcStyles {
public:
    explicit IfcStyles(const StepFile& step);

    /// Of a shape, such as an IfcExtrudedAreaSolid
    [[nodiscard]] std::optional<PartColor> OfShape(int id) const;
    /// Of a material by its name
    [[nodiscard]] std::optional<PartColor> OfMaterial(const std::string& name) const;

    struct FaceColors {
        std::vector<PartColor> colors;
        std::vector<int> faces; // For each face its color, counted from 1
        [[nodiscard]] std::optional<PartColor> Of(std::size_t face) const;
    };
    /// Of a set of faces with a color for each. Null for others.
    [[nodiscard]] const FaceColors* OfFaces(int id) const;

private:
    [[nodiscard]] std::optional<PartColor> StyleColor(int id, int depth) const;
    [[nodiscard]] PartColor ColorAt(const std::vector<StepValue>& numbers, double transparency) const;
    void ReadMaterial(int id);
    void ReadMap(int id);

    const StepFile& step_;
    std::unordered_map<int, PartColor> shapes_;
    std::unordered_map<std::string, PartColor> materials_;
    std::unordered_map<int, FaceColors> faces_;
};

} // namespace spark3d::bim
