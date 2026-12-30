#pragma once

/// Where the sun stands, for shadows and for the sun that shines into rooms
namespace spark3d::bim {

/// Where a building is on the earth
struct SitePlace {
    double latitude = 0.0;  // In degrees, north is positive
    double longitude = 0.0; // East is positive
    double north = 0.0;     // From the Y axis clockwise to true north, in degrees

    bool operator==(const SitePlace&) const = default;
};
[[nodiscard]] bool IsPossible(const SitePlace& place) noexcept;

/// A moment on the clocks of a place
struct SunMoment {
    int year = 2027;
    int month = 6;
    int day = 21;
    double hour = 12.0; // With minutes as a part of it
    double zone = 0.0;  // How many hours these clocks are ahead of UTC, with summer time

    bool operator==(const SunMoment&) const = default;
};

struct SunAngles {
    double height = 0.0;  // Above the horizon, in degrees, as one sees it through the air. Negative at night
    double azimuth = 0.0; // From true north clockwise
};

/// After the equations of the NOAA solar calculator, right to about 0.02 degrees from 1950 to 2050
[[nodiscard]] SunAngles SunAt(const SitePlace& place, const SunMoment& moment) noexcept;

/// From the Y axis of the building clockwise to the sun, in degrees from 0 to 360
[[nodiscard]] double SunFromY(const SitePlace& place, const SunAngles& sun) noexcept;

} // namespace spark3d::bim
