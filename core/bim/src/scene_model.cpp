#include "spark3d/bim/scene_model.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <set>

namespace spark3d::bim {

namespace {

constexpr double kDegToRad = 3.14159265358979323846 / 180.0;

void AppendBoxMesh(const Aabb3& bb, std::vector<RenderVertex>& verts, std::vector<std::uint32_t>& idx) {
    struct FaceDef {
        Vec3 n;
        std::array<Vec3, 4> corners;
    };
    const double x0 = bb.min.x, y0 = bb.min.y, z0 = bb.min.z;
    const double x1 = bb.max.x, y1 = bb.max.y, z1 = bb.max.z;

    const std::array<FaceDef, 6> faces = {{
        {{ 0,  0, -1}, {{{x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}}}}, // bottom
        {{ 0,  0,  1}, {{{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}}}, // top
        {{ 0, -1,  0}, {{{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}}}}, // south
        {{ 0,  1,  0}, {{{x1, y1, z0}, {x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}}}}, // north
        {{-1,  0,  0}, {{{x0, y1, z0}, {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}}}}, // west
        {{ 1,  0,  0}, {{{x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}}}}, // east
    }};

    for (const auto& f : faces) {
        const auto base = static_cast<std::uint32_t>(verts.size());
        for (const auto& c : f.corners) {
            verts.push_back({c, f.n});
        }
        idx.push_back(base + 0);
        idx.push_back(base + 1);
        idx.push_back(base + 2);
        idx.push_back(base + 0);
        idx.push_back(base + 2);
        idx.push_back(base + 3);
    }
}

void AppendStairMesh(const Aabb3& bb, int stepCount, std::vector<RenderVertex>& verts, std::vector<std::uint32_t>& idx) {
    const int n = std::max(2, std::min(stepCount, 30));
    const double dx = bb.SizeX() / static_cast<double>(n);
    const double dz = bb.SizeZ() / static_cast<double>(n);
    const int mid = n / 2;
    for (int i = 0; i < n; ++i) {
        const double x0 = bb.min.x + i * dx;
        const double x1 = x0 + dx;
        const bool isLanding = (n >= 8 && i == mid);
        const double zTop = bb.min.z + (i + 1) * dz;
        const double zBot = std::max(bb.min.z, zTop - dz * (isLanding ? 2.2 : 1.6));
        AppendBoxMesh({{x0, bb.min.y, zBot}, {x1, bb.max.y, zTop}}, verts, idx);
    }
    // Dual side steel stringer beams under the stair edges
    const double strW = 0.08;
    const double segCount = 6.0;
    for (int s = 0; s < 6; ++s) {
        const double t0 = static_cast<double>(s) / segCount;
        const double t1 = static_cast<double>(s + 1) / segCount;
        const double x0 = bb.min.x + bb.SizeX() * t0;
        const double x1 = bb.min.x + bb.SizeX() * t1;
        const double z0 = bb.min.z + bb.SizeZ() * t0;
        const double z1 = bb.min.z + bb.SizeZ() * t1;
        const double zBot = std::max(bb.min.z, z0 - 0.18);
        AppendBoxMesh({{x0, bb.min.y - strW, zBot}, {x1, bb.min.y, z1}}, verts, idx);
        AppendBoxMesh({{x0, bb.max.y, zBot}, {x1, bb.max.y + strW, z1}}, verts, idx);
    }
}

void AppendPitchedRoofMesh(const Aabb3& bb, std::vector<RenderVertex>& verts, std::vector<std::uint32_t>& idx) {
    const double x0 = bb.min.x, y0 = bb.min.y, z0 = bb.min.z;
    const double x1 = bb.max.x, y1 = bb.max.y, z1 = bb.max.z;
    const double ym = (y0 + y1) * 0.5;
    auto pushTri = [&](Vec3 a, Vec3 b, Vec3 c) {
        const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        double nx = uy * vz - uz * vy;
        double ny = uz * vx - ux * vz;
        double nz = ux * vy - uy * vx;
        const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (len > 1e-9) { nx /= len; ny /= len; nz /= len; }
        const auto base = static_cast<std::uint32_t>(verts.size());
        const Vec3 n{nx, ny, nz};
        verts.push_back({a, n}); verts.push_back({b, n}); verts.push_back({c, n});
        idx.push_back(base); idx.push_back(base + 1); idx.push_back(base + 2);
    };
    // South slope (outward CCW normal points -Y, +Z)
    pushTri({x0, y0, z0}, {x1, y0, z0}, {x1, ym, z1});
    pushTri({x0, y0, z0}, {x1, ym, z1}, {x0, ym, z1});
    // North slope (outward CCW normal points +Y, +Z)
    pushTri({x1, y1, z0}, {x0, y1, z0}, {x0, ym, z1});
    pushTri({x1, y1, z0}, {x0, ym, z1}, {x1, ym, z1});
    // West & East gable triangles (outward -X / +X)
    pushTri({x0, y1, z0}, {x0, y0, z0}, {x0, ym, z1});
    pushTri({x1, y0, z0}, {x1, y1, z0}, {x1, ym, z1});
    // Soffit underside (outward -Z)
    pushTri({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0});
    pushTri({x0, y0, z0}, {x1, y1, z0}, {x1, y0, z0});
}

Aabb3 ClipAabb(const Aabb3& src, const Aabb3& clip) {
    return {
        {std::max(src.min.x, clip.min.x),
         std::max(src.min.y, clip.min.y),
         std::max(src.min.z, clip.min.z)},
        {std::min(src.max.x, clip.max.x),
         std::min(src.max.y, clip.max.y),
         std::min(src.max.z, clip.max.z)},
    };
}

} // namespace

// --- WalkthroughCamera ---

void WalkthroughCamera::JumpToLevel(double levelElevationMeters, double x, double y) {
    position_ = {x, y, levelElevationMeters + kDefaultEyeHeightMeters};
}

Vec3 WalkthroughCamera::Forward() const noexcept {
    const double yaw = yawDeg_ * kDegToRad;
    const double pitch = pitchDeg_ * kDegToRad;
    const double cp = std::cos(pitch);
    return {std::cos(yaw) * cp, std::sin(yaw) * cp, std::sin(pitch)};
}

void WalkthroughCamera::MoveForward(double distanceMeters) {
    const auto f = Forward();
    position_.x += f.x * distanceMeters;
    position_.y += f.y * distanceMeters;
    position_.z += f.z * distanceMeters;
}

void WalkthroughCamera::StrafeRight(double distanceMeters) {
    const double yaw = yawDeg_ * kDegToRad;
    const Vec3 right{std::sin(yaw), -std::cos(yaw), 0.0};
    position_.x += right.x * distanceMeters;
    position_.y += right.y * distanceMeters;
}

void WalkthroughCamera::Elevate(double deltaZ) {
    position_.z += deltaZ;
}

void WalkthroughCamera::Turn(double deltaYawDeg, double deltaPitchDeg) {
    yawDeg_ = std::fmod(yawDeg_ + deltaYawDeg, 360.0);
    if (yawDeg_ < 0.0) yawDeg_ += 360.0;
    pitchDeg_ = std::clamp(pitchDeg_ + deltaPitchDeg, -80.0, 80.0);
}

Vec3 WalkthroughCamera::Target(double distance) const noexcept {
    const auto f = Forward();
    return {
        position_.x + f.x * distance,
        position_.y + f.y * distance,
        position_.z + f.z * distance,
    };
}

// --- BimViewerSession ---

BimViewerSession::BimViewerSession(IfcDocument document)
    : document_(std::move(document)) {}

IfcDocument BimViewerSession::BuildDemoOfficeBuilding() {
    IfcDocument doc("SPARK3D 3-Story Office");
    doc.AddLevel({"LVL_1", "Level 1 (Ground)", 0.0});
    doc.AddLevel({"LVL_2", "Level 2", 3.6});
    doc.AddLevel({"LVL_3", "Level 3 (Roof)", 7.2});

    // Structural grids
    doc.AddGridLine({"A", {0, 0, 0}, {0, 12, 0}});
    doc.AddGridLine({"B", {6, 0, 0}, {6, 12, 0}});
    doc.AddGridLine({"C", {12, 0, 0}, {12, 12, 0}});
    doc.AddGridLine({"1", {0, 0, 0}, {12, 0, 0}});
    doc.AddGridLine({"2", {0, 6, 0}, {12, 6, 0}});
    doc.AddGridLine({"3", {0, 12, 0}, {12, 12, 0}});

    // Revit-style Family & Type Library
    doc.AddFamilyType({"SL-C30", "Floor", "Concrete C30 250mm", IfcElementType::Slab, "Concrete C30", 0.25, 0.25, 165.0, "2HR", 0.0});
    doc.AddFamilyType({"RF-FLAT", "Basic Roof", "Membrane + R-30", IfcElementType::Roof, "Membrane + Rigid Insulation", 0.30, 0.30, 210.0, "1HR", 30.0});
    doc.AddFamilyType({"COL-W10X49", "W-Wide Flange Column", "W10x49", IfcElementType::Column, "Steel A992", 0.30, 7.20, 4200.0, "2HR", 0.0});
    doc.AddFamilyType({"BM-W14X22", "W-Wide Flange", "W14x22", IfcElementType::Beam, "Steel A992", 0.25, 0.40, 4100.0, "2HR", 0.0});
    doc.AddFamilyType({"FT-PAD", "Footing-Rectangular", "1300x1300x500mm", IfcElementType::Footing, "Concrete C30", 1.30, 0.50, 180.0, "", 0.0});
    doc.AddFamilyType({"WT-BRICK", "Basic Wall", "Exterior Brick + Stud", IfcElementType::Wall, "Brick + Stud", 0.25, 3.35, 320.0, "2HR", 19.0});
    doc.AddFamilyType({"WT-CMU200", "Basic Wall", "Generic - CMU 200mm", IfcElementType::Wall, "CMU 200mm", 0.25, 3.35, 240.0, "4HR", 8.0});
    doc.AddFamilyType({"DR-SINGLE", "M_Single-Flush", "1800x2200mm", IfcElementType::Door, "Aluminum / Glass", 0.25, 2.20, 1850.0, "1HR", 0.0});
    doc.AddFamilyType({"WN-GLAZED", "Curtain Glazing", "Low-E Double", IfcElementType::Window, "Low-E Curtain Wall", 0.12, 3.35, 1100.0, "", 4.5});
    doc.AddFamilyType({"STR-MONOLITHIC", "Monolithic Stair", "12-Riser Run", IfcElementType::Stair, "Concrete / Steel", 1.40, 3.60, 620.0, "2HR", 0.0});
    doc.AddFamilyType({"DT-SUPPLY", "Rectangular Duct", "Supply Trunk 400x300", IfcElementType::Duct, "Galvanized Steel", 0.40, 0.30, 950.0, "", 0.0});
    doc.AddFamilyType({"PP-CHW", "Copper Pipe", "Type L 150mm", IfcElementType::Pipe, "Copper Type L", 0.15, 0.15, 1400.0, "", 0.0});

    // Floor slabs & roof
    doc.AddElement({"SLAB_1", "Ground Slab", IfcElementType::Slab, IfcDiscipline::Structure,
                    "LVL_1", "", "Concrete C30", "SL-C30", BimPhase::Existing, {{0, 0, -0.25}, {12, 12, 0.0}},
                    {{"FireRating", "2HR"}}});
    doc.AddElement({"SLAB_2", "Level 2 Slab", IfcElementType::Slab, IfcDiscipline::Structure,
                    "LVL_2", "", "Concrete C30", "SL-C30", BimPhase::NewConstruction, {{0, 0, 3.35}, {12, 12, 3.60}},
                    {{"FireRating", "2HR"}}});
    doc.AddElement({"ROOF_1", "Flat Roof Assembly", IfcElementType::Roof, IfcDiscipline::Architecture,
                    "LVL_3", "", "Membrane + Rigid Insulation", "RF-FLAT", BimPhase::NewConstruction, {{0, 0, 7.20}, {12, 12, 7.50}},
                    {{"RValue", "R-30"}}});

    // Perimeter columns (inset slightly from exterior wall planes so walls enclose cleanly)
    for (int ix = 0; ix <= 2; ++ix) {
        for (int iy = 0; iy <= 2; ++iy) {
            const double x = (ix == 0) ? 0.5 : (ix == 2 ? 11.5 : 6.0);
            const double y = (iy == 0) ? 0.5 : (iy == 2 ? 11.5 : 6.0);
            const std::string cid = "COL_" + std::to_string(ix) + "_" + std::to_string(iy);
            doc.AddElement({cid, "Steel Column W10x49", IfcElementType::Column, IfcDiscipline::Structure,
                            "LVL_1", "", "Steel A992", "COL-W10X49", BimPhase::NewConstruction,
                            {{x - 0.15, y - 0.15, 0.0}, {x + 0.15, y + 0.15, 7.2}},
                            {{"Section", "W10x49"}}});
            const std::string fid = "FTG_" + std::to_string(ix) + "_" + std::to_string(iy);
            doc.AddElement({fid, "Concrete Pad Footing", IfcElementType::Footing, IfcDiscipline::Structure,
                            "LVL_1", "", "Concrete C30", "FT-PAD", BimPhase::Existing,
                            {{x - 0.65, y - 0.65, -0.75}, {x + 0.65, y + 0.65, -0.25}},
                            {{"BearingPSF", "3000"}}});
        }
    }

    // Exterior walls with hosted door & windows (Level 1 East kept open/glazed for interior visibility)
    doc.AddElement({"WALL_S", "South Curtain Wall", IfcElementType::Wall, IfcDiscipline::Architecture,
                    "LVL_1", "", "Brick + Stud", "WT-BRICK", BimPhase::NewConstruction, {{0, 0, 0.0}, {12, 0.25, 3.35}}, {}});
    doc.AddElement({"DOOR_1", "Main Entry Door", IfcElementType::Door, IfcDiscipline::Architecture,
                    "LVL_1", "WALL_S", "Aluminum / Glass", "DR-SINGLE", BimPhase::NewConstruction, {{2.2, 0.0, 0.0}, {4.0, 0.25, 2.2}},
                    {{"Hardware", "Panic Bar"}}});
    doc.AddElement({"WALL_N", "North Wall", IfcElementType::Wall, IfcDiscipline::Architecture,
                    "LVL_1", "", "CMU 200mm", "WT-CMU200", BimPhase::NewConstruction, {{0, 11.75, 0.0}, {12, 12.0, 3.35}}, {}});
    doc.AddElement({"WIN_1", "North Window W1", IfcElementType::Window, IfcDiscipline::Architecture,
                    "LVL_1", "WALL_N", "Double Glazing", "WN-GLAZED", BimPhase::NewConstruction, {{2.5, 11.75, 1.0}, {5.0, 12.0, 2.4}}, {}});
    doc.AddElement({"WALL_W", "West Shear Wall", IfcElementType::Wall, IfcDiscipline::Architecture,
                    "LVL_1", "", "CMU 200mm", "WT-CMU200", BimPhase::NewConstruction, {{0.0, 0.25, 0.0}, {0.25, 11.75, 3.35}}, {}});
    // Level 2 low glazed curtain ribbon bands
    doc.AddElement({"WIN_L2_S", "L2 South Glazing Band", IfcElementType::Window, IfcDiscipline::Architecture,
                    "LVL_2", "", "Low-E Curtain Wall", "WN-GLAZED", BimPhase::NewConstruction, {{0.8, 0.0, 3.60}, {11.2, 0.12, 6.95}}, {}});
    doc.AddElement({"WIN_L2_N", "L2 North Glazing Band", IfcElementType::Window, IfcDiscipline::Architecture,
                    "LVL_2", "", "Low-E Curtain Wall", "WN-GLAZED", BimPhase::NewConstruction, {{0.8, 11.88, 3.60}, {11.2, 12.0, 6.95}}, {}});

    // Interior monolithic stair (Level 1 -> underside of Level 2 slab opening)
    doc.AddElement({"STAIR_1", "Lobby Feature Stair", IfcElementType::Stair, IfcDiscipline::Architecture,
                    "LVL_1", "", "Concrete / Steel", "STR-MONOLITHIC", BimPhase::NewConstruction,
                    {{6.5, 1.2, 0.0}, {10.7, 2.6, 3.35}}, {{"StepCount", "12"}, {"TopLevel", "LVL_2"}}});

    // Level 1 & Level 2 structural beams
    doc.AddElement({"BEAM_1", "Girder W14x22 (L1)", IfcElementType::Beam, IfcDiscipline::Structure,
                    "LVL_1", "", "Steel A992", "BM-W14X22", BimPhase::NewConstruction, {{0.35, 5.85, 2.95}, {11.65, 6.15, 3.35}},
                    {{"Section", "W14x22"}}});
    doc.AddElement({"BEAM_2", "Girder W14x22 (L2)", IfcElementType::Beam, IfcDiscipline::Structure,
                    "LVL_2", "", "Steel A992", "BM-W14X22", BimPhase::NewConstruction, {{0.35, 5.85, 6.55}, {11.65, 6.15, 6.95}},
                    {{"Section", "W14x22"}}});

    // MEP systems — intentional clash between DUCT_1 and BEAM_1 on Level 1
    doc.AddElement({"DUCT_1", "HVAC Supply Trunk 400x300", IfcElementType::Duct, IfcDiscipline::MEP,
                    "LVL_1", "", "Galvanized Steel", "DT-SUPPLY", BimPhase::NewConstruction, {{3.8, 1.5, 3.00}, {4.2, 10.5, 3.30}},
                    {{"AirflowCFM", "1800"}}});
    doc.AddElement({"PIPE_1", "Chilled Water Riser", IfcElementType::Pipe, IfcDiscipline::MEP,
                    "LVL_2", "", "Copper Type L", "PP-CHW", BimPhase::NewConstruction, {{8.5, 2.0, 5.8}, {8.65, 9.5, 5.95}},
                    {{"NominalDia", "150mm"}}});

    // Level 1 lobby space
    doc.AddElement({"SPACE_1", "Main Lobby", IfcElementType::Space, IfcDiscipline::Architecture,
                    "LVL_1", "", "Interior Air", "", BimPhase::NewConstruction, {{0.25, 0.25, 0.0}, {11.75, 11.75, 2.95}},
                    {{"Occupancy", "45"}}});

    return doc;
}

IfcDocument BimViewerSession::BuildGableHouseTemplate() {
    IfcDocument doc("SPARK3D Residential Gable House");
    doc.AddLevel({"LVL_1", "Main Floor", 0.0});
    doc.AddLevel({"LVL_2", "Roof Eave", 3.0});
    doc.AddGridLine({"A", {0, 0, 0}, {0, 8, 0}});
    doc.AddGridLine({"B", {10, 0, 0}, {10, 8, 0}});
    doc.AddGridLine({"1", {0, 0, 0}, {10, 0, 0}});
    doc.AddGridLine({"2", {0, 8, 0}, {10, 8, 0}});

    doc.AddFamilyType({"SL-HOUSE", "Floor", "Concrete Slab 200mm", IfcElementType::Slab, "Concrete C30", 0.20, 0.20, 165.0, "1HR", 0.0});
    doc.AddFamilyType({"WT-SIDING", "Basic Wall", "Exterior Wood Siding", IfcElementType::Wall, "Wood / Insulation", 0.20, 3.00, 220.0, "1HR", 21.0});
    doc.AddFamilyType({"RF-GABLE", "Gable Roof", "Asphalt Shingle 4:12", IfcElementType::Roof, "Wood Truss + Shingle", 0.30, 2.20, 195.0, "1HR", 38.0});
    doc.AddFamilyType({"DR-FRONT", "Entry Door", "900x2100mm", IfcElementType::Door, "Solid Wood", 0.20, 2.10, 1200.0, "", 0.0});
    doc.AddFamilyType({"WN-RES", "Casement Window", "1500x1200mm", IfcElementType::Window, "Double Glazing", 0.20, 1.20, 950.0, "", 4.5});

    doc.AddElement({"SLAB_H", "Foundation Slab", IfcElementType::Slab, IfcDiscipline::Structure, "LVL_1", "", "Concrete C30", "SL-HOUSE", BimPhase::NewConstruction, {{0, 0, -0.20}, {10, 8, 0.0}}, {}});
    doc.AddElement({"WALL_HS", "South Wall", IfcElementType::Wall, IfcDiscipline::Architecture, "LVL_1", "", "Wood / Insulation", "WT-SIDING", BimPhase::NewConstruction, {{0, 0, 0.0}, {10, 0.20, 3.0}}, {}});
    doc.AddElement({"WALL_HN", "North Wall", IfcElementType::Wall, IfcDiscipline::Architecture, "LVL_1", "", "Wood / Insulation", "WT-SIDING", BimPhase::NewConstruction, {{0, 7.80, 0.0}, {10, 8.0, 3.0}}, {}});
    doc.AddElement({"WALL_HW", "West Wall", IfcElementType::Wall, IfcDiscipline::Architecture, "LVL_1", "", "Wood / Insulation", "WT-SIDING", BimPhase::NewConstruction, {{0, 0.20, 0.0}, {0.20, 7.80, 3.0}}, {}});
    doc.AddElement({"WALL_HE", "East Wall", IfcElementType::Wall, IfcDiscipline::Architecture, "LVL_1", "", "Wood / Insulation", "WT-SIDING", BimPhase::NewConstruction, {{9.80, 0.20, 0.0}, {10.0, 7.80, 3.0}}, {}});
    doc.AddElement({"DOOR_H", "Front Entry", IfcElementType::Door, IfcDiscipline::Architecture, "LVL_1", "WALL_HS", "Solid Wood", "DR-FRONT", BimPhase::NewConstruction, {{4.5, 0.0, 0.0}, {5.4, 0.20, 2.1}}, {}});
    doc.AddElement({"WIN_HS1", "Living Window", IfcElementType::Window, IfcDiscipline::Architecture, "LVL_1", "WALL_HS", "Double Glazing", "WN-RES", BimPhase::NewConstruction, {{1.5, 0.0, 0.9}, {3.2, 0.20, 2.1}}, {}});
    doc.AddElement({"WIN_HS2", "Dining Window", IfcElementType::Window, IfcDiscipline::Architecture, "LVL_1", "WALL_HS", "Double Glazing", "WN-RES", BimPhase::NewConstruction, {{6.8, 0.0, 0.9}, {8.5, 0.20, 2.1}}, {}});
    doc.AddElement({"ROOF_GABLE", "Gable Roof", IfcElementType::Roof, IfcDiscipline::Architecture, "LVL_2", "", "Wood Truss + Shingle", "RF-GABLE", BimPhase::NewConstruction, {{-0.4, -0.4, 3.0}, {10.4, 8.4, 5.2}}, {{"RoofStyle", "Gable"}}});
    return doc;
}

IfcDocument BimViewerSession::BuildTowerTemplate(int storyCount) {
    const int floors = std::max(2, std::min(storyCount, 12));
    IfcDocument doc("SPARK3D " + std::to_string(floors) + "-Story Mixed-Use Tower");
    const double h = 3.6;
    for (int f = 0; f <= floors; ++f) {
        doc.AddLevel({"LVL_" + std::to_string(f + 1), "Level " + std::to_string(f + 1), f * h});
    }
    doc.AddGridLine({"A", {0, 0, 0}, {0, 18, 0}});
    doc.AddGridLine({"B", {6, 0, 0}, {6, 18, 0}});
    doc.AddGridLine({"C", {12, 0, 0}, {12, 18, 0}});
    doc.AddGridLine({"D", {18, 0, 0}, {18, 18, 0}});

    doc.AddFamilyType({"SL-TOWER", "Floor", "Post-Tension Slab 250mm", IfcElementType::Slab, "Concrete C40", 0.25, 0.25, 190.0, "2HR", 0.0});
    doc.AddFamilyType({"COL-TOWER", "W-Wide Flange", "W14x90", IfcElementType::Column, "Steel A992", 0.35, h, 4500.0, "3HR", 0.0});
    doc.AddFamilyType({"BM-TOWER", "W-Wide Flange", "W18x35", IfcElementType::Beam, "Steel A992", 0.25, 0.45, 4200.0, "2HR", 0.0});
    doc.AddFamilyType({"CW-TOWER", "Curtain Wall", "Unitized Low-E", IfcElementType::Window, "Low-E Curtain Wall", 0.15, h - 0.25, 1200.0, "", 5.0});

    for (int f = 0; f < floors; ++f) {
        const std::string lid = "LVL_" + std::to_string(f + 1);
        const double z = f * h;
        doc.AddElement({"SLAB_T_" + std::to_string(f + 1), "Floor Slab L" + std::to_string(f + 1),
                        IfcElementType::Slab, IfcDiscipline::Structure, lid, "", "Concrete C40", "SL-TOWER",
                        BimPhase::NewConstruction, {{0, 0, z - 0.25}, {18, 18, z}}, {}});
        // 4x4 column grid per floor
        for (int ix = 0; ix < 4; ++ix) {
            for (int iy = 0; iy < 4; ++iy) {
                const double x = ix * 6.0;
                const double y = iy * 6.0;
                doc.AddElement({"COL_T_" + std::to_string(f + 1) + "_" + std::to_string(ix) + "_" + std::to_string(iy),
                                "Column L" + std::to_string(f + 1), IfcElementType::Column, IfcDiscipline::Structure,
                                lid, "", "Steel A992", "COL-TOWER", BimPhase::NewConstruction,
                                {{x - 0.18, y - 0.18, z}, {x + 0.18, y + 0.18, z + h - 0.25}}, {}});
            }
        }
        // Perimeter beams & glazed curtain walls
        doc.AddElement({"BM_T_" + std::to_string(f + 1) + "_S", "Spandrel Beam S",
                        IfcElementType::Beam, IfcDiscipline::Structure, lid, "", "Steel A992", "BM-TOWER",
                        BimPhase::NewConstruction, {{0.2, 0.0, z + h - 0.70}, {17.8, 0.25, z + h - 0.25}}, {}});
        doc.AddElement({"CW_T_" + std::to_string(f + 1) + "_S", "Curtain Wall S",
                        IfcElementType::Window, IfcDiscipline::Architecture, lid, "", "Low-E Curtain Wall", "CW-TOWER",
                        BimPhase::NewConstruction, {{0.2, -0.35, z}, {17.8, -0.20, z + h - 0.70}}, {}});
        doc.AddElement({"CW_T_" + std::to_string(f + 1) + "_N", "Curtain Wall N",
                        IfcElementType::Window, IfcDiscipline::Architecture, lid, "", "Low-E Curtain Wall", "CW-TOWER",
                        BimPhase::NewConstruction, {{0.2, 18.20, z}, {17.8, 18.35, z + h - 0.70}}, {}});
    }
    const double zTop = floors * h;
    doc.AddElement({"ROOF_TOWER", "Tower Roof Slab", IfcElementType::Roof, IfcDiscipline::Architecture,
                    "LVL_" + std::to_string(floors + 1), "", "Membrane + Concrete", "SL-TOWER",
                    BimPhase::NewConstruction, {{0, 0, zTop - 0.25}, {18, 18, zTop}}, {}});
    return doc;
}

void BimViewerSession::PushUndoSnapshot() {
    undoStack_.push_back(document_);
    if (undoStack_.size() > 50) {
        undoStack_.erase(undoStack_.begin());
    }
    redoStack_.clear();
}

bool BimViewerSession::DeleteElement(std::string_view globalId) {
    if (!document_.FindElement(globalId)) {
        return false;
    }
    PushUndoSnapshot();
    return document_.RemoveElement(globalId, true);
}

bool BimViewerSession::Undo() {
    if (undoStack_.empty()) {
        return false;
    }
    redoStack_.push_back(document_);
    document_ = std::move(undoStack_.back());
    undoStack_.pop_back();
    return true;
}

bool BimViewerSession::Redo() {
    if (redoStack_.empty()) {
        return false;
    }
    undoStack_.push_back(document_);
    document_ = std::move(redoStack_.back());
    redoStack_.pop_back();
    return true;
}

void BimViewerSession::SetLevelVisible(const std::string& levelGlobalId, bool visible) {
    if (visible) hiddenLevels_.erase(levelGlobalId);
    else hiddenLevels_.insert(levelGlobalId);
}

bool BimViewerSession::IsLevelVisible(std::string_view levelGlobalId) const {
    return hiddenLevels_.find(std::string(levelGlobalId)) == hiddenLevels_.end();
}

void BimViewerSession::SetDisciplineVisible(IfcDiscipline discipline, bool visible) {
    if (visible) hiddenDisciplines_.erase(discipline);
    else hiddenDisciplines_.insert(discipline);
}

bool BimViewerSession::IsDisciplineVisible(IfcDiscipline discipline) const {
    return hiddenDisciplines_.find(discipline) == hiddenDisciplines_.end();
}

void BimViewerSession::SetCategoryVisible(IfcElementType type, bool visible) {
    if (visible) hiddenCategories_.erase(type);
    else hiddenCategories_.insert(type);
}

bool BimViewerSession::IsCategoryVisible(IfcElementType type) const {
    return hiddenCategories_.find(type) == hiddenCategories_.end();
}

void BimViewerSession::SetWorksetVisible(const std::string& worksetId, bool visible) {
    if (visible) hiddenWorksets_.erase(worksetId);
    else hiddenWorksets_.insert(worksetId);
}

bool BimViewerSession::IsWorksetVisible(std::string_view worksetId) const {
    return hiddenWorksets_.find(std::string(worksetId)) == hiddenWorksets_.end();
}

void BimViewerSession::ResetSectionBoxToProjectBounds() {
    double minX = std::numeric_limits<double>::max();
    double minY = minX, minZ = minX;
    double maxX = std::numeric_limits<double>::lowest();
    double maxY = maxX, maxZ = maxX;
    bool any = false;
    for (const auto& el : document_.Elements()) {
        minX = std::min(minX, el.bounds.min.x);
        minY = std::min(minY, el.bounds.min.y);
        minZ = std::min(minZ, el.bounds.min.z);
        maxX = std::max(maxX, el.bounds.max.x);
        maxY = std::max(maxY, el.bounds.max.y);
        maxZ = std::max(maxZ, el.bounds.max.z);
        any = true;
    }
    if (any) {
        sectionBox_.bounds = {{minX, minY, minZ}, {maxX, maxY, maxZ}};
    }
    sectionBox_.enabled = false;
}

ColorRgba BimViewerSession::DefaultColorFor(
    IfcDiscipline discipline,
    IfcElementType type,
    bool isClashing) noexcept {
    if (isClashing) {
        return {0.92f, 0.16f, 0.16f, 1.0f}; // High-contrast clash red
    }
    if (type == IfcElementType::Window) {
        return {0.45f, 0.78f, 0.96f, 0.45f};
    }
    if (type == IfcElementType::Space) {
        return {0.85f, 0.92f, 1.0f, 0.12f};
    }
    switch (discipline) {
    case IfcDiscipline::Architecture: return {0.84f, 0.80f, 0.74f, 1.0f};
    case IfcDiscipline::Structure:    return {0.44f, 0.50f, 0.58f, 1.0f};
    case IfcDiscipline::MEP:          return {0.18f, 0.62f, 0.82f, 1.0f};
    case IfcDiscipline::Site:         return {0.42f, 0.66f, 0.40f, 1.0f};
    default:                          return {0.75f, 0.75f, 0.75f, 1.0f};
    }
}

RenderScene BimViewerSession::BuildRenderScene() const {
    RenderScene scene;
    std::set<std::string> clashIds;
    if (highlightClashes_) {
        for (const auto& c : document_.DetectClashes(true, 0.0)) {
            const auto elA = document_.FindElement(c.elementAGlobalId);
            const auto elB = document_.FindElement(c.elementBGlobalId);
            if (!elA || !elB) continue;
            if (!IsLevelVisible(elA->levelGlobalId) || !IsLevelVisible(elB->levelGlobalId)) continue;
            if (!IsDisciplineVisible(elA->discipline) || !IsDisciplineVisible(elB->discipline)) continue;
            clashIds.insert(c.elementAGlobalId);
            clashIds.insert(c.elementBGlobalId);
        }
    }

    double minX = std::numeric_limits<double>::max();
    double minY = minX, minZ = minX;
    double maxX = std::numeric_limits<double>::lowest();
    double maxY = maxX, maxZ = maxX;
    bool any = false;

    for (const auto& el : document_.Elements()) {
        if (!IsLevelVisible(el.levelGlobalId)) continue;
        if (!IsDisciplineVisible(el.discipline)) continue;
        if (!IsCategoryVisible(el.type)) continue;
        if (!hiddenWorksets_.empty()) {
            std::string wsId = "WS_ARCH";
            if (auto it = el.properties.find("Workset"); it != el.properties.end()) {
                wsId = it->second;
            } else if (el.discipline == IfcDiscipline::Structure) {
                wsId = "WS_STRUCT";
            } else if (el.discipline == IfcDiscipline::MEP) {
                wsId = "WS_MEP";
            } else if (el.discipline == IfcDiscipline::Site) {
                wsId = "WS_SITE";
            }
            if (!IsWorksetVisible(wsId)) continue;
        }
        if (!PassesPhaseFilter(el.phase, phaseFilter_)) continue;
        if (sectionBox_.enabled && !el.bounds.Intersects(sectionBox_.bounds)) continue;

        const Aabb3 bb = sectionBox_.enabled ? ClipAabb(el.bounds, sectionBox_.bounds) : el.bounds;
        if (bb.Volume() <= 0.0) continue;

        RenderMeshNode node;
        node.globalId = el.globalId;
        node.name = el.name;
        node.type = el.type;
        node.discipline = el.discipline;
        node.levelGlobalId = el.levelGlobalId;
        node.clippedBounds = bb;
        node.hasClash = highlightClashes_ && clashIds.contains(el.globalId);
        node.color = DefaultColorFor(el.discipline, el.type, node.hasClash);
        // Revit-style Phase Graphics tinting when not clashing
        if (!node.hasClash && el.phase == BimPhase::Demolished) {
            node.color = {0.88f, 0.25f, 0.25f, 0.42f};
        } else if (!node.hasClash && el.phase == BimPhase::Existing && el.type != IfcElementType::Window) {
            node.color = {0.58f, 0.60f, 0.64f, 0.88f};
        }
        if (el.type == IfcElementType::Stair) {
            int steps = 12;
            if (auto it = el.properties.find("StepCount"); it != el.properties.end()) {
                try { steps = std::stoi(it->second); } catch (...) { steps = 12; }
            }
            AppendStairMesh(bb, steps, node.vertices, node.indices);
        } else if (el.type == IfcElementType::Roof &&
                   el.properties.contains("RoofStyle") &&
                   el.properties.at("RoofStyle") == "Gable") {
            node.color = {0.50f, 0.36f, 0.30f, 1.0f}; // Solid architectural shingle terracotta-slate
            AppendPitchedRoofMesh(bb, node.vertices, node.indices);
        } else {
            if (el.type == IfcElementType::Roof) {
                node.color.a = 0.35f; // Flat office roof translucent so interior frame stays visible
            }
            AppendBoxMesh(bb, node.vertices, node.indices);
        }

        if (node.hasClash) ++scene.clashHighlightedCount;
        scene.totalVertices += node.vertices.size();
        scene.totalTriangles += node.indices.size() / 3;

        minX = std::min(minX, bb.min.x);
        minY = std::min(minY, bb.min.y);
        minZ = std::min(minZ, bb.min.z);
        maxX = std::max(maxX, bb.max.x);
        maxY = std::max(maxY, bb.max.y);
        maxZ = std::max(maxZ, bb.max.z);
        any = true;

        scene.nodes.push_back(std::move(node));
    }

    if (any) {
        scene.bounds = {{minX, minY, minZ}, {maxX, maxY, maxZ}};
    }
    return scene;
}

ElementInspection BimViewerSession::InspectElement(std::string_view globalId) const {
    ElementInspection info;
    const auto el = document_.FindElement(globalId);
    if (!el) return info;

    info.found = true;
    info.globalId = el->globalId;
    info.name = el->name;
    info.ifcEntity = ToIfcEntityName(el->type);
    info.discipline = ToDisciplineLabel(el->discipline);
    if (const auto lvl = document_.FindLevel(el->levelGlobalId)) {
        info.levelName = lvl->name;
        info.levelElevationMeters = lvl->elevationMeters;
    } else {
        info.levelName = "Unassigned";
    }
    info.materialName = el->materialName;
    info.familyTypeId = el->familyTypeId;
    if (const auto ft = document_.FindFamilyType(el->familyTypeId)) {
        info.familyName = ft->familyName;
        info.typeName = ft->typeName;
    }
    info.phase = ToPhaseLabel(el->phase);
    info.hostGlobalId = el->hostGlobalId;
    info.volumeM3 = el->bounds.Volume();
    info.footprintM2 = std::max(0.0, el->bounds.SizeX()) * std::max(0.0, el->bounds.SizeY());
    info.bounds = el->bounds;
    info.properties = el->properties;

    for (const auto& c : document_.DetectClashes(true, 0.0)) {
        if (c.elementAGlobalId == globalId || c.elementBGlobalId == globalId) {
            info.clashIds.push_back(c.id);
        }
    }
    return info;
}

Result<bool> BimViewerSession::ExportSceneObj(
    const RenderScene& scene,
    const std::filesystem::path& outputPath) {
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return Result<bool>::Failure("Failed to open OBJ output file: " + outputPath.string());
    }
    ofs << std::fixed << std::setprecision(4);
    ofs << "# SPARK3D-BIM Stage A Export\n";
    std::size_t vOffset = 1;
    for (const auto& node : scene.nodes) {
        ofs << "o " << node.globalId << "\n";
        for (const auto& v : node.vertices) {
            ofs << "v " << v.position.x << " " << v.position.y << " " << v.position.z << "\n";
        }
        for (std::size_t i = 0; i + 2 < node.indices.size(); i += 3) {
            ofs << "f " << (vOffset + node.indices[i])
                << " " << (vOffset + node.indices[i + 1])
                << " " << (vOffset + node.indices[i + 2]) << "\n";
        }
        vOffset += node.vertices.size();
    }
    return Result<bool>::Success(true);
}

} // namespace spark3d::bim
