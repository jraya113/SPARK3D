#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <locale>
#include <numbers>
#include <sstream>
#include <system_error>

namespace spark3d::sheetmetal {

namespace {

constexpr double kSmallest = 1.0e-3; // Straight pieces shorter than this do not count, in mm
constexpr double kHemAngleDeg = 180.0;

constexpr double Radians(double degrees) noexcept {
    return degrees * std::numbers::pi / 180.0;
}

std::string TooShort(double lengthMm, double neededMm) {
    std::ostringstream text;
    text << "A length of " << lengthMm << " mm is too short for this bend, which needs more than " << neededMm
         << " mm";
    return text.str();
}

void WritePoint(std::ostream& out, int code, const kernel::Vec2& p) {
    out << code << '\n' << p.u << '\n' << code + 10 << '\n' << p.v << '\n' << code + 20 << "\n0.0\n";
}

void WriteCurve(std::ostream& out, const char* layer, const kernel::ProfileCurve& curve) {
    const auto angle = [&](const kernel::Vec2& p) {
        const double a = std::atan2(p.v - curve.points[0].v, p.u - curve.points[0].u) * 180.0 / std::numbers::pi;
        return a < 0.0 ? a + 360.0 : a;
    };
    switch (curve.kind) {
    case kernel::SketchCurveKind::Line:
        out << "0\nLINE\n8\n" << layer << '\n';
        WritePoint(out, 10, curve.points[0]);
        WritePoint(out, 11, curve.points[1]);
        break;
    case kernel::SketchCurveKind::Circle:
        out << "0\nCIRCLE\n8\n" << layer << '\n';
        WritePoint(out, 10, curve.points[0]);
        out << "40\n" << curve.radius << '\n';
        break;
    case kernel::SketchCurveKind::Arc:
        out << "0\nARC\n8\n" << layer << '\n';
        WritePoint(out, 10, curve.points[0]);
        out << "40\n" << std::hypot(curve.points[1].u - curve.points[0].u, curve.points[1].v - curve.points[0].v)
            << "\n50\n" << angle(curve.points[1]) << "\n51\n" << angle(curve.points[2]) << '\n';
        break;
    default:
        out << "0\nPOLYLINE\n8\n" << layer << "\n66\n1\n70\n0\n";
        for (const auto& p : kernel::SampleCurve(curve)) {
            out << "0\nVERTEX\n8\n" << layer << '\n';
            WritePoint(out, 10, p);
        }
        out << "0\nSEQEND\n8\n" << layer << '\n';
        break;
    }
}

} // namespace

double SheetMetalEngine::ComputeBendAllowance(
    double bendRadiusMm, double thicknessMm, double bendAngleDeg, double kFactor) noexcept {
    return Radians(std::abs(bendAngleDeg)) * (bendRadiusMm + kFactor * thicknessMm);
}

double SheetMetalEngine::ComputeOutsideSetback(
    double bendRadiusMm, double thicknessMm, double bendAngleDeg) noexcept {
    if (std::abs(bendAngleDeg) >= kHemAngleDeg - 1.0e-6) {
        // The outer faces of a hem never meet in front of it.
        return bendRadiusMm + thicknessMm;
    }
    return std::tan(0.5 * Radians(std::abs(bendAngleDeg))) * (bendRadiusMm + thicknessMm);
}

double SheetMetalEngine::ComputeBendDeduction(
    double bendRadiusMm, double thicknessMm, double bendAngleDeg, double kFactor) noexcept {
    return 2.0 * ComputeOutsideSetback(bendRadiusMm, thicknessMm, bendAngleDeg) -
           ComputeBendAllowance(bendRadiusMm, thicknessMm, bendAngleDeg, kFactor);
}

kernel::Result<FoldStep> SheetMetalEngine::FlangeStep(
    double lengthMm, double angleDeg, double bendRadiusMm, double thicknessMm, HeightFrom from) {
    using Out = kernel::Result<FoldStep>;
    if (lengthMm <= 0.0 || angleDeg <= 0.0 || angleDeg > kHemAngleDeg || bendRadiusMm < 0.0) {
        return Out::Failure("The length must be positive, the angle from 0 to 180 degrees and the bend radius "
                            "not negative");
    }
    const double setback = from == HeightFrom::BendEnd
                               ? 0.0
                               : ComputeOutsideSetback(bendRadiusMm, from == HeightFrom::InnerFaces ? 0.0 : thicknessMm, angleDeg);
    if (lengthMm - setback <= kSmallest) {
        return Out::Failure(TooShort(lengthMm, setback));
    }
    return Out::Success({angleDeg, bendRadiusMm, lengthMm - setback});
}

kernel::Result<std::vector<FoldStep>> SheetMetalEngine::HemSteps(
    HemKind kind, double lengthMm, double gapMm, double radiusMm, double angleDeg, double thicknessMm) {
    using Out = kernel::Result<std::vector<FoldStep>>;
    const double t = thicknessMm;
    if (gapMm < 0.0 || radiusMm < 0.0) {
        return Out::Failure("The gap and the radius cannot be negative");
    }
    switch (kind) {
    case HemKind::Single: {
        const auto step = FlangeStep(lengthMm, kHemAngleDeg, 0.5 * gapMm, t);
        return step ? Out::Success({step.value}) : Out::Failure(step.error);
    }
    case HemKind::Double: {
        // The second fold lies inside the first one, with the gap on both sides of it.
        const double outer = 0.5 * (t + 2.0 * gapMm);
        const double inner = 0.5 * gapMm;
        const double leg = lengthMm - (outer + t) - (inner + t);
        if (leg <= kSmallest) {
            return Out::Failure(TooShort(lengthMm, lengthMm - leg));
        }
        return Out::Success({{kHemAngleDeg, outer, leg}, {kHemAngleDeg, inner, leg}});
    }
    case HemKind::Rolled: {
        if (radiusMm <= 0.0) {
            return Out::Failure("The radius must be positive");
        }
        const double most = 360.0 - std::acos(radiusMm / (radiusMm + t)) * 180.0 / std::numbers::pi;
        if (angleDeg <= 0.0 || angleDeg >= most) {
            std::ostringstream text;
            text << "The angle must be less than " << std::floor(most)
                 << " degrees, or the roll runs into the sheet";
            return Out::Failure(text.str());
        }
        return Out::Success({{angleDeg, radiusMm, 0.0}});
    }
    case HemKind::Teardrop: {
        if (radiusMm <= 0.0) {
            return Out::Failure("The radius must be positive");
        }
        // How far past 180 degrees the bend goes until the end of the hem is `gapMm` above the sheet
        const auto legAt = [&](double past) {
            return (lengthMm - radiusMm - t - radiusMm * std::sin(past)) / std::cos(past);
        };
        const auto heightAt = [&](double past) {
            return radiusMm * (1.0 + std::cos(past)) - legAt(past) * std::sin(past) - std::max(gapMm, 0.02);
        };
        double low = 0.0;
        double high = 0.4 * std::numbers::pi;
        if (heightAt(low) <= 0.0) {
            return Out::Failure("The gap must be smaller than twice the radius");
        }
        if (legAt(high) <= kSmallest || heightAt(high) > 0.0) {
            return Out::Failure(TooShort(lengthMm, 2.0 * radiusMm + t));
        }
        for (int i = 0; i < 60; ++i) {
            const double middle = 0.5 * (low + high);
            (heightAt(middle) > 0.0 ? low : high) = middle;
        }
        return Out::Success({{kHemAngleDeg + low * 180.0 / std::numbers::pi, radiusMm, legAt(low)}});
    }
    case HemKind::Rope: {
        if (radiusMm <= 0.0) {
            return Out::Failure("The radius must be positive");
        }
        if (gapMm >= 2.0 * radiusMm) {
            return Out::Failure("The gap must be smaller than twice the radius");
        }
        // The roll goes on until a bend back, of the same radius, ends level with the sheet.
        const double past = std::acos((gapMm + t) / (2.0 * radiusMm + t));
        const double used = radiusMm + t + (2.0 * radiusMm + t) * std::sin(past);
        if (lengthMm - used <= kSmallest) {
            return Out::Failure(TooShort(lengthMm, used));
        }
        const double pastDeg = past * 180.0 / std::numbers::pi;
        return Out::Success({{kHemAngleDeg + pastDeg, radiusMm, 0.0}, {-pastDeg, radiusMm, lengthMm - used}});
    }
    }
    return Out::Failure("Unknown kind of hem");
}

kernel::Result<bool> SheetMetalEngine::ExportFlatPatternDxf(
    const FlatPattern& pattern, const std::filesystem::path& outputPath) {
    std::error_code ignored; // Opening the file reports what went wrong
    if (!outputPath.parent_path().empty()) {
        std::filesystem::create_directories(outputPath.parent_path(), ignored);
    }
    std::ofstream out(outputPath);
    if (!out) {
        return kernel::Result<bool>::Failure("The file could not be written");
    }
    out.imbue(std::locale::classic());
    out.precision(10);

    // $INSUNITS = 4 states that one drawing unit is one millimetre.
    out << "0\nSECTION\n2\nHEADER\n9\n$INSUNITS\n70\n4\n0\nENDSEC\n"
        << "0\nSECTION\n2\nTABLES\n0\nTABLE\n2\nLAYER\n"
        << "0\nLAYER\n2\nOUTLINE\n70\n0\n62\n7\n6\nCONTINUOUS\n"
        << "0\nLAYER\n2\nBEND_UP\n70\n0\n62\n1\n6\nDASHED\n"
        << "0\nLAYER\n2\nBEND_DOWN\n70\n0\n62\n5\n6\nDASHED\n"
        << "0\nLAYER\n2\nFORM\n70\n0\n62\n3\n6\nCONTINUOUS\n"
        << "0\nENDTAB\n0\nENDSEC\n"
        << "0\nSECTION\n2\nENTITIES\n";
    for (const auto& curve : pattern.outline) {
        WriteCurve(out, "OUTLINE", curve);
    }
    for (const auto& curve : pattern.forms) {
        WriteCurve(out, "FORM", curve);
    }
    for (const auto& bend : pattern.bends) {
        for (const auto& [a, b] : bend.lines) {
            WriteCurve(out, bend.up ? "BEND_UP" : "BEND_DOWN", {kernel::SketchCurveKind::Line, {a, b}, 0.0});
        }
    }
    out << "0\nENDSEC\n0\nEOF\n";
    out.flush();
    return out ? kernel::Result<bool>::Success(true)
               : kernel::Result<bool>::Failure("The file could not be written");
}

} // namespace spark3d::sheetmetal
