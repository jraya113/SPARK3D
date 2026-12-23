#include "spark3d/generators/routes.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace spark3d::generators {

namespace {

const std::vector<PipeSize> kEn10220{
    {"DN 15", 21.3, 2.0, 28, {95, 65, 4, 14, 14}},      {"DN 20", 26.9, 2.3, 29, {105, 75, 4, 14, 16}},
    {"DN 25", 33.7, 2.6, 38, {115, 85, 4, 14, 16}},     {"DN 32", 42.4, 2.6, 48, {140, 100, 4, 18, 18}},
    {"DN 40", 48.3, 2.6, 57, {150, 110, 4, 18, 18}},    {"DN 50", 60.3, 2.9, 76, {165, 125, 4, 18, 20}},
    {"DN 65", 76.1, 2.9, 95, {185, 145, 8, 18, 20}},    {"DN 80", 88.9, 3.2, 114, {200, 160, 8, 18, 20}},
    {"DN 100", 114.3, 3.6, 152, {220, 180, 8, 18, 22}}, {"DN 125", 139.7, 4.0, 190, {250, 210, 8, 18, 22}},
    {"DN 150", 168.3, 4.5, 229, {285, 240, 8, 22, 24}}, {"DN 200", 219.1, 6.3, 305, {340, 295, 12, 22, 26}}};
const std::vector<PipeSize> kSch40{
    {"NPS 1/2", 21.34, 2.77, 38.1, {}},   {"NPS 3/4", 26.67, 2.87, 38.1, {}}, {"NPS 1", 33.40, 3.38, 38.1, {}},
    {"NPS 1-1/4", 42.16, 3.56, 47.6, {}}, {"NPS 1-1/2", 48.26, 3.68, 57.2, {}}, {"NPS 2", 60.33, 3.91, 76.2, {}},
    {"NPS 2-1/2", 73.03, 5.16, 95.3, {}}, {"NPS 3", 88.90, 5.49, 114.3, {}},  {"NPS 4", 114.30, 6.02, 152.4, {}},
    {"NPS 5", 141.30, 6.55, 190.5, {}},   {"NPS 6", 168.28, 7.11, 228.6, {}}, {"NPS 8", 219.08, 8.18, 304.8, {}}};

/// ASME B16.9, in mm, by the place in either list. Both lists have the same nominal sizes.
const std::vector<FittingSize> kFittings{
    {0, 25, 25, 0},     {0, 29, 25, 38},    {25, 38, 38, 51},   {32, 48, 38, 51},  {38, 57, 38, 64},   {51, 64, 38, 76},
    {64, 76, 38, 89},   {76, 86, 51, 89},   {102, 105, 64, 102}, {127, 124, 76, 127}, {152, 143, 89, 140}, {203, 178, 102, 152}};
/// From the middle of a tee to the end of its smaller branch, for the branches that ASME B16.9 lists.
struct Outlet {
    int run;
    int branch;
    double length;
};
constexpr Outlet kOutlets[]{
    {1, 0, 29},  {2, 0, 38},  {2, 1, 38},  {3, 0, 48},  {3, 1, 48},   {3, 2, 48},   {4, 0, 57},   {4, 1, 57},   {4, 2, 57},
    {4, 3, 57},  {5, 1, 44},  {5, 2, 51},  {5, 3, 57},  {5, 4, 60},   {6, 2, 57},   {6, 3, 64},   {6, 4, 67},   {6, 5, 70},
    {7, 3, 70},  {7, 4, 73},  {7, 5, 76},  {7, 6, 83},  {8, 4, 86},   {8, 5, 89},   {8, 6, 95},   {8, 7, 98},   {9, 5, 105},
    {9, 6, 108}, {9, 7, 111}, {9, 8, 117}, {10, 6, 121}, {10, 7, 124}, {10, 8, 130}, {10, 9, 137}, {11, 8, 156}, {11, 9, 162},
    {11, 10, 168}};

} // namespace

const std::vector<PipeSize>& PipeSizes(PipeStandard standard) {
    return standard == PipeStandard::AsmeSch40 ? kSch40 : kEn10220;
}

const FittingSize& FittingsOf(int size) {
    return kFittings.at(static_cast<std::size_t>(size));
}

double TeeOutlet(int run, int branch) {
    if (run == branch) {
        return FittingsOf(run).tee;
    }
    const auto* it = std::ranges::find_if(kOutlets, [&](const Outlet& o) { return o.run == run && o.branch == branch; });
    return it == std::end(kOutlets) ? 0.0 : it->length;
}

} // namespace spark3d::generators
