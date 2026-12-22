#include "spark3d/flight/flight_record.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::flight {

namespace {

double Mix(double a, double b, double part) { return a + (b - a) * part; }

kernel::Vec3 Mix(const kernel::Vec3& a, const kernel::Vec3& b, double part) {
    return {Mix(a.x, b.x, part), Mix(a.y, b.y, part), Mix(a.z, b.z, part)};
}

/// The same turning speed all the way, along the shorter way.
Quaternion Mix(const Quaternion& a, Quaternion b, double part) {
    double cosine = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (cosine < 0.0) {
        cosine = -cosine;
        b = {-b.w, -b.x, -b.y, -b.z};
    }
    double ofA = 1.0 - part;
    double ofB = part;
    if (cosine < 0.9999) {
        const double angle = std::acos(cosine);
        ofA = std::sin(ofA * angle) / std::sin(angle);
        ofB = std::sin(ofB * angle) / std::sin(angle);
    }
    Quaternion q{ofA * a.w + ofB * b.w, ofA * a.x + ofB * b.x, ofA * a.y + ofB * b.y, ofA * a.z + ofB * b.z};
    const double length = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return {q.w / length, q.x / length, q.y / length, q.z / length};
}

} // namespace

kernel::Vec3 Rotate(const Quaternion& q, const kernel::Vec3& v) {
    const kernel::Vec3 t{2.0 * (q.y * v.z - q.z * v.y), 2.0 * (q.z * v.x - q.x * v.z), 2.0 * (q.x * v.y - q.y * v.x)};
    return {v.x + q.w * t.x + q.y * t.z - q.z * t.y, v.y + q.w * t.y + q.z * t.x - q.x * t.z,
            v.z + q.w * t.z + q.x * t.y - q.y * t.x};
}

FlightSample SampleAt(const FlightRecord& record, double time) {
    const auto next = std::upper_bound(record.begin(), record.end(), time,
                                       [](double t, const FlightSample& sample) { return t < sample.time; });
    if (next == record.begin()) {
        return record.front();
    }
    if (next == record.end()) {
        return record.back();
    }
    const FlightSample& a = *(next - 1);
    const FlightSample& b = *next;
    const double part = (time - a.time) / (b.time - a.time);
    FlightSample out;
    out.time = time;
    out.position = Mix(a.position, b.position, part);
    out.attitude = Mix(a.attitude, b.attitude, part);
    out.velocity = Mix(a.velocity, b.velocity, part);
    out.turnRate = Mix(a.turnRate, b.turnRate, part);
    out.heightAboveGround = Mix(a.heightAboveGround, b.heightAboveGround, part);
    out.airspeed = Mix(a.airspeed, b.airspeed, part);
    out.angleOfAttack = Mix(a.angleOfAttack, b.angleOfAttack, part);
    out.sideslip = Mix(a.sideslip, b.sideslip, part);
    out.massKg = Mix(a.massKg, b.massKg, part);
    return out;
}

} // namespace spark3d::flight
