#include "spark3d/bim/service_sizes.hpp"

#include "run_network.hpp"

#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_form.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::bim {

namespace {

struct Fluid {
    double density = 0.0;   // kg/m3
    double viscosity = 0.0; // m2/s
    double roughness = 0.0; // Meters
};

/// At 20 degrees, and at 50 degrees for heating. Sheet steel, copper or steel
Fluid FluidOf(Service service, const std::string& material) {
    if (service == Service::Air) {
        return {1.2, 1.51e-5, 0.09e-3};
    }
    const double roughness = material.find("teel") != std::string::npos ? 0.045e-3 : 0.0015e-3;
    return service == Service::Heat ? Fluid{988.0, 0.553e-6, roughness} : Fluid{998.0, 1.004e-6, roughness};
}

struct Size {
    double width = 0.0; // Outside
    double height = 0.0;
    double area = 0.0;     // Inside, m2
    double diameter = 0.0; // Of a round one with the same friction
};

Size RoundSize(double outside, double inside) {
    return {outside, outside, std::numbers::pi * 0.25 * inside * inside, inside};
}

/// Huebscher's formula for rectangular ducts
Size RectangularSize(double width, double height) {
    return {width, height, width * height, 1.3 * std::pow(width * height, 0.625) / std::pow(width + height, 0.25)};
}

constexpr double kInch = 0.0254;

std::vector<Size> PipeSizes(bool isUs) {
    // Outside and wall in millimeters: EN 1057, and ASTM B88 type L from 1/2 to 4 inches
    static constexpr std::array<std::array<double, 2>, 9> kMetric{{{15, 1.0}, {18, 1.0}, {22, 1.2}, {28, 1.2}, {35, 1.5}, {42, 1.5}, {54, 2.0}, {76.1, 2.0}, {108, 2.5}}};
    static constexpr std::array<std::array<double, 2>, 9> kUs{
        {{15.88, 1.02}, {22.23, 1.14}, {28.58, 1.27}, {34.93, 1.40}, {41.28, 1.52}, {53.98, 1.78}, {66.68, 2.03}, {79.38, 2.29}, {104.78, 2.79}}};
    std::vector<Size> out;
    for (const auto& [outside, wall] : isUs ? kUs : kMetric) {
        out.push_back(RoundSize(outside / 1000.0, (outside - 2.0 * wall) / 1000.0));
    }
    return out;
}

/// Rectangular ducts keep their height and get wider.
std::vector<Size> DuctSizes(const IfcElement& run, bool isUs) {
    std::vector<Size> out;
    if (IsRound(run.type, *run.form)) {
        const std::vector<double> sizes = isUs ? std::vector<double>{4, 5, 6, 7, 8, 9, 10, 12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 42, 48}
                                               : std::vector<double>{80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250};
        for (const double each : sizes) {
            const double diameter = isUs ? each * kInch : each / 1000.0;
            out.push_back(RoundSize(diameter, diameter));
        }
        return out;
    }
    const double step = isUs ? 2.0 * kInch : 0.05;
    for (int i = 2; i <= 60; ++i) {
        out.push_back(RectangularSize(i * step, run.form->height));
    }
    return out;
}

double FrictionOf(double cubicMeters, const Size& size, const Fluid& fluid) {
    const double speed = cubicMeters / size.area;
    return FrictionFactor(speed * size.diameter / fluid.viscosity, fluid.roughness / size.diameter) / size.diameter * 0.5 * fluid.density * speed * speed;
}

class Sizer {
public:
    Sizer(const std::vector<IfcElement>& parts, const SizeRules& rules) : parts_(parts), rules_(rules) {}

    Result<SizePlan> Run() {
        using Answer = Result<SizePlan>;
        const auto trees = RunTreesOf(parts_);
        for (const auto& tree : trees) {
            if (tree.isRing) {
                return Answer::Failure("The ducts or pipes behind " + parts_[tree.source].name + " form a ring. Only sizes of runs that branch like a tree can be calculated.");
            }
            for (const auto& piece : tree.pieces) {
                flows_[piece.run] = std::max(flows_[piece.run], FlowIn(tree, piece));
                services_[piece.run] = tree.service;
            }
        }
        std::erase_if(flows_, [](const auto& each) { return !(each.second > 0.0); });
        if (flows_.empty()) {
            return Answer::Failure("No duct or pipe leads from a source to devices. Add equipment such as an air handling unit, a boiler or a water meter, and connect it.");
        }
        for (const auto& [run, flow] : flows_) {
            Choose(run, flow);
        }
        for (const auto& tree : trees) {
            AddNetwork(tree);
        }
        const auto loose = std::count_if(parts_.begin(), parts_.end(), [&](const auto& part) { return IsServiceRun(part) && !flows_.contains(static_cast<std::size_t>(&part - parts_.data())); });
        if (loose > 0) {
            out_.notes.push_back(std::to_string(loose) + " ducts and pipes keep their size, because no source feeds devices through them. Waste pipes are not calculated.");
        }
        return Answer::Success(std::move(out_));
    }

private:
    [[nodiscard]] double FlowIn(const RunTree& tree, const RunTree::Piece& piece) const {
        if (tree.service == Service::Heat) {
            constexpr double kWarmth = 4180.0; // J/(kg K), and nearly one kilogram in a liter
            return piece.demand / (kWarmth * std::max(rules_.heatDrop, 0.1));
        }
        return tree.service == Service::Water ? PeakWaterFlow(piece.demand, piece.largest) : piece.demand;
    }

    void Choose(std::size_t run, double flow) {
        const auto& part = parts_[run];
        const Service service = services_[run];
        const auto fluid = FluidOf(service, part.materialName);
        const auto sizes = service == Service::Air ? DuctSizes(part, rules_.isUs) : PipeSizes(rules_.isUs);
        const double cubic = flow / 1000.0;
        const auto fits = [&](const Size& size) {
            const double speed = cubic / size.area;
            switch (service) {
            case Service::Air: return speed <= rules_.airSpeed && FrictionOf(cubic, size, fluid) <= rules_.airFriction;
            case Service::Heat: return FrictionOf(cubic, size, fluid) <= rules_.heatFriction;
            default: return speed <= rules_.waterSpeed;
            }
        };
        const auto found = std::find_if(sizes.begin(), sizes.end(), fits);
        const auto& size = found == sizes.end() ? sizes.back() : *found;
        if (found == sizes.end()) {
            out_.notes.push_back(part.name + " would have to be larger than the largest size.");
        }
        sizes_[run] = size;
        out_.runs.push_back({part.globalId, part.name, flow, part.form->width, part.form->height, size.width, size.height, cubic / size.area, FrictionOf(cubic, size, fluid)});
    }

    void AddNetwork(const RunTree& tree) {
        Network network{parts_[tree.source].name, tree.service, 0.0, 0.0, {}};
        std::vector<double> losses(tree.pieces.size(), 0.0);
        RunTree::Piece all;
        for (std::size_t i = 0; i < tree.pieces.size(); ++i) {
            const auto& piece = tree.pieces[i];
            const double flow = FlowIn(tree, piece);
            if (!(flow > 0.0)) {
                continue;
            }
            const auto& size = sizes_.at(piece.run);
            const auto fluid = FluidOf(tree.service, parts_[piece.run].materialName);
            const double speed = flow / 1000.0 / size.area;
            const bool isFirst = piece.before == i;
            losses[i] = (isFirst ? 0.0 : losses[piece.before]) + piece.length * FrictionOf(flow / 1000.0, size, fluid) + piece.loss * 0.5 * fluid.density * speed * speed;
            if (isFirst) {
                all.demand += piece.demand;
                all.largest = std::max(all.largest, piece.largest);
            }
            if (!piece.devices.empty() && losses[i] > network.loss) {
                network.loss = losses[i];
                network.farthest = parts_[piece.devices.front()].name;
            }
        }
        network.flow = FlowIn(tree, all);
        if (network.flow > 0.0) {
            out_.networks.push_back(std::move(network));
        }
    }

    const std::vector<IfcElement>& parts_;
    const SizeRules& rules_;
    std::map<std::size_t, double> flows_;
    std::map<std::size_t, Service> services_;
    std::map<std::size_t, Size> sizes_;
    SizePlan out_;
};

} // namespace

double FrictionFactor(double reynolds, double roughnessToDiameter) {
    if (!(reynolds > 0.0)) {
        return 0.0;
    }
    if (reynolds < 2300.0) {
        return 64.0 / reynolds;
    }
    double root = -2.0 * std::log10(roughnessToDiameter / 3.7 + 5.74 / std::pow(reynolds, 0.9)); // Swamee and Jain, as a start. 1 / sqrt(f)
    for (int i = 0; i < 20; ++i) {
        root = -2.0 * std::log10(roughnessToDiameter / 3.7 + 2.51 * root / reynolds);
    }
    return 1.0 / (root * root);
}

double PeakWaterFlow(double sum, double largest) {
    if (!(sum > 0.2)) { // The formula begins here.
        return sum;
    }
    return std::clamp(1.48 * std::pow(sum, 0.19) - 0.94, largest, sum);
}

Result<SizePlan> PlanSizes(const IfcDocument& building, const SizeRules& rules) {
    return Sizer(building.Elements(), rules).Run();
}

void GiveSizes(IfcDocument& building, const SizePlan& plan) {
    std::map<std::string_view, const RunSize*> wanted;
    for (const auto& each : plan.runs) {
        wanted[each.id] = &each;
    }
    std::vector<std::string> ids;
    for (auto& part : building.EditElements()) {
        const auto found = wanted.find(part.globalId);
        if (found == wanted.end() || !IsServiceRun(part)) {
            continue;
        }
        auto form = *part.form;
        form.width = found->second->width;
        form.height = found->second->height;
        SetForm(part, std::move(form));
        ids.push_back(part.globalId);
    }
    FitTypes(building, ids);
    UpdateShapes(building);
}

} // namespace spark3d::bim
