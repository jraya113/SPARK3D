#pragma once

#include "math.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/mbd/stack_up.hpp"

#include <cstddef>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <string>
#include <vector>

// Private to core/mbd: the faces and sizes between two places of a model.
namespace spark3d::mbd {

using namespace math;

using Kind = Contributor::Kind;
using Shape = Feature::Shape;

inline constexpr double kSamePlace = 1.0e-4; // mm

inline std::string Number(double value) {
    return drawing::NumberText(value, 4);
}

/// The annotations of this document, or those in the file of a part of the assembly.
struct Layer {
    AnnotationSet set;
    std::string prefix; // Of keys and names. Empty for this document
    bool own = false;
};

struct Face {
    Reference reference;
    const Feature* feature = nullptr;
};

/// A place along the way: a plane square to it, or an axis or edge that crosses it. Faces of one body
/// at the same level count as one. A hole and a face at the same level do not.
struct Node {
    std::string body;
    double at = 0.0;
    bool isAxis = false;
    Vec3 point{}; // On the axis
    Vec3 axis{};
    std::vector<Reference> on;
    int exact = -1; // The node where it should be, by exact sizes
    bool isExact = false; // Is such a node itself
    bool isDatum = false;
    bool isCorner = false; // Where the datums in `on` meet. Exact sizes lead there in any direction
    std::optional<Contributor> geometric; // How far it may be from there
};

struct Link {
    int to = 0;
    double cost = 0.0;
    int step = -1; // In Graph::steps. -1 for nothing to add
    bool forward = true;
};

struct Graph {
    Vec3 way{};
    std::vector<Node> nodes;
    std::vector<std::vector<Link>> links;
    std::vector<Contributor> steps;
    std::map<std::string, std::map<double, int>> planes;
    std::map<std::string, std::vector<int>> axes;
    std::map<std::string, int> hubs; // One for each body, joined to all its nodes
    std::map<std::string, int> corners; // By the letters of their datums
};

/// The steps from one node to another one
struct Path {
    std::vector<Contributor> steps;
    int end = 0;
};

/// The chain of an angle
struct AngleChain {
    std::vector<Contributor> steps;
    double base = 0.0; // Added to the sum of the steps, it gives the angle
};

/// The faces and edges that the letters of the datums stand for
using DatumFaces = std::map<std::string, std::vector<Reference>>;

/// A shaft that sits in a hole
struct Fit {
    double most = 0.0; // The largest play of the diameters
    bool open = false; // One of the diameters has no tolerance
};

/// Where a geometric tolerance allows a face to be
struct Zone {
    double width = 0.0;
    bool isLarger = false; // By what the size of a hole adds to it
};

/// Whether a tolerance says how far a face may be from its datums.
[[nodiscard]] bool Locates(const drawing::GeometricTolerance& tolerance);
/// What an annotation on one face is about: that face, and the other equal ones
[[nodiscard]] std::vector<Reference> PlacesOfOne(const Annotation& item);
/// Whether two faces come this close to each other
[[nodiscard]] bool Meet(const PartFeatures& part, const Reference& a, const Reference& b, double within);
/// The same step in the other direction
[[nodiscard]] Contributor Turned(Contributor step);

/// Works out the results from the chain. `base` is added to all of them.
void WorkOut(const StackUp& stack, StackResult& out, double base = 0.0);

struct StackModel::Impl {
    const PartFeatures& part;
    std::vector<Layer> layers;
    std::map<std::string, std::string> names;     // Of the bodies
    std::map<std::string, std::size_t> layerOf;   // Of the bodies
    std::vector<Face> faces;
    mutable std::list<Graph> graphs; // For the directions that were asked for last

    explicit Impl(const PartFeatures& features)
        : part(features) {}

    void Read(const document::ICommandSession& session, const AnnotationSet& set);

    [[nodiscard]] std::string NameOf(const std::string& body) const;
    [[nodiscard]] std::string KeyOf(const Layer& layer, const Annotation& item) const {
        return (layer.own ? std::string("annotation:") : layer.prefix + ":") + std::to_string(item.id);
    }
    [[nodiscard]] std::string TextOf(const Layer& layer, const Annotation& item) const;
    [[nodiscard]] GeneralTolerance GeneralOf(const std::string& body) const;

    // --- The graph for one direction ---

    static int AddNode(Graph& g, Node node);
    static void Join(Graph& g, int a, int b, double cost, int step);
    static int AddStep(Graph& g, Contributor step);
    static Node& At(Graph& g, int index) { return g.nodes[static_cast<std::size_t>(index)]; }

    static int NodeFor(Graph& g, const Reference& reference, bool isAxis, const Vec3& point, const Vec3& axis);

    /// Where a face or an edge lies along the way. Nothing when it is not square to it.
    std::optional<int> NodeOf(Graph& g, const Reference& reference) const;

    /// The place where exact sizes put it.
    static int ExactOf(Graph& g, int index);

    void AddSizes(Graph& g, const Layer& layer) const;

    /// Limits of the diameter of a round face.
    [[nodiscard]] std::optional<Limits> DiameterLimits(const Reference& reference, const Feature& feature) const;

    [[nodiscard]] std::optional<Zone> ZoneOf(const drawing::GeometricTolerance& tolerance, const Reference& face) const;
    void AddGeometric(Graph& g, const Layer& layer) const;
    /// The same for one of the faces that the tolerance is about
    void AddGeometricOn(Graph& g, const Layer& layer, const Annotation& item, const drawing::GeometricTolerance& tolerance, const Reference& face,
                        const DatumFaces& datums) const;
    static DatumFaces DatumsOf(const Layer& layer);

    static void JoinExact(Graph& g);

    void AddContacts(Graph& g) const;

    /// Nothing when the shaft does not sit in the hole.
    [[nodiscard]] std::optional<Fit> FitOf(const Face& hole, const Face& shaft) const;
    void AddClearances(Graph& g) const;

    Graph& GraphFor(const Vec3& way) const;

    /// The step between two nodes of one body that no size joins.
    Contributor FromModel(const Node& a, const Node& b) const;

    /// The cheapest way from a node to one that `isEnd` accepts. Empty when there is none. `fromModel` gives the
    /// step between two nodes of one body that no size joins.
    using Test = std::function<bool(int)>;
    using Filler = std::function<Contributor(const Node&, const Node&)>;
    static std::optional<Path> Find(const Graph& g, int from, const Test& isEnd, const Filler& fromModel);
    [[nodiscard]] std::optional<std::vector<Contributor>> Chain(const Graph& g, int from, int to) const;

    /// The chain from one face to the other, straight or by way of sizes at an angle to it
    [[nodiscard]] kernel::Result<std::vector<Contributor>> ChainOfDistance(const Reference& from, const Reference& to) const;

    // --- Sizes at an angle to the distance, in stack_slanted.cpp ---

    /// The place where the datums of a tolerance meet, when they say where it is along the way.
    std::optional<int> CornerOf(Graph& g, const Layer& layer, const std::vector<std::string>& letters, const DatumFaces& datums) const;
    /// The chain by way of sizes in two or three directions that are square to each other. Empty when there is none.
    std::optional<std::vector<Contributor>> SlantedChain(const Graph& g, int from, int to) const;

    // --- Angles, in stack_angles.cpp ---

    struct Angles;
    [[nodiscard]] kernel::Result<AngleChain> ChainOfAngle(const Reference& from, const Reference& to) const;
    /// Plus and minus this many degrees, by the general tolerance
    [[nodiscard]] std::optional<double> GeneralAngleOf(const std::string& body, double leg) const;
};

} // namespace spark3d::mbd
