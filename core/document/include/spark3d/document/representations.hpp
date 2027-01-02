#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/presentation_file.hpp"

#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The record of a session that holds its design views and positions.
inline constexpr std::string_view kRepresentationsRecord = "representations";

/// Where the picture of the model is cut open. The normals point to the side that is cut away.
struct ViewSection {
    enum class Kind {
        Half,         // Cut at the first plane
        Quarter,      // Only a quarter stays
        ThreeQuarter, // Only a quarter is left out
    };
    Kind kind = Kind::Half;
    kernel::Plane3 first{};
    std::optional<kernel::Plane3> second{}; // Not for Half
};
[[nodiscard]] bool operator==(const ViewSection& a, const ViewSection& b);

/// How to look at the model: what is visible, in which colors and from where. It changes no shape.
struct DesignView {
    int id = 0;
    std::string name;
    std::set<std::string> hiddenBodies;
    std::map<std::string, std::array<double, 3>> bodyColors; // On top of those of the document
    std::optional<PresentationCamera> camera;
    std::optional<std::set<int>> annotations; // The IDs of those that it shows. All of them without a value
    std::optional<ViewSection> section;
    bool isLocked = false; // Hiding a part or changing its color does not change the view.

    bool operator==(const DesignView&) const = default;
};

/// What holds the parts where they are.
struct AssemblyValues {
    struct Value {
        double number = 0.0;
        std::string formula;

        /// A number that comes from a formula says nothing by itself.
        bool operator==(const Value& other) const { return formula == other.formula && (!formula.empty() || number == other.number); }
    };
    /// By the ID of a constraint or joint, and the name of its parameter
    std::map<std::string, std::map<std::string, Value>> values;
    std::map<std::string, bool> suppressed;
    std::map<std::string, kernel::Plane3> places; // By the ID of the component
};

/// Another position of the same assembly, such as a door that is open.
struct Position {
    int id = 0;
    std::string name;
    AssemblyValues own; // Only what differs from the main position. The places are complete.
};

struct Representations {
    std::vector<DesignView> views;
    int activeView = 0; // 0 is the default one, which shows everything
    std::vector<Position> positions;
    int activePosition = 0; // 0 is the main one
    AssemblyValues main;    // Of the main position, while another one is active

    [[nodiscard]] const DesignView* ActiveView() const;
    [[nodiscard]] DesignView* FindView(int id);
    [[nodiscard]] Position* FindPosition(int id);
};

/// An unreadable record counts as empty.
[[nodiscard]] Representations ReadRepresentations(const ICommandSession& session);
/// The record as StoreRepresentations writes it, to change it together with another one.
[[nodiscard]] std::string Serialize(const Representations& representations);
/// One step for Undo.
CommandResult StoreRepresentations(ICommandSession& session, const Representations& representations);

/// Adds a view, which becomes the active one. Returns its ID.
int AddView(Representations& representations, const std::string& name);

/// Adds a position with the parts where they are now, and makes it the active one. Values that change
/// from now on belong to this position alone.
CommandResult AddPosition(ICommandSession& session, const std::string& name);
/// Brings the parts to a position, or to the main one when `id` is 0. What was changed in the position
/// before stays with it. One step for Undo.
CommandResult ActivatePosition(ICommandSession& session, int id);
/// The active position cannot be removed.
CommandResult RemovePosition(ICommandSession& session, int id);

} // namespace spark3d::document
