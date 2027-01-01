#pragma once

#include "solid_helpers.hpp"
#include "spark3d/kernel/solid_options.hpp"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// Private to core/kernel: a solid through several outlines.
namespace spark3d::kernel::lofting {

using Out = Result<Shape>;

inline constexpr int kAcross = 24; // Pieces of one side of the outline

/// A curve through values at growing places, without a bend at its two ends.
template <typename Value>
class Smooth {
public:
    Smooth(std::vector<double> at, std::vector<Value> values) : at_(std::move(at)), values_(std::move(values)) {
        const std::size_t n = at_.size();
        bend_.assign(n, values_.front() * 0.0);
        if (n < 3) {
            return;
        }
        // The usual three-term system for the second derivatives
        std::vector<double> upper(n, 0.0);
        for (std::size_t i = 1; i + 1 < n; ++i) {
            const double before = at_[i] - at_[i - 1];
            const double after = at_[i + 1] - at_[i];
            const double pivot = 2.0 * (before + after) - before * upper[i - 1];
            upper[i] = after / pivot;
            const Value slope = (values_[i + 1] - values_[i]) * (1.0 / after) - (values_[i] - values_[i - 1]) * (1.0 / before);
            bend_[i] = (slope * 6.0 - bend_[i - 1] * before) * (1.0 / pivot);
        }
        for (std::size_t i = n - 1; i-- > 1;) {
            bend_[i] = bend_[i] - bend_[i + 1] * upper[i];
        }
    }
    [[nodiscard]] Value At(double t) const {
        const auto [i, h] = Piece(t);
        const double a = (at_[i + 1] - t) / h;
        const double b = (t - at_[i]) / h;
        return values_[i] * a + values_[i + 1] * b + bend_[i] * ((a * a * a - a) * h * h / 6.0) +
               bend_[i + 1] * ((b * b * b - b) * h * h / 6.0);
    }
    [[nodiscard]] Value Slope(double t) const {
        const auto [i, h] = Piece(t);
        const double a = (at_[i + 1] - t) / h;
        const double b = (t - at_[i]) / h;
        return (values_[i + 1] - values_[i]) * (1.0 / h) - bend_[i] * ((3.0 * a * a - 1.0) * h / 6.0) +
               bend_[i + 1] * ((3.0 * b * b - 1.0) * h / 6.0);
    }

private:
    [[nodiscard]] std::pair<std::size_t, double> Piece(double t) const {
        std::size_t i = 0;
        while (i + 2 < at_.size() && t > at_[i + 1]) {
            ++i;
        }
        return {i, at_[i + 1] - at_[i]};
    }
    std::vector<double> at_;
    std::vector<Value> values_;
    std::vector<Value> bend_;
};

struct Section {
    TopoDS_Shape shape; // A wire or a vertex
    bool isPoint = false;
    std::vector<gp_XYZ> points; // kAcross + 1 for each side. Neighbors repeat their common corner
    gp_XYZ middle;
    gp_Dir normal; // Towards the next section
    std::vector<gp_XYZ> leave; // For each point, the way that goes on from the faces around it
};

/// A line that the sides follow: at the station `t`, the outline at `place` must lie on `at`.
struct Rail {
    Smooth<double> place; // In sides of the outline
    std::function<gp_XYZ(double)> at;
};

class Loft {
public:
    Loft(const std::vector<Shape>& sections, const LoftSpec& spec);

    Out Build();

private:
    std::string FindSections();

    std::string FindNeighbors();

    /// How the faces around `end` go on at each point of the section. `arrives` turns it along the loft.
    std::string Leave(Section& section, const LoftEnd& end, bool arrives) const;

    /// Where on the outline of a section the point lies, in sides.
    [[nodiscard]] double PlaceOf(const Section& section, const gp_Pnt& at) const;

    std::string FindRails();

    static double ParameterAt(const BRepAdaptor_CompCurve& curve, const gp_Pnt& at);

    /// Where the rail passes the level of the station `t`.
    [[nodiscard]] gp_XYZ OnRail(const BRepAdaptor_CompCurve& curve, const std::vector<double>& parameters, double t) const;
    [[nodiscard]] Smooth<gp_XYZ> Middles() const;
    [[nodiscard]] Smooth<gp_XYZ> Normals() const;

    [[nodiscard]] Smooth<gp_XYZ> LineThrough(std::size_t column) const;

    /// The way that the sides must take at an end. `line` starts or ends there with `slope`.
    static gp_XYZ WantedSlope(const Section& end, const gp_XYZ& slope, double weight, std::size_t column);

    [[nodiscard]] gp_XYZ SlopeAtEnd(const Smooth<gp_XYZ>& line, std::size_t column, bool atStart) const;

    [[nodiscard]] gp_XYZ Bent(const Smooth<gp_XYZ>& line, std::size_t column, double t) const;

    [[nodiscard]] double Around(double a, double b) const {
        return std::abs(std::remainder(a - b, static_cast<double>(sides_)));
    }

    /// Moves the points of one row so that it touches every rail.
    void FollowRails(std::vector<gp_XYZ>& row, double t) const;

    [[nodiscard]] Out Close(const std::vector<std::vector<gp_XYZ>>& rows, const std::vector<double>& along,
                            const std::vector<gp_XYZ>& starts, const std::vector<gp_XYZ>& ends) const;

    LoftSpec spec_;
    std::vector<Section> sections_;
    std::vector<double> stations_; // One for each section
    std::vector<Rail> rails_;
    int sides_ = 0;
};

} // namespace spark3d::kernel::lofting
