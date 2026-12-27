#include "mesh_parts.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/process/process_runner.hpp"

#include <Bindings/Cpp/lib3mf_implicit.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::io {

namespace {

double MillimetersPer(Lib3MF::eModelUnit unit) {
    switch (unit) {
    case Lib3MF::eModelUnit::MicroMeter: return 0.001;
    case Lib3MF::eModelUnit::MilliMeter: return 1.0;
    case Lib3MF::eModelUnit::CentiMeter: return 10.0;
    case Lib3MF::eModelUnit::Inch: return 25.4;
    case Lib3MF::eModelUnit::Foot: return 304.8;
    case Lib3MF::eModelUnit::Meter: return 1000.0;
    }
    return 1.0;
}

Placement PlacementOf(const Lib3MF::sTransform& t) {
    const auto row = [&t](int i) { return kernel::Vec3{t.m_Fields[i][0], t.m_Fields[i][1], t.m_Fields[i][2]}; };
    return {row(0), row(1), row(2), row(3)};
}

/// Collects the objects that the file places in the print, each at its own place.
class ObjectReader {
public:
    explicit ObjectReader(Lib3MF::PModel model) : model_(std::move(model)) {}

    std::vector<MeshPart> Read() {
        const double unit = MillimetersPer(model_->GetUnit());
        const Placement toMillimeters{{unit, 0.0, 0.0}, {0.0, unit, 0.0}, {0.0, 0.0, unit}, {}};
        for (auto items = model_->GetBuildItems(); items->MoveNext();) {
            const auto item = items->GetCurrent();
            Add(item->GetObjectResource(), toMillimeters * PlacementOf(item->GetObjectTransform()), 0);
        }
        return std::move(parts_);
    }

private:
    void Add(const Lib3MF::PObject& object, const Placement& place, int depth) {
        constexpr int kDeepest = 64;
        if (depth > kDeepest || ++placed_ > kMostTriangles) {
            throw std::runtime_error("the objects are nested too deeply");
        }
        const auto type = object->GetType();
        if (type == Lib3MF::eObjectType::Support || type == Lib3MF::eObjectType::SolidSupport) {
            return; // Material that holds the part up while it is printed
        }
        if (object->IsComponentsObject()) {
            const auto group = model_->GetComponentsObjectByID(object->GetUniqueResourceID());
            for (Lib3MF_uint32 i = 0; i < group->GetComponentCount(); ++i) {
                const auto component = group->GetComponent(i);
                Add(component->GetObjectResource(), place * PlacementOf(component->GetTransform()), depth + 1);
            }
            return;
        }
        if (!object->IsMeshObject()) {
            return;
        }
        const auto source = model_->GetMeshObjectByID(object->GetUniqueResourceID());
        std::vector<Lib3MF::sPosition> points;
        std::vector<Lib3MF::sTriangle> triangles;
        source->GetVertices(points);
        source->GetTriangleIndices(triangles);
        triangles_ += triangles.size();
        if (triangles_ > kMostTriangles) {
            throw std::runtime_error("the file has too many triangles");
        }
        if (triangles.empty()) {
            return;
        }
        MeshPart part;
        part.name = object->GetName();
        part.mesh.points.reserve(points.size());
        for (const auto& p : points) {
            part.mesh.points.push_back({p.m_Coordinates[0], p.m_Coordinates[1], p.m_Coordinates[2]});
        }
        part.mesh.corners.reserve(triangles.size());
        for (const auto& t : triangles) {
            part.mesh.corners.push_back({t.m_Indices[0], t.m_Indices[1], t.m_Indices[2]});
        }
        Place(part.mesh, place);
        parts_.push_back(std::move(part));
    }

    Lib3MF::PModel model_;
    std::vector<MeshPart> parts_;
    std::size_t triangles_ = 0;
    std::size_t placed_ = 0;
};

} // namespace

kernel::Result<bool> IoPipeline::Export3mf(
    const AssemblyDocument& doc, const std::filesystem::path& path, const MeshOptions& options) {
    const auto parts = TessellateParts(doc, options);
    if (parts.empty()) {
        return kernel::Result<bool>::Failure("Export3mf: assembly has no geometry");
    }
    try {
        if (!path.parent_path().empty()) {
            std::filesystem::create_directories(path.parent_path());
        }
        const Lib3MF::PWrapper wrapper = Lib3MF::CWrapper::loadLibrary();
        const Lib3MF::PModel model = wrapper->CreateModel();
        model->SetUnit(Lib3MF::eModelUnit::MilliMeter);
        for (const auto& part : parts) {
            const auto mesh = JoinedTriangles(part.mesh);
            std::vector<Lib3MF::sPosition> points;
            points.reserve(mesh.points.size());
            for (const auto& p : mesh.points) {
                points.push_back({{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}});
            }
            std::vector<Lib3MF::sTriangle> triangles;
            triangles.reserve(mesh.corners.size());
            for (const auto& t : mesh.corners) {
                triangles.push_back({{t[0], t[1], t[2]}});
            }
            const Lib3MF::PMeshObject object = model->AddMeshObject();
            object->SetName(part.name);
            object->SetGeometry(points, triangles);
            model->AddBuildItem(object.get(), wrapper->GetIdentityTransform());
        }
        model->QueryWriter("3mf")->WriteToFile(process::PathToUtf8(path));
        return kernel::Result<bool>::Success(true);
    } catch (const std::exception& ex) {
        return kernel::Result<bool>::Failure(std::string("Export3mf failed: ") + ex.what());
    }
}

kernel::Result<std::vector<MeshPart>> Read3mf(const std::filesystem::path& path) {
    using Res = kernel::Result<std::vector<MeshPart>>;
    if (!std::filesystem::is_regular_file(path)) {
        return Res::Failure("Import3mf: file not found");
    }
    try {
        const Lib3MF::PWrapper wrapper = Lib3MF::CWrapper::loadLibrary();
        const Lib3MF::PModel model = wrapper->CreateModel();
        std::ifstream file(path, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        // lib3mf ends the program when an entry of the ZIP file goes on after the end of the file.
        if (!package::Reader::Open(bytes)) {
            return Res::Failure("Import3mf: the file is damaged or not a 3MF file");
        }
        model->QueryReader("3mf")->ReadFromFile(process::PathToUtf8(path));
        auto parts = ObjectReader(model).Read();
        return parts.empty() ? Res::Failure("Import3mf: the file places no objects") : Res::Success(std::move(parts));
    } catch (const std::exception& ex) {
        return Res::Failure(std::string("Import3mf failed: ") + ex.what());
    }
}

kernel::Result<TriangleMesh> IoPipeline::Import3mf(const std::filesystem::path& path) {
    return Combined(Read3mf(path));
}

} // namespace spark3d::io
