#include "spark3d/bim/sun_position.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::bim {

namespace {

constexpr double kDegree = std::numbers::pi / 180.0;

double Sin(double degrees) { return std::sin(degrees * kDegree); }
double Cos(double degrees) { return std::cos(degrees * kDegree); }

/// From 0 to 360
double Turned(double degrees) {
    const double rest = std::fmod(degrees, 360.0);
    return rest < 0.0 ? rest + 360.0 : rest;
}

/// The Julian day at midnight, in the calendar of today
double JulianDay(int year, int month, int day) {
    if (month <= 2) {
        year -= 1;
        month += 12;
    }
    const int century = year / 100;
    return std::floor(365.25 * (year + 4716)) + std::floor(30.6001 * (month + 1)) + day + 2 - century + century / 4 - 1524.5;
}

/// How much higher the air makes the sun seem, in degrees
double Refraction(double height) {
    if (height > 85.0) {
        return 0.0;
    }
    const double tangent = std::tan(height * kDegree);
    if (height > 5.0) {
        return (58.1 / tangent - 0.07 / std::pow(tangent, 3) + 0.000086 / std::pow(tangent, 5)) / 3600.0;
    }
    if (height > -0.575) {
        return (1735.0 + height * (-518.2 + height * (103.4 + height * (-12.79 + height * 0.711)))) / 3600.0;
    }
    return -20.772 / tangent / 3600.0;
}

} // namespace

bool IsPossible(const SitePlace& place) noexcept {
    return std::abs(place.latitude) <= 90.0 && std::abs(place.longitude) <= 180.0 && std::abs(place.north) <= 360.0;
}

SunAngles SunAt(const SitePlace& place, const SunMoment& moment) noexcept {
    const double utc = moment.hour - moment.zone;
    const double century = (JulianDay(moment.year, moment.month, moment.day) + utc / 24.0 - 2451545.0) / 36525.0;

    const double meanLongitude = Turned(280.46646 + century * (36000.76983 + century * 0.0003032));
    const double anomaly = 357.52911 + century * (35999.05029 - 0.0001537 * century);
    const double eccentricity = 0.016708634 - century * (0.000042037 + 0.0000001267 * century);
    const double center = Sin(anomaly) * (1.914602 - century * (0.004817 + 0.000014 * century)) + Sin(2.0 * anomaly) * (0.019993 - 0.000101 * century) +
                          Sin(3.0 * anomaly) * 0.000289;
    const double node = 125.04 - 1934.136 * century;
    const double longitude = meanLongitude + center - 0.00569 - 0.00478 * Sin(node);
    const double tilt = 23.0 + (26.0 + (21.448 - century * (46.815 + century * (0.00059 - century * 0.001813))) / 60.0) / 60.0 + 0.00256 * Cos(node);
    const double declination = std::asin(std::clamp(Sin(tilt) * Sin(longitude), -1.0, 1.0)) / kDegree;

    // How far a sundial is ahead of the clocks, in minutes
    const double y = std::pow(std::tan(0.5 * tilt * kDegree), 2);
    const double ahead = 4.0 / kDegree *
                         (y * Sin(2.0 * meanLongitude) - 2.0 * eccentricity * Sin(anomaly) + 4.0 * eccentricity * y * Sin(anomaly) * Cos(2.0 * meanLongitude) -
                          0.5 * y * y * Sin(4.0 * meanLongitude) - 1.25 * eccentricity * eccentricity * Sin(2.0 * anomaly));
    const double hourAngle = Turned((utc * 60.0 + ahead + 4.0 * place.longitude) / 4.0) - 180.0;

    // Toward the east, the north and up
    const double east = -Cos(declination) * Sin(hourAngle);
    const double north = Cos(place.latitude) * Sin(declination) - Sin(place.latitude) * Cos(declination) * Cos(hourAngle);
    const double up = Sin(place.latitude) * Sin(declination) + Cos(place.latitude) * Cos(declination) * Cos(hourAngle);
    const double height = std::asin(std::clamp(up, -1.0, 1.0)) / kDegree;
    return {height + Refraction(height), Turned(std::atan2(east, north) / kDegree)};
}

double SunFromY(const SitePlace& place, const SunAngles& sun) noexcept {
    return Turned(place.north + sun.azimuth);
}

} // namespace spark3d::bim
