#pragma once

#include "openrocket_parts.hpp"
#include "openrocket_weights.hpp"
#include "spark3d/document/openrocket_import.hpp"

#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document::openrocket {

inline constexpr double kMm = 1000.0;    // Millimeters in a meter
inline constexpr double kGrams = 1000.0; // In a kilogram
inline constexpr double kShoulderPlay = 0.05e-3; // See rocket_features.cpp

/// Makes a document of a design from OpenRocket.
class RocketImporter {
public:
    RocketImporter(const Node& root, const std::vector<rocketry::Motor>& motors);
    kernel::Result<ImportedRocket> Run();

private:
    void Note(const std::string& text);

    // --- Reading ----------------------------------------------------------------------------
    std::string ReadBody();
    /// Finds everything in and on a part, down to the parts in its parts.
    void Collect(const Node& host, std::size_t piece, double start, double length, double inner, double factor);

    // --- Writing ----------------------------------------------------------------------------
    static FeatureNode Part(FeatureType type, const std::string& name, const std::string& joins);
    /// Adds a part if it fits, and otherwise says why not.
    std::string Add(FeatureNode f, std::string* bodyId = nullptr);
    /// The density where it gives the right weight, so that the weight follows when the part is
    /// changed. Otherwise the weight itself.
    static void SetWeight(FeatureNode& f, double density, double volume, double mass);
    std::string AddPiece(std::size_t index);
    /// Where the last body ends, also of those beside the rocket.
    [[nodiscard]] double Tail() const;
    /// Puts the nose of side boosters or pods beside the tube that carries them.
    void SetPlace(FeatureNode& f);
    /// Reads side boosters or pods like a small rocket of their own.
    void AddBeside(const Beside& beside);
    std::string RunBeside();
    /// The motor of side boosters, and when they drop off.
    void ReadSideFlight();
    void NoteMissing(const Node& motor);
    /// Something that counts with its weight only.
    void AddLoad(const Item& item, RocketLoadKind kind = RocketLoadKind::Other);
    void NoteTypedValues(const Node& n);
    /// Some designs draw each fin as its own set. Equal ones evenly around a tube become one set,
    /// because three fins make a rocket stable and a single one does not.
    void JoinSingleFins();
    void AddItem(const Item& item);
    void AddFins(const Item& item);
    void AddLugs(const Item& item);
    /// Their place counts to the middle of the first button.
    void AddButtons(const Item& item);
    [[nodiscard]] std::string UsualConfiguration() const;
    /// The settings for the usual configuration, or those for all of them.
    [[nodiscard]] const Node& Configured(const Node& n, std::string_view name) const;
    /// Finds the motor mount of each stage. A stage only drops off when it has a motor and leaves
    /// one behind, so any other joins its neighbor.
    void FindMotors();
    /// When a stage drops off and lights the next one, as far as it follows its burnout.
    void ReadStaging(std::size_t index);
    void AddMount(Stage& stage);
    void ReadFlight();

    const Node& root_;
    const Node& rocket_;
    const std::vector<rocketry::Motor>& motors_;
    ImportedRocket out_;
    std::vector<Piece> pieces_;
    PartWeights weights_{rocket_, pieces_};
    std::vector<double> pieceMass_;
    std::vector<Item> items_;
    std::set<std::string> noted_;
    std::vector<const Node*> fileStages_;
    std::vector<Stage> stages_; // Those that drop off one after the other, from the nose
    std::string configuration_;
    std::vector<Beside> besides_;
    Beside beside_; // For an importer that reads side boosters
    const Piece* carrier_ = nullptr;
    bool otherMotors_ = false; // Some do not count.
};

} // namespace spark3d::document::openrocket
