#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/render/renderer.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QColor>
#include <QString>
#include <QStringList>

#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

/// A lamp that somebody has put into the scene.
struct RenderLamp {
    kernel::Vec3 position;
    kernel::Vec3 target; // Where a spot points, and where `brightness` holds
    QColor color{0xff, 0xff, 0xff};
    double brightness = 0.0; // In stops. Zero is as bright as the other light
    double size = 10.0;      // Its diameter, in millimeters
    double beam = 0.0;       // Of a spot, in degrees. Zero shines to all sides
    bool on = true;

    friend bool operator==(const RenderLamp& a, const RenderLamp& b) {
        const auto values = [](const RenderLamp& l) {
            return std::tuple(l.position.x, l.position.y, l.position.z, l.target.x, l.target.y, l.target.z, l.brightness, l.size, l.beam, l.on);
        };
        return values(a) == values(b) && a.color == b.color;
    }
};
inline constexpr std::size_t kMostLamps = 16;

/// The moment of the sun over a building whose place is known
struct RenderSun {
    bool isByPlace = false;
    int month = 6;
    int day = 21;
    double hour = 15.0;           // On the clocks of the place
    std::optional<double> zone{}; // Hours ahead of UTC, with summer time. Empty: by the longitude

    friend bool operator==(const RenderSun&, const RenderSun&) = default;
};

/// Everything the user chooses in the Render tab, except for the camera's place. A document keeps it.
struct RenderSettings {
    // Materials, by their IDs. An ID that starts with kFolderMaterial names a folder of pictures.
    std::string material;                                                // Of all bodies. Empty: as in the model
    std::map<std::string, std::string> bodyMaterials;                    // By body
    std::map<std::pair<std::string, std::string>, std::string> partMaterials; // By body and RenderPart::path in it
    std::map<std::pair<std::string, std::string>, std::string> faceMaterials; // By body and face
    std::map<std::string, double> folderSizes;                           // Width of the pictures, in millimeters

    render::Lighting lighting = render::Lighting::SoftStudio;
    QString photo; // The file with the surroundings
    double lightTurn = 0.0;
    double brightness = 0.0; // Of the lights, in stops
    double sunHeight = 40.0;
    bool lightsFollowCamera = true;
    std::vector<RenderLamp> lamps;
    RenderSun sun;
    int trees = 0; // Around a building

    render::Ground ground = render::Ground::Surface;
    std::string groundMaterial = "paper";
    render::Backdrop backdrop = render::Backdrop::Color;
    QColor backdropTop{0xe4, 0xe7, 0xeb};
    QColor backdropBottom{0xe4, 0xe7, 0xeb};
    double edgeRadius = -1.0; // Negative: fits the size of the model

    double aperture = 0.0; // Zero: everything is sharp
    render::ToneSettings tone;

    int width = 1920;
    int height = 1080;
    int passes = 128;

    friend bool operator==(const RenderSettings&, const RenderSettings&) = default;
};

inline constexpr const char* kFolderMaterial = "folder:";
/// The look that the model has in the 3D view, for a part of something that has another material.
inline constexpr const char* kModelMaterial = "model";

/// The text for a document that is saved as `document`. Files in other folders than the
/// document's cannot be kept, because the text would then tell where they lie on this computer.
/// `left` gets their names.
[[nodiscard]] std::string ToText(const RenderSettings& settings, const QString& document, QStringList* left = nullptr);
/// Empty when the text is damaged. Unknown or impossible values become the usual ones.
[[nodiscard]] std::optional<RenderSettings> FromText(const std::string& text, const QString& document);

[[nodiscard]] render::Vec3f ToLinear(const QColor& color);

/// The finish that the model has outside the Render tab.
[[nodiscard]] render::Material MaterialOfAppearance(const std::string& appearanceId);

/// Reads a picture of all directions, and makes a very large one smaller.
[[nodiscard]] kernel::Result<std::shared_ptr<const render::Image>> LoadSurroundings(const QString& file);

/// Makes a material from the pictures in a folder, as Poly Haven, ambientCG and others offer them.
/// The names of the files tell what they show.
[[nodiscard]] kernel::Result<render::Material> LoadMaterialFolder(const QString& folder);

/// The lamp for the renderer.
[[nodiscard]] render::Lamp ToLamp(const RenderLamp& lamp);

/// The camera of the 3D view, for the renderer.
[[nodiscard]] render::Camera ToCamera(const viewport::CameraState& state);
/// How far the camera looks away from the direction for which the studio lights are drawn, in degrees.
[[nodiscard]] double TurnOf(const viewport::CameraState& state);

} // namespace spark3d::ui::desktop
