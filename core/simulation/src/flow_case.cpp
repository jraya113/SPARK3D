#include "spark3d/simulation/flow_case.hpp"

#include "vec.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <functional>
#include <string_view>
#include <system_error>

namespace spark3d::simulation {

namespace {

constexpr double kMetersPerMm = 1.0e-3;
constexpr double kCmu = 0.09; // Of the turbulence model

/// Text with numbers as OpenFOAM reads them, whatever the language of the computer.
class Text {
public:
    Text& operator<<(std::string_view s) {
        text_ += s;
        return *this;
    }
    Text& operator<<(double value) { return Number(value); }
    Text& operator<<(int value) { return Number(value); }
    Text& operator<<(std::size_t value) { return Number(value); }
    Text& operator<<(const Vec3& v) { return *this << "(" << v.x << " " << v.y << " " << v.z << ")"; }
    [[nodiscard]] const std::string& Get() const { return text_; }

private:
    template <typename T>
    Text& Number(T value) {
        std::array<char, 32> digits{};
        const auto end = std::to_chars(digits.data(), digits.data() + digits.size(), value).ptr;
        text_.append(digits.data(), end);
        return *this;
    }
    std::string text_;
};

bool Save(const std::filesystem::path& file, std::string_view kind, const Text& body) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out << "FoamFile\n{\n    version 2.0;\n    format ascii;\n    class " << kind << ";\n    object "
        << file.filename().string() << ";\n}\n\n"
        << body.Get();
    out.close();
    return static_cast<bool>(out);
}

bool WriteMesh(const std::filesystem::path& folder, const FlowMesh& mesh) {
    Text points;
    points << mesh.nodes.size() << "\n(\n";
    for (const auto& n : mesh.nodes) {
        points << Times(n, kMetersPerMm) << "\n";
    }
    points << ")\n";
    Text faces;
    Text owner;
    Text neighbour;
    std::size_t between = 0;
    faces << mesh.faces.size() << "\n(\n";
    owner << mesh.faces.size() << "\n(\n";
    for (const auto& f : mesh.faces) {
        const std::size_t corners = f.nodes[3] < 0 ? 3 : 4;
        faces << corners << "(";
        for (std::size_t k = 0; k < corners; ++k) {
            faces << (k > 0 ? " " : "") << f.nodes[k];
        }
        faces << ")\n";
        owner << f.owner << "\n";
        between += f.neighbour >= 0 ? 1U : 0U;
    }
    faces << ")\n";
    owner << ")\n";
    neighbour << between << "\n(\n";
    for (std::size_t i = 0; i < between; ++i) {
        neighbour << mesh.faces[i].neighbour << "\n";
    }
    neighbour << ")\n";
    Text boundary;
    boundary << mesh.patches.size() << "\n(\n";
    for (const auto& p : mesh.patches) {
        boundary << p.name << " { type " << (p.kind == FlowBoundary::Wall ? "wall" : "patch") << "; nFaces " << p.faceCount
                 << "; startFace " << p.firstFace << "; }\n";
    }
    boundary << ")\n";
    return Save(folder / "points", "vectorField", points) && Save(folder / "faces", "faceList", faces) &&
           Save(folder / "owner", "labelList", owner) && Save(folder / "neighbour", "labelList", neighbour) &&
           Save(folder / "boundary", "polyBoundaryMesh", boundary);
}

} // namespace

namespace {

/// Writes the files of a case for OpenFOAM
class FlowCaseWriting {
public:
    FlowCaseWriting(const std::filesystem::path& folder, const FlowMesh& mesh, const FlowCase& flow) : folder_(folder), mesh_(mesh), flow_(flow) {}

    bool Run();

private:
    FlowCondition ConditionOf(const FlowMesh::Patch& patch);
    /// One line for each patch. `write` adds what is between the braces.
    bool Field(const char* name, const char* kind, std::string_view units, const Text& start,
               const std::function<void(Text&, const FlowMesh::Patch&)>& write);
    void WriteFields();
    bool WriteSettings();

    const std::filesystem::path& folder_;
    const FlowMesh& mesh_;
    const FlowCase& flow_;
    double nu_ = 0.0;
    double k_ = 0.0;
    double omega_ = 0.0;
    bool ok_ = false;
    Text zero_;
};

bool FlowCaseWriting::Run() {
    nu_ = flow_.viscosity / flow_.density;
    const double speed = std::max(std::abs(flow_.referenceSpeed), 1.0e-9);
    k_ = std::max(1.5 * speed * speed * flow_.intensity * flow_.intensity, 1.0e-12);
    omega_ = std::sqrt(k_) / (std::pow(kCmu, 0.25) * std::max(flow_.referenceSize * kMetersPerMm, 1.0e-9));

    const bool around = std::any_of(mesh_.patches.begin(), mesh_.patches.end(),
                                    [](const auto& p) { return p.kind == FlowBoundary::Upwind; });
    Text startSpeed;
    startSpeed << (around ? flow_.wind : Vec3{});
    ok_ = WriteMesh(folder_ / "constant" / "polyMesh", mesh_);
    ok_ = ok_ && Field("U", "volVectorField", "[0 1 -1 0 0 0 0]", startSpeed, [&](Text& t, const FlowMesh::Patch& patch) {
              switch (patch.kind) {
              case FlowBoundary::Wall: t << "type noSlip;"; break;
              case FlowBoundary::Upwind: t << "type fixedValue; value uniform " << flow_.wind << ";"; break;
              case FlowBoundary::Downwind: t << "type inletOutlet; inletValue uniform (0 0 0); value uniform " << flow_.wind << ";"; break;
              case FlowBoundary::Side: t << "type slip;"; break;
              case FlowBoundary::Opening:
                  if (const auto c = ConditionOf(patch); c.isPressure) {
                      t << "type pressureInletOutletVelocity; value uniform (0 0 0);";
                  } else {
                      t << "type surfaceNormalFixedValue; refValue uniform " << -c.speed << "; value uniform (0 0 0);";
                  }
                  break;
              }
          });
    zero_ << 0;
    WriteFields();

    return WriteSettings();
}

FlowCondition FlowCaseWriting::ConditionOf(const FlowMesh::Patch& patch) {
    const auto it = std::find_if(flow_.openings.begin(), flow_.openings.end(),
                                 [&](const FlowCondition& c) { return c.loadId == patch.loadId; });
    return it == flow_.openings.end() ? FlowCondition{} : *it;
}

bool FlowCaseWriting::Field(const char* name, const char* kind, std::string_view units, const Text& start,
                            const std::function<void(Text&, const FlowMesh::Patch&)>& write) {
    Text t;
    t << "dimensions " << units << ";\ninternalField uniform " << start.Get() << ";\nboundaryField\n{\n";
    for (const auto& patch : mesh_.patches) {
        t << "    " << patch.name << " { ";
        write(t, patch);
        t << " }\n";
    }
    t << "}\n";
    return Save(folder_ / "0" / name, kind, t);
}

void FlowCaseWriting::WriteFields() {
    ok_ = ok_ && Field("p", "volScalarField", "[0 2 -2 0 0 0 0]", zero_, [&](Text& t, const FlowMesh::Patch& patch) {
              const auto c = ConditionOf(patch);
              if (patch.kind == FlowBoundary::Downwind) {
                  t << "type fixedValue; value uniform 0;";
              } else if (patch.kind == FlowBoundary::Side) {
                  t << "type slip;";
              } else if (patch.kind == FlowBoundary::Opening && c.isPressure) {
            // Where fluid comes in, its speed has to be made from this pressure.
                  t << "type totalPressure; p0 uniform " << c.pressure / flow_.density << "; value uniform " << c.pressure / flow_.density << ";";
              } else {
                  t << "type zeroGradient;";
              }
          });
    if (flow_.turbulent) {
        const auto turbulence = [&](double value, std::string_view wall) {
            return [value, wall](Text& t, const FlowMesh::Patch& patch) {
                switch (patch.kind) {
                case FlowBoundary::Wall: t << "type " << wall << "; value uniform " << value << ";"; break;
                case FlowBoundary::Side: t << "type slip;"; break;
                case FlowBoundary::Upwind: t << "type fixedValue; value uniform " << value << ";"; break;
                case FlowBoundary::Downwind:
                case FlowBoundary::Opening:
                    t << "type inletOutlet; inletValue uniform " << value << "; value uniform " << value << ";";
                    break;
                }
            };
        };
        Text startK;
        startK << k_;
        Text startOmega;
        startOmega << omega_;
        Text startNut;
        startNut << k_ / omega_;
        ok_ = ok_ && Field("k", "volScalarField", "[0 2 -2 0 0 0 0]", startK, turbulence(k_, "kqRWallFunction"));
        ok_ = ok_ && Field("omega", "volScalarField", "[0 0 -1 0 0 0 0]", startOmega, turbulence(omega_, "omegaWallFunction"));
        ok_ = ok_ && Field("nut", "volScalarField", "[0 2 -1 0 0 0 0]", startNut, [&](Text& t, const FlowMesh::Patch& patch) {
                  t << "type " << (patch.kind == FlowBoundary::Wall ? "nutUSpaldingWallFunction" : "calculated") << "; value uniform "
                    << (patch.kind == FlowBoundary::Wall ? 0.0 : k_ / omega_) << ";";
              });
    }
}

bool FlowCaseWriting::WriteSettings() {
    Text transport;
    transport << "transportModel Newtonian;\nnu " << nu_ << ";\n";
    ok_ = ok_ && Save(folder_ / "constant" / "transportProperties", "dictionary", transport);
    Text model;
    if (flow_.turbulent) {
        model << "simulationType RAS;\nRAS { RASModel kOmegaSST; turbulence on; printCoeffs off; }\n";
    } else {
        model << "simulationType laminar;\n";
    }
    ok_ = ok_ && Save(folder_ / "constant" / "turbulenceProperties", "dictionary", model);

    Text control;
    control << "application simpleFoam;\nstartFrom startTime;\nstartTime 0;\nstopAt endTime;\nendTime " << flow_.iterations
            << ";\ndeltaT 1;\nwriteControl timeStep;\nwriteInterval " << kFlowInterval
            << ";\npurgeWrite 2;\nwriteFormat ascii;\nwritePrecision 8;\ntimeFormat general;\nrunTimeModifiable false;\n";
    ok_ = ok_ && Save(folder_ / "system" / "controlDict", "dictionary", control);

    Text schemes;
    schemes << "ddtSchemes { default steadyState; }\n"
               "gradSchemes { default Gauss linear; limited cellLimited Gauss linear 1; grad(U) $limited; grad(k) $limited; grad(omega) $limited; }\n"
               "divSchemes\n{\n    default none;\n    div(phi,U) bounded Gauss linearUpwind grad(U);\n"
               "    div(phi,k) bounded Gauss limitedLinear 1;\n    div(phi,omega) bounded Gauss limitedLinear 1;\n"
               "    div((nuEff*dev2(T(grad(U))))) Gauss linear;\n}\n"
               "laplacianSchemes { default Gauss linear limited 0.5; }\ninterpolationSchemes { default linear; }\n"
               "snGradSchemes { default limited 0.5; }\nwallDist { method meshWave; }\n";
    ok_ = ok_ && Save(folder_ / "system" / "fvSchemes", "dictionary", schemes);

    Text solution;
    solution << "solvers\n{\n    p { solver GAMG; smoother GaussSeidel; tolerance 1e-12; relTol 0.05; }\n"
                "    \"(U|k|omega)\" { solver smoothSolver; smoother symGaussSeidel; tolerance 1e-14; relTol 0.1; }\n}\n"
                "SIMPLE\n{\n    consistent yes;\n    nNonOrthogonalCorrectors 1;\n"
                "    residualControl { p 1e-4; U 1e-4; \"(k|omega)\" 1e-4; }\n}\n"
                "relaxationFactors { equations { U 0.8; k 0.7; omega 0.7; } }\n";
    return ok_ && Save(folder_ / "system" / "fvSolution", "dictionary", solution);
}

} // namespace

bool WriteFlowCase(const std::filesystem::path& folder, const FlowMesh& mesh, const FlowCase& flow) {
    return FlowCaseWriting(folder, mesh, flow).Run();
}

} // namespace spark3d::simulation
