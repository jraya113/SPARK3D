#include "spark3d/aircraft/mass_items.hpp"

#include <cmath>

namespace spark3d::aircraft {

kernel::Result<MassSum> AddMasses(const std::vector<MassItem>& items) {
    using Out = kernel::Result<MassSum>;
    MassSum sum;
    for (const MassItem& item : items) {
        if (!(item.massKg >= 0.0) || !std::isfinite(item.massKg) || !(item.size.x >= 0.0) || !(item.size.y >= 0.0) ||
            !(item.size.z >= 0.0)) {
            return Out::Failure("The mass and the size of \"" + item.name + "\" can't be negative");
        }
        sum.massKg += item.massKg;
        sum.centerOfGravity.x += item.massKg * item.at.x;
        sum.centerOfGravity.y += item.massKg * item.at.y;
        sum.centerOfGravity.z += item.massKg * item.at.z;
    }
    if (!(sum.massKg > 0.0)) {
        return Out::Failure("The aircraft needs parts that weigh something");
    }
    sum.centerOfGravity.x /= sum.massKg;
    sum.centerOfGravity.y /= sum.massKg;
    sum.centerOfGravity.z /= sum.massKg;
    for (const MassItem& item : items) {
        const double x = item.at.x - sum.centerOfGravity.x;
        const double y = item.at.y - sum.centerOfGravity.y;
        const double z = item.at.z - sum.centerOfGravity.z;
        const double xx = x * x + item.size.x * item.size.x / 12.0; // Mean of x^2 over the box
        const double yy = y * y + item.size.y * item.size.y / 12.0;
        const double zz = z * z + item.size.z * item.size.z / 12.0;
        const double kg = item.massKg * 1.0e-6; // From mm^2 to m^2
        sum.inertia.xx += kg * (yy + zz);
        sum.inertia.yy += kg * (xx + zz);
        sum.inertia.zz += kg * (xx + yy);
        sum.inertia.xz += kg * x * z;
    }
    return Out::Success(sum);
}

} // namespace spark3d::aircraft
