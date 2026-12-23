#include "air_system.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <vector>

namespace spark3d::simulation {

namespace {

double Dot(const std::vector<double>& a, const std::vector<double>& b) { return std::inner_product(a.begin(), a.end(), b.begin(), 0.0); }

} // namespace

AirSystem::AirSystem(const std::array<std::size_t, 3>& count)
    : count_(count), step_{1, count[0], count[0] * count[1]}, size_(count[0] * count[1] * count[2]) {
    const std::size_t all = size_ + 2 * step_[2];
    middle.resize(all);
    right.resize(all);
    x_.resize(all);
    inverse_.resize(all);
    for (std::size_t a = 0; a < 3; ++a) {
        low[a].resize(all);
        high[a].resize(all);
    }
    Clear();
}

void AirSystem::Clear() {
    std::fill(middle.begin(), middle.end(), 1.0);
    std::fill(right.begin(), right.end(), 0.0);
    for (std::size_t a = 0; a < 3; ++a) {
        std::fill(low[a].begin(), low[a].end(), 0.0);
        std::fill(high[a].begin(), high[a].end(), 0.0);
    }
}

void AirSystem::Load(const std::vector<double>& x) {
    std::fill(x_.begin(), x_.end(), 0.0);
    std::copy(x.begin(), x.end(), x_.begin() + static_cast<std::ptrdiff_t>(step_[2]));
}

void AirSystem::Store(std::vector<double>& x) const {
    const auto from = x_.begin() + static_cast<std::ptrdiff_t>(step_[2]);
    std::copy(from, from + static_cast<std::ptrdiff_t>(size_), x.begin());
}

void AirSystem::Sweep(std::vector<double>& x, int times) {
    Load(x);
    std::vector<double> factor;
    std::vector<double> part;
    for (int time = 0; time < times; ++time) {
        for (std::size_t a = 0; a < 3; ++a) {
            const std::size_t b = (a + 1) % 3;
            const std::size_t c = (a + 2) % 3;
            factor.assign(count_[a], 0.0);
            part.assign(count_[a], 0.0);
            for (std::size_t k = 0; k < count_[c]; ++k) {
                for (std::size_t j = 0; j < count_[b]; ++j) {
                    const std::size_t start = step_[2] + k * step_[c] + j * step_[b];
                    double lastFactor = 0.0;
                    double lastPart = 0.0;
                    for (std::size_t i = 0; i < count_[a]; ++i) {
                        const std::size_t at = start + i * step_[a];
                        const double known = right[at] + low[b][at] * x_[at - step_[b]] + high[b][at] * x_[at + step_[b]] +
                                             low[c][at] * x_[at - step_[c]] + high[c][at] * x_[at + step_[c]];
                        const double inverse = 1.0 / (middle[at] - low[a][at] * lastFactor);
                        lastPart = (known + low[a][at] * lastPart) * inverse;
                        lastFactor = high[a][at] * inverse;
                        factor[i] = lastFactor;
                        part[i] = lastPart;
                    }
                    double next = 0.0;
                    for (std::size_t i = count_[a]; i-- > 0;) {
                        next = part[i] + factor[i] * next;
                        x_[start + i * step_[a]] = next;
                    }
                }
            }
        }
    }
    Store(x);
}

void AirSystem::Factor(double modified) {
    std::fill(inverse_.begin(), inverse_.end(), 0.0);
    for (std::size_t at = step_[2]; at < step_[2] + size_; ++at) {
        double d = middle[at];
        for (std::size_t a = 0; a < 3; ++a) {
            const std::size_t before = at - step_[a];
            // What the factors leave out is taken from the diagonal, which carries slow changes over many cells.
            const double left = high[(a + 1) % 3][before] + high[(a + 2) % 3][before];
            d -= low[a][at] * (high[a][before] + modified * left) * inverse_[before];
        }
        inverse_[at] = 1.0 / (d > 1.0e-3 * middle[at] ? d : middle[at]);
    }
}

void AirSystem::Precondition(const std::vector<double>& r, std::vector<double>& z) const {
    const std::size_t first = step_[2];
    const std::size_t last = first + size_;
    const std::size_t row = step_[1];
    const std::size_t layer = step_[2];
    for (std::size_t at = first; at < last; ++at) {
        z[at] = (r[at] + low[0][at] * z[at - 1] + low[1][at] * z[at - row] + low[2][at] * z[at - layer]) * inverse_[at];
    }
    for (std::size_t at = last; at-- > first;) {
        z[at] += (high[0][at] * z[at + 1] + high[1][at] * z[at + row] + high[2][at] * z[at + layer]) * inverse_[at];
    }
}

void AirSystem::Multiply(const std::vector<double>& x, std::vector<double>& out) const {
    const std::size_t row = step_[1];
    const std::size_t layer = step_[2];
    for (std::size_t at = layer; at < layer + size_; ++at) {
        out[at] = middle[at] * x[at] - low[0][at] * x[at - 1] - high[0][at] * x[at + 1] - low[1][at] * x[at - row] -
                  high[1][at] * x[at + row] - low[2][at] * x[at - layer] - high[2][at] * x[at + layer];
    }
}

int AirSystem::SolveSymmetric(std::vector<double>& x, double reduction, int most) {
    Load(x);
    Factor(0.95);
    std::vector<double> r(x_.size(), 0.0);
    std::vector<double> z(x_.size(), 0.0);
    std::vector<double> q(x_.size(), 0.0);
    Multiply(x_, r);
    for (std::size_t at = step_[2]; at < step_[2] + size_; ++at) {
        r[at] = right[at] - r[at];
    }
    const double enough = reduction * reduction * Dot(r, r);
    if (!(enough > 0.0)) {
        return 0;
    }
    Precondition(r, z);
    std::vector<double> p = z;
    double rz = Dot(r, z);
    int done = 0;
    while (done < most) {
        ++done;
        Multiply(p, q);
        const double pq = Dot(p, q);
        if (!(pq > 0.0)) {
            break;
        }
        const double step = rz / pq;
        for (std::size_t i = 0; i < r.size(); ++i) {
            x_[i] += step * p[i];
            r[i] -= step * q[i];
        }
        if (Dot(r, r) <= enough) {
            break;
        }
        Precondition(r, z);
        const double next = Dot(r, z);
        const double turn = next / rz;
        rz = next;
        for (std::size_t i = 0; i < r.size(); ++i) {
            p[i] = z[i] + turn * p[i];
        }
    }
    Store(x);
    return done;
}

int AirSystem::Solve(std::vector<double>& x, double reduction, int most) {
    Load(x);
    Factor(0.0);
    const std::size_t all = x_.size();
    std::vector<double> r(all, 0.0);
    Multiply(x_, r);
    for (std::size_t at = step_[2]; at < step_[2] + size_; ++at) {
        r[at] = right[at] - r[at];
    }
    const double enough = reduction * reduction * Dot(r, r);
    if (!(enough > 0.0)) {
        return 0;
    }
    const std::vector<double> first = r;
    std::vector<double> p(all, 0.0);
    std::vector<double> v(all, 0.0);
    std::vector<double> y(all, 0.0);
    std::vector<double> z(all, 0.0);
    std::vector<double> t(all, 0.0);
    double rho = 1.0;
    double alpha = 1.0;
    double omega = 1.0;
    int done = 0;
    while (done < most) {
        ++done;
        const double next = Dot(first, r);
        if (std::abs(next) < 1.0e-300) {
            break;
        }
        const double beta = next / rho * alpha / omega;
        rho = next;
        for (std::size_t i = 0; i < all; ++i) {
            p[i] = r[i] + beta * (p[i] - omega * v[i]);
        }
        Precondition(p, y);
        Multiply(y, v);
        const double fv = Dot(first, v);
        if (std::abs(fv) < 1.0e-300) {
            break;
        }
        alpha = rho / fv;
        for (std::size_t i = 0; i < all; ++i) {
            x_[i] += alpha * y[i];
            r[i] -= alpha * v[i];
        }
        if (Dot(r, r) <= enough) {
            break;
        }
        Precondition(r, z);
        Multiply(z, t);
        const double tt = Dot(t, t);
        if (!(tt > 0.0)) {
            break;
        }
        omega = Dot(t, r) / tt;
        for (std::size_t i = 0; i < all; ++i) {
            x_[i] += omega * z[i];
            r[i] -= omega * t[i];
        }
        if (Dot(r, r) <= enough || omega == 0.0) {
            break;
        }
    }
    Store(x);
    return done;
}

} // namespace spark3d::simulation
