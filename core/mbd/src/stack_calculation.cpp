#include "stack_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <random>
#include <vector>

// What the steps of a chain come to: in the worst case, by the sum of squares, and for many parts made by chance.
namespace spark3d::mbd {

namespace {

double Deviation(const Contributor& step, double capability) {
    const double half = 0.5 * step.limits.Width();
    switch (step.spread) {
    case Spread::Normal: return half / (3.0 * std::max(capability, 1.0e-3));
    case Spread::Triangle: return half / std::sqrt(6.0);
    case Spread::Even: return half / std::sqrt(3.0);
    }
    return 0.0;
}

/// Share of a normal distribution below this many standard deviations.
double Below(double deviations) {
    return 0.5 * std::erfc(-deviations / std::sqrt(2.0));
}

/// The standard library's distributions differ from one system to the next, so this one does not use them.
class Chance {
public:
    double Even() { return (static_cast<double>(engine_() >> 11U) + 0.5) * 0x1.0p-53; }
    double Normal() {
        if (hasSpare_) {
            hasSpare_ = false;
            return spare_;
        }
        const double radius = std::sqrt(-2.0 * std::log(Even()));
        const double angle = 2.0 * kPi * Even();
        spare_ = radius * std::sin(angle);
        hasSpare_ = true;
        return radius * std::cos(angle);
    }

private:
    std::mt19937_64 engine_{20250101};
    double spare_ = 0.0;
    bool hasSpare_ = false;
};

void Simulate(const StackUp& stack, StackResult& out) {
    constexpr std::size_t kCount = 100000;
    constexpr std::size_t kBars = 40;
    std::vector<double> all(kCount, out.mean);
    Chance chance;
    for (const auto& step : out.chain) {
        const double half = 0.5 * step.limits.Width();
        if (half <= 0.0) {
            continue;
        }
        const double deviation = Deviation(step, stack.capability);
        for (double& value : all) {
            switch (step.spread) {
            case Spread::Normal: value += deviation * chance.Normal(); break;
            case Spread::Triangle: value += half * (chance.Even() + chance.Even() - 1.0); break;
            case Spread::Even: value += half * (2.0 * chance.Even() - 1.0); break;
            }
        }
    }
    std::sort(all.begin(), all.end());
    const auto left = static_cast<std::size_t>(std::llround(Below(-3.0) * static_cast<double>(kCount)));
    out.simulatedLowest = all[left];
    out.simulatedHighest = all[kCount - 1 - left];
    out.histogramFrom = all.front();
    out.histogramTo = all.back();
    const double width = out.histogramTo - out.histogramFrom;
    if (width > 1.0e-12) {
        out.histogram.assign(kBars, 0);
        for (const double value : all) {
            const auto bar = static_cast<std::size_t>((value - out.histogramFrom) / width * static_cast<double>(kBars));
            ++out.histogram[std::min(bar, kBars - 1)];
        }
    }
    if (stack.lowest || stack.highest) {
        const auto outside = std::count_if(all.begin(), all.end(), [&](double value) {
            return (stack.lowest && value < *stack.lowest) || (stack.highest && value > *stack.highest);
        });
        out.simulatedRejected = static_cast<double>(outside) / static_cast<double>(kCount);
    }
}

} // namespace

void WorkOut(const StackUp& stack, StackResult& out, double base) {
    out.nominal = out.lowest = out.highest = out.mean = base;
    double variance = 0.0;
    double width = 0.0;
    for (const auto& step : out.chain) {
        out.nominal += step.nominal;
        out.lowest += step.nominal + step.limits.lower;
        out.highest += step.nominal + step.limits.upper;
        out.mean += step.nominal + step.limits.Middle();
        const double deviation = Deviation(step, stack.capability);
        variance += deviation * deviation;
        width += step.limits.Width();
    }
    for (auto& step : out.chain) {
        const double deviation = Deviation(step, stack.capability);
        step.worstShare = width > 0.0 ? step.limits.Width() / width : 0.0;
        step.statisticalShare = variance > 0.0 ? deviation * deviation / variance : 0.0;
    }
    out.deviation = std::sqrt(variance);
    out.statisticalLowest = out.mean - 3.0 * out.deviation;
    out.statisticalHighest = out.mean + 3.0 * out.deviation;
    Simulate(stack, out);

    if (!stack.lowest && !stack.highest) {
        return;
    }
    const auto fits = [&](double low, double high) {
        constexpr double kRounding = 1.0e-9;
        return (!stack.lowest || low >= *stack.lowest - kRounding) && (!stack.highest || high <= *stack.highest + kRounding);
    };
    out.fitsWorst = fits(out.lowest, out.highest);
    out.fitsStatistical = fits(out.statisticalLowest, out.statisticalHighest);
    const double infinite = std::numeric_limits<double>::infinity();
    const double below = stack.lowest ? out.mean - *stack.lowest : infinite;
    const double above = stack.highest ? *stack.highest - out.mean : infinite;
    if (out.deviation > 0.0) {
        out.rejected = (stack.lowest ? Below(-below / out.deviation) : 0.0) + (stack.highest ? Below(-above / out.deviation) : 0.0);
        out.cpk = std::min(below, above) / (3.0 * out.deviation);
        if (stack.lowest && stack.highest) {
            out.cp = (*stack.highest - *stack.lowest) / (6.0 * out.deviation);
        }
    } else {
        out.rejected = below < 0.0 || above < 0.0 ? 1.0 : 0.0;
    }
    if (stack.lowest && stack.highest) {
        out.shift = 0.5 * (*stack.lowest + *stack.highest) - out.mean;
    }
    if (width > 0.0 && std::min(below, above) > 0.0) {
        out.scale = std::min(below, above) / (0.5 * width);
    }
}

} // namespace spark3d::mbd
