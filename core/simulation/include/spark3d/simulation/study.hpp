#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/simulation/fatigue_settings.hpp"
#include "spark3d/simulation/printing.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::simulation {

/// Properties of a material in the units that data sheets use.
struct Material {
    std::string name;
    double youngMPa = 0.0;
    double poisson = 0.3;
    double densityKgM3 = 0.0;
    double yieldMPa = 0.0;            // Strength of a brittle material. 0 when unknown
    double conductivityWmK = 0.0;     // W/(m K)
    double expansionPerK = 0.0;       // Thermal expansion, 1/K
    double breakMPa = 0.0;            // Tensile strength. 0 when unknown
    double breakStretch = 0.0;        // How much longer it is when it breaks, 0.2 for 20 %. 0 when unknown
    double acrossWmK = 0.0;           // Heat conduction through the thickness of a plate, such as a circuit board. 0 when it is no different
    /// From fatigue tests: how often a load can go back and forth, and its stress in MPa to each side. Often empty
    std::vector<std::array<double, 2>> fatigue{};

    friend bool operator==(const Material&, const Material&) = default;
};

/// The values of a material of the library or of the user. One that is not known is 0, except that
/// Poisson's ratio is then 0.3. The strength is the one in tension where the material breaks
/// before it yields.
[[nodiscard]] Material FromLibrary(const materials::Material& known);

/// A liquid or a gas in a flow study.
struct Fluid {
    std::string name = "Air";
    double densityKgM3 = 1.204;
    double viscosityMPas = 0.01825; // Dynamic viscosity, mPa s

    friend bool operator==(const Fluid&, const Fluid&) = default;
};

/// Common fluids at the temperature in their name, or at 20 °C, and at the pressure of the air.
[[nodiscard]] const std::vector<Fluid>& FluidLibrary();

enum class StudyKind {
    Stress,     // Stress and bending under steady loads
    Vibration,  // Natural frequencies
    Buckling,   // By how much the loads can grow before the part buckles
    Heat,       // Steady temperatures
    HeatStress, // Steady temperatures, and the stress that they and the loads cause
    Flow,       // Steady flow of a liquid or gas around the body or through it
    Warping,    // How a 3D printed part bends when its layers cool, and the stress that stays in it
    Impact,     // What happens in the short time in which a part hits the floor or another part
    Cooling,    // Steady temperatures of parts and of the air that flows between them
    Fatigue,    // How often a load can come and go before a crack starts
};

enum class SupportKind {
    Fixed,        // Does not move at all
    Frictionless, // Slides along its face, but does not leave it or sink in
    Pin,          // Around a cylinder, with a choice of free directions
    Displacement, // Moves by a given distance along the axes
};

/// All faces of a support or load are on the bodies of the study. FaceKey says how they are named.
struct Support {
    int id = 0;
    std::string name;
    SupportKind kind = SupportKind::Fixed;
    std::vector<std::string> faceIds;
    // Pin only: what the pin holds
    bool holdsRadial = true;
    bool holdsAxial = true;
    bool holdsTurning = false;
    /// Displacement only, in mm. An axis without a value is free.
    std::array<std::optional<double>, 3> displacement;

    friend bool operator==(const Support&, const Support&) = default;
};

enum class LoadKind {
    Force,       // N in total, spread evenly over the faces
    Pressure,    // MPa, against the face
    Bearing,     // N in total on a round face, as from a shaft that presses against it
    Moment,      // N m in total, around an axis through the middle of the faces
    Gravity,     // m/s2, on the whole body. Magnitude and direction
    Spin,        // rpm of the whole body around the axis of the face
    Warming,     // K, of the whole body, compared with the temperature at which it is free of stress
    Temperature, // Celsius, of the faces
    HeatFlow,    // W in total, into the faces
    Convection,  // W/(m2 K), to surroundings at `ambient`
    HeatSource,  // W in total, made inside the whole body
    HeatSpot,    // W in total, into a round spot of a face
    Wind,         // m/s of the fluid far from the body, which it flows around
    FlowSpeed,    // m/s into the body through the holes in the faces. Negative goes out
    FlowVolume,   // L/min in total into the body through the holes in the faces. Negative goes out
    FlowPressure, // kPa at the holes in the faces, compared with the pressure around the body
    Speed,        // m/s, with which a part or all of them hit the floor or another part
    Fan,          // m3/h of air through a disc
    Preload,      // N, with which a bolt is tightened. On its round shank, before the other loads come
};

enum class LoadDirection {
    Face,   // Against the first face, or around the axis of a round one
    Vector, // Along `direction`
};

/// How two parts of a study act on each other where they touch.
enum class ContactKind {
    Glued,    // They move together, as when they are welded or bonded
    Sliding,  // They slide along each other, but do not come apart
    Touching, // They press on each other, rub, and can come apart
    None,     // They go through each other as if the other one was not there
};

/// What happens between two bodies of the study. Pairs without one follow Study::contact.
struct Contact {
    int id = 0;
    std::string name;
    ContactKind kind = ContactKind::Glued;
    std::array<std::string, 2> bodyIds;
    double friction = 0.0; // Touching only

    friend bool operator==(const Contact&, const Contact&) = default;
};

/// A body that is solved together with the one of the study.
struct StudyPart {
    std::string bodyId;
    Material material;

    friend bool operator==(const StudyPart&, const StudyPart&) = default;
};

struct Load {
    int id = 0;
    std::string name;
    LoadKind kind = LoadKind::Force;
    std::vector<std::string> faceIds;
    double magnitude = 0.0;
    LoadDirection along = LoadDirection::Face;
    kernel::Vec3 direction{0.0, 0.0, -1.0}; // Need not have the length 1
    double ambient = 20.0;                  // Celsius
    // Only for a heat spot and a fan, in mm
    kernel::Vec3 at{}; // The middle
    double diameter = 5.0;
    std::string bodyId; // Only for a heat source and a speed: the part that has it. Empty for all of them
    // Only for a speed
    bool hitsFloor = false; // All parts fall on a hard, flat floor that lies across the direction
    double friction = 0.3;  // On that floor

    friend bool operator==(const Load& a, const Load& b);
};

/// The surroundings in a cooling study.
struct Surroundings {
    double celsius = 25.0;
    kernel::Vec3 up{0.0, 0.0, 1.0}; // Warm air rises this way. One of the axes
    double emissivity = 0.9;        // How well the surfaces give off heat as radiation, from 0 to 1. Bare metal has about 0.1
    double limit = 85.0;            // Celsius. A part that gets hotter is reported

    friend bool operator==(const Surroundings& a, const Surroundings& b);
};

/// Smaller elements on some faces.
struct LocalSize {
    int id = 0;
    std::vector<std::string> faceIds;
    double size = 1.0; // mm

    friend bool operator==(const LocalSize&, const LocalSize&) = default;
};

enum class WeldCode { Eurocode, // EN 1993-1-8, the directional method
                      Aisc };   // AISC 360, with load and resistance factors

/// How the welds of a study are checked. The loads must have their safety factors in them.
struct WeldCheck {
    WeldCode code = WeldCode::Eurocode;
    double fillerMPa = 482.0;    // Tensile strength of the filler, for AISC. This is E70
    bool strongerAcross = false; // AISC lets fillets carry up to 1.5 times as much across as along

    friend bool operator==(const WeldCheck&, const WeldCheck&) = default;
};

struct Study {
    int id = 0;
    std::string name;
    StudyKind kind = StudyKind::Stress;
    std::string bodyId;
    Material material;
    /// More bodies, which touch the first one or each other. Not for flows and warping.
    std::vector<StudyPart> others;
    ContactKind contact = ContactKind::Glued; // Where parts touch and `contacts` has nothing about them
    double friction = 0.0;                    // The same, for parts that are only touching
    std::vector<Contact> contacts;
    bool largeMovement = false; // Stress only: the shape changes so much that the load acts in another way
    bool yields = false;        // Stress only: above its strength, the material bends for good
    double contactGap = 0.0; // mm. Parts that are this close count as touching. 0 picks a small distance
    Printing printing;
    std::vector<Support> supports;
    std::vector<Load> loads;
    double elementSize = 0.0; // mm. 0 picks one that suits the size of the body
    std::vector<LocalSize> localSizes;
    double leftOutHoles = 0.0;     // mm. Holes up to this size are filled before the study is solved. Not for flows
    int modes = 6;                 // Vibration and buckling: how many shapes to find
    double impactMs = 0.0;         // Impact only: how long to follow it. 0 goes on until the parts are apart again
    double freeTemperature = 20.0; // Celsius, at which the body is free of stress
    FatigueSettings fatigue;       // Fatigue only
    WeldCheck welds;               // Stress only, when some of the bodies are welds
    Fluid fluid;                   // Flow only
    Surroundings air;              // Cooling only
    /// Flow only: the nose cone feature of a rocket. The study is then about the closed outside of
    /// the whole rocket, and `bodyId` is its nose cone.
    std::string rocketId;

    friend bool operator==(const Study&, const Study&) = default;
};

/// The studies of a document.
struct StudyBook {
    std::vector<Study> studies;
    int active = 0; // ID of the study that is shown, or 0
    int nextId = 1; // For studies, and for what they hold

    [[nodiscard]] Study* Active();
    [[nodiscard]] const Study* Active() const;

    friend bool operator==(const StudyBook&, const StudyBook&) = default;
};

/// Names for the user.
[[nodiscard]] const char* TitleOf(StudyKind kind);
[[nodiscard]] const char* TitleOf(SupportKind kind);
[[nodiscard]] const char* TitleOf(LoadKind kind);
[[nodiscard]] const char* TitleOf(ContactKind kind);
/// The unit of the magnitude, in UTF-8.
[[nodiscard]] const char* UnitOf(LoadKind kind);
/// A number with about four digits.
[[nodiscard]] std::string NumberText(double value);
/// What it does in a few words, such as "100 N along (0, 0, -1)".
[[nodiscard]] std::string Describe(const Support& support);
[[nodiscard]] std::string Describe(const Load& load);
[[nodiscard]] std::string Describe(const Contact& contact);

/// The bodies of the study, the main one first.
[[nodiscard]] std::vector<std::string> BodiesOf(const Study& study);
/// The material of the main body for part 0, else that of `others`.
[[nodiscard]] const Material& MaterialOf(const Study& study, std::size_t part);
/// How supports and loads name a face. Faces of the main body have their own ID. Those of other
/// bodies have the body in front, because two bodies can have faces with the same ID.
[[nodiscard]] std::string FaceKey(const Study& study, std::string_view bodyId, std::string_view faceId);
struct FaceOfBody {
    std::string bodyId;
    std::string faceId;
};
[[nodiscard]] FaceOfBody BodyAndFace(const Study& study, std::string_view key);
/// What happens between two parts, by their place in BodiesOf.
[[nodiscard]] Contact ContactBetween(const Study& study, std::size_t a, std::size_t b);
/// True when the study shows the part with the load and once more after it is taken away.
[[nodiscard]] bool ShowsUnloaded(const Study& study);
/// False for studies about one body only.
[[nodiscard]] bool TakesMoreParts(StudyKind kind);
/// Makes the study about these bodies. The main one stays if it is among them, else the first one takes its place.
/// Faces, contacts and materials of bodies that stay are kept. New bodies get the material of the main one.
void SetBodies(Study& study, const std::vector<std::string>& bodyIds);

[[nodiscard]] bool NeedsFaces(LoadKind kind);
/// False for loads that a study of this kind has no use for, such as a pressure in a heat study.
[[nodiscard]] bool Accepts(StudyKind study, LoadKind load);
[[nodiscard]] bool Accepts(StudyKind study, SupportKind support);

/// True for studies whose results depend on how the body is printed.
[[nodiscard]] bool UsesPrinting(StudyKind kind);

/// What is still missing before the study can run, in words for the user. Empty when it is ready.
[[nodiscard]] std::string MissingInput(const Study& study);

/// JSON for the document file.
[[nodiscard]] std::string Serialize(const StudyBook& book);
[[nodiscard]] kernel::Result<StudyBook> Parse(std::string_view text);

/// The studies with undo and redo.
class StudyEditor {
public:
    [[nodiscard]] const StudyBook& Get() const noexcept { return book_; }
    /// One undo step. Nothing happens when `next` is the same.
    void Set(StudyBook next);
    /// Shows another study, if there is one with this ID. This is no undo step.
    void Activate(int studyId);
    void Reset(StudyBook book = {});
    [[nodiscard]] bool CanUndo() const noexcept { return !undo_.empty(); }
    [[nodiscard]] bool CanRedo() const noexcept { return !redo_.empty(); }
    bool Undo();
    bool Redo();

private:
    StudyBook book_;
    std::vector<StudyBook> undo_;
    std::vector<StudyBook> redo_;
};

} // namespace spark3d::simulation
