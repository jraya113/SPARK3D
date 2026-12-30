#include "router_heights.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace spark3d::machining {

namespace {

constexpr double kStart = 0.5;   // Above the sheet
constexpr double kSlope = 0.35;  // Of the sides of a tab, about 20 degrees

} // namespace

RouterHeights::RouterHeights(const kernel::PathLoop& loop, const FlatProcess& process, double thickness, bool isHole)
    : loop_(loop), slant_(1.0 / std::tan(3.0 * std::numbers::pi / 180.0)) {
    for (const auto& piece : loop) {
        length_ += piece.Length();
    }
    const double depth = thickness + process.below;
    const int count = std::max(static_cast<int>(std::ceil(depth / process.stepdown - 1.0e-6)), 1);
    levels_.push_back(kStart);
    for (int i = 1; i <= count; ++i) {
        levels_.push_back(-depth * i / count);
    }
    for (std::size_t i = 1; i < levels_.size(); ++i) { // Down, and then once around
        starts_.push_back(total_);
        total_ += (levels_[i - 1] - levels_[i]) * slant_ + length_;
    }
    if (!isHole) { // What falls out of a hole is waste
        AddTabs(process, thickness);
    }
}

void RouterHeights::AddTabs(const FlatProcess& process, double thickness) {
    tabHalf_ = (process.tabWidth + process.tool.diameter) / 2.0;
    tabTop_ = process.tabHeight - thickness;
    const double each = 2.0 * (tabHalf_ + (process.tabHeight + process.below) / kSlope) * 1.2;
    const int count = std::min(process.tabs, static_cast<int>(length_ / each));
    for (int i = 0; i < count; ++i) {
        tabs_.push_back(length_ * (i + 0.5) / count);
    }
}

double RouterHeights::TabAt(double along) const {
    double height = -std::numeric_limits<double>::infinity();
    const double here = std::fmod(along, length_);
    for (const double tab : tabs_) {
        const double away = std::min(std::abs(here - tab), length_ - std::abs(here - tab));
        height = std::max(height, tabTop_ - std::max(away - tabHalf_, 0.0) * kSlope);
    }
    return height;
}

double RouterHeights::HeightAt(double along) const {
    std::size_t level = 0;
    while (level + 1 < starts_.size() && along >= starts_[level + 1]) {
        ++level;
    }
    const double plain = std::max(levels_[level] - (along - starts_[level]) / slant_, levels_[level + 1]);
    return std::max(plain, TabAt(along));
}

std::vector<RouterHeights::Step> RouterHeights::Steps() const {
    std::vector<double> breaks; // Where the height begins to change in another way
    for (std::size_t i = 0; i < starts_.size(); ++i) {
        breaks.push_back(starts_[i]);
        breaks.push_back(starts_[i] + (levels_[i] - levels_[i + 1]) * slant_);
    }
    const double lowest = levels_.back();
    const double foot = tabHalf_ + (tabTop_ - lowest) / kSlope;
    for (const double tab : tabs_) {
        for (double round = -length_; round < total_ + length_; round += length_) {
            for (const double off : {-foot, -tabHalf_, tabHalf_, foot}) {
                breaks.push_back(round + tab + off);
            }
            for (int i = 1; i < 8; ++i) { // A tab can cut a slanted way or a level off anywhere
                const double off = tabHalf_ + (foot - tabHalf_) * i / 8.0;
                breaks.push_back(round + tab - off);
                breaks.push_back(round + tab + off);
            }
        }
    }
    std::sort(breaks.begin(), breaks.end());
    std::vector<Step> out;
    std::size_t next = 0;
    double at = 0.0;
    while (at < total_ - 1.0e-6) {
        for (const auto& piece : loop_) {
            const double length = piece.Length();
            if (length < 1.0e-9) {
                continue;
            }
            double done = 0.0;
            while (done < 1.0 && at + done * length < total_ - 1.0e-6) {
                while (next < breaks.size() && breaks[next] <= at + done * length + 1.0e-6) {
                    ++next;
                }
                const double stop = std::min(next < breaks.size() ? breaks[next] : total_, total_);
                double end = std::min((stop - at) / length, 1.0);
                if ((1.0 - end) * length < 1.0e-6) {
                    end = 1.0;
                }
                kernel::PathPiece part = piece;
                part.from = piece.At(done);
                part.to = piece.At(end);
                part.turn = piece.turn * (end - done);
                out.push_back({part, HeightAt(at + end * length - 1.0e-9)});
                done = end;
            }
            at += length;
        }
    }
    return out;
}

} // namespace spark3d::machining
