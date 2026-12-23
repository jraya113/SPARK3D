#include "shadow_maps.hpp"

#include "triangle_pixels.hpp"

#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkIdList.h>
#include <vtkImageData.h>
#include <vtkMath.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkShaderProperty.h>
#include <vtkTexture.h>
#include <vtkUniforms.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <locale>
#include <numbers>
#include <sstream>
#include <string>
#include <utility>

namespace spark3d::viewport {

namespace {

using kernel::Vec3;

constexpr const char* kLight = "//VTK::Light::Impl";
constexpr const char* kSunName = "sunDepths";
constexpr const char* kSkyName = "skyDepths";
constexpr const char* kPlaceName = "shadowPlace";
constexpr int kSunPixels = 1536;
constexpr int kSkyPixels = 192; // For each direction
constexpr int kSkyRows = 8;     // Of directions, and as many in each row

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 Normalized(const Vec3& a) {
    const double length = std::sqrt(Dot(a, a));
    return {a.x / length, a.y / length, a.z / length};
}

/// Where light comes from, and the axes of the picture that is taken from there.
struct Direction {
    Vec3 toLight{};
    Vec3 right{};
    Vec3 up{};
};

Direction From(const Vec3& toLight) {
    Direction direction;
    direction.toLight = Normalized(toLight);
    const Vec3 other = std::abs(direction.toLight.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    direction.right = Normalized(Cross(other, direction.toLight));
    direction.up = Cross(direction.toLight, direction.right);
    return direction;
}

/// From the upper left, for someone who looks from the front.
Direction Sun() {
    return From({-0.55, -0.42, 1.0});
}

/// Evenly around the model.
std::vector<Direction> Sky() {
    constexpr int kCount = kSkyRows * kSkyRows;
    std::vector<Direction> directions;
    for (int i = 0; i < kCount; ++i) {
        const double z = 1.0 - (2.0 * i + 1.0) / kCount;
        const double angle = i * std::numbers::pi * (3.0 - std::sqrt(5.0));
        const double r = std::sqrt(1.0 - z * z);
        directions.push_back(From({r * std::cos(angle), r * std::sin(angle), z}));
    }
    return directions;
}

std::string Text(const Vec3& v) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << "vec3(" << v.x << ", " << v.y << ", " << v.z << ")";
    return out.str();
}

/// `spot` is the place in the picture and `deep` the depth of the fragment there, both from 0 to 1.
/// Writes into `result` how much of the light is blocked.
std::string Lookup(const std::string& map, const std::string& test) {
    return "      vec2 cell = spot * mapSize - 0.5;\n"
           "      vec2 corner = floor(cell);\n"
           "      vec2 part = cell - corner;\n"
           "      float result = 0.0;\n"
           "      for (int k = 0; k < 4; ++k) {\n"
           "        ivec2 next = ivec2(k % 2, k / 2);\n"
           "        vec3 stored = texelFetch(" +
           map +
           ", ivec2(origin + clamp(corner + vec2(next), vec2(0.0), vec2(mapSize - 1.0))), 0).rgb;\n"
           "        float gap = deep - dot(stored, vec3(1.0, 1.0 / 255.0, 1.0 / 65025.0));\n"
           "        float share = (k % 2 == 0 ? 1.0 - part.x : part.x) * (k / 2 == 0 ? 1.0 - part.y : part.y);\n"
           "        result += share * " +
           test +
           ";\n"
           "      }\n";
}

std::string ShaderFor(bool object, bool ambient) {
    std::ostringstream code;
    code.imbue(std::locale::classic());
    // The place in a ball of radius 1 around the model, and the way the face looks there
    code << "//VTK::Light::Impl\n"
            "  {\n"
            "  vec3 shadowAt = (shadowPlace * vec4(vertexVC.xyz, 1.0)).xyz;\n"
            "  vec3 shadowNormal = normalize(mat3(shadowPlace) * normalVCVSOutput);\n"
            "  float dimmed = 1.0;\n";
    if (object) {
        const Direction sun = Sun();
        code << "  {\n"
                "    const float mapSize = "
             << kSunPixels
             << ".0;\n"
                "    vec2 origin = vec2(0.0);\n"
                "    float facing = dot(shadowNormal, "
             << Text(sun.toLight)
             << ");\n"
                "    vec3 off = shadowAt + shadowNormal * 0.005;\n"
                "    float blocked = 0.0;\n"
                // Nine places close by give the shadow a soft border.
                "    for (int n = 0; n < 9; ++n) {\n"
                "      vec2 beside = (vec2(n % 3, n / 3) - 1.0) * 1.4 / mapSize;\n"
                "      vec2 spot = 0.5 + 0.5 * vec2(dot(off, "
             << Text(sun.right) << "), dot(off, " << Text(sun.up)
             << ")) + beside;\n"
                "      float deep = 0.5 - 0.5 * dot(off, "
             << Text(sun.toLight) << ");\n"
             << Lookup(kSunName, "step(0.0015, gap)")
             << "      blocked += result / 9.0;\n"
                "    }\n"
                "    blocked = max(blocked, 1.0 - smoothstep(0.0, 0.18, facing));\n"
                "    dimmed *= 1.0 - 0.42 * blocked;\n"
                "  }\n";
    }
    if (ambient) {
        std::string lights;
        std::string rights;
        std::string ups;
        const auto sky = Sky();
        for (const auto& direction : sky) {
            const std::string comma = lights.empty() ? "" : ", ";
            lights += comma + Text(direction.toLight);
            rights += comma + Text(direction.right);
            ups += comma + Text(direction.up);
        }
        const std::string type = "vec3[" + std::to_string(sky.size()) + "](";
        code << "  {\n"
                "    vec3 skyLight["
             << sky.size() << "] = " << type << lights << ");\n    vec3 skyRight[" << sky.size() << "] = " << type << rights
             << ");\n    vec3 skyUp[" << sky.size() << "] = " << type << ups
             << ");\n"
                "    const float mapSize = "
             << kSkyPixels
             << ".0;\n"
                "    float blocked = 0.0;\n"
                "    float all = 0.0;\n"
                "    vec3 off = shadowAt + shadowNormal * 0.012;\n"
                "    for (int n = 0; n < "
             << sky.size()
             << "; ++n) {\n"
                "      float weight = dot(shadowNormal, skyLight[n]);\n"
                "      if (weight <= 0.05) { continue; }\n"
                "      vec2 origin = vec2(n % "
             << kSkyRows << ", n / " << kSkyRows
             << ") * mapSize;\n"
                "      vec2 spot = 0.5 + 0.5 * vec2(dot(off, skyRight[n]), dot(off, skyUp[n]));\n"
                "      float deep = 0.5 - 0.5 * dot(off, skyLight[n]);\n"
             // What is far away blocks less than what is close.
             << Lookup(kSkyName, "smoothstep(0.004, 0.018, gap) * (1.0 - smoothstep(0.06, 0.45, gap))")
             << "      blocked += weight * result;\n"
                "      all += weight;\n"
                "    }\n"
                "    dimmed *= 1.0 - 0.80 * smoothstep(0.02, 0.80, blocked / max(all, 0.001));\n"
                "  }\n";
    }
    code << "  gl_FragData[0].rgb *= dimmed;\n"
            "  }\n";
    return code.str();
}

} // namespace

struct ShadowMaps::Impl {
    vtkRenderer* renderer = nullptr;
    bool object = false;
    bool ambient = false;
    bool changed = false;
    std::vector<vtkSmartPointer<FaceActor>> bodies;
    std::function<bool(const Vec3&)> isCutAway;
    vtkSmartPointer<vtkTexture> sun;
    vtkSmartPointer<vtkTexture> sky;
    Vec3 middle{};
    double radius = 0.0; // Of a ball around the model. 0 without one
    std::vector<vtkSmartPointer<FaceActor>> shaded; // The bodies that have the shader now

    void Clear() {
        for (const auto& body : shaded) {
            body->GetShaderProperty()->ClearFragmentShaderReplacement(kLight, false);
            body->GetShaderProperty()->GetFragmentCustomUniforms()->RemoveUniform(kPlaceName);
            body->GetProperty()->RemoveTexture(kSunName);
            body->GetProperty()->RemoveTexture(kSkyName);
        }
        shaded.clear();
    }

    void Measure() {
        std::array<double, 6> box{1.0, -1.0, 1.0, -1.0, 1.0, -1.0};
        for (const auto& body : bodies) {
            const double* b = body->GetBounds();
            if (!b || !vtkMath::AreBoundsInitialized(b)) {
                continue;
            }
            const bool isFirst = box[0] > box[1];
            for (std::size_t i = 0; i < 6; i += 2) {
                box[i] = isFirst ? b[i] : std::min(box[i], b[i]);
                box[i + 1] = isFirst ? b[i + 1] : std::max(box[i + 1], b[i + 1]);
            }
        }
        middle = {0.5 * (box[0] + box[1]), 0.5 * (box[2] + box[3]), 0.5 * (box[4] + box[5])};
        radius = box[0] > box[1] ? 0.0 : 0.51 * std::hypot(box[1] - box[0], box[3] - box[2], box[5] - box[4]);
    }

    /// Every triangle of the bodies, in the ball of radius 1.
    [[nodiscard]] std::vector<std::array<Vec3, 3>> Triangles() const {
        std::vector<std::array<Vec3, 3>> triangles;
        vtkNew<vtkIdList> ids;
        for (const auto& body : bodies) {
            auto* mapper = vtkPolyDataMapper::SafeDownCast(body->GetMapper());
            vtkPolyData* mesh = mapper ? mapper->GetInput() : nullptr;
            if (!mesh || !mesh->GetPolys()) {
                continue;
            }
            const double* m = body->GetMatrix()->GetData();
            const auto at = [&](vtkIdType id) {
                std::array<double, 3> p{};
                mesh->GetPoint(id, p.data());
                const auto row = [&](std::size_t r) { return m[4 * r] * p[0] + m[4 * r + 1] * p[1] + m[4 * r + 2] * p[2] + m[4 * r + 3]; };
                return Vec3{(row(0) - middle.x) / radius, (row(1) - middle.y) / radius, (row(2) - middle.z) / radius};
            };
            auto* cells = mesh->GetPolys();
            for (cells->InitTraversal(); cells->GetNextCell(ids) != 0;) {
                if (ids->GetNumberOfIds() == 3) {
                    triangles.push_back({at(ids->GetId(0)), at(ids->GetId(1)), at(ids->GetId(2))});
                }
            }
        }
        return triangles;
    }

    /// Pictures of the depth from each direction, `rows` in a row. Depth is from 0 at the light to 1.
    [[nodiscard]] vtkSmartPointer<vtkTexture> Depths(const std::vector<std::array<Vec3, 3>>& triangles,
                                                     const std::vector<Direction>& directions, int size, int rows) const {
        const int side = size * rows;
        vtkNew<vtkImageData> image;
        image->SetDimensions(side, side, 1);
        image->AllocateScalars(VTK_UNSIGNED_CHAR, 3);
        auto* pixels = static_cast<unsigned char*>(image->GetScalarPointer());
        std::fill_n(pixels, static_cast<std::size_t>(side) * static_cast<std::size_t>(side) * 3, static_cast<unsigned char>(255));
        std::vector<float> depths(static_cast<std::size_t>(size) * static_cast<std::size_t>(size));
        for (std::size_t i = 0; i < directions.size(); ++i) {
            const auto& [light, right, up] = directions[i];
            std::fill(depths.begin(), depths.end(), 1.0F);
            for (const auto& triangle : triangles) {
                std::array<Vec3, 3> seen{};
                std::transform(triangle.begin(), triangle.end(), seen.begin(), [&, &light = light, &right = right, &up = up](const Vec3& p) {
                    return Vec3{(0.5 + 0.5 * Dot(p, right)) * size, (0.5 + 0.5 * Dot(p, up)) * size, 0.5 - 0.5 * Dot(p, light)};
                });
                ForEachPixel(seen[0], seen[1], seen[2], size, [&, &light = light, &right = right, &up = up](int x, int y, double deep) {
                    float& nearest = depths[static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)];
                    if (deep >= static_cast<double>(nearest)) {
                        return;
                    }
                    if (isCutAway) {
                        const double u = 2.0 * (x + 0.5) / size - 1.0;
                        const double v = 2.0 * (y + 0.5) / size - 1.0;
                        const double w = 1.0 - 2.0 * deep;
                        if (isCutAway({middle.x + radius * (u * right.x + v * up.x + w * light.x),
                                       middle.y + radius * (u * right.y + v * up.y + w * light.y),
                                       middle.z + radius * (u * right.z + v * up.z + w * light.z)})) {
                            return;
                        }
                    }
                    nearest = static_cast<float>(deep);
                });
            }
            const int left = static_cast<int>(i) % rows * size;
            const int bottom = static_cast<int>(i) / rows * size;
            for (int y = 0; y < size; ++y) {
                for (int x = 0; x < size; ++x) {
                    double rest = std::clamp(static_cast<double>(depths[static_cast<std::size_t>(y * size + x)]), 0.0, 0.999999) * 255.0;
                    auto* pixel = pixels + 3 * (static_cast<std::size_t>(bottom + y) * static_cast<std::size_t>(side) + static_cast<std::size_t>(left + x));
                    for (int byte = 0; byte < 3; ++byte) {
                        const double whole = std::floor(rest);
                        pixel[byte] = static_cast<unsigned char>(whole);
                        rest = (rest - whole) * 255.0;
                    }
                }
            }
        }
        auto texture = vtkSmartPointer<vtkTexture>::New();
        texture->SetInputData(image);
        texture->InterpolateOff();
        texture->MipmapOff();
        texture->SetColorModeToDirectScalars();
        return texture;
    }

    void Build() {
        Clear();
        if (!object && !ambient) {
            return;
        }
        std::erase_if(bodies, [](const auto& body) { return !body->IsDrawn(); });
        Measure();
        if (radius <= 0.0) {
            return;
        }
        const auto triangles = Triangles();
        if (object) {
            sun = Depths(triangles, {Sun()}, kSunPixels, 1);
        }
        if (ambient) {
            sky = Depths(triangles, Sky(), kSkyPixels, kSkyRows);
        }
        const std::string code = ShaderFor(object, ambient);
        for (const auto& body : bodies) {
            body->GetShaderProperty()->AddFragmentShaderReplacement(kLight, false, code, false);
            if (object) {
                body->GetProperty()->SetTexture(kSunName, sun);
            }
            if (ambient) {
                body->GetProperty()->SetTexture(kSkyName, sky);
            }
            shaded.push_back(body);
        }
    }
};

ShadowMaps::ShadowMaps(vtkRenderer* renderer)
    : impl_(std::make_unique<Impl>()) {
    impl_->renderer = renderer;
}

ShadowMaps::~ShadowMaps() = default;

void ShadowMaps::Set(bool object, bool ambient) {
    if (object != impl_->object || ambient != impl_->ambient) {
        impl_->object = object;
        impl_->ambient = ambient;
        impl_->changed = true;
    }
}

void ShadowMaps::SetBodies(std::vector<vtkSmartPointer<FaceActor>> bodies, std::function<bool(const Vec3&)> isCutAway) {
    impl_->bodies = std::move(bodies);
    impl_->isCutAway = std::move(isCutAway);
    impl_->changed = true;
}

void ShadowMaps::BeforeRender() {
    if (std::exchange(impl_->changed, false)) {
        impl_->Build();
    }
    vtkCamera* camera = impl_->renderer->GetActiveCamera();
    if (impl_->shaded.empty() || !camera) {
        return;
    }
    // From the space of the eye to the ball of radius 1 around the model
    vtkNew<vtkMatrix4x4> back;
    vtkMatrix4x4::Invert(camera->GetModelViewTransformMatrix(), back);
    vtkNew<vtkMatrix4x4> ball;
    const double scale = 1.0 / impl_->radius;
    const std::array<double, 3> middle{impl_->middle.x, impl_->middle.y, impl_->middle.z};
    for (int i = 0; i < 3; ++i) {
        ball->SetElement(i, i, scale);
        ball->SetElement(i, 3, -scale * middle[static_cast<std::size_t>(i)]);
    }
    vtkNew<vtkMatrix4x4> place;
    vtkMatrix4x4::Multiply4x4(ball, back, place);
    std::array<float, 16> columns{}; // As OpenGL stores it
    for (int i = 0; i < 16; ++i) {
        columns[static_cast<std::size_t>(i)] = static_cast<float>(place->GetElement(i % 4, i / 4));
    }
    for (const auto& body : impl_->shaded) {
        body->GetShaderProperty()->GetFragmentCustomUniforms()->SetUniformMatrix4x4(kPlaceName, columns.data());
    }
}

} // namespace spark3d::viewport
