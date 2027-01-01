#pragma once

/// Physical constants in SI units, each in one place and with its source. Changing one changes results, so never do
/// it in a refactoring. Two values for the same thing are here only because calculations already used both.
namespace spark3d::constants {

// --- Gravity, m/s2 ---

/// Standard acceleration of free fall, exact by definition (3rd CGPM, 1901; ISO 80000-3).
inline constexpr double kStandardGravity = 9.80665;
/// The same, rounded as textbooks and building codes do. Used for buildings and for vehicles on the ground.
inline constexpr double kRoundedGravity = 9.81;

// --- Earth and its air ---

/// Mean radius of the Earth in m, rounded (IUGG: 6,371,008.8 m).
inline constexpr double kEarthRadius = 6371000.0;
/// Standard pressure at sea level in Pa, exact by definition (ISO 2533, the standard atmosphere).
inline constexpr double kSeaLevelPressure = 101325.0;
/// Standard temperature at sea level in K: 15 °C (ISO 2533).
inline constexpr double kSeaLevelTemperature = 288.15;
/// Standard density of air at sea level in kg/m3 (ISO 2533).
inline constexpr double kSeaLevelAirDensity = 1.225;
/// Gas constant of dry air in J/(kg K) (ISO 2533: 287.05287).
inline constexpr double kDryAirGasConstant = 287.053;
/// The same with one digit less, as the cooling of parts uses it.
inline constexpr double kRoundedDryAirGasConstant = 287.05;

// --- Heat ---

/// 0 °C in K, exact by definition (ISO 80000-5).
inline constexpr double kZeroCelsius = 273.15;
/// Stefan-Boltzmann constant in W/(m2 K4) (CODATA 2018: 5.670374419e-8).
inline constexpr double kStefanBoltzmann = 5.670374e-8;

} // namespace spark3d::constants
