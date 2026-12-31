#include "part_shape.hpp"
#include "special_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kShortest = 0.25; // Meters. What is shorter between two corners belongs to the landing.

/// A straight piece of the line between the landings at its corners
struct Piece {
    PlanLine line;
    double from = 0.0;
    double to = 0.0;
    [[nodiscard]] double Length() const { return to - from; }
};

std::vector<PlanLine> LinesOf(const PartForm& form) {
    std::vector<PlanLine> out;
    for (std::size_t i = 0; i + 1 < form.line.size(); ++i) {
        PartForm part;
        part.line = {form.line[i], form.line[i + 1]};
        if (const auto line = PlanLineOf(part)) {
            out.push_back(*line);
        }
    }
    return out;
}

/// The angle between two lines, positive to the left
double TurnOf(const PlanLine& a, const PlanLine& b) {
    return std::atan2(a.way.x * b.way.y - a.way.y * b.way.x, a.way.x * b.way.x + a.way.y * b.way.y);
}

/// Counterclockwise and without points that are twice there
std::vector<std::array<double, 2>> Tidy(const Loop& loop) {
    std::vector<std::array<double, 2>> out;
    for (const auto& p : loop) {
        if (out.empty() || std::hypot(p.x - out.back()[0], p.y - out.back()[1]) > 1e-6) {
            out.push_back({p.x, p.y});
        }
    }
    if (out.size() > 1 && std::hypot(out.front()[0] - out.back()[0], out.front()[1] - out.back()[1]) < 1e-6) {
        out.pop_back();
    }
    if (AreaOf(loop) < 0.0) {
        std::reverse(out.begin(), out.end());
    }
    return out;
}

/// The area around the corner between two pieces
Loop CornerOf(const Piece& before, const Piece& after, double half) {
    const double side = TurnOf(before.line, after.line) >= 0.0 ? -half : half; // The outer one
    const Point2 a = before.line.At(before.to, side);
    const Point2 b = after.line.At(after.from, side);
    const double back = before.line.length - before.to;
    const Point2 tip = before.line.At(before.line.length + back, side);
    return {before.line.At(before.to, -side), a, tip, b, after.line.At(after.from, -side)};
}

/// Gives each flight its share of `count` by its length, and at least one
std::vector<int> Shared(const std::vector<double>& lengths, int count) {
    const double whole = std::accumulate(lengths.begin(), lengths.end(), 0.0);
    std::vector<int> out;
    int given = 0;
    for (const double length : lengths) {
        out.push_back(std::max(1, static_cast<int>(length / whole * count)));
        given += out.back();
    }
    while (given != count) {
        // The flight whose steps are the deepest gets one more, or the one with the narrowest gives one back.
        std::size_t best = 0;
        for (std::size_t i = 1; i < out.size(); ++i) {
            const bool isBetter = given < count ? lengths[i] / out[i] > lengths[best] / out[best] : lengths[i] / out[i] < lengths[best] / out[best];
            best = isBetter && (given < count || out[i] > 1) ? i : best;
        }
        out[best] += given < count ? 1 : -1;
        given += given < count ? 1 : -1;
    }
    return out;
}

/// The side of a flight: how far along it, and how high above where it starts
Loop SideOf(double length, double rise, int treads, double riser, double frame, double low) {
    const double slope = treads > 0 ? riser * treads / length : rise / length;
    const double under = frame * std::hypot(1.0, slope);
    Loop side;
    const double turn = (low + under) / slope; // Where the lower side leaves the floor
    if (turn <= 0.0) {
        side = {{0.0, -under}, {length, slope * length - under}};
    } else if (turn >= length) {
        side = {{0.0, low}, {length, low}};
    } else {
        side = {{0.0, low}, {turn, low}, {length, slope * length - under}};
    }
    if (treads == 0) {
        side.push_back({length, rise});
        if (low < 0.0 || turn <= 0.0) {
            side.push_back({0.0, 0.0});
        }
        return side;
    }
    for (int i = treads; i > 0; --i) {
        side.push_back({length * i / treads, riser * i});
        side.push_back({length * (i - 1) / treads, riser * i});
    }
    return side;
}

void AddFlight(ElementMesh& mesh, const Climb::Flight& flight, double width, double frame, bool isFirst, bool hasSteps) {
    const double length = std::hypot(flight.end.x - flight.start.x, flight.end.y - flight.start.y);
    const Vec3 way{(flight.end.x - flight.start.x) / length, (flight.end.y - flight.start.y) / length, 0.0};
    const double rise = flight.end.z - flight.start.z;
    const int treads = !hasSteps ? 0 : flight.isLast ? flight.steps : flight.steps - 1;
    const Loop side = SideOf(length, rise, treads, hasSteps ? rise / flight.steps : 0.0, frame, isFirst ? 0.0 : -frame);
    std::vector<std::array<double, 2>> outline;
    for (const auto& p : side) {
        outline.push_back({p.x, p.y});
    }
    const double half = width * 0.5;
    AddPushed(mesh, outline, TrianglesOf({side}), {way.y * width, -way.x * width, 0.0}, [&](double along, double up) {
        return Vec3{flight.start.x + way.x * along - way.y * half, flight.start.y + way.y * along + way.x * half, flight.start.z + up};
    });
}

ElementMesh ClimbShape(const PartForm& form, bool hasSteps) {
    const Climb climb = ClimbOf(form, hasSteps);
    ElementMesh mesh;
    for (std::size_t i = 0; i < climb.flights.size(); ++i) {
        AddFlight(mesh, climb.flights[i], form.width, form.frame, i == 0, hasSteps);
    }
    for (const auto& landing : climb.landings) {
        Loop loop;
        for (const auto& p : landing.outline) {
            loop.push_back({p[0], p[1]});
        }
        AddPushed(mesh, landing.outline, TrianglesOf({loop}), {0.0, 0.0, form.frame}, [&](double x, double y) { return Vec3{x, y, landing.top - form.frame}; });
    }
    return mesh;
}

} // namespace

Climb ClimbOf(const PartForm& form, bool hasSteps) {
    const auto lines = LinesOf(form);
    const double half = form.width * 0.5;
    std::vector<Piece> pieces;
    for (const auto& line : lines) {
        pieces.push_back({line, 0.0, line.length});
    }
    for (std::size_t i = 0; i + 1 < pieces.size(); ++i) {
        const double back = half * std::tan(std::abs(TurnOf(lines[i], lines[i + 1])) * 0.5);
        pieces[i].to -= back;
        pieces[i + 1].from += back;
    }
    std::vector<double> lengths;
    for (const auto& piece : pieces) {
        if (piece.Length() < -1e-6) {
            return {};
        }
        if (piece.Length() >= kShortest) {
            lengths.push_back(piece.Length());
        }
    }
    const int flights = static_cast<int>(lengths.size());
    const int treads = form.steps - (flights - 1);
    if (flights == 0 || (hasSteps && treads < flights)) {
        return {};
    }
    const auto shared = hasSteps ? Shared(lengths, treads) : std::vector<int>(lengths.size(), 0);
    const double whole = std::accumulate(lengths.begin(), lengths.end(), 0.0);
    Climb climb;
    double z = form.line.front().z;
    const auto addLanding = [&](const Loop& loop) {
        if (!climb.flights.empty() && std::abs(AreaOf(loop)) > 1e-6) {
            climb.landings.push_back({Tidy(loop), z, climb.flights.size()});
        }
    };
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const Piece& piece = pieces[i];
        if (piece.Length() >= kShortest) {
            const std::size_t number = climb.flights.size();
            const bool isLast = number + 1 == lengths.size();
            const int steps = shared[number] + (isLast || !hasSteps ? 0 : 1);
            const double rise = hasSteps ? form.height * steps / form.steps : form.height * lengths[number] / whole;
            const Point2 a = piece.line.At(piece.from, 0.0);
            const Point2 b = piece.line.At(piece.to, 0.0);
            climb.flights.push_back({{a.x, a.y, z}, {b.x, b.y, z + rise}, steps, isLast});
            z += rise;
        } else {
            addLanding({piece.line.At(piece.from, -half), piece.line.At(piece.to, -half), piece.line.At(piece.to, half), piece.line.At(piece.from, half)});
        }
        if (i + 1 < pieces.size()) {
            addLanding(CornerOf(piece, pieces[i + 1], half));
        }
    }
    return climb;
}

ElementMesh StairShape(const PartForm& form) {
    return ClimbShape(form, true);
}

ElementMesh RampShape(const PartForm& form) {
    return ClimbShape(form, false);
}

} // namespace spark3d::bim
