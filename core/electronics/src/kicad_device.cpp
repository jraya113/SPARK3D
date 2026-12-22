#include "spark3d/electronics/kicad_device.hpp"

#include "spark3d/electronics/kicad.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <map>
#include <random>
#include <set>
#include <system_error>
#include <utility>

namespace spark3d::electronics {

namespace {

namespace fs = std::filesystem;

/// A new, empty folder that is deleted with everything in it.
class TemporaryFolder {
public:
    TemporaryFolder() {
        std::error_code ec;
        const fs::path root = fs::temp_directory_path(ec);
        std::random_device random;
        for (int attempt = 0; !ec && attempt < 100; ++attempt) {
            const fs::path candidate = root / ("spark3d_board_" + std::to_string(random()));
            if (fs::create_directory(candidate, ec)) {
                path_ = candidate;
                return;
            }
        }
    }
    ~TemporaryFolder() {
        if (!path_.empty()) {
            std::error_code ec;
            fs::remove_all(path_, ec);
        }
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;

    /// Empty when the folder could not be created.
    [[nodiscard]] const fs::path& Path() const { return path_; }

private:
    fs::path path_;
};

using ShapesByName = std::map<std::string, std::vector<kernel::Shape>>;

/// Sorts all shapes below `node` by the component they belong to. KiCad names the group of each
/// component by its reference, and the solids in it by their package.
void Collect(const io::AssemblyNode& node, const std::set<std::string>& references, std::string owner, ShapesByName& out) {
    if (references.contains(node.name)) {
        owner = node.name;
    }
    if (!node.shape.IsNull()) {
        out[owner].push_back(node.shape);
    }
    for (const auto& child : node.children) {
        Collect(child, references, owner, out);
    }
}

/// Gives the board the thickness of its shape. KiCad takes that from the layers of the board, which
/// can differ from the thickness in the board file.
void SetThickness(Device& device, double thickness) {
    device.thickness = thickness;
    for (auto& component : device.components) {
        if (component.onBottom) {
            continue;
        }
        component.position.z = thickness;
        for (auto& pin : component.pins) {
            pin.position.z = thickness;
        }
    }
}

} // namespace

kernel::Result<DeviceModel> ImportKicadDevice(const fs::path& board, const fs::path& program) {
    using Res = kernel::Result<DeviceModel>;
    auto read = ReadKicadBoard(board);
    if (!read) {
        return Res::Failure(read.error);
    }
    const TemporaryFolder folder;
    if (folder.Path().empty()) {
        return Res::Failure("No temporary folder could be created");
    }
    const fs::path step = folder.Path() / "board.step";
    if (const auto made = ExportKicadBoardToStep(program, board, read.value.origin, step); !made) {
        return Res::Failure(made.error);
    }
    const auto assembly = io::IoPipeline::ImportStep(step);
    if (!assembly) {
        return Res::Failure(assembly.error);
    }

    DeviceModel out;
    out.device = std::move(read.value.device);
    std::set<std::string> references;
    for (const auto& component : out.device.components) {
        if (!component.reference.empty()) {
            references.insert(component.reference);
        }
    }
    ShapesByName shapes;
    for (const auto& root : assembly.value.roots) {
        Collect(root, references, {}, shapes);
    }
    if (const auto bare = shapes.find({}); bare != shapes.end() && bare->second.size() == 1) {
        if (const auto box = kernel::KernelAdapter::ComputeBoundingBox(bare->second.front()); box) {
            SetThickness(out.device, box.value.max.z);
        }
    }
    // The board has no reference, so it is under the empty name, which sorts first.
    for (auto& [reference, solids] : shapes) {
        auto shape = solids.size() == 1 ? kernel::Result<kernel::Shape>::Success(std::move(solids.front()))
                                        : kernel::MakeCompound(solids);
        if (!shape) {
            return Res::Failure(shape.error);
        }
        out.parts.push_back({reference.empty() ? std::string("Board") : reference, std::move(shape.value)});
    }
    for (const auto& component : out.device.components) {
        if (!component.pins.empty() && !shapes.contains(component.reference)) {
            out.withoutShape.push_back(component.reference);
        }
    }
    return out.parts.empty() ? Res::Failure("KiCad made an empty 3D shape of the board") : Res::Success(std::move(out));
}

} // namespace spark3d::electronics
