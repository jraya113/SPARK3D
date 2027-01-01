#include "repeats.hpp"

#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <utility>

namespace spark3d::recognition {

namespace {

constexpr double kSame = 1.0e-5;

gp_Pnt CenterOf(const TopoDS_Shape &face) {
  GProp_GProps props;
  BRepGProp::SurfaceProperties(face, props, 1.0e-7);
  return props.CentreOfMass();
}

double LevelOf(const PrismStep &step) {
  return Along(
      step.direction,
      PointOn(TopoDS::Edge(SubShapes(step.profile, TopAbs_EDGE).FindKey(1)),
              0.5));
}

bool AreEqual(const PrismStep &a, const PrismStep &b, double slack) {
  const double reach = kSame + 2.0 * slack;
  return a.op == b.op && a.through == b.through &&
         AreParallel(a.direction, b.direction) &&
         a.direction.Dot(b.direction) > 0.0 &&
         std::abs(a.length - b.length) < reach &&
         std::abs(a.taper - b.taper) < kSame &&
         std::abs(LevelOf(a) - LevelOf(b)) < reach;
}

bool AreEqual(const HoleStep &a, const HoleStep &b, double slack) {
  const double reach = kSame + 2.0 * slack;
  const auto fits = [reach](double x, double y) {
    return std::abs(x - y) < reach;
  };
  return a.spec.type == b.spec.type && a.spec.throughAll == b.spec.throughAll &&
         AreParallel(a.into, b.into) && a.into.Dot(b.into) > 0.0 &&
         fits(a.spec.diameter, b.spec.diameter) &&
         fits(a.spec.depth, b.spec.depth) &&
         fits(a.spec.cboreDiameter, b.spec.cboreDiameter) &&
         fits(a.spec.cboreDepth, b.spec.cboreDepth) &&
         fits(a.spec.csinkDiameter, b.spec.csinkDiameter) &&
         std::abs(a.spec.csinkAngleDeg - b.spec.csinkAngleDeg) < 1.0 &&
         std::abs(a.spec.pointAngleDeg - b.spec.pointAngleDeg) < 1.0 &&
         fits(Along(a.into, a.places.front()), Along(b.into, b.places.front()));
}

/// Places in a full circle, in equal steps. The one that is closest to a main
/// axis comes first, because its sketch is the simplest.
std::optional<Repeat> AsCircle(const std::vector<gp_Pnt> &points,
                               const gp_Dir &normal, double reach,
                               std::vector<std::size_t> &order) {
  const std::size_t n = points.size();
  if (n < 3) {
    return std::nullopt;
  }
  gp_XYZ sum(0.0, 0.0, 0.0);
  for (const auto &p : points) {
    sum += p.XYZ();
  }
  const gp_Pnt middle(sum / static_cast<double>(n));
  const double radius = middle.Distance(points.front());
  if (radius < 10.0 * reach) {
    return std::nullopt;
  }
  std::size_t first = 0;
  double least = 2.0;
  for (const gp_Dir &main :
       {gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)}) {
    for (std::size_t i = 0; i < n; ++i) {
      const double off =
          1.0 - gp_Vec(middle, points[i]).Dot(gp_Vec(main)) / radius;
      if (off < least - 1.0e-4) {
        least = off;
        first = i;
      }
    }
  }
  const gp_Ax2 frame(middle, normal, gp_Dir(gp_Vec(middle, points[first])));
  std::vector<std::pair<double, std::size_t>> angles;
  for (std::size_t i = 0; i < n; ++i) {
    const gp_Vec arm(middle, points[i]);
    if (std::abs(arm.Magnitude() - radius) > reach) {
      return std::nullopt;
    }
    double angle =
        std::atan2(arm.Dot(frame.YDirection()), arm.Dot(frame.XDirection()));
    if (angle * radius < -reach) {
      angle += 2.0 * std::numbers::pi;
    }
    angles.emplace_back(i == first ? 0.0 : angle, i);
  }
  std::sort(angles.begin(), angles.end());
  order.clear();
  for (std::size_t i = 0; i < n; ++i) {
    const double wanted = 2.0 * std::numbers::pi * static_cast<double>(i) /
                          static_cast<double>(n);
    if (std::abs(angles[i].first - wanted) * radius > 2.0 * reach) {
      return std::nullopt;
    }
    order.push_back(angles[i].second);
  }
  Repeat out;
  out.kind = Repeat::Kind::Circle;
  out.countX = static_cast<int>(n);
  out.axis = gp_Ax1(middle, normal);
  return out;
}

/// The places along one direction, when they go up in equal steps.
std::optional<std::pair<int, double>>
StepsAlong(const std::vector<gp_Pnt> &points, const gp_Dir &along,
           double reach) {
  std::vector<double> places;
  for (const auto &p : points) {
    places.push_back(Along(along, p));
  }
  std::sort(places.begin(), places.end());
  std::vector<double> levels{places.front()};
  for (const double at : places) {
    if (at - levels.back() > reach) {
      levels.push_back(at);
    }
  }
  const int count = static_cast<int>(levels.size());
  const double step =
      count > 1 ? (levels.back() - levels.front()) / (count - 1) : 0.0;
  for (int i = 1; i < count; ++i) {
    if (std::abs(levels[static_cast<std::size_t>(i)] - levels.front() -
                 i * step) > reach) {
      return std::nullopt;
    }
  }
  return std::pair(count, step);
}

std::optional<Repeat> AsGrid(const std::vector<gp_Pnt> &points,
                             const gp_Dir &normal, double reach,
                             std::vector<std::size_t> &order) {
  std::vector<gp_Dir> ways;
  for (const gp_Dir &main :
       {gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)}) {
    if (ArePerpendicular(main, normal)) {
      ways.push_back(main);
    }
  }
  if (ways.empty()) {
    return std::nullopt; // Patterns along other lines would need an edge that
                         // shows the way.
  }
  const gp_Dir x = ways.front();
  const gp_Dir y = ways.size() > 1 ? ways[1] : gp_Dir(normal.Crossed(x));
  const auto alongX = StepsAlong(points, x, reach),
             alongY = StepsAlong(points, y, reach);
  if (!alongX || !alongY ||
      static_cast<std::size_t>(alongX->first * alongY->first) !=
          points.size() ||
      (ways.size() < 2 && alongY->first > 1)) {
    return std::nullopt;
  }
  double lowX = Along(x, points.front()), lowY = Along(y, points.front());
  for (const auto &p : points) {
    lowX = std::min(lowX, Along(x, p));
    lowY = std::min(lowY, Along(y, p));
  }
  order.assign(points.size(), points.size());
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto place = [](double from, double at,
                          const std::pair<int, double> &steps) {
      return steps.first > 1 ? static_cast<std::size_t>(
                                   std::lround((at - from) / steps.second))
                             : std::size_t{0};
    };
    const std::size_t slot = place(lowX, Along(x, points[i]), *alongX) +
                             static_cast<std::size_t>(alongX->first) *
                                 place(lowY, Along(y, points[i]), *alongY);
    if (slot >= points.size() || order[slot] != points.size()) {
      return std::nullopt;
    }
    order[slot] = i;
  }
  Repeat out;
  out.kind = Repeat::Kind::Grid;
  out.countX = alongX->first;
  out.countY = alongY->first;
  out.stepX = alongX->second;
  out.stepY = alongY->second;
  out.alongX = x;
  out.alongY = y;
  return out;
}

/// The move that brings the original to the copy with this number.
gp_Trsf MoveOf(const Repeat &repeat, std::size_t number) {
  gp_Trsf move;
  switch (repeat.kind) {
  case Repeat::Kind::Circle:
    move.SetRotation(repeat.axis, 2.0 * std::numbers::pi *
                                      static_cast<double>(number) /
                                      repeat.countX);
    break;
  case Repeat::Kind::Grid: {
    const auto wide = static_cast<std::size_t>(repeat.countX);
    move.SetTranslation(
        gp_Vec(repeat.alongX) *
            (repeat.stepX * static_cast<double>(number % wide)) +
        gp_Vec(repeat.alongY) *
            (repeat.stepY * static_cast<double>(number / wide)));
    break;
  }
  case Repeat::Kind::Mirror:
    move.SetMirror(gp_Ax2(repeat.axis.Location(), repeat.axis.Direction()));
    break;
  }
  return move;
}

/// Whether the moved face covers the other one, going by corners and area.
bool Covers(const TopoDS_Shape &face, const gp_Trsf &move,
            const TopoDS_Shape &other, double reach) {
  const ShapeMap from = SubShapes(face, TopAbs_VERTEX),
                 to = SubShapes(other, TopAbs_VERTEX);
  if (from.Extent() != to.Extent() ||
      SubShapes(face, TopAbs_EDGE).Extent() !=
          SubShapes(other, TopAbs_EDGE).Extent()) {
    return false;
  }
  if (SubShapes(face, TopAbs_EDGE).Extent() == 1) {
    return true; // A circle, whose only corner can be anywhere on it
  }
  for (int i = 1; i <= from.Extent(); ++i) {
    const gp_Pnt at =
        BRep_Tool::Pnt(TopoDS::Vertex(from.FindKey(i))).Transformed(move);
    bool isThere = false;
    for (int k = 1; k <= to.Extent() && !isThere; ++k) {
      isThere =
          at.Distance(BRep_Tool::Pnt(TopoDS::Vertex(to.FindKey(k)))) < reach;
    }
    if (!isThere) {
      return false;
    }
  }
  return true;
}

template <typename Item>
void Sort(std::vector<Item> &items, const std::vector<std::size_t> &order) {
  std::vector<Item> sorted;
  for (const auto i : order) {
    sorted.push_back(items[i]);
  }
  items = std::move(sorted);
}

/// Four places in a square are a circle as well as a grid. Something round in
/// the middle decides.
std::vector<Repeat::Kind>
WaysToTry(const std::vector<gp_Pnt> &points, const gp_Dir &normal, double reach,
          const std::function<bool(const gp_Ax1 &)> &isAxis) {
  std::vector<std::size_t> order;
  const auto circle = AsCircle(points, normal, reach, order);
  return circle && isAxis(circle->axis)
             ? std::vector{Repeat::Kind::Circle, Repeat::Kind::Grid}
             : std::vector{Repeat::Kind::Grid, Repeat::Kind::Circle};
}

} // namespace

std::vector<Step> JoinEqual(const std::vector<Step> &steps, double slack) {
  std::vector<Step> out;
  for (const auto &step : steps) {
    if (!out.empty()) {
      Step &last = out.back();
      auto *prism = std::get_if<PrismStep>(&last.what);
      const auto *other = std::get_if<PrismStep>(&step.what);
      auto *hole = std::get_if<HoleStep>(&last.what);
      const auto *next = std::get_if<HoleStep>(&step.what);
      bool isJoined = false;
      if (prism != nullptr && other != nullptr &&
          AreEqual(*prism, *other, slack)) {
        prism->profile = MakeGroup({prism->profile, other->profile});
        isJoined = true;
      } else if (hole != nullptr && next != nullptr &&
                 AreEqual(*hole, *next, slack)) {
        hole->places.insert(hole->places.end(), next->places.begin(),
                            next->places.end());
        isJoined = true;
      }
      if (isJoined) {
        last.volume = step.volume;
        last.result = step.result;
        continue;
      }
    }
    out.push_back(step);
  }
  return out;
}

std::optional<Repeat>
RepeatOfFaces(std::vector<TopoDS_Shape> &faces, const gp_Dir &normal,
              double slack, const std::function<bool(const gp_Ax1 &)> &isAxis) {
  if (faces.size() < 2) {
    return std::nullopt;
  }
  const double reach = kSame + 2.0 * slack;
  std::vector<gp_Pnt> centers;
  double length = 0.0;
  for (const auto &face : faces) {
    centers.push_back(CenterOf(face));
    const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
      GProp_GProps props;
      BRepGProp::LinearProperties(edges.FindKey(i), props);
      length = std::max(length, props.Mass() * edges.Extent());
    }
    if (std::abs(AreaOf(face) - AreaOf(faces.front())) > reach * length) {
      return std::nullopt;
    }
  }
  const auto fits = [&](const Repeat &repeat,
                        const std::vector<std::size_t> &order) {
    for (std::size_t i = 1; i < order.size(); ++i) {
      if (!Covers(faces[order.front()], MoveOf(repeat, i), faces[order[i]],
                  3.0 * reach)) {
        return false;
      }
    }
    return true;
  };
  std::vector<std::size_t> order{0, 1};
  if (faces.size() == 2) {
    const gp_Vec between(centers[0], centers[1]);
    if (between.Magnitude() < 10.0 * reach) {
      return std::nullopt;
    }
    Repeat mirror;
    mirror.kind = Repeat::Kind::Mirror;
    mirror.countX = 2;
    mirror.axis = gp_Ax1(gp_Pnt((centers[0].XYZ() + centers[1].XYZ()) * 0.5),
                         gp_Dir(between));
    for (const gp_Dir &main :
         {gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)}) {
      // The centers of measured shapes are off by a little.
      if (main.XYZ().Crossed(mirror.axis.Direction().XYZ()).Modulus() *
              between.Magnitude() <
          2.0 * reach) {
        mirror.axis.SetDirection(main);
        if (fits(mirror, order)) {
          return mirror;
        }
      }
    }
    return std::nullopt;
  }
  for (const auto way : WaysToTry(centers, normal, reach, isAxis)) {
    const auto repeat = way == Repeat::Kind::Circle
                            ? AsCircle(centers, normal, reach, order)
                            : AsGrid(centers, normal, reach, order);
    if (repeat && fits(*repeat, order)) {
      Sort(faces, order);
      return repeat;
    }
  }
  return std::nullopt;
}

std::optional<Repeat>
RepeatOfPoints(std::vector<gp_Pnt> &points, const gp_Dir &normal, double slack,
               const std::function<bool(const gp_Ax1 &)> &isAxis) {
  if (points.size() < 3) {
    return std::nullopt;
  }
  const double reach = kSame + 2.0 * slack;
  std::vector<std::size_t> order;
  for (const auto way : WaysToTry(points, normal, reach, isAxis)) {
    const auto repeat = way == Repeat::Kind::Circle
                            ? AsCircle(points, normal, reach, order)
                            : AsGrid(points, normal, reach, order);
    if (repeat) {
      Sort(points, order);
      return repeat;
    }
  }
  return std::nullopt;
}

} // namespace spark3d::recognition
