#include "bearing_shapes.hpp"
#include "library_rows.hpp"
#include "spark3d/generators/bearings.hpp"

#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::generators::tables {

namespace {

using bearings::Size;

/// Bore, outside diameter, width
using Sizes = std::vector<Size>;
/// The same three for a bearing with a designation of its own, and what else its shape needs. In mm,
/// or in inches where the name of the table says so.
struct NamedRow {
    const char* name;
    RowValues values;
};
using Named = std::vector<NamedRow>;

const Sizes kThin{
    {10, 19, 5}, {12, 21, 5}, {15, 24, 5}, {17, 26, 5}, {20, 32, 7}, {25, 37, 7}, {30, 42, 7}, {35, 47, 7},
    {40, 52, 7}, {45, 58, 7}, {50, 65, 7}, {55, 72, 9}, {60, 78, 10}, {65, 85, 10}, {70, 90, 10}, {75, 95, 10},
    {80, 100, 10}, {85, 110, 13}, {90, 115, 13}, {95, 120, 13}, {100, 125, 13}};
const Sizes kSlim{
    {10, 22, 6}, {12, 24, 6}, {15, 28, 7}, {17, 30, 7}, {20, 37, 9}, {25, 42, 9}, {30, 47, 9}, {35, 55, 10},
    {40, 62, 12}, {45, 68, 12}, {50, 72, 12}, {55, 80, 13}, {60, 85, 13}, {65, 90, 13}, {70, 100, 16}, {75, 105, 16},
    {80, 110, 16}, {85, 120, 18}, {90, 125, 18}, {95, 130, 18}, {100, 140, 20}};
const Sizes kNarrow{
    {15, 32, 8}, {17, 35, 8}, {20, 42, 8}, {25, 47, 8}, {30, 55, 9}, {35, 62, 9}, {40, 68, 9}, {45, 75, 10},
    {50, 80, 10}, {55, 90, 11}, {60, 95, 11}, {65, 100, 11}, {70, 110, 13}, {75, 115, 13}, {80, 125, 14},
    {85, 130, 14}, {90, 140, 16}, {95, 145, 16}, {100, 150, 16}};
const Sizes kVeryHeavy{
    {17, 62, 17}, {20, 72, 19}, {25, 80, 21}, {30, 90, 23}, {35, 100, 25}, {40, 110, 27}, {45, 120, 29},
    {50, 130, 31}, {55, 140, 33}, {60, 150, 35}, {65, 160, 37}, {70, 180, 42}};
const Sizes kWide22{
    {10, 30, 14}, {12, 32, 14}, {15, 35, 14}, {17, 40, 16}, {20, 47, 18}, {25, 52, 18}, {30, 62, 20}, {35, 72, 23},
    {40, 80, 23}, {45, 85, 23}, {50, 90, 23}, {55, 100, 25}, {60, 110, 28}, {65, 120, 31}, {70, 125, 31},
    {75, 130, 31}, {80, 140, 33}, {85, 150, 36}, {90, 160, 40}, {95, 170, 43}, {100, 180, 46}};
const Sizes kSpherical22{
    {20, 47, 18}, {25, 52, 18}, {30, 62, 20}, {35, 72, 23}, {40, 80, 23}, {45, 85, 23}, {50, 90, 23}, {55, 100, 25},
    {60, 110, 28}, {65, 120, 31}, {70, 125, 31}, {75, 130, 31}, {80, 140, 33}, {85, 150, 36}, {90, 160, 40},
    {95, 170, 43}, {100, 180, 46}, {110, 200, 53}, {120, 215, 58}};
const Sizes kSpherical23{
    {40, 90, 33}, {45, 100, 36}, {50, 110, 40}, {55, 120, 43}, {60, 130, 46}, {65, 140, 48}, {70, 150, 51},
    {75, 160, 55}, {80, 170, 58}, {85, 180, 60}, {90, 190, 64}, {95, 200, 67}, {100, 215, 73}};
const Sizes kDoubleRow{
    {10, 30, 14}, {12, 32, 15.9}, {15, 35, 15.9}, {17, 40, 17.5}, {20, 47, 20.6}, {25, 52, 20.6}, {30, 62, 23.8},
    {35, 72, 27}, {40, 80, 30.2}, {45, 85, 30.2}, {50, 90, 30.2}, {55, 100, 33.3}, {60, 110, 36.5}};
const Sizes kThrust512{
    {10, 26, 11}, {12, 28, 11}, {15, 32, 12}, {17, 35, 12}, {20, 40, 14}, {25, 47, 15}, {30, 52, 16}, {35, 62, 18},
    {40, 68, 19}, {45, 73, 20}, {50, 78, 22}, {55, 90, 25}, {60, 95, 26}, {65, 100, 27}, {70, 105, 27},
    {75, 110, 27}, {80, 115, 28}, {85, 125, 31}, {90, 135, 35}, {100, 150, 38}};
const Sizes kThrust513{
    {25, 52, 18}, {30, 60, 21}, {35, 68, 24}, {40, 78, 26}, {45, 85, 28}, {50, 95, 31}, {55, 105, 35}, {60, 110, 35},
    {65, 115, 36}, {70, 125, 40}, {75, 135, 44}};
const Named kMiniature{
    {"623", {3, 10, 4}}, {"624", {4, 13, 5}}, {"625", {5, 16, 5}}, {"626", {6, 19, 6}}, {"627", {7, 22, 7}},
    {"628", {8, 24, 8}}, {"629", {9, 26, 8}}, {"604", {4, 12, 4}}, {"605", {5, 14, 5}}, {"606", {6, 17, 6}},
    {"607", {7, 19, 6}}, {"608", {8, 22, 7}}, {"609", {9, 24, 7}}, {"634", {4, 16, 5}}, {"635", {5, 19, 6}},
    {"681", {1, 3, 1}}, {"682", {2, 5, 1.5}}, {"683", {3, 7, 2}}, {"684", {4, 9, 2.5}}, {"685", {5, 11, 3}},
    {"686", {6, 13, 3.5}}, {"687", {7, 14, 3.5}}, {"688", {8, 16, 4}}, {"689", {9, 17, 4}}, {"691", {1, 4, 1.6}},
    {"692", {2, 6, 2.3}}, {"693", {3, 8, 3}}, {"694", {4, 11, 4}}, {"695", {5, 13, 4}}, {"696", {6, 15, 5}},
    {"697", {7, 17, 5}}, {"698", {8, 19, 6}}, {"699", {9, 20, 6}}, {"MR63", {3, 6, 2}}, {"MR74", {4, 7, 2}},
    {"MR83", {3, 8, 2.5}}, {"MR84", {4, 8, 2}}, {"MR85", {5, 8, 2}}, {"MR95", {5, 9, 2.5}}, {"MR104", {4, 10, 3}},
    {"MR105", {5, 10, 3}}, {"MR106", {6, 10, 2.5}}, {"MR115", {5, 11, 4}}, {"MR117", {7, 11, 2.5}},
    {"MR126", {6, 12, 3}}, {"MR128", {8, 12, 2.5}}, {"MR137", {7, 13, 3}}, {"MR148", {8, 14, 3.5}}};
const Named kMiniatureShielded{
    {"623", {3, 10, 4}}, {"624", {4, 13, 5}}, {"625", {5, 16, 5}}, {"626", {6, 19, 6}}, {"627", {7, 22, 7}},
    {"628", {8, 24, 8}}, {"629", {9, 26, 8}}, {"604", {4, 12, 4}}, {"605", {5, 14, 5}}, {"606", {6, 17, 6}},
    {"607", {7, 19, 6}}, {"608", {8, 22, 7}}, {"609", {9, 24, 7}}, {"634", {4, 16, 5}}, {"635", {5, 19, 6}},
    {"683", {3, 7, 3}}, {"684", {4, 9, 4}}, {"685", {5, 11, 5}}, {"686", {6, 13, 5}}, {"687", {7, 14, 5}},
    {"688", {8, 16, 5}}, {"689", {9, 17, 5}}, {"693", {3, 8, 4}}, {"694", {4, 11, 4}}, {"695", {5, 13, 4}},
    {"696", {6, 15, 5}}, {"697", {7, 17, 5}}, {"698", {8, 19, 6}}, {"699", {9, 20, 6}}, {"MR52", {2, 5, 2.5}},
    {"MR63", {3, 6, 2.5}}, {"MR74", {4, 7, 2.5}}, {"MR83", {3, 8, 3}}, {"MR84", {4, 8, 3}}, {"MR85", {5, 8, 2.5}},
    {"MR95", {5, 9, 3}}, {"MR104", {4, 10, 4}}, {"MR105", {5, 10, 4}}, {"MR106", {6, 10, 3}}, {"MR115", {5, 11, 4}},
    {"MR117", {7, 11, 3}}, {"MR126", {6, 12, 4}}, {"MR128", {8, 12, 3.5}}, {"MR137", {7, 13, 4}},
    {"MR148", {8, 14, 4}}};
/// With the diameter and the width of the flange
const Named kFlanged{
    {"MF52ZZ", {2, 5, 2.5, 6.2, 0.6}}, {"MF63ZZ", {3, 6, 2.5, 7.2, 0.6}}, {"MF74ZZ", {4, 7, 2.5, 8.2, 0.6}},
    {"MF83ZZ", {3, 8, 3, 9.2, 0.6}}, {"MF85ZZ", {5, 8, 2.5, 9.2, 0.6}}, {"MF95ZZ", {5, 9, 3, 10.2, 0.6}},
    {"MF105ZZ", {5, 10, 4, 11.6, 0.8}}, {"MF117ZZ", {7, 11, 3, 12.2, 0.6}}, {"MF128ZZ", {8, 12, 3.5, 13.6, 0.8}},
    {"MF148ZZ", {8, 14, 4, 15.6, 0.8}}, {"F683ZZ", {3, 7, 3, 8.1, 0.8}}, {"F684ZZ", {4, 9, 4, 10.3, 1}},
    {"F685ZZ", {5, 11, 5, 12.5, 1}}, {"F686ZZ", {6, 13, 5, 15, 1.1}}, {"F687ZZ", {7, 14, 5, 16, 1.1}},
    {"F688ZZ", {8, 16, 5, 18, 1.1}}, {"F689ZZ", {9, 17, 5, 19, 1.1}}, {"F6700ZZ", {10, 15, 4, 16.5, 0.8}},
    {"F6701ZZ", {12, 18, 4, 19.5, 0.8}}, {"F6800ZZ", {10, 19, 5, 21, 1}}, {"F6801ZZ", {12, 21, 5, 23, 1.1}},
    {"F6802ZZ", {15, 24, 5, 26, 1.1}}, {"F6803ZZ", {17, 26, 5, 28, 1.1}}, {"F6804ZZ", {20, 32, 7, 35, 1.5}},
    {"F6805ZZ", {25, 37, 7, 40, 1.5}}, {"F6900ZZ", {10, 22, 6, 25, 1.5}}, {"F6901ZZ", {12, 24, 6, 26.5, 1.5}},
    {"F6902ZZ", {15, 28, 7, 30.5, 1.5}}, {"F6903ZZ", {17, 30, 7, 32.5, 1.5}}, {"F6904ZZ", {20, 37, 9, 40, 2}},
    {"F6905ZZ", {25, 42, 9, 45, 2}}, {"F6000ZZ", {10, 26, 8, 28, 2}}, {"F6001ZZ", {12, 28, 8, 30, 2}},
    {"F6002ZZ", {15, 32, 9, 34.25, 2.25}}, {"F6003ZZ", {17, 35, 10, 37.5, 2.5}}, {"F6004ZZ", {20, 42, 12, 45, 3}},
    {"F6005ZZ", {25, 47, 12, 50, 3}}, {"F6006ZZ", {30, 55, 13, 58.25, 3.25}}};
const Named kInch{
    {"R2", {0.125, 0.375, 0.15625}}, {"R3", {0.1875, 0.5, 0.15625}}, {"R4", {0.25, 0.625, 0.196}},
    {"R6", {0.375, 0.875, 0.21875}}, {"R8", {0.5, 1.125, 0.25}}, {"R10", {0.625, 1.375, 0.28125}},
    {"R12", {0.75, 1.625, 0.3125}}, {"R14", {0.875, 1.875, 0.375}}, {"R16", {1, 2, 0.375}},
    {"R18", {1.125, 2.125, 0.375}}, {"R20", {1.25, 2.25, 0.375}}, {"R22", {1.375, 2.5, 0.4375}},
    {"R24", {1.5, 2.625, 0.4375}}};
const Named kInchShielded{
    {"R2", {0.125, 0.375, 0.15625}}, {"R3", {0.1875, 0.5, 0.196}}, {"R4", {0.25, 0.625, 0.196}},
    {"R6", {0.375, 0.875, 0.28125}}, {"R8", {0.5, 1.125, 0.3125}}, {"R10", {0.625, 1.375, 0.34375}},
    {"R12", {0.75, 1.625, 0.4375}}, {"R14", {0.875, 1.875, 0.5}}, {"R16", {1, 2, 0.5}}, {"R18", {1.125, 2.125, 0.5}},
    {"R20", {1.25, 2.25, 0.5}}, {"R22", {1.375, 2.5, 0.5625}}, {"R24", {1.5, 2.625, 0.5625}}};
const Named kInch1600{
    {"1602", {0.25, 0.6875, 0.25}}, {"1603", {0.3125, 0.875, 0.28125}}, {"1604", {0.375, 0.875, 0.28125}},
    {"1605", {0.3125, 0.90625, 0.3125}}, {"1606", {0.375, 0.90625, 0.3125}}, {"1607", {0.4375, 0.90625, 0.3125}},
    {"1614", {0.375, 1.125, 0.375}}, {"1615", {0.4375, 1.125, 0.375}}, {"1616", {0.5, 1.125, 0.375}},
    {"1620", {0.4375, 1.375, 0.4375}}, {"1621", {0.5, 1.375, 0.4375}}, {"1622", {0.5625, 1.375, 0.4375}},
    {"1623", {0.625, 1.375, 0.4375}}, {"1628", {0.625, 1.625, 0.5}}, {"1630", {0.75, 1.625, 0.5}},
    {"1633", {0.625, 1.75, 0.5}}, {"1635", {0.75, 1.75, 0.5}}, {"1638", {0.75, 2, 0.5625}},
    {"1640", {0.875, 2, 0.5625}}, {"1641", {1, 2, 0.5625}}, {"1652", {1.125, 2.5, 0.625}},
    {"1654", {1.25, 2.5, 0.625}}, {"1657", {1.25, 2.5625, 0.6875}}, {"1658", {1.3125, 2.5625, 0.6875}}};
/// Bore, outside diameter, width of the bearing, of its inner ring and of its cup
const Named kTapered{
    {"30202", {15, 35, 11.75, 11, 10}}, {"30203", {17, 40, 13.25, 12, 11}}, {"30204", {20, 47, 15.25, 14, 12}},
    {"30205", {25, 52, 16.25, 15, 13}}, {"30206", {30, 62, 17.25, 16, 14}}, {"30207", {35, 72, 18.25, 17, 15}},
    {"30208", {40, 80, 19.75, 18, 16}}, {"30209", {45, 85, 20.75, 19, 16}}, {"30210", {50, 90, 21.75, 20, 17}},
    {"30211", {55, 100, 22.75, 21, 18}}, {"30212", {60, 110, 23.75, 22, 19}}, {"30213", {65, 120, 24.75, 23, 20}},
    {"30214", {70, 125, 26.25, 24, 21}}, {"30215", {75, 130, 27.25, 25, 22}}, {"30216", {80, 140, 28.25, 26, 22}},
    {"30217", {85, 150, 30.5, 28, 24}}, {"30218", {90, 160, 32.5, 30, 26}}, {"30219", {95, 170, 34.5, 32, 27}},
    {"30220", {100, 180, 37, 34, 29}}, {"30302", {15, 42, 14.25, 13, 11}}, {"30303", {17, 47, 15.25, 14, 12}},
    {"30304", {20, 52, 16.25, 15, 13}}, {"30305", {25, 62, 18.25, 17, 15}}, {"30306", {30, 72, 20.75, 19, 16}},
    {"30307", {35, 80, 22.75, 21, 18}}, {"30308", {40, 90, 25.25, 23, 20}}, {"30309", {45, 100, 27.25, 25, 22}},
    {"30310", {50, 110, 29.25, 27, 23}}, {"30311", {55, 120, 31.5, 29, 25}}, {"30312", {60, 130, 33.5, 31, 26}},
    {"30313", {65, 140, 36, 33, 28}}, {"30314", {70, 150, 38, 35, 30}}, {"30315", {75, 160, 40, 37, 31}},
    {"32004X", {20, 42, 15, 15, 12}}, {"32005X", {25, 47, 15, 15, 11.5}}, {"32006X", {30, 55, 17, 17, 13}},
    {"32007X", {35, 62, 18, 18, 14}}, {"32008X", {40, 68, 19, 19, 14.5}}, {"32009X", {45, 75, 20, 20, 15.5}},
    {"32010X", {50, 80, 20, 20, 15.5}}, {"32011X", {55, 90, 23, 23, 17.5}}, {"32012X", {60, 95, 23, 23, 17.5}},
    {"32013X", {65, 100, 23, 23, 17.5}}, {"32014X", {70, 110, 25, 25, 19}}, {"32015X", {75, 115, 25, 25, 19}},
    {"32016X", {80, 125, 29, 29, 22}}, {"32017X", {85, 130, 29, 29, 22}}, {"32018X", {90, 140, 32, 32, 24}},
    {"32020X", {100, 150, 32, 32, 24}}, {"32206", {30, 62, 21.25, 20, 17}}, {"32207", {35, 72, 24.25, 23, 19}},
    {"32208", {40, 80, 24.75, 23, 19}}, {"32209", {45, 85, 24.75, 23, 19}}, {"32210", {50, 90, 24.75, 23, 19}},
    {"32211", {55, 100, 26.75, 25, 21}}, {"32212", {60, 110, 29.75, 28, 24}}, {"32213", {65, 120, 32.75, 31, 27}},
    {"32214", {70, 125, 33.25, 31, 27}}, {"32215", {75, 130, 33.25, 31, 27}}, {"32216", {80, 140, 35.25, 33, 28}},
    {"32217", {85, 150, 38.5, 36, 30}}, {"32218", {90, 160, 42.5, 40, 34}}, {"32220", {100, 180, 49, 46, 39}}};
const Named kTaperedInch{
    {"A4050/A4138", {12.7, 34.988, 10.998, 10.988, 8.73}},
    {"L21549/L21511", {15.875, 34.988, 10.998, 10.998, 8.712}},
    {"A6062/A6157", {15.875, 39.992, 12.014, 11.153, 9.525}},
    {"03062/03162", {15.875, 41.275, 14.288, 14.681, 11.112}},
    {"11590/11520", {15.875, 42.862, 14.288, 14.288, 9.525}},
    {"17580/17520", {15.875, 42.862, 16.67, 16.67, 13.495}}, {"05062/05175", {15.875, 44.45, 15.494, 14.381, 11.43}},
    {"09062/09195", {15.875, 49.225, 19.845, 21.539, 14.288}},
    {"LM11749/LM11710", {17.462, 39.878, 13.843, 14.605, 10.668}},
    {"05068/05185", {17.462, 47, 14.381, 14.381, 11.112}}, {"A6075/A6157", {19.05, 39.992, 12.014, 11.153, 9.525}},
    {"LM11949/LM11910", {19.05, 45.237, 15.494, 16.637, 12.065}},
    {"05075/05185", {19.05, 47, 14.381, 14.381, 11.112}}, {"09067/09195", {19.05, 49.225, 18.034, 19.05, 14.288}},
    {"09078/09195", {19.05, 49.225, 19.845, 21.539, 14.288}},
    {"LM12749/LM12710", {21.999, 45.242, 15.494, 16.637, 12.065}},
    {"07100/07196", {25.4, 50.005, 13.495, 14.249, 9.525}},
    {"L44643/L44610", {25.4, 50.292, 14.224, 14.732, 10.668}},
    {"15100/15245", {25.4, 61.999, 19.05, 20.637, 14.287}},
    {"L44649/L44610", {26.987, 50.292, 14.224, 14.732, 10.668}},
    {"15118/15245", {30.213, 61.999, 19.05, 20.637, 14.287}},
    {"LM67048/LM67010", {31.75, 59.131, 15.875, 16.764, 11.811}},
    {"14125A/14276", {31.75, 69.012, 19.845, 19.583, 15.875}},
    {"M88048/M88010", {33.337, 68.263, 22.225, 22.225, 17.462}},
    {"LM48548/LM48510", {34.925, 65.087, 18.034, 18.288, 13.97}},
    {"14137A/14276", {34.925, 69.012, 19.845, 19.583, 15.875}},
    {"LM29749/LM29710", {38.1, 65.087, 18.034, 18.288, 13.97}}, {"2788/2720", {38.1, 76.2, 23.812, 25.654, 19.05}},
    {"LM501349/LM501310", {41.275, 73.431, 19.845, 19.583, 14.765}},
    {"LM102949/LM102910", {45.242, 73.431, 19.845, 19.845, 15.748}},
    {"25580/25520", {44.45, 82.931, 23.812, 25.4, 19.05}},
    {"LM104949/LM104911", {50.8, 82.55, 21.59, 22.225, 16.51}}, {"368A/362A", {50.8, 88.9, 20.637, 22.225, 16.51}},
    {"387A/382A", {57.15, 96.837, 21.001, 21.946, 15.875}}, {"29585/29520", {63.5, 107.95, 25.4, 25.4, 19.05}}};
const Named kThrustMiniature{
    {"F4-9", {4, 9, 4}}, {"F5-10", {5, 10, 4}}, {"F6-12", {6, 12, 4.5}}, {"F8-16", {8, 16, 5}},
    {"F10-18", {10, 18, 5.5}}};

Size SizeOf(const RowValues& v) {
    return {v[0], v[1], v[2]};
}

/// The last two digits of a designation.
std::string Code(double bore) {
    const long mm = std::lround(bore);
    const long code = mm == 10 ? 0 : mm == 12 ? 1 : mm == 15 ? 2 : mm == 17 ? 3 : mm / 5;
    return (code < 10 ? "0" : "") + std::to_string(code);
}

std::vector<LibrarySize> Coded(const std::string& prefix, const Sizes& sizes, const std::string& suffix = {}) {
    std::vector<LibrarySize> out;
    for (const auto& s : sizes) {
        out.push_back({prefix + Code(s.bore) + suffix, {s.bore, s.outer, s.width}, {}, SizeNote({s.bore, s.outer, s.width})});
    }
    return out;
}

std::vector<LibrarySize> WithNames(const Named& rows, bool inch = false, const std::string& suffix = {}) {
    std::vector<LibrarySize> out;
    for (const auto& row : rows) {
        const auto& v = row.values;
        out.push_back({row.name + suffix, inch ? InMm(v) : v, {}, inch ? InchNote({v[0], v[1], v[2]}) : SizeNote({v[0], v[1], v[2]})});
    }
    return out;
}

std::vector<LibrarySize> Joined(std::initializer_list<std::vector<LibrarySize>> lists) {
    std::vector<LibrarySize> out;
    for (const auto& list : lists) {
        out.insert(out.end(), list.begin(), list.end());
    }
    return out;
}

/// The series with the numbers 60, 62 and 63, whose sizes other kinds of bearings share.
Sizes SizesOfSeries(BearingSeries series) {
    Sizes out;
    for (const auto& s : BearingSizes(series)) {
        out.push_back({s.bore, s.outer, s.width});
    }
    return out;
}

Sizes Between(Sizes sizes, double least, double most) {
    std::erase_if(sizes, [&](const Size& s) { return s.bore < least || s.bore > most; });
    return sizes;
}

LibraryFamily Bearing(std::string id, std::string name, std::string standard, std::vector<LibrarySize> sizes, RowMaker make, bool inch = false) {
    return NewFamily(std::move(id), std::move(name), std::move(standard), LibraryGroup::Bearings, inch, std::move(sizes), std::move(make));
}

RowMaker Balls(const bearings::BallOptions& options) {
    return [options](const RowValues& v, double) { return bearings::DeepGroove(SizeOf(v), options); };
}

void AddDeepGroove(Families& all) {
    const auto light = SizesOfSeries(BearingSeries::Ball60);
    const auto medium = SizesOfSeries(BearingSeries::Ball62);
    const auto heavy = SizesOfSeries(BearingSeries::Ball63);
    const auto open = Balls({});
    bearings::BallOptions shields;
    shields.shields = true;
    const auto shielded = Balls(shields);
    all.push_back(Bearing("bearing-618", "Ball bearing, very thin", "ISO 15", Coded("618", kThin), open));
    all.push_back(Bearing("bearing-619", "Ball bearing, thin", "ISO 15", Coded("619", kSlim), open));
    all.push_back(Bearing("bearing-160", "Ball bearing, narrow", "ISO 15", Coded("160", kNarrow), open));
    all.push_back(Bearing("bearing-64", "Ball bearing, very heavy", "ISO 15", Coded("64", kVeryHeavy), open));
    all.push_back(Bearing("bearing-miniature", "Ball bearing, miniature", "ISO 15", WithNames(kMiniature), open));
    // "ZZ" has metal shields and "2RS" rubber seals. Outside, they are the same.
    for (const auto& [suffix, kind] : {std::pair<std::string, std::string>{"ZZ", "shielded"}, {"2RS", "sealed"}}) {
        const std::string id = suffix == "ZZ" ? "-shielded" : "-sealed";
        const std::string end = "-" + suffix;
        all.push_back(Bearing("bearing-60" + id, "Ball bearing, light, " + kind, "ISO 15", Coded("60", light, end), shielded));
        all.push_back(Bearing("bearing-62" + id, "Ball bearing, medium, " + kind, "ISO 15", Coded("62", medium, end), shielded));
        all.push_back(Bearing("bearing-63" + id, "Ball bearing, heavy, " + kind, "ISO 15", Coded("63", heavy, end), shielded));
        all.push_back(Bearing("bearing-thin" + id, "Ball bearing, thin, " + kind, "ISO 15",
                              Joined({Coded("618", kThin, end), Coded("619", kSlim, end)}), shielded));
        all.push_back(Bearing("bearing-miniature" + id, "Ball bearing, miniature, " + kind, "ISO 15", WithNames(kMiniatureShielded, false, end), shielded));
        all.push_back(Bearing("bearing-inch" + id, "Ball bearing, " + kind, "ABMA 12.2",
                              Joined({WithNames(kInchShielded, true, end), WithNames(kInch1600, true, end)}), shielded, true));
    }
    all.push_back(Bearing("bearing-inch", "Ball bearing", "ABMA 12.2", Joined({WithNames(kInch, true), WithNames(kInch1600, true)}), open, true));
    all.push_back(Bearing("bearing-flanged", "Ball bearing with flange, shielded", "ISO 8443", WithNames(kFlanged), [](const RowValues& v, double) {
        bearings::BallOptions options;
        options.shields = true;
        options.flange = v[3];
        options.flangeWidth = v[4];
        return bearings::DeepGroove(SizeOf(v), options);
    }));
}

void AddOtherBalls(Families& all) {
    bearings::BallOptions angular;
    angular.angular = true;
    const auto light = SizesOfSeries(BearingSeries::Ball60);
    const auto medium = SizesOfSeries(BearingSeries::Ball62);
    const auto heavy = SizesOfSeries(BearingSeries::Ball63);
    all.push_back(Bearing("bearing-70", "Angular contact bearing, light", "ISO 15", Coded("70", light), Balls(angular)));
    all.push_back(Bearing("bearing-72", "Angular contact bearing, medium", "ISO 15", Coded("72", medium), Balls(angular)));
    all.push_back(Bearing("bearing-73", "Angular contact bearing, heavy", "ISO 15", Coded("73", heavy), Balls(angular)));
    all.push_back(Bearing("bearing-32", "Angular contact bearing, two rows", "ISO 15", Coded("32", kDoubleRow),
                          [](const RowValues& v, double) { return bearings::DoubleRow(SizeOf(v)); }));
    const auto aligning = [](const RowValues& v, double) { return bearings::SelfAligning(SizeOf(v)); };
    all.push_back(Bearing("bearing-12", "Self-aligning ball bearing", "ISO 15", Coded("12", Between(medium, 10.0, 100.0)), aligning));
    all.push_back(Bearing("bearing-13", "Self-aligning ball bearing, heavy", "ISO 15", Coded("13", Between(heavy, 10.0, 100.0)), aligning));
    all.push_back(Bearing("bearing-22", "Self-aligning ball bearing, wide", "ISO 15", Coded("22", kWide22), aligning));
    const auto thrust = [](const RowValues& v, double) { return bearings::ThrustBalls(SizeOf(v)); };
    all.push_back(Bearing("bearing-512", "Thrust ball bearing, medium", "ISO 104", Coded("512", kThrust512), thrust));
    all.push_back(Bearing("bearing-513", "Thrust ball bearing, heavy", "ISO 104", Coded("513", kThrust513), thrust));
    all.push_back(Bearing("bearing-thrust-miniature", "Thrust ball bearing, miniature", "ISO 104", WithNames(kThrustMiniature), thrust));
}

void AddRollers(Families& all) {
    const auto plain = [](const RowValues& v, double) { return bearings::PlainInnerRollers(SizeOf(v)); };
    // Cylindrical rollers have the sizes of the ball bearings from a bore of 20 mm.
    all.push_back(Bearing("bearing-nu-2", "Roller bearing NU, medium", "ISO 15", Coded("NU 2", Between(SizesOfSeries(BearingSeries::Ball62), 20.0, 150.0)), plain));
    all.push_back(Bearing("bearing-nu-3", "Roller bearing NU, heavy", "ISO 15", Coded("NU 3", Between(SizesOfSeries(BearingSeries::Ball63), 20.0, 120.0)), plain));
    all.push_back(Bearing("bearing-nu-22", "Roller bearing NU, wide", "ISO 15", Coded("NU 22", kSpherical22), plain));
    const auto spherical = [](const RowValues& v, double) { return bearings::SphericalRollers(SizeOf(v)); };
    all.push_back(Bearing("bearing-222", "Spherical roller bearing", "ISO 15", Coded("222", kSpherical22), spherical));
    all.push_back(Bearing("bearing-223", "Spherical roller bearing, heavy", "ISO 15", Coded("223", kSpherical23), spherical));
    const auto tapered = [](const RowValues& v, double) { return bearings::TaperedRollers(SizeOf(v), v[3], v[4]); };
    all.push_back(Bearing("bearing-tapered", "Tapered roller bearing", "ISO 355", WithNames(kTapered), tapered));
    auto inch = Bearing("bearing-tapered-inch", "Tapered roller bearing", "ABMA 19.2", WithNames(kTaperedInch), tapered, true);
    for (auto& size : inch.sizes) {
        size.note = InchNote({size.values[0] / kMmPerInch, size.values[1] / kMmPerInch, size.values[2] / kMmPerInch});
    }
    all.push_back(std::move(inch));
}

} // namespace

Families RollingBearings() {
    Families all;
    AddDeepGroove(all);
    AddOtherBalls(all);
    AddRollers(all);
    return all;
}

} // namespace spark3d::generators::tables
