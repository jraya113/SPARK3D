#pragma once

#include "math.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/mbd/stack_up.hpp"

#include <cstddef>
#include <cstring>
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
    bool isDatum = false;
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
};

struct StackModel::Impl {
    const PartFeatures& part;
    std::vector<Layer> layers;
    std::map<std::string, std::string> names;     // Of the bodies
    std::map<std::string, std::size_t> layerOf;   // Of the bodies
    std::vector<Face> faces;
    mutable std::optional<Graph> graph; // For the last direction that was asked for

    explicit Impl(const PartFeatures& features)
        : part(features) {}

    void Read(const document::ICommandSession& session, const AnnotationSet& set);

    /// The same annotations on the faces that the part has in the assembly.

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

    void AddGeometric(Graph& g, const Layer& layer) const;
    /// The same for one of the faces that the tolerance is about
    void AddGeometricOn(Graph& g, const Layer& layer, const Annotation& item, const drawing::GeometricTolerance& tolerance, const Reference& face,
                        const std::map<std::string, std::vector<Reference>>& datums) const;

    static void JoinExact(Graph& g);

    void AddContacts(Graph& g) const;

    void AddClearances(Graph& g) const;

    Graph& GraphFor(const Vec3& way) const;

    /// The step between two nodes of one body that no size joins.
    Contributor FromModel(const Node& a, const Node& b) const;

    /// The cheapest way between two nodes. Empty when there is none.
    std::optional<std::vector<Contributor>> Chain(const Graph& g, int from, int to) const;
};

} // namespace spark3d::mbd
