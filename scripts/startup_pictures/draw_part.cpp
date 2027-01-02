// Renders one part for the startup screen, and writes what the line drawing of it needs. make_pictures.py starts it.
#include "part_shapes.hpp"

#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/render/renderer.hpp"
#include "spark3d/render/shape_mesh.hpp"

#include <Standard_Failure.hxx>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace spark3d;
using render::Vec3f;
using startup_pictures::kPi;

const std::map<std::string, startup_pictures::Bodies (*)()>& Parts() {
    static const std::map<std::string, startup_pictures::Bodies (*)()> kParts{
        {"turbo-wheel", startup_pictures::TurboWheel},
        {"gearbox", startup_pictures::Gearbox},
        {"house", startup_pictures::House},
        {"drone", startup_pictures::Drone},
        {"radial-engine", startup_pictures::RadialEngine},
        {"rocket-engine", startup_pictures::RocketEngine},
        {"safe", startup_pictures::Safe},
    };
    return kParts;
}

/// The settings of a picture, which can all be given as NAME=NUMBER. README.md explains them.
std::map<std::string, double> Settings(int argc, char** argv) {
    std::map<std::string, double> settings{
        {"width", 1640},
        {"height", 960},
        {"passes", 48},
        {"azimuth", -60},
        {"elevation", 30},
        {"distance", 500},
        {"view_angle", 20},
        {"right", 0},
        {"up", 0},
        {"target_height", 10},
        {"light_turn", 0},
        {"lamp", 0},
        {"lamp_azimuth", -75},
        {"lamp_height", 330},
        {"exposure", 0},
    };
    for (int i = 3; i < argc; ++i) {
        const std::string text = argv[i];
        const std::size_t equals = text.find('=');
        const auto found = settings.find(text.substr(0, equals));
        if (equals == std::string::npos || found == settings.end()) {
            throw std::runtime_error("There is no setting " + text);
        }
        found->second = std::stod(text.substr(equals + 1));
    }
    return settings;
}

render::Scene MakeScene(const startup_pictures::Bodies& bodies, const std::map<std::string, double>& set) {
    render::Scene scene;
    float lowest = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const auto mesh = render::MeshOfShape(std::to_string(i), kernel::FromOcctShape(bodies[i].shape));
        if (!mesh.ok) {
            throw std::runtime_error("Body " + std::to_string(i) + ": " + mesh.error);
        }
        for (const Vec3f& point : mesh.value->positions) {
            lowest = std::min(lowest, point.z);
        }
        render::Object& object = scene.objects.emplace_back();
        object.mesh = mesh.value;
        object.material = bodies[i].material;
    }
    scene.lightTurn = static_cast<float>(set.at("light_turn"));
    if (set.at("lamp") > 0) {
        const double angle = set.at("lamp_azimuth") * kPi / 180;
        scene.lamps.push_back({{static_cast<float>(500 * std::cos(angle)), static_cast<float>(500 * std::sin(angle)),
                                static_cast<float>(set.at("lamp_height"))},
                               {0, 0, 0},
                               {1.0F, 0.97F, 0.92F},
                               static_cast<float>(set.at("lamp")),
                               90.0F,
                               0.0F});
    }
    scene.ground = render::Ground::Surface;
    scene.groundMaterial = startup_pictures::Look("plastic_matte_black", 0.35F);
    scene.groundHeight = lowest;
    scene.backdropTop = {0.012F, 0.014F, 0.022F};
    scene.backdropBottom = {0.016F, 0.017F, 0.020F};
    scene.edgeRadius = 0.25F;
    return scene;
}

/// The camera, and the directions of the picture.
struct View {
    render::Camera camera;
    Vec3f toCamera;
    Vec3f right;
    Vec3f up;
};

View MakeView(const std::map<std::string, double>& set) {
    const double azimuth = set.at("azimuth") * kPi / 180;
    const double elevation = set.at("elevation") * kPi / 180;
    View view;
    view.toCamera = {static_cast<float>(std::cos(elevation) * std::cos(azimuth)),
                     static_cast<float>(std::cos(elevation) * std::sin(azimuth)),
                     static_cast<float>(std::sin(elevation))};
    view.right = {static_cast<float>(-std::sin(azimuth)), static_cast<float>(std::cos(azimuth)), 0};
    view.up = render::Cross(view.toCamera, view.right);
    view.camera.viewAngle = static_cast<float>(set.at("view_angle"));
    // The part moves to the right when the camera looks to its left.
    view.camera.target = Vec3f{0, 0, static_cast<float>(set.at("target_height"))} -
                         view.right * static_cast<float>(set.at("right")) - view.up * static_cast<float>(set.at("up"));
    view.camera.position = view.camera.target + view.toCamera * static_cast<float>(set.at("distance"));
    return view;
}

template <class T>
void Write(const std::string& file, const std::vector<T>& values) {
    std::ofstream out(file, std::ios::binary);
    // Only numbers go through here, and the script reads them as bytes.
    out.write(reinterpret_cast<const char*>(values.data()), static_cast<std::streamsize>(values.size() * sizeof(T)));
    if (!out) {
        throw std::runtime_error("Could not write " + file);
    }
}

/// Which face each point shows, and how far away it is, with two points for each pixel in both directions.
void WriteFaces(const std::string& name, const render::PreparedScene& scene, const View& view, int width, int height) {
    const int columns = width * 2;
    const int rows = height * 2;
    std::vector<std::int32_t> faces(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows), -1);
    std::vector<float> depths(faces.size(), 0.0F);
    const int count = static_cast<int>(std::max(1U, std::thread::hardware_concurrency()));
    std::vector<std::jthread> threads;
    for (int first = 0; first < count; ++first) {
        threads.emplace_back([&, first] {
            for (int y = first; y < rows; y += count) {
                for (int x = 0; x < columns; ++x) {
                    const auto hit = render::PickInPicture(scene, view.camera, static_cast<double>(width) / height,
                                                           (x + 0.5) / columns, (y + 0.5) / rows);
                    if (hit) {
                        const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(columns) +
                                               static_cast<std::size_t>(x);
                        faces[at] = std::stoi(hit->bodyId) * 4096 + hit->face; // The script divides it again.
                        depths[at] = hit->distance;
                    }
                }
            }
        });
    }
    threads.clear(); // Waits
    Write(name + ".id", faces);
    Write(name + ".z", depths);
}

/// All edges of the bodies as lines in the picture, from 0 to 1, hidden ones too.
void WriteEdges(const std::string& file, const render::Scene& scene, const View& view, double aspect) {
    const double scale = 1 / std::tan(view.camera.viewAngle * kPi / 360);
    std::ofstream out(file);
    const auto write = [&](const Vec3f& point) {
        const Vec3f way = point - view.camera.position;
        const double depth = -render::Dot(way, view.toCamera);
        out << ' ' << (render::Dot(way, view.right) * scale / depth / aspect + 1) / 2 << ' '
            << (1 - render::Dot(way, view.up) * scale / depth) / 2;
    };
    for (const auto& object : scene.objects) {
        for (const auto& edge : object.mesh->sharpEdges) {
            out << object.mesh->bodyId;
            write(edge.from);
            write(edge.to);
            out << '\n';
        }
    }
}

int Run(int argc, char** argv) {
    const auto part = argc > 2 ? Parts().find(argv[1]) : Parts().end();
    if (part == Parts().end()) {
        std::cerr << "Usage: spark3d_startup_part PART OUTPUT [NAME=NUMBER ...]\nParts:";
        for (const auto& [name, make] : Parts()) {
            std::cerr << ' ' << name;
        }
        std::cerr << '\n';
        return 2;
    }
    const std::string output = argv[2];
    const auto settings = Settings(argc, argv);
    const int width = static_cast<int>(settings.at("width"));
    const int height = static_cast<int>(settings.at("height"));
    const render::Scene scene = MakeScene(part->second(), settings);
    const View view = MakeView(settings);
    const auto prepared = std::make_shared<const render::PreparedScene>(scene);
    render::ToneSettings tone;
    tone.exposure = static_cast<float>(settings.at("exposure"));
    const auto picture =
        render::RenderPicture(prepared, view.camera, {width, height}, static_cast<int>(settings.at("passes")), tone);
    if (!picture) {
        throw std::runtime_error("There is no picture");
    }
    Write(output + ".rgba", picture->rgba);
    WriteFaces(output, *prepared, view, width, height);
    WriteEdges(output + ".edges", scene, view, static_cast<double>(width) / height);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return Run(argc, argv);
    } catch (const Standard_Failure& failure) {
        std::cerr << "Open CASCADE: " << failure.what() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
