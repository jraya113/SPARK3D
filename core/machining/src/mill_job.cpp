#include "spark3d/machining/job.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::machining {

namespace {

using kernel::Vec3;

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// The axes when the tool comes from a side. Those of opposite sides are the same, turned over around X.
Frame FrameOf(PartSide side) {
    switch (side) {
    case PartSide::Top:
        return {};
    case PartSide::Bottom:
        return {{}, {1.0, 0.0, 0.0}, {0.0, -1.0, 0.0}, {0.0, 0.0, -1.0}};
    case PartSide::Front:
        return {{}, {1.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {0.0, -1.0, 0.0}};
    case PartSide::Back:
        return {{}, {1.0, 0.0, 0.0}, {0.0, 0.0, -1.0}, {0.0, 1.0, 0.0}};
    case PartSide::Right:
        return {{}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    case PartSide::Left:
        return {{}, {0.0, 1.0, 0.0}, {0.0, 0.0, -1.0}, {-1.0, 0.0, 0.0}};
    }
    return {};
}

bool AreOpposite(PartSide a, PartSide b) {
    return Dot(FrameOf(a).z, FrameOf(b).z) < -0.5;
}

kernel::BoundingBox BoundsOf(const kernel::Triangles& mesh) {
    kernel::BoundingBox out{mesh.points.front(), mesh.points.front()};
    for (const auto& p : mesh.points) {
        out.min = {std::min(out.min.x, p.x), std::min(out.min.y, p.y), std::min(out.min.z, p.z)};
        out.max = {std::max(out.max.x, p.x), std::max(out.max.y, p.y), std::max(out.max.z, p.z)};
    }
    return out;
}

double At(ZeroAt place, double low, double high) {
    return place == ZeroAt::Low ? low : place == ZeroAt::High ? high : (low + high) / 2.0;
}

Stock Moved(Stock stock, const Vec3& by) {
    stock.grid.left += by.x;
    stock.grid.front += by.y;
    for (auto* heights : {&stock.top, &stock.bottom}) {
        for (auto& height : *heights) {
            height = static_cast<float>(height + by.z);
        }
    }
    return stock;
}

double SmallestTool(const MillSetup& setup) {
    double least = 6.0;
    for (const auto& tool : setup.tools) {
        const bool isUsed = std::any_of(setup.operations.begin(), setup.operations.end(),
                                        [&](const Operation& o) { return o.active && o.tool == tool.number; });
        if (isUsed && tool.diameter > 0.0) {
            least = std::min(least, tool.diameter);
        }
    }
    return least;
}

std::string ProblemOf(const MachiningPlan& plan, std::size_t index) {
    const auto& setup = plan.mill[index];
    const auto good = [](double value) { return std::isfinite(value) && value >= 0.0 && value <= 1.0e4; };
    if (!good(setup.margin) || !good(setup.marginAbove) || !good(setup.marginBelow) || !good(setup.depth)) {
        return "The margins of the block and the depth cannot be negative.";
    }
    if (setup.goesOn && (index == 0 || !AreOpposite(setup.side, plan.mill[index - 1].side) || setup.bodyId != plan.mill[index - 1].bodyId)) {
        return "To go on with the block of the setup before, that one must mill the same body from the opposite side.";
    }
    for (std::size_t i = 0; i < setup.tools.size(); ++i) {
        for (std::size_t j = i + 1; j < setup.tools.size(); ++j) {
            if (setup.tools[i].number == setup.tools[j].number) {
                return "Two tools have the number " + std::to_string(setup.tools[i].number) + ".";
            }
        }
    }
    return {};
}

/// What the setup starts with, in the coordinates of its program
struct Scene {
    Frame frame;
    MillTask task;
    kernel::BoundingBox part;
    double check = 0.2; // Step of the grid that the finished program is checked on
    Stock block;
};

Scene SceneOf(const MillSetup& setup, const kernel::Triangles& mesh, const MillResult* before) {
    Scene scene;
    scene.frame = FrameOf(setup.side);
    auto& part = scene.task.part;
    part.corners = mesh.corners;
    part.points.reserve(mesh.points.size());
    for (const auto& p : mesh.points) {
        part.points.push_back(scene.frame.ToProgram(p));
    }
    const double tool = SmallestTool(setup);
    scene.check = std::clamp(tool / 25.0, 0.08, 0.3);
    auto box = BoundsOf(part);
    if (before == nullptr) {
        box.min = {box.min.x - setup.margin, box.min.y - setup.margin, box.min.z - setup.marginBelow};
        box.max = {box.max.x + setup.margin, box.max.y + setup.margin, box.max.z + setup.marginAbove};
        scene.block = FullBlock(box, GridOver(box, scene.check));
    } else {
        // Into the model, over around X, and there it is, because the axes of both sides are opposite
        const auto& was = before->frame;
        const Vec3 shift{Dot(was.origin, was.x), Dot(was.origin, was.y), Dot(was.origin, was.z)};
        scene.block = TurnedOver(Moved(before->review.stock, shift));
        const auto& grid = scene.block.grid;
        box.min = {grid.left, grid.front, *std::min_element(scene.block.bottom.begin(), scene.block.bottom.end())};
        box.max = {grid.left + grid.columns * grid.stepX, grid.front + grid.rows * grid.stepY,
                   *std::max_element(scene.block.top.begin(), scene.block.top.end())};
    }
    const Vec3 zero{At(setup.zeroX, box.min.x, box.max.x), At(setup.zeroY, box.min.y, box.max.y),
                    setup.zeroOnTop ? box.max.z : box.min.z};
    scene.frame.origin = scene.frame.ToModel(zero);
    for (auto& p : part.points) {
        p = {p.x - zero.x, p.y - zero.y, p.z - zero.z};
    }
    scene.block = Moved(std::move(scene.block), {-zero.x, -zero.y, -zero.z});
    scene.part = BoundsOf(part);
    const auto& grid = scene.block.grid;
    // The plan can be coarser, because the check comes afterwards
    const kernel::BoundingBox block{{box.min.x - zero.x, box.min.y - zero.y, box.min.z - zero.z},
                                    {box.max.x - zero.x, box.max.y - zero.y, box.max.z - zero.z}};
    scene.task.stock = before == nullptr ? FullBlock(block, GridOver(block, std::max(grid.stepX, tool / 15.0), 1'000'000)) : scene.block;
    scene.task.floor = setup.depth > 0.0 ? std::max(scene.part.min.z, scene.part.max.z - setup.depth) : scene.part.min.z;
    scene.task.tools = setup.tools;
    scene.task.operations = setup.operations;
    return scene;
}

MillJob CheckOf(const Scene& scene) {
    MillJob job;
    job.stock = scene.block;
    job.part = HeightsOver(scene.task.part, scene.block.grid);
    job.tools = scene.task.tools;
    job.lowest = scene.task.floor - 0.002;
    return job;
}

} // namespace

Vec3 Frame::ToModel(const Vec3& p) const noexcept {
    return {origin.x + x.x * p.x + y.x * p.y + z.x * p.z, origin.y + x.y * p.x + y.y * p.y + z.y * p.z,
            origin.z + x.z * p.x + y.z * p.y + z.z * p.z};
}

Vec3 Frame::ToProgram(const Vec3& p) const noexcept {
    const Vec3 to{p.x - origin.x, p.y - origin.y, p.z - origin.z};
    return {Dot(to, x), Dot(to, y), Dot(to, z)};
}

MillResult RunMill(const MachiningPlan& plan, std::size_t index, const MeshSource& meshes, const std::atomic<bool>* cancel) {
    MillResult out;
    if (index >= plan.mill.size()) {
        out.problem = "There is no such setup.";
        return out;
    }
    const auto& setup = plan.mill[index];
    out.problem = ProblemOf(plan, index);
    if (!out.problem.empty()) {
        return out;
    }
    const auto mesh = meshes(setup.bodyId);
    if (mesh.corners.empty()) {
        out.problem = "The body of this setup is gone. Pick another one.";
        return out;
    }
    MillResult before;
    if (setup.goesOn) {
        before = RunMill(plan, index - 1, meshes, cancel);
        if (!before.problem.empty()) {
            out.problem = "The setup before this one has a problem: " + before.problem;
            return out;
        }
    }
    auto scene = SceneOf(setup, mesh, setup.goesOn ? &before : nullptr);
    out.frame = scene.frame;
    out.before = scene.block;
    const auto paths = MakeMillPaths(scene.task, cancel);
    out.problem = paths.problem;
    out.notes = paths.notes;
    if (!out.problem.empty() || (cancel != nullptr && *cancel)) {
        return out;
    }
    if (scene.task.floor < scene.part.min.z + 0.2 && setup.marginBelow < 0.2 && !setup.goesOn) {
        out.notes.push_back("The tool goes down to the bottom of the block. In the end, only your clamps hold the part.");
    }
    out.files = WriteMillPrograms(paths.paths, setup.operations, setup.tools, setup.machine, {setup.name, setup.zeroPoint, 3.0});
    out.review = ReviewMillPrograms(out.files, setup.machine, CheckOf(scene), cancel);
    if (out.files.empty()) {
        out.problem = "The tools find nothing to cut.";
    }
    return out;
}

MillSetup StarterSetup(std::string bodyId) {
    MillSetup setup;
    setup.bodyId = std::move(bodyId);
    Tool flat;
    flat.number = 1;
    flat.cutLength = 22.0;
    flat.reach = 32.0;
    Tool ball;
    ball.number = 2;
    ball.shape = ToolShape::Ball;
    ball.diameter = 3.0;
    ball.cutLength = 12.0;
    ball.reach = 25.0;
    setup.tools = {flat, ball};
    Operation rough;
    rough.allowance = 0.3;
    Operation steep;
    steep.kind = OperationKind::Waterline;
    steep.tool = 2;
    steep.stepdown = 0.4;
    Operation level;
    level.kind = OperationKind::Raster;
    level.tool = 2;
    level.stepover = 0.3;
    setup.operations = {rough, steep, level};
    return setup;
}

} // namespace spark3d::machining
