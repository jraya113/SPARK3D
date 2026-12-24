// The only file that uses CGAL.
#include "ransac.hpp"

#include "vectors.hpp"

#include <CGAL/Random.h>
#include <CGAL/Shape_detection/Efficient_RANSAC.h>
#include <CGAL/Simple_cartesian.h>
#include <CGAL/property_map.h>

#include <utility>

namespace spark3d::scan {

namespace {

using Kernel = CGAL::Simple_cartesian<double>;
struct Numbered {
    Kernel::Point_3 point;
    Kernel::Vector_3 normal;
    std::size_t sample = 0; // The search changes the order
};
struct PointOf {
    using key_type = Numbered;
    using value_type = Kernel::Point_3;
    using reference = const value_type&;
    using category = boost::lvalue_property_map_tag;
    friend reference get(PointOf, const Numbered& each) { return each.point; }
};
struct NormalOf {
    using key_type = Numbered;
    using value_type = Kernel::Vector_3;
    using reference = const value_type&;
    using category = boost::lvalue_property_map_tag;
    friend reference get(NormalOf, const Numbered& each) { return each.normal; }
};
using Traits = CGAL::Shape_detection::Efficient_RANSAC_traits<Kernel, std::vector<Numbered>, PointOf, NormalOf>;
using Search = CGAL::Shape_detection::Efficient_RANSAC<Traits>;
namespace sd = CGAL::Shape_detection;

Vec3 From(const Kernel::Point_3& p) { return {p.x(), p.y(), p.z()}; }
Vec3 From(const Kernel::Vector_3& v) { return Unit({v.x(), v.y(), v.z()}); }

FittedShape ShapeOf(const Search::Shape& found) {
    FittedShape shape;
    if (const auto* plane = dynamic_cast<const sd::Plane<Traits>*>(&found)) {
        shape.kind = RegionKind::Plane;
        shape.axis = From(plane->plane_normal());
        shape.origin = From(static_cast<Kernel::Plane_3>(*plane).point());
    } else if (const auto* cylinder = dynamic_cast<const sd::Cylinder<Traits>*>(&found)) {
        shape.kind = RegionKind::Cylinder;
        shape.axis = From(cylinder->axis().to_vector());
        shape.origin = From(cylinder->axis().point());
        shape.radius = cylinder->radius();
    } else if (const auto* cone = dynamic_cast<const sd::Cone<Traits>*>(&found)) {
        shape.kind = RegionKind::Cone;
        shape.axis = From(cone->axis());
        shape.origin = From(cone->apex());
        shape.halfAngle = cone->angle();
    } else if (const auto* ball = dynamic_cast<const sd::Sphere<Traits>*>(&found)) {
        shape.kind = RegionKind::Ball;
        shape.origin = From(ball->center());
        shape.radius = ball->radius();
    } else if (const auto* ring = dynamic_cast<const sd::Torus<Traits>*>(&found)) {
        shape.kind = RegionKind::Ring;
        shape.axis = From(ring->axis());
        shape.origin = From(ring->center());
        shape.radius = ring->major_radius();
        shape.tubeRadius = ring->minor_radius();
    }
    return shape;
}

} // namespace

bool CanFindRegions() {
    return true;
}

std::vector<FoundShape> SearchShapes(const std::vector<Sample>& samples, const SearchOptions& options, const Progress& progress) {
    std::vector<FoundShape> found;
    if (samples.size() < options.least) {
        return found;
    }
    std::vector<Numbered> points;
    points.reserve(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& [p, n] = samples[i];
        points.push_back({{p.x, p.y, p.z}, {n.x, n.y, n.z}, i});
    }
    CGAL::get_default_random() = CGAL::Random(7);
    Search search;
    search.set_input(points);
    if (!options.onlyRings) {
        search.add_shape_factory<sd::Plane<Traits>>();
        search.add_shape_factory<sd::Cylinder<Traits>>();
        search.add_shape_factory<sd::Cone<Traits>>();
        search.add_shape_factory<sd::Sphere<Traits>>();
    }
    search.add_shape_factory<sd::Torus<Traits>>();
    Search::Parameters parameters;
    parameters.probability = 0.001;
    parameters.min_points = options.least;
    parameters.epsilon = options.distance;
    parameters.cluster_epsilon = options.gap;
    parameters.normal_threshold = options.leastCosine;
    if (!search.detect(parameters, [&progress](double share) { return !progress || progress(share); })) {
        return found;
    }
    for (const auto& shape : search.shapes()) {
        FoundShape each{ShapeOf(*shape), {}};
        each.samples.reserve(shape->indices_of_assigned_points().size());
        for (const auto index : shape->indices_of_assigned_points()) {
            each.samples.push_back(points[index].sample);
        }
        found.push_back(std::move(each));
    }
    return found;
}

} // namespace spark3d::scan
