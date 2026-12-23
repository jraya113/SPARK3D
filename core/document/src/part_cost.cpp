#include "spark3d/document/part_cost.hpp"

#include "feature_support.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <tuple>

namespace spark3d::document {

using namespace support;

namespace {

/// Holes count once, also when their wall is in several pieces, and what they add to the surface is drilled.
struct Holes {
    int count = 0;
    double area = 0.0;   // mm2
    double volume = 0.0; // mm3
};

Holes HolesOf(const Shape& shape) {
    Holes out;
    std::set<std::array<long long, 5>> seen;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        if (face.surfaceType != kernel::FaceSurfaceType::Cylinder || !kernel::IsHoleWall(shape, face.index)) {
            continue;
        }
        const auto round = kernel::DescribeCylinderFace(shape, face.index);
        if (!round || round.value.radius > 25.0) {
            continue; // Milled, not drilled
        }
        const Vec3 way = round.value.axis.direction;
        const Vec3 at = round.value.axis.origin - way * Dot(round.value.axis.origin, way);
        const auto key = [](double value) { return std::llround(value * 100.0); };
        const double sweep = face.area / (round.value.radius * round.value.length);
        if (sweep < 0.9 * std::numbers::pi) {
            continue; // A rounded corner
        }
        out.area += face.area;
        out.volume += 0.5 * face.area * round.value.radius;
        out.count += seen.insert({key(at.x), key(at.y), key(at.z), key(std::abs(way.x) + 2.0 * std::abs(way.y)), key(round.value.radius)}).second ? 1 : 0;
    }
    return out;
}

/// The sides that a mill has to come from: directions in which flat faces look, at most six.
int SidesOf(const Shape& shape) {
    std::set<std::tuple<int, int, int>> sides;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        if (face.surfaceType == kernel::FaceSurfaceType::Plane) {
            sides.insert({static_cast<int>(std::lround(face.normal.x)), static_cast<int>(std::lround(face.normal.y)), static_cast<int>(std::lround(face.normal.z))});
        }
    }
    return std::clamp(static_cast<int>(sides.size()) / 3, 1, 3);
}

} // namespace

MakingWay LikelyWay(const ICommandSession& session, const std::string& bodyId) {
    const auto features = session.ListFeatures();
    if (FindSheetMetalRule(features, bodyId) && FlatPatternOf(session, bodyId)) {
        return MakingWay::Sheet;
    }
    const auto shape = session.GetBodyShape(bodyId);
    if (!shape) {
        return MakingWay::Milling;
    }
    // Mostly round about one axis
    std::map<std::array<long long, 6>, double> round;
    double all = 0.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape.value)) {
        all += face.area;
        if (face.surfaceType != kernel::FaceSurfaceType::Cylinder || kernel::IsHoleWall(shape.value, face.index)) {
            continue;
        }
        if (const auto wall = kernel::DescribeCylinderFace(shape.value, face.index)) {
            const Vec3 way = wall.value.axis.direction;
            const Vec3 at = wall.value.axis.origin - way * Dot(wall.value.axis.origin, way);
            const auto key = [](double value) { return std::llround(value * 100.0); };
            round[{key(at.x), key(at.y), key(at.z), key(std::abs(way.x)), key(std::abs(way.y)), key(std::abs(way.z))}] += face.area;
        }
    }
    for (const auto& [axis, area] : round) {
        if (area > 0.4 * all) {
            return MakingWay::Turning;
        }
    }
    return MakingWay::Milling;
}

ShopRates UsualRates(MakingWay way) {
    ShopRates rates;
    switch (way) {
    case MakingWay::Milling:
        break;
    case MakingWay::Turning:
        rates.hour = 60.0;
        rates.setupMinutes = 20.0;
        break;
    case MakingWay::Printing: // It runs alone, and filament costs more than bar.
        rates.materialPerKg = 25.0;
        rates.hour = 5.0;
        rates.setupMinutes = 10.0;
        break;
    case MakingWay::Sheet:
        rates.hour = 80.0;
        rates.setupMinutes = 15.0;
        break;
    }
    return rates;
}

kernel::Result<CostEstimate> EstimateCost(const ICommandSession& session, const std::string& bodyId, MakingWay way, const ShopRates& rates,
                                          double density, int count) {
    using Out = kernel::Result<CostEstimate>;
    using Kind = CostLine::Kind;
    const auto shape = session.GetBodyShape(bodyId);
    if (!shape) {
        return Out::Failure(shape.error);
    }
    const auto mass = MassOf(session, {bodyId}, [density](const std::string&) { return density; });
    if (!mass) {
        return Out::Failure(mass.error);
    }
    const auto box = session.GetBodyBoundingBox(bodyId);
    if (!mass.value.withoutMass.empty() || !box) {
        return Out::Failure("The body is not closed, so its weight is unknown");
    }
    if (count < 1 || rates.hour < 0.0 || rates.removal <= 0.0 || rates.finishing <= 0.0 || rates.printing <= 0.0 || rates.cutting <= 0.0) {
        return Out::Failure("The number of parts and the speeds must be larger than 0");
    }
    const double kgPerMm3 = density * 1.0e-9;
    CostEstimate out;
    out.partKg = mass.value.kg;
    const auto add = [&](Kind kind, double amount, double minutes, double cost) {
        if (minutes > 0.0 || cost > 0.0) {
            out.lines.push_back({kind, amount, minutes, cost});
        }
    };
    const auto work = [&](Kind kind, double amount, double minutes) { add(kind, amount, minutes, minutes / 60.0 * rates.hour); };
    const auto buy = [&](double kg) {
        out.stockKg = kg;
        add(Kind::Material, kg, 0.0, kg * rates.materialPerKg);
    };
    const auto setup = [&](int times) { work(Kind::Setup, times, times * rates.setupMinutes / count); };

    if (way == MakingWay::Milling || way == MakingWay::Turning) {
        constexpr double kAllowance = 2.0; // mm on each side
        std::array size{box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()};
        std::sort(size.begin(), size.end());
        double stock = (size[0] + 2.0 * kAllowance) * (size[1] + 2.0 * kAllowance) * (size[2] + 2.0 * kAllowance);
        if (way == MakingWay::Turning) {
            // The two sides that are most alike lie across the bar.
            const bool isDisk = size[2] - size[1] < size[1] - size[0];
            const double across = isDisk ? size[2] : size[1];
            const double along = isDisk ? size[0] : size[2];
            stock = 0.25 * std::numbers::pi * std::pow(across + 2.0 * kAllowance, 2) * (along + 2.0 * kAllowance);
        }
        const auto holes = HolesOf(shape.value);
        buy(stock * kgPerMm3);
        setup(way == MakingWay::Turning ? 2 : SidesOf(shape.value));
        const double chips = std::max(0.0, stock - mass.value.volume - holes.volume) / 1000.0;
        work(Kind::Removal, chips, chips / rates.removal);
        const double surface = std::max(0.0, mass.value.area - holes.area) / 100.0;
        work(Kind::Finishing, surface, surface / rates.finishing);
        work(Kind::Holes, holes.count, holes.count * rates.holeSeconds / 60.0);
    } else if (way == MakingWay::Printing) {
        constexpr double kShell = 1.0; // mm of solid wall
        const double shell = std::min(mass.value.volume, mass.value.area * kShell);
        const double filled = shell + std::clamp(rates.infill, 0.0, 1.0) * (mass.value.volume - shell);
        buy(filled * kgPerMm3);
        out.partKg = out.stockKg;
        setup(1);
        work(Kind::Printing, filled / 1000.0, filled / 1000.0 / rates.printing * 60.0);
    } else {
        const auto flat = FlatPatternOf(session, bodyId);
        if (!flat) {
            return Out::Failure("This body can't be unfolded: " + flat.error);
        }
        if (flat.value.thicknessMm > 0.5 * std::min(flat.value.lengthMm, flat.value.widthMm)) {
            return Out::Failure("This body is a block and not a sheet");
        }
        constexpr double kWaste = 5.0; // mm around the blank
        buy((flat.value.lengthMm + 2.0 * kWaste) * (flat.value.widthMm + 2.0 * kWaste) * flat.value.thicknessMm * kgPerMm3);
        const auto bends = static_cast<int>(flat.value.bends.size());
        setup(bends > 0 ? 2 : 1);
        // Each cut wall is as high as the sheet is thick.
        const double around = flat.value.thicknessMm > 0.0 ? std::max(0.0, mass.value.area - 2.0 * mass.value.volume / flat.value.thicknessMm) / flat.value.thicknessMm : 0.0;
        work(Kind::Cutting, around, around / rates.cutting);
        work(Kind::Bending, bends, bends * rates.bendSeconds / 60.0);
    }
    for (const auto& line : out.lines) {
        out.each += line.cost;
        out.minutes += line.minutes;
    }
    if (rates.extra > 0.0) {
        add(Kind::Extra, rates.extra, 0.0, out.each * rates.extra / 100.0);
        out.each *= 1.0 + rates.extra / 100.0;
    }
    out.all = out.each * count;
    return Out::Success(std::move(out));
}

} // namespace spark3d::document
