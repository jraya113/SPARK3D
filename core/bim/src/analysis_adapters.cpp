#include "spark3d/bim/analysis_adapters.hpp"
#include "spark3d/bim/element_shape.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <fstream>
#include <iomanip>
#include <sstream>

namespace spark3d::bim {

Result<std::string> BuildingAnalysisAdapters::GenerateOpenSeesTcl(
    const IfcDocument& doc,
    double youngModulusPa,
    double sectionAreaM2,
    double inertiaM4) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    out << "# Spark Designer -> OpenSees 3D Frame Model\n";
    out << "# Project: " << doc.ProjectName() << "\n";
    out << "model BasicBuilder -ndm 3 -ndf 6\n";
    out << "geomTransf Linear 1 0 1 0\n\n";

    int nodeId = 1;
    int elemId = 1;
    int memberCount = 0;

    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Column && el.type != IfcElementType::Beam) {
            continue;
        }
        const auto c = el.bounds.Center();
        Vec3 p0{}, p1{};
        if (el.type == IfcElementType::Column) {
            p0 = {c.x, c.y, el.bounds.min.z};
            p1 = {c.x, c.y, el.bounds.max.z};
        } else if (el.bounds.SizeX() >= el.bounds.SizeY()) {
            p0 = {el.bounds.min.x, c.y, c.z};
            p1 = {el.bounds.max.x, c.y, c.z};
        } else {
            p0 = {c.x, el.bounds.min.y, c.z};
            p1 = {c.x, el.bounds.max.y, c.z};
        }

        const int n0 = nodeId++;
        const int n1 = nodeId++;
        out << "# " << el.globalId << " (" << el.name << ")\n";
        out << "node " << n0 << " " << p0.x << " " << p0.y << " " << p0.z << "\n";
        out << "node " << n1 << " " << p1.x << " " << p1.y << " " << p1.z << "\n";
        if (el.type == IfcElementType::Column && p0.z <= 0.05) {
            out << "fix " << n0 << " 1 1 1 1 1 1\n";
        }
        out << "element elasticBeamColumn " << elemId++ << " " << n0 << " " << n1 << " "
            << std::scientific << std::setprecision(4)
            << sectionAreaM2 << " " << youngModulusPa << " " << (youngModulusPa * 0.385) << " "
            << (inertiaM4 * 0.2) << " " << inertiaM4 << " " << inertiaM4 << " 1\n"
            << std::fixed << std::setprecision(4);
        ++memberCount;
    }

    if (memberCount == 0) {
        return Result<std::string>::Failure("No structural Columns or Beams found for OpenSees export.");
    }

    out << "\n# Modal eigenvalue request (first 3 modes)\n";
    out << "set lambdas [eigen 3]\n";
    out << "puts \"SPARK3D_OPENSEES_MEMBERS=" << memberCount << "\"\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> BuildingAnalysisAdapters::GenerateEnergyPlusIdf(
    const IfcDocument& doc,
    double heatingSetpointC,
    double coolingSetpointC) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3);
    out << "! Spark Designer -> EnergyPlus IDF Starter Model\n";
    out << "! Project: " << doc.ProjectName() << "\n\n";
    out << "Version,24.2;\n\n";
    out << "Building,\n  " << doc.ProjectName() << ", 0.0, City, 0.04, 0.4, FullExterior, 25, 6;\n\n";

    int spaceCount = 0;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Space) continue;
        const auto c = el.bounds.Center();
        out << "Zone,\n"
            << "  " << el.globalId << ",\n"
            << "  0.0,\n"
            << "  " << c.x << ", " << c.y << ", " << el.bounds.min.z << ",\n"
            << "  1, 1,\n"
            << "  " << el.bounds.SizeZ() << ",\n"
            << "  " << SolidVolume(el) << ";\n\n";
        ++spaceCount;
    }

    out << "! Heating/Cooling Thermostat Setpoints (C)\n";
    out << "Schedule:Constant,HeatingSetpoint,Temperature," << heatingSetpointC << ";\n";
    out << "Schedule:Constant,CoolingSetpoint,Temperature," << coolingSetpointC << ";\n";

    if (spaceCount == 0) {
        return Result<std::string>::Failure("No IfcSpace elements found for EnergyPlus export.");
    }
    return Result<std::string>::Success(out.str());
}

Result<std::string> BuildingAnalysisAdapters::GenerateRadianceRad(const IfcDocument& doc) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    out << "# Spark Designer -> Radiance Daylighting Scene\n";
    out << "# Project: " << doc.ProjectName() << "\n\n";
    out << "void plastic mat_wall 0 0 5 0.72 0.70 0.66 0.02 0.1\n";
    out << "void plastic mat_struct 0 0 5 0.45 0.48 0.52 0.10 0.15\n";
    out << "void glass mat_glazing 0 0 3 0.75 0.85 0.88\n\n";

    int exported = 0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        const char* mat = (el.type == IfcElementType::Window)
                              ? "mat_glazing"
                              : (el.discipline == IfcDiscipline::Structure ? "mat_struct" : "mat_wall");
        const auto& b = el.bounds;
        out << mat << " box " << el.globalId << "\n"
            << "0\n0\n"
            << "12 " << b.min.x << " " << b.min.y << " " << b.min.z << " "
            << b.SizeX() << " 0 0 0 " << b.SizeY() << " 0 0 0 " << b.SizeZ() << "\n\n";
        ++exported;
    }

    if (exported == 0) {
        return Result<std::string>::Failure("No geometry elements found for Radiance export.");
    }
    return Result<std::string>::Success(out.str());
}

Result<bool> BuildingAnalysisAdapters::WriteTextFile(
    const std::string& content,
    const std::filesystem::path& outputPath) {
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return Result<bool>::Failure("Failed to open output file: " + PathText(outputPath));
    }
    ofs << content;
    return Result<bool>::Success(true);
}

} // namespace spark3d::bim
