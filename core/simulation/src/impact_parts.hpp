#pragma once

#include "impact.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

// Private to core/simulation: follows a part that hits something, in very small steps of time.
namespace spark3d::simulation::impacts {

using meshing::VolumeMesh;

inline constexpr std::size_t kSome = 128;        // Elements that a thread takes at a time
inline constexpr std::array<std::array<std::size_t, 2>, 6> kEnds{{{0, 1}, {1, 2}, {2, 0}, {0, 3}, {1, 3}, {2, 3}}};
inline constexpr double kNear = 0.585410196624969;
inline constexpr double kFar = 0.138196601125011;

/// How the material answers to being stretched.
struct Law {
    double shear = 0.0;
    double bulk = 0.0;
    double density = 0.0; // t/mm3
    double sound = 0.0;   // mm/s
    double yield = 0.0;   // 0 when it never yields
    double hardening = 0.0;
    double most = 0.0; // The highest stress that hardening leads to
};

/// A place in an element at which stress is calculated.
struct Point {
    std::array<Vec3, 10> slope; // How much each node counts, for a step along each axis at the start
    double volume = 0.0;
    Stress stress{};
    double stretch = 0.0; // For good
};

struct Element {
    std::array<Point, 4> points;
    const Law* law = nullptr;
    double mass = 0.0;
    double size = 0.0;
    std::array<Vec3, 10> force;
    std::array<Stress, 4> worst{}; // At the time of the highest stress in this element
    double highest = 0.0;
    double bent = 0.0; // Energy
    bool crushed = false;
};

struct Gradient {
    Vec3 x, y, z; // How the x, y and z of something change, for a step along each axis
};

class Impact {
public:
    Impact(const ImpactInput& input, VolumeMesh& mesh) : in_(input), study_(input.study), mesh_(mesh) {}

    kernel::Result<ImpactOutput> Run();

private:
    void Record(double& curveFrom, double& curveEvery, double& pushed, ImpactResult& impact, double& peakAt, double& nextFrame, double& frameEvery);

    struct Triangle {
        std::array<int, 3> nodes{};
        std::size_t part = 0;
    };
    struct Near {
        int node = 0;
        std::vector<std::size_t> triangles;
        double friction = 0.0;
    };
    struct Frame {
        double time = 0.0;
        std::vector<Vec3> moved;
        std::vector<Stress> stress;
        std::vector<double> stretch;
    };

    [[nodiscard]] bool Cancelled() const { return in_.cancel && in_.cancel->load(); }
    [[nodiscard]] std::size_t PartOfNode(int node) const;
    static std::size_t Index(int node) { return static_cast<std::size_t>(node); }

    /// The triangles on the outside, cut into flat ones, and their nodes.
    void FindSurface();

    /// The parts that have the speed, with everything that is fixed to them.
    void FindMoving();

    [[nodiscard]] bool Meet(std::size_t a, std::size_t b) const;

    /// Puts the floor under the parts, or moves the parts that have the speed to those that they hit.
    std::string MoveTogether();

    void PrepareElements();

    /// The longest step for one element: half of its fastest vibration, found by letting it swing.
    [[nodiscard]] static double LongestStep(const Element& e);

    static void AddForce(std::array<Vec3, 10>& force, const std::array<Vec3, 10>& slope, const Stress& s, double volume);

    /// A few slivers would set the pace for everything. They get a little more mass.
    void ChooseStep();

    void PrepareNodes();

    [[nodiscard]] std::size_t TiesOf(const Deck::Tie& tie);

    /// In t mm2/s2, which are mJ
    [[nodiscard]] double Energy() const;

    [[nodiscard]] Vec3 At(int node) const { return Plus(mesh_.nodes[Index(node)], moved_[Index(node)]); }

    // --- The forces inside the elements ---

    void StretchElements();

    /// Lets the material at a place follow the movement for one step. Returns the energy per volume that
    /// goes into bending it for good.
    double Stretch(Point& p, const Law& law, const Gradient& g) const;

    // --- What touches ---

    void HitFloor();

    /// Lists the triangles around each node of the surface that belong to a part that it can hit.
    void FindNear();

    struct Touch {
        double depth = 0.0;
        Vec3 normal;
        std::size_t triangle = 0;
        std::array<double, 3> share{};
    };

    /// The shares of the corners at the place of a triangle that is closest to a point.
    static std::array<double, 3> Closest(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& p);

    [[nodiscard]] Touch TouchOf(const Near& entry) const;

    void HitParts();

    // --- The steps ---

    void Step();

    /// False while the moving parts still follow what they hit, so that they will touch it again.
    [[nodiscard]] bool FlyApart() const;

    std::string Follow();

    // --- Results ---

    /// The stress in the nodes, from the four places in each element in a straight line to its corners.
    template <typename Take>
    [[nodiscard]] std::vector<Stress> AtNodes(const Take& take) const {
        std::vector<Stress> sum(mesh_.nodes.size(), Stress{});
        std::vector<int> count(mesh_.nodes.size(), 0);
        for (std::size_t e = 0; e < elements_.size(); ++e) {
            std::array<Stress, 10> at{};
            const std::array<Stress, 4> inside = take(elements_[e]);
            for (std::size_t i = 0; i < 6; ++i) {
                const double middle = 0.25 * (inside[0][i] + inside[1][i] + inside[2][i] + inside[3][i]);
                for (std::size_t c = 0; c < 4; ++c) {
                    at[c][i] = middle + (inside[c][i] - middle) / (kNear - kFar);
                }
                for (std::size_t m = 0; m < 6; ++m) {
                    at[4 + m][i] = 0.5 * (at[kEnds[m][0]][i] + at[kEnds[m][1]][i]);
                }
            }
            for (std::size_t n = 0; n < 10; ++n) {
                const auto node = Index(mesh_.elements[e][n]);
                ++count[node];
                for (std::size_t i = 0; i < 6; ++i) {
                    sum[node][i] += at[n][i];
                }
            }
        }
        for (std::size_t n = 0; n < sum.size(); ++n) {
            for (auto& s : sum[n]) {
                s /= std::max(count[n], 1);
            }
        }
        return sum;
    }

    [[nodiscard]] std::vector<Stress> StressNow() const;

    [[nodiscard]] std::vector<double> StretchNow() const;

    void Keep() { frames_.push_back({time_, moved_, StressNow(), StretchNow()}); }

    /// Takes the flight and the turning of the whole part away, so that its bending is left.
    void LeaveFlightOut(std::vector<Vec3>& moved) const;

    ImpactOutput Results();

    static constexpr double kOverlap = 0.2; // mm. Parts that already touch may overlap by this much

    const ImpactInput& in_;
    const Study& study_;
    VolumeMesh& mesh_;
    std::vector<Law> laws_;    // Of the parts
    std::vector<bool> moves_;  // The same
    std::vector<bool> meets_;  // For each two parts
    Vec3 way_;                 // Of the parts that move
    double speed_ = 0.0;       // mm/s
    bool floor_ = false;
    double friction_ = 0.0;    // On the floor
    bool stopped_ = false;     // By supports, and by nothing else
    double level_ = 0.0;       // Where the floor is, along way_
    std::vector<int> surface_; // Nodes
    std::vector<Triangle> triangles_;
    std::vector<Element> elements_;
    std::vector<std::size_t> firstOf_; // Of each node, in around_
    std::vector<std::pair<std::uint32_t, std::uint32_t>> around_; // The element, and the place of the node in it
    std::vector<double> mass_;    // t, with that of the nodes that follow
    std::vector<double> ownMass_;
    std::map<int, std::size_t> tieCount_;
    std::vector<Vec3> moved_;
    std::vector<Vec3> speeds_;
    std::vector<Vec3> force_;
    std::vector<double> overlap_;
    std::vector<Vec3> listed_; // moved_ when near_ was made
    std::vector<Near> near_;
    std::vector<Touch> touches_;
    double margin_ = 0.0;
    double movingMass_ = 0.0;
    double before_ = 0.0;
    double step_ = 0.0; // s
    double time_ = 0.0;
    std::size_t count_ = 0;
    bool unstable_ = false;
    Vec3 touch_; // N, on the moving parts
    std::vector<Frame> frames_;
    ImpactOutput out_;
};

} // namespace spark3d::simulation::impacts
