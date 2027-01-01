#pragma once

#include <filesystem>
#include <string>
#include <vector>

// Small files that use many parts of their format. Written here, so that the repository needs no binary files.
namespace spark3d::tests::samples {

using Files = std::vector<std::string>;
using Folder = std::filesystem::path;

[[nodiscard]] Files Step(const Folder& folder);
[[nodiscard]] Files Iges(const Folder& folder);
[[nodiscard]] Files Brep(const Folder& folder);
[[nodiscard]] Files Stl(const Folder& folder);
[[nodiscard]] Files Obj(const Folder& folder);
[[nodiscard]] Files Ply(const Folder& folder);
[[nodiscard]] Files Gltf(const Folder& folder);
[[nodiscard]] Files Glb(const Folder& folder);
[[nodiscard]] Files ThreeMf(const Folder& folder);

[[nodiscard]] Files Svg(const Folder& folder);
[[nodiscard]] Files Dxf(const Folder& folder);
[[nodiscard]] Files Pdf(const Folder& folder);

[[nodiscard]] Files Xyz(const Folder& folder);
[[nodiscard]] Files Pts(const Folder& folder);
[[nodiscard]] Files Ptx(const Folder& folder);
[[nodiscard]] Files Las(const Folder& folder);
[[nodiscard]] Files PlyPoints(const Folder& folder);

[[nodiscard]] Files Document(const Folder& folder);
[[nodiscard]] Files OneFile(const Folder& folder);
[[nodiscard]] Files DocumentText(const Folder& folder);
[[nodiscard]] Files SheetFile(const Folder& folder);
[[nodiscard]] Files Instruction(const Folder& folder);
[[nodiscard]] Files Presentation(const Folder& folder);
[[nodiscard]] Files DrawingText(const Folder& folder);
[[nodiscard]] Files Annotations(const Folder& folder);
[[nodiscard]] Files StackUps(const Folder& folder);
[[nodiscard]] Files Studies(const Folder& folder);
[[nodiscard]] Files Harness(const Folder& folder);

[[nodiscard]] Files Table(const Folder& folder);
[[nodiscard]] Files ExcelTable(const Folder& folder);
[[nodiscard]] Files KicadBoard(const Folder& folder);
[[nodiscard]] Files CircuitSetup(const Folder& folder);
[[nodiscard]] Files Machining(const Folder& folder);
[[nodiscard]] Files ChipProgram(const Folder& folder);
[[nodiscard]] Files DesignHistory(const Folder& folder);
[[nodiscard]] Files OpenRocket(const Folder& folder);
[[nodiscard]] Files RaspMotors(const Folder& folder);
[[nodiscard]] Files RockSimMotors(const Folder& folder);
[[nodiscard]] Files Airfoil(const Folder& folder);
[[nodiscard]] Files Building(const Folder& folder);
[[nodiscard]] Files Requirements(const Folder& folder);
[[nodiscard]] Files Issues(const Folder& folder);

} // namespace spark3d::tests::samples
