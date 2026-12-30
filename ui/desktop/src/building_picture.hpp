#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

/// Turns a building into colored parts for the 3D view. A part that looks as before keeps its object, so that only the
/// changed ones are made again.
class BuildingPicture {
public:
    struct Filter {
        std::set<std::string> hiddenLevels;
        std::set<bim::IfcDiscipline> hiddenTrades;
        std::vector<std::pair<std::string, std::string>> collisions{}; // The IDs of parts that are red, unless one of them is hidden
        /// Of a comparison. The other parts are pale then.
        std::optional<std::map<std::string, bim::PartColor>> colors{};
    };
    [[nodiscard]] std::shared_ptr<const viewport::ColoredPartList> Draw(const bim::IfcDocument& building, const Filter& filter);
    void Clear() { known_.clear(); }

private:
    /// All that decides about the look of a part
    struct Look {
        bim::Aabb3 bounds{};
        std::shared_ptr<const bim::ElementMesh> shape;
        bim::IfcElementType type{};
        bim::IfcDiscipline trade{};
        bim::BimPhase phase{};
        bool collides = false;
        std::optional<bim::PartColor> own{}; // From another program
        std::optional<bim::PartColor> compared{};
        bool isPale = false;
        std::vector<bim::Aabb3> openings;

        bool operator==(const Look&) const = default;
    };
    struct Known {
        Look look;
        std::shared_ptr<const viewport::ColoredPart> part;
    };
    std::unordered_map<std::string, Known> known_;
};

} // namespace spark3d::ui::desktop
