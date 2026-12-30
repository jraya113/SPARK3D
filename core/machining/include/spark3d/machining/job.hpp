#pragma once

#include "spark3d/machining/flat_cut.hpp"
#include "spark3d/machining/mill_check.hpp"
#include "spark3d/machining/mill_paths.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::machining {

/// The side of the part that the tool comes from
enum class PartSide {
    Top,
    Bottom,
    Front,
    Back,
    Left,
    Right,
};

/// Where the zero point lies along an axis
enum class ZeroAt {
    Low, // Left or front
    Middle,
    High,
};

/// How to mill one body from one side
struct MillSetup {
    std::string name;
    std::string bodyId;
    PartSide side = PartSide::Top;
    double margin = 2.0;       // Of the block, on all four sides
    double marginAbove = 1.0;
    double marginBelow = 0.0;
    double depth = 0.0;        // How far down the tool may go from the highest place of the part. 0 is the whole part
    ZeroAt zeroX = ZeroAt::Low;
    ZeroAt zeroY = ZeroAt::Low;
    bool zeroOnTop = true;     // Of the block. Or else on its bottom
    int zeroPoint = 54;
    bool goesOn = false;       // Takes the block as the setup before leaves it. That one must be on the opposite side
    Machine machine = UsualMachine(MachineKind::Mill, Controller::Grbl);
    std::vector<Tool> tools;
    std::vector<Operation> operations;
};

struct FlatItem {
    std::string bodyId;
    int quantity = 1;
    bool canTurn = true;
};

/// How to cut bodies out of sheets
struct FlatSetup {
    std::string name;
    std::vector<FlatItem> items;
    Sheet sheet;
    FlatProcess process;
    int zeroPoint = 54;
    Machine machine = UsualMachine(MachineKind::Laser, Controller::Grbl);
};

/// What a document keeps for its machines
struct MachiningPlan {
    std::vector<MillSetup> mill;
    std::vector<FlatSetup> flat;

    [[nodiscard]] bool IsEmpty() const noexcept { return mill.empty() && flat.empty(); }
};

/// The name of the record in a document, see ICommandSession::Record
inline constexpr char kMachiningRecord[] = "machining";

/// Empty for an empty plan
[[nodiscard]] std::string ToJson(const MachiningPlan& plan);
/// Leaves out what cannot be read. A plan that is damaged as a whole is a failure.
[[nodiscard]] kernel::Result<MachiningPlan> PlanFromJson(std::string_view text);
[[nodiscard]] std::string ToJson(const std::vector<Tool>& tools);
[[nodiscard]] kernel::Result<std::vector<Tool>> ToolsFromJson(std::string_view text);

/// The coordinates of a program in the model
struct Frame {
    kernel::Vec3 origin{};
    kernel::Vec3 x{1.0, 0.0, 0.0};
    kernel::Vec3 y{0.0, 1.0, 0.0};
    kernel::Vec3 z{0.0, 0.0, 1.0};

    [[nodiscard]] kernel::Vec3 ToModel(const kernel::Vec3& p) const noexcept;
    [[nodiscard]] kernel::Vec3 ToProgram(const kernel::Vec3& p) const noexcept;
};

struct MillResult {
    std::string problem; // Why there is no program
    std::vector<std::string> notes;
    Frame frame;
    Stock before;
    std::vector<ProgramFile> files;
    MillReview review;
};

/// The triangles of a body, or nothing when it is gone
using MeshSource = std::function<kernel::Triangles(const std::string& bodyId)>;

/// Plans one of the setups, writes its programs, and checks them by reading them back.
[[nodiscard]] MillResult RunMill(const MachiningPlan& plan, std::size_t setup, const MeshSource& meshes,
                                 const std::atomic<bool>* cancel = nullptr);

struct SheetResult {
    std::vector<kernel::FlatOutline> parts; // Where they lie
    ProgramFile file;
    FlatReview review;
    std::string dxf;
};

struct FlatResult {
    std::string problem;
    std::vector<std::string> notes;
    Nest nest;
    std::vector<SheetResult> sheets;

    [[nodiscard]] bool IsBlocked() const noexcept;
};

/// Lays the parts on sheets, writes a program for each sheet, and checks it by reading it back.
[[nodiscard]] FlatResult RunFlat(const FlatSetup& setup, const std::vector<FlatPart>& parts,
                                 const std::atomic<bool>* cancel = nullptr);

/// The parts of a sheet as a drawing, with the layers SHEET, OUTLINE and HOLES
[[nodiscard]] std::string SheetDxf(const std::vector<kernel::FlatOutline>& parts, const Sheet& sheet);

/// Three operations with common tools, for a start: roughing, steep walls and flat faces
[[nodiscard]] MillSetup StarterSetup(std::string bodyId);

} // namespace spark3d::machining
