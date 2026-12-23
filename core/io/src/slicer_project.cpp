#include "spark3d/io/slicer_project.hpp"

#include "mesh_parts.hpp"
#include "spark3d/process/process_runner.hpp"

#include <Bindings/Cpp/lib3mf_implicit.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <locale>
#include <sstream>
#include <utility>

namespace spark3d::io {

namespace {

constexpr const char* kCura = "http://software.ultimaker.com/xml/cura/3mf/2015/10";
constexpr const char* kIdentity = "1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1";
constexpr double kLineWidth = 0.45; // mm, of the usual nozzle of 0.4 mm

const char* PatternName(SlicerPattern pattern, Slicer slicer) {
    const bool cura = slicer == Slicer::Cura;
    switch (pattern) {
    case SlicerPattern::Grid: return "grid";
    case SlicerPattern::Lines: return cura ? "lines" : slicer == Slicer::OrcaSlicer ? "zig-zag" : "rectilinear";
    case SlicerPattern::Triangles: return "triangles";
    case SlicerPattern::Cubic: return "cubic";
    case SlicerPattern::Gyroid: return "gyroid";
    case SlicerPattern::Honeycomb: return cura ? "trihexagon" : "honeycomb"; // Cura has no plain honeycomb.
    }
    return "grid";
}

std::string Number(double value) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::round(value * 1000.0) / 1000.0;
    return text.str();
}

std::string Percent(double share) { return std::to_string(std::lround(100.0 * share)); }

std::string Escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
        }
    }
    return out;
}

int WallLoops(const SlicerProject& project) { return std::max(0, static_cast<int>(std::lround(project.wall / kLineWidth))); }

class Writer {
public:
    Writer(const SlicerProject& project, Slicer slicer)
        : project_(project),
          slicer_(slicer),
          wrapper_(Lib3MF::CWrapper::loadLibrary()),
          model_(wrapper_->CreateModel()) {
        model_->SetUnit(Lib3MF::eModelUnit::MilliMeter);
    }

    void Write(const std::filesystem::path& path) {
        switch (slicer_) {
        case Slicer::PrusaSlicer: ForPrusa(); break;
        case Slicer::OrcaSlicer: ForOrca(); break;
        case Slicer::Cura: ForCura(); break;
        }
        model_->QueryWriter("3mf")->WriteToFile(process::PathToUtf8(path));
    }

private:
    using Metadata = std::vector<std::pair<std::string, std::string>>;

    static void Append(const kernel::Triangles& mesh, std::vector<Lib3MF::sPosition>& points, std::vector<Lib3MF::sTriangle>& triangles) {
        const auto first = static_cast<std::uint32_t>(points.size());
        for (const auto& p : mesh.points) {
            points.push_back({{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}});
        }
        for (const auto& t : mesh.corners) {
            triangles.push_back({{first + t[0], first + t[1], first + t[2]}});
        }
    }

    Lib3MF::PMeshObject AddMesh(const kernel::Triangles& mesh, const std::string& name) {
        std::vector<Lib3MF::sPosition> points;
        std::vector<Lib3MF::sTriangle> triangles;
        Append(mesh, points, triangles);
        auto object = model_->AddMeshObject();
        object->SetName(name);
        object->SetGeometry(points, triangles);
        return object;
    }

    [[nodiscard]] std::string RegionName(std::size_t i) const { return "Infill " + Percent(project_.regions[i].infill) + " %"; }

    void Attach(const std::string& name, const std::string& text) {
        const std::vector<Lib3MF_uint8> bytes(text.begin(), text.end());
        model_->AddCustomContentType("config", "text/xml");
        model_->AddAttachment("/Metadata/" + name, "urn:spark3d:slicer-settings")->ReadFromBuffer(bytes);
    }

    /// All meshes are one object. The settings say which triangles belong to which region.
    void ForPrusa() {
        std::vector<Lib3MF::sPosition> points;
        std::vector<Lib3MF::sTriangle> triangles;
        std::ostringstream text;
        text.imbue(std::locale::classic());
        const auto volume = [&](const kernel::Triangles& mesh, const std::string& name, const Metadata& settings) {
            const std::size_t first = triangles.size();
            Append(mesh, points, triangles);
            text << "  <volume firstid=\"" << first << "\" lastid=\"" << triangles.size() - 1 << "\">\n"
                 << "   <metadata type=\"volume\" key=\"name\" value=\"" << Escaped(name) << "\"/>\n";
            for (const auto& [key, value] : settings) {
                text << "   <metadata type=\"volume\" key=\"" << key << "\" value=\"" << value << "\"/>\n";
            }
            text << "   <metadata type=\"volume\" key=\"matrix\" value=\"" << kIdentity << "\"/>\n  </volume>\n";
        };
        const std::string pattern = PatternName(project_.pattern, slicer_);
        volume(project_.body, project_.name, {{"volume_type", "ModelPart"}});
        for (std::size_t i = 0; i < project_.regions.size(); ++i) {
            volume(project_.regions[i].space, RegionName(i),
                   {{"modifier", "1"},
                    {"volume_type", "ParameterModifier"},
                    {"fill_density", Percent(project_.regions[i].infill) + "%"},
                    {"fill_pattern", pattern}});
        }
        const auto object = model_->AddMeshObject();
        object->SetName(project_.name);
        object->SetGeometry(points, triangles);
        model_->AddBuildItem(object.get(), wrapper_->GetIdentityTransform());
        model_->GetMetaDataGroup()->AddMetaData("http://schemas.slic3r.org/3mf/2017/06", "Version3mf", "1", "xs:string", true);

        std::ostringstream all;
        all.imbue(std::locale::classic());
        all << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<config>\n <object id=\"" << object->GetModelResourceID()
            << "\" instances_count=\"1\">\n";
        for (const auto& [key, value] : Metadata{{"name", Escaped(project_.name)},
                                                 {"fill_density", Percent(project_.infill) + "%"},
                                                 {"fill_pattern", pattern},
                                                 {"fill_angle", Number(project_.infillAngle)},
                                                 {"perimeters", std::to_string(WallLoops(project_))},
                                                 {"top_solid_min_thickness", Number(project_.topAndBottom)},
                                                 {"bottom_solid_min_thickness", Number(project_.topAndBottom)}}) {
            all << "  <metadata type=\"object\" key=\"" << key << "\" value=\"" << value << "\"/>\n";
        }
        all << text.str() << " </object>\n</config>\n";
        Attach("Slic3r_PE_model.config", all.str());
    }

    /// Every mesh is an object, and one more object holds them together.
    void ForOrca() {
        const std::string pattern = PatternName(project_.pattern, slicer_);
        std::ostringstream text;
        text.imbue(std::locale::classic());
        const auto group = model_->AddComponentsObject();
        const auto part = [&](const kernel::Triangles& mesh, const std::string& name, const char* kind, const Metadata& settings) {
            const auto object = AddMesh(mesh, name);
            group->AddComponent(object.get(), wrapper_->GetIdentityTransform());
            text << "    <part id=\"" << object->GetModelResourceID() << "\" subtype=\"" << kind << "\">\n"
                 << "      <metadata key=\"name\" value=\"" << Escaped(name) << "\"/>\n"
                 << "      <metadata key=\"matrix\" value=\"" << kIdentity << "\"/>\n";
            for (const auto& [key, value] : settings) {
                text << "      <metadata key=\"" << key << "\" value=\"" << value << "\"/>\n";
            }
            text << "    </part>\n";
        };
        part(project_.body, project_.name, "normal_part", {});
        for (std::size_t i = 0; i < project_.regions.size(); ++i) {
            part(project_.regions[i].space, RegionName(i), "modifier_part",
                 {{"sparse_infill_density", Percent(project_.regions[i].infill) + "%"}, {"sparse_infill_pattern", pattern}});
        }
        group->SetName(project_.name);
        model_->AddBuildItem(group.get(), wrapper_->GetIdentityTransform());
        std::ostringstream all;
        all.imbue(std::locale::classic());
        all << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<config>\n  <object id=\"" << group->GetModelResourceID() << "\">\n";
        for (const auto& [key, value] : Metadata{{"name", Escaped(project_.name)},
                                                 {"sparse_infill_density", Percent(project_.infill) + "%"},
                                                 {"sparse_infill_pattern", pattern},
                                                 {"infill_direction", Number(project_.infillAngle)},
                                                 {"wall_loops", std::to_string(WallLoops(project_))},
                                                 {"top_shell_thickness", Number(project_.topAndBottom)},
                                                 {"bottom_shell_thickness", Number(project_.topAndBottom)}}) {
            all << "    <metadata key=\"" << key << "\" value=\"" << value << "\"/>\n";
        }
        all << text.str() << "  </object>\n</config>\n";
        Attach("model_settings.config", all.str());
    }

    /// The settings belong to the objects themselves.
    void ForCura() {
        const auto set = [](const Lib3MF::PMeshObject& object, const Metadata& settings) {
            const auto group = object->GetMetaDataGroup();
            for (const auto& [key, value] : settings) {
                group->AddMetaData(kCura, key, value, "xs:string", false);
            }
        };
        const std::string pattern = PatternName(project_.pattern, slicer_);
        const auto group = model_->AddComponentsObject();
        const auto body = AddMesh(project_.body, project_.name);
        set(body, {{"infill_sparse_density", Percent(project_.infill)},
                   {"infill_pattern", pattern},
                   {"infill_angles", "[" + Number(project_.infillAngle) + ", " + Number(project_.infillAngle + 90.0) + "]"},
                   {"wall_thickness", Number(project_.wall)},
                   {"top_bottom_thickness", Number(project_.topAndBottom)}});
        group->AddComponent(body.get(), wrapper_->GetIdentityTransform());
        for (std::size_t i = 0; i < project_.regions.size(); ++i) {
            const auto region = AddMesh(project_.regions[i].space, RegionName(i));
            set(region, {{"drop_to_buildplate", "False"},
                         {"infill_mesh", "True"},
                         {"infill_mesh_order", std::to_string(i + 1)},
                         {"infill_sparse_density", Percent(project_.regions[i].infill)},
                         {"infill_pattern", pattern},
                         {"wall_line_count", "0"},
                         {"wall_thickness", "0"},
                         {"top_bottom_thickness", "0"},
                         {"top_layers", "0"},
                         {"bottom_layers", "0"}});
            group->AddComponent(region.get(), wrapper_->GetIdentityTransform());
        }
        group->SetName(project_.name);
        model_->AddBuildItem(group.get(), wrapper_->GetIdentityTransform());
    }

    const SlicerProject& project_;
    Slicer slicer_;
    Lib3MF::PWrapper wrapper_;
    Lib3MF::PModel model_;
};

} // namespace

kernel::Triangles SurfaceForPrinting(const kernel::Shape& shape, double tolerance) {
    AssemblyDocument document;
    document.roots.push_back({});
    document.roots.back().shape = shape;
    MeshOptions options;
    options.linearDeflection = tolerance;
    kernel::Triangles all;
    for (const auto& part : TessellateParts(document, options)) {
        const auto mesh = JoinedTriangles(part.mesh);
        const auto first = static_cast<std::uint32_t>(all.points.size());
        all.points.insert(all.points.end(), mesh.points.begin(), mesh.points.end());
        for (const auto& t : mesh.corners) {
            all.corners.push_back({first + t[0], first + t[1], first + t[2]});
        }
    }
    return all;
}

kernel::Result<bool> WriteSlicerProject(const SlicerProject& project, Slicer slicer, const std::filesystem::path& path) {
    if (project.body.corners.empty()) {
        return kernel::Result<bool>::Failure("The part has no surface");
    }
    // Slicers put the lowest point of everything on the bed, so nothing may reach out of the body.
    const auto [low, high] = std::minmax_element(project.body.points.begin(), project.body.points.end(),
                                                 [](const kernel::Vec3& a, const kernel::Vec3& b) { return a.z < b.z; });
    const double bottom = low->z;
    const double top = high->z;
    SlicerProject fitted = project;
    for (auto& p : fitted.body.points) {
        p.z -= bottom;
    }
    for (auto& region : fitted.regions) {
        for (auto& p : region.space.points) {
            p.z = std::clamp(p.z, bottom, top) - bottom;
        }
    }
    try {
        Writer(fitted, slicer).Write(path);
        return kernel::Result<bool>::Success(true);
    } catch (const std::exception& ex) {
        return kernel::Result<bool>::Failure(std::string("The 3MF file could not be written: ") + ex.what());
    }
}

} // namespace spark3d::io
