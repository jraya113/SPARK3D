#include "spark3d/bim/dxf_exporter.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace spark3d::bim {

namespace {

void WriteHeader(std::ostringstream& out) {
    out << "0\nSECTION\n2\nHEADER\n"
        << "9\n$ACADVER\n1\nAC1009\n"
        << "9\n$INSUNITS\n70\n6\n" // meters
        << "0\nENDSEC\n";
}

void WriteLayer(std::ostringstream& out, const char* name, int colorIndex) {
    out << "0\nLAYER\n2\n" << name << "\n70\n0\n62\n" << colorIndex << "\n6\nCONTINUOUS\n";
}

void WriteTables(std::ostringstream& out) {
    out << "0\nSECTION\n2\nTABLES\n0\nTABLE\n2\nLAYER\n70\n10\n";
    WriteLayer(out, "A-WALL", 7);
    WriteLayer(out, "A-DOOR", 30);
    WriteLayer(out, "A-GLAZ", 4);
    WriteLayer(out, "A-ROOF", 1);
    WriteLayer(out, "S-COLS", 5);
    WriteLayer(out, "S-BEAM", 6);
    WriteLayer(out, "S-GRID", 8);
    WriteLayer(out, "M-DUCT", 3);
    WriteLayer(out, "P-PIPE", 140);
    WriteLayer(out, "A-ANNO", 7);
    out << "0\nENDTAB\n0\nENDSEC\n";
}

void WriteLine(std::ostringstream& out, const char* layer,
               double x1, double y1, double x2, double y2) {
    out << "0\nLINE\n8\n" << layer
        << "\n10\n" << x1 << "\n20\n" << y1 << "\n30\n0.0"
        << "\n11\n" << x2 << "\n21\n" << y2 << "\n31\n0.0\n";
}

void WriteRect(std::ostringstream& out, const char* layer,
               double x1, double y1, double x2, double y2) {
    WriteLine(out, layer, x1, y1, x2, y1);
    WriteLine(out, layer, x2, y1, x2, y2);
    WriteLine(out, layer, x2, y2, x1, y2);
    WriteLine(out, layer, x1, y2, x1, y1);
}

void WriteCircle(std::ostringstream& out, const char* layer,
                 double cx, double cy, double r) {
    out << "0\nCIRCLE\n8\n" << layer
        << "\n10\n" << cx << "\n20\n" << cy << "\n30\n0.0"
        << "\n40\n" << r << "\n";
}

void WriteText(std::ostringstream& out, const char* layer,
               double x, double y, double height, const std::string& text) {
    out << "0\nTEXT\n8\n" << layer
        << "\n10\n" << x << "\n20\n" << y << "\n30\n0.0"
        << "\n40\n" << height << "\n1\n" << text << "\n";
}

const char* LayerFor(IfcElementType type) noexcept {
    switch (type) {
    case IfcElementType::Wall:    return "A-WALL";
    case IfcElementType::Door:    return "A-DOOR";
    case IfcElementType::Window:  return "A-GLAZ";
    case IfcElementType::Roof:    return "A-ROOF";
    case IfcElementType::CurtainWall: return "A-GLAZ";
    case IfcElementType::Stair:
    case IfcElementType::Ramp:
    case IfcElementType::Railing: return "A-FLOR-STRS";
    case IfcElementType::Ceiling: return "A-CLNG";
    case IfcElementType::Column:  return "S-COLS";
    case IfcElementType::Beam:    return "S-BEAM";
    case IfcElementType::Footing: return "S-COLS";
    case IfcElementType::Duct:    return "M-DUCT";
    case IfcElementType::Pipe:    return "P-PIPE";
    case IfcElementType::Space:   return "A-ANNO";
    default:                      return "A-WALL";
    }
}

void BeginEntities(std::ostringstream& out) {
    out << "0\nSECTION\n2\nENTITIES\n";
}

void EndDxf(std::ostringstream& out) {
    out << "0\nENDSEC\n0\nEOF\n";
}

} // namespace

Result<std::string> DxfExporter::ExportFloorPlanDxf(
    const IfcDocument& doc,
    const std::string& levelGlobalId) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) {
        return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    }

    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    WriteHeader(out);
    WriteTables(out);
    BeginEntities(out);

    for (const auto& g : doc.GridLines()) {
        WriteLine(out, "S-GRID", g.start.x, g.start.y, g.end.x, g.end.y);
        WriteCircle(out, "S-GRID", g.start.x, g.start.y - 0.6, 0.35);
        WriteText(out, "A-ANNO", g.start.x - 0.12, g.start.y - 0.72, 0.28, g.label);
    }

    for (const auto& e : doc.Elements()) {
        if (e.levelGlobalId != levelGlobalId) continue;
        if (e.type == IfcElementType::Slab || e.type == IfcElementType::Roof) continue;
        const auto& b = e.bounds;
        if (e.type == IfcElementType::Space) {
            const Vec3 c = b.Center();
            WriteText(out, "A-ANNO", c.x - 1.0, c.y, 0.32, e.name);
            continue;
        }
        WriteRect(out, LayerFor(e.type), b.min.x, b.min.y, b.max.x, b.max.y);
    }

    WriteText(out, "A-ANNO", 0.0, -2.0, 0.45, "FLOOR PLAN: " + lvl->name);
    EndDxf(out);
    return Result<std::string>::Success(out.str());
}

Result<std::string> DxfExporter::ExportSectionDxf(
    const IfcDocument& doc,
    char cutAxis,
    double cutPositionMeters) {
    const char axis = (cutAxis == 'x' || cutAxis == 'X') ? 'X' : 'Y';
    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    WriteHeader(out);
    WriteTables(out);
    BeginEntities(out);

    double minU = 0.0;
    double maxU = 18.0;
    for (const auto& e : doc.Elements()) {
        const auto& b = e.bounds;
        const double u0 = (axis == 'X') ? b.min.y : b.min.x;
        const double u1 = (axis == 'X') ? b.max.y : b.max.x;
        minU = std::min(minU, u0);
        maxU = std::max(maxU, u1);
    }

    for (const auto& lvl : doc.Levels()) {
        WriteLine(out, "S-GRID", minU - 1.5, lvl.elevationMeters, maxU + 1.5, lvl.elevationMeters);
        WriteText(out, "A-ANNO", maxU + 1.7, lvl.elevationMeters + 0.08, 0.25, lvl.name);
    }

    const double sliceHalfWidth = 1.5;
    for (const auto& e : doc.Elements()) {
        if (e.type == IfcElementType::Space) continue;
        const auto& b = e.bounds;
        const double cMin = (axis == 'X') ? b.min.x : b.min.y;
        const double cMax = (axis == 'X') ? b.max.x : b.max.y;
        if (cMax < cutPositionMeters - sliceHalfWidth || cMin > cutPositionMeters + sliceHalfWidth) {
            continue;
        }
        const double u0 = (axis == 'X') ? b.min.y : b.min.x;
        const double u1 = (axis == 'X') ? b.max.y : b.max.x;
        WriteRect(out, LayerFor(e.type), u0, b.min.z, u1, b.max.z);
    }

    WriteText(out, "A-ANNO", minU, -1.5, 0.45,
              std::string("SECTION ") + axis + " = " + NumberText(cutPositionMeters));
    EndDxf(out);
    return Result<std::string>::Success(out.str());
}

Result<std::string> DxfExporter::ExportElevationDxf(
    const IfcDocument& doc,
    ElevationDirection direction) {
    const bool lookAlongY = (direction == ElevationDirection::North || direction == ElevationDirection::South);
    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    WriteHeader(out);
    WriteTables(out);
    BeginEntities(out);

    double minU = 0.0;
    double maxU = 18.0;
    for (const auto& e : doc.Elements()) {
        const auto& b = e.bounds;
        minU = std::min(minU, lookAlongY ? b.min.x : b.min.y);
        maxU = std::max(maxU, lookAlongY ? b.max.x : b.max.y);
    }

    for (const auto& lvl : doc.Levels()) {
        WriteLine(out, "S-GRID", minU - 1.5, lvl.elevationMeters, maxU + 1.5, lvl.elevationMeters);
        WriteText(out, "A-ANNO", maxU + 1.7, lvl.elevationMeters + 0.08, 0.25, lvl.name);
    }

    for (const auto& e : doc.Elements()) {
        if (e.type == IfcElementType::Space || e.type == IfcElementType::Duct || e.type == IfcElementType::Pipe) {
            continue;
        }
        const auto& b = e.bounds;
        const double u0 = lookAlongY ? b.min.x : b.min.y;
        const double u1 = lookAlongY ? b.max.x : b.max.y;
        WriteRect(out, LayerFor(e.type), u0, b.min.z, u1, b.max.z);
    }

    const char* label = "SOUTH";
    switch (direction) {
    case ElevationDirection::North: label = "NORTH"; break;
    case ElevationDirection::South: label = "SOUTH"; break;
    case ElevationDirection::East:  label = "EAST";  break;
    case ElevationDirection::West:  label = "WEST";  break;
    }
    WriteText(out, "A-ANNO", minU, -1.5, 0.45, std::string("ELEVATION: ") + label);
    EndDxf(out);
    return Result<std::string>::Success(out.str());
}

Result<bool> DxfExporter::WriteDxfFile(
    const std::string& dxfContent,
    const std::filesystem::path& outputPath) {
    if (outputPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(outputPath.parent_path(), ec);
    }
    std::ofstream f(outputPath, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return Result<bool>::Failure("Failed to open DXF output file: " + PathText(outputPath));
    }
    f << dxfContent;
    if (!f.good()) {
        return Result<bool>::Failure("Failed to write DXF output file: " + PathText(outputPath));
    }
    return Result<bool>::Success(true);
}

} // namespace spark3d::bim
