#include "constraint_equations.hpp"

#include <algorithm>
#include <numeric>
#include <utility>

namespace spark3d::assembly::solving {

Equations::Equations(std::vector<RigidPart>& parts, const std::vector<PartConstraint>& constraints,
          const std::vector<Link>& links, std::vector<int> moving, std::vector<std::size_t> used)
    : parts_(parts), constraints_(constraints), links_(links), moving_(std::move(moving)), used_(std::move(used)) {
    size_ = 1.0;
    for (const int p : moving_) {
        const auto& bounds = parts_[static_cast<std::size_t>(p)].bounds;
        size_ = std::max(size_, Length(bounds.max - bounds.min));
    }
    for (const std::size_t i : used_) {
        const auto& c = constraints_[i];
        if (IsLink(c.kind)) {
            sense_.push_back(0.0);
            continue;
        }
        sense_.push_back(WantedSense(c, Dot(Along(c, parts_), TurnBy(PlaceOf(c.b), c.second.direction))));
    }
}

std::vector<double> Equations::Residuals(bool withLimits) const {
    std::vector<double> out;
    for (std::size_t i = 0; i < used_.size(); ++i) {
        Add(i, withLimits, out);
    }
    return out;
}

Matrix Equations::Derivatives(bool withLimits) {
    Matrix out(Residuals(withLimits).size(), Unknowns());
    std::size_t row = 0;
    for (std::size_t i = 0; i < used_.size(); ++i) {
        const auto touched = PartsOf(constraints_[used_[i]], constraints_);
        std::vector<double> plus;
        std::vector<double> minus;
        Add(i, withLimits, plus);
        const std::size_t count = plus.size();
        for (std::size_t m = 0; m < moving_.size(); ++m) {
            if (std::find(touched.begin(), touched.end(), moving_[m]) == touched.end()) {
                continue;
            }
            Plane3& place = parts_[static_cast<std::size_t>(moving_[m])].place;
            const Plane3 before = place;
            for (std::size_t k = 0; k < 6; ++k) {
                constexpr double kStep = 1.0e-5;
                std::array<double, 6> x{};
                x[k] = kStep;
                place = Stepped(moving_[m], x);
                plus.clear();
                Add(i, withLimits, plus);
                place = before;
                x[k] = -kStep;
                place = Stepped(moving_[m], x);
                minus.clear();
                Add(i, withLimits, minus);
                place = before;
                for (std::size_t r = 0; r < count; ++r) {
                    out(row + r, 6 * m + k) = (plus[r] - minus[r]) / (2.0 * kStep);
                }
            }
        }
        row += count;
    }
    return out;
}

void Equations::Apply(const std::vector<double>& x) {
    for (std::size_t m = 0; m < moving_.size(); ++m) {
        std::array<double, 6> own{};
        std::copy_n(x.begin() + static_cast<std::ptrdiff_t>(6 * m), 6, own.begin());
        parts_[static_cast<std::size_t>(moving_[m])].place = Stepped(moving_[m], own);
    }
}

std::vector<Plane3> Equations::Places() const {
    std::vector<Plane3> out;
    for (const int p : moving_) {
        out.push_back(PlaceOf(p));
    }
    return out;
}

void Equations::SetPlaces(const std::vector<Plane3>& places) {
    for (std::size_t m = 0; m < moving_.size(); ++m) {
        parts_[static_cast<std::size_t>(moving_[m])].place = places[m];
    }
}

bool Equations::Settle(int iterations) {
    PartCoincident();
    double damping = 1.0e-3;
    auto residuals = Residuals();
    const auto cost = [](const std::vector<double>& r) {
        return std::inner_product(r.begin(), r.end(), r.begin(), 0.0);
    };
    for (int i = 0; i < iterations; ++i) {
        if (Largest(residuals) < kTolerance) {
            return true;
        }
        const std::size_t n = Unknowns();
        const Matrix j = Derivatives();
        Matrix normal(n, n);
        std::vector<double> gradient(n, 0.0);
        std::vector<std::size_t> filled;
        for (std::size_t r = 0; r < j.Rows(); ++r) {
            filled.clear();
            for (std::size_t c = 0; c < n; ++c) {
                if (j(r, c) != 0.0) {
                    filled.push_back(c);
                }
            }
            for (const std::size_t c : filled) {
                gradient[c] -= j(r, c) * residuals[r];
                for (const std::size_t d : filled) {
                    normal(c, d) += j(r, c) * j(r, d);
                }
            }
        }
        if (Largest(gradient) < 1.0e-13) {
            break;
        }
        bool better = false;
        while (!better && damping < 1.0e8) {
            Matrix damped = normal;
            for (std::size_t c = 0; c < n; ++c) {
                // A part would rather move than turn, as a hand would put it there. The last, short steps are exact.
                damped(c, c) += c % 6 < 3 || damping < 1.0e-6 ? damping : 100.0 * damping;
            }
            auto step = SolveSymmetric(std::move(damped), gradient);
            if (!step.empty()) {
                Shorten(step, 0.7);
                const auto before = Places();
                Apply(step);
                auto now = Residuals();
                if (cost(now) < cost(residuals)) {
                    residuals = std::move(now);
                    better = true;
                } else {
                    SetPlaces(before);
                }
            }
            damping = better ? std::max(damping * 0.1, 1.0e-9) : damping * 10.0;
        }
        if (!better) {
            break;
        }
    }
    return Largest(residuals) < kHolds;
}

void Equations::Shorten(std::vector<double>& x, double most) {
    double turn = 0.0;
    for (std::size_t m = 0; m < x.size(); m += 6) {
        turn = std::max(turn, Length({x[m + 3], x[m + 4], x[m + 5]}));
    }
    if (turn > most) {
        for (auto& value : x) {
            value *= most / turn;
        }
    }
}

void Equations::PartCoincident() {
    for (const std::size_t i : used_) {
        const auto& c = constraints_[i];
        if (c.kind != ConstraintKind::Mate || c.offset == 0.0 || c.first.form == Form::Plane || c.second.form == Form::Plane) {
            continue;
        }
        const Datum a = ToModel(PlaceOf(c.a), c.first);
        const Datum b = ToModel(PlaceOf(c.b), c.second);
        const Vec3 between = b.point - a.point;
        const Vec3 along = a.form != Form::Point ? a.direction : b.form != Form::Point ? b.direction : Vec3{};
        if (Length(between - along * Dot(between, along)) > 1.0e-6 * size_) {
            continue;
        }
        const auto part = std::find_if(moving_.begin(), moving_.end(), [&](int p) { return p == c.a || p == c.b; });
        if (part != moving_.end()) {
            const Datum& axis = a.form != Form::Point ? a : b;
            auto& origin = parts_[static_cast<std::size_t>(*part)].place.origin;
            origin = origin + (axis.xDir + Cross(axis.direction, axis.xDir)) * (1.0e-3 * size_);
        }
    }
}

void Equations::Add(std::size_t i, bool withLimits, std::vector<double>& out) const {
    const auto& c = constraints_[used_[i]];
    if (IsLink(c.kind)) {
        out.push_back(LinkResidual(c, links_[used_[i]], constraints_, parts_, size_));
        return;
    }
    AddResiduals(c, sense_[i], PlaceOf(c.a), PlaceOf(c.b), c.c < 0 ? Plane3{} : PlaceOf(c.c), size_, withLimits, out);
}

Plane3 Equations::Stepped(int part, const std::array<double, 6>& x) const {
    return Moved(PlaceOf(part), CenterOf(parts_[static_cast<std::size_t>(part)]), {x[3], x[4], x[5]},
                 Vec3{x[0], x[1], x[2]} * size_);
}

} // namespace spark3d::assembly::solving
