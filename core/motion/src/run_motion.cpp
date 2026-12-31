#include "spark3d/motion/run_motion.hpp"

#include "spark3d/motion/motion_engine.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace spark3d::motion {

namespace {

std::string Number(double value) {
    char text[32];
    std::snprintf(text, sizeof text, "%.*f", std::abs(value) >= 100.0 ? 0 : std::abs(value) >= 1.0 ? 1 : 3, value);
    return text;
}

std::string Quoted(const std::string& text) {
    std::string out = "\"";
    // A spreadsheet must not take a name for a formula.
    out += !text.empty() && std::string_view("=+-@\t\r").find(text.front()) != std::string_view::npos ? "'" : "";
    for (const char c : text) {
        out += c == '"' ? "\"\"" : std::string(1, c);
    }
    return out + '"';
}

/// The number of the moment with the largest value, whatever its sign
std::size_t Peak(const std::vector<double>& values) {
    const auto found = std::max_element(values.begin(), values.end(), [](double a, double b) { return std::abs(a) < std::abs(b); });
    return static_cast<std::size_t>(found - values.begin());
}

} // namespace

const Moment& MotionResult::At(double seconds) const {
    const auto index = static_cast<long>(std::lround(std::max(0.0, seconds) * kPicturesPerSecond));
    return moments[std::min(static_cast<std::size_t>(index), moments.size() - 1)];
}

kernel::Result<MotionResult> RunMotion(StudyScene model, double seconds, const std::function<bool(double)>& goOn) {
    using Out = kernel::Result<MotionResult>;
    auto engine = MakeMotionEngine(model.scene);
    if (!engine) {
        return Out::Failure(engine.error);
    }
    MotionResult out;
    out.model = std::move(model);
    const int count = std::max(1, static_cast<int>(std::lround(seconds * MotionResult::kPicturesPerSecond)));
    out.moments.reserve(static_cast<std::size_t>(count) + 1);
    out.moments.push_back(engine.value->Now());
    for (int i = 1; i <= count; ++i) {
        if (goOn && !goOn(static_cast<double>(i - 1) / count)) {
            out.isWhole = false;
            break;
        }
        if (const auto done = engine.value->Advance(1.0 / MotionResult::kPicturesPerSecond); !done) {
            return Out::Failure(done.error + " (after " + Number(out.moments.back().seconds) + " s)");
        }
        out.moments.push_back(engine.value->Now());
    }
    if (out.moments.size() > 1) { // Nothing has been worked out at the very beginning. The joints carry about the same right after it.
        const auto& next = out.moments[1];
        auto& first = out.moments.front();
        for (std::size_t i = 0; i < first.holds.size(); ++i) {
            first.holds[i].newton = next.holds[i].newton;
            first.holds[i].newtonMeter = next.holds[i].newtonMeter;
        }
        for (std::size_t i = 0; i < first.bodies.size(); ++i) {
            first.bodies[i].acceleration = next.bodies[i].acceleration;
        }
        first.motors = next.motors;
    }
    return Out::Success(std::move(out));
}

std::vector<Curve> CurvesOf(const MotionResult& result) {
    std::vector<Curve> out;
    const auto add = [&](Curve::Of of, std::size_t number, const std::string& what, const std::string& name, const char* unit, const auto& read) {
        Curve curve{of, number, what + " of " + name, unit, {}};
        curve.values.reserve(result.moments.size());
        for (const auto& moment : result.moments) {
            curve.values.push_back(read(moment));
        }
        const auto [least, most] = std::minmax_element(curve.values.begin(), curve.values.end());
        if (*most - *least > 1.0e-9 || std::abs(*most) > 1.0e-6) {
            out.push_back(std::move(curve));
        }
    };
    const auto& model = result.model;
    const Vec3 up = Length(model.scene.gravity) > 0.0 ? Unit(model.scene.gravity) * -1.0 : Vec3{0.0, 0.0, 1.0};
    for (std::size_t i = 0; i < model.parts.size(); ++i) {
        if (model.scene.bodies[i].fixed) {
            continue;
        }
        const auto& name = model.parts[i].name;
        const double start = Dot(result.moments.front().bodies[i].center, up);
        add(Curve::Of::Height, i, "Rise", name, "mm", [&](const Moment& m) { return Dot(m.bodies[i].center, up) - start; });
        add(Curve::Of::Speed, i, "Speed", name, "mm/s", [&](const Moment& m) { return Length(m.bodies[i].velocity); });
        add(Curve::Of::Acceleration, i, "Acceleration", name, "m/s²", [&](const Moment& m) { return Length(m.bodies[i].acceleration) / 1000.0; });
        add(Curve::Of::Turning, i, "Turning speed", name, "rpm", [&](const Moment& m) { return Length(m.bodies[i].spin) / 6.0; });
    }
    for (std::size_t i = 0; i < model.joints.size(); ++i) {
        const auto& name = model.joints[i].name;
        const auto& hold = model.scene.holds[i];
        add(Curve::Of::JointForce, i, "Force", name, "N", [&](const Moment& m) { return m.holds[i].newton; });
        add(Curve::Of::JointMoment, i, "Moment", name, "N·m", [&](const Moment& m) { return m.holds[i].newtonMeter; });
        if (!hold.held[5] && hold.held[3] && hold.held[4]) {
            add(Curve::Of::JointTurn, i, "Turn", name, "°", [&](const Moment& m) { return m.holds[i].turn; });
        }
        if (!hold.held[2] && hold.held[0] && hold.held[1]) {
            add(Curve::Of::JointSlide, i, "Slide", name, "mm", [&](const Moment& m) { return m.holds[i].slide; });
        }
    }
    for (std::size_t i = 0; i < model.motors.size(); ++i) {
        const auto& d = model.motors[i];
        add(Curve::Of::MotorEffort, i, d.slides ? "Force" : "Torque", d.name, d.slides ? "N" : "N·m", [&](const Moment& m) { return m.motors[i].effort; });
        add(Curve::Of::MotorPower, i, "Power", d.name, "W", [&](const Moment& m) { return m.motors[i].watt; });
    }
    for (std::size_t i = 0; i < model.springs.size(); ++i) {
        add(Curve::Of::SpringForce, i, "Force", model.springs[i].name, "N", [&](const Moment& m) { return m.springs[i]; });
    }
    return out;
}

std::string ToCsv(const MotionResult& result, const std::vector<Curve>& curves) {
    std::string out = "\"Time (s)\"";
    for (const auto& curve : curves) {
        out += ',' + Quoted(curve.name + " (" + curve.unit + ")");
    }
    out += '\n';
    for (std::size_t i = 0; i < result.moments.size(); ++i) {
        char text[32];
        std::snprintf(text, sizeof text, "%.4f", result.moments[i].seconds);
        out += text;
        for (const auto& curve : curves) {
            std::snprintf(text, sizeof text, ",%.6g", curve.values[i]);
            out += text;
        }
        out += '\n';
    }
    return out;
}

std::vector<std::string> InWords(const MotionResult& result) {
    std::vector<std::string> out;
    const auto curves = CurvesOf(result);
    const auto largest = [&](Curve::Of of) {
        const Curve* best = nullptr;
        for (const auto& curve : curves) {
            if (curve.of == of && (!best || std::abs(curve.values[Peak(curve.values)]) > std::abs(best->values[Peak(best->values)]))) {
                best = &curve;
            }
        }
        return best;
    };
    const auto at = [&](std::size_t moment) { return Number(result.moments[moment].seconds) + " s"; };
    if (const auto* force = largest(Curve::Of::JointForce)) {
        const auto peak = Peak(force->values);
        out.push_back(result.model.joints[force->number].name + " carries the most: " + Number(force->values[peak]) + " N, at " + at(peak) + ".");
    }
    if (const auto* moment = largest(Curve::Of::JointMoment); moment && moment->values[Peak(moment->values)] > 0.001) {
        const auto peak = Peak(moment->values);
        out.push_back("The largest moment is " + Number(moment->values[peak]) + " N·m in " + result.model.joints[moment->number].name + ", at " + at(peak) + ".");
    }
    for (const auto& curve : curves) {
        if (curve.of != Curve::Of::MotorEffort) {
            continue;
        }
        const auto peak = Peak(curve.values);
        std::string text = result.model.motors[curve.number].name + " needs up to " + Number(std::abs(curve.values[peak])) + ' ' + curve.unit;
        const auto power = std::find_if(curves.begin(), curves.end(), [&](const auto& c) { return c.of == Curve::Of::MotorPower && c.number == curve.number; });
        if (power != curves.end()) {
            text += " and " + Number(std::abs(power->values[Peak(power->values)])) + " W";
        }
        out.push_back(text + ".");
    }
    if (const auto* speed = largest(Curve::Of::Speed)) {
        const auto peak = Peak(speed->values);
        out.push_back(result.model.parts[speed->number].name + " moves the fastest: " + Number(speed->values[peak] / 1000.0) + " m/s, at " + at(peak) + ".");
    }
    if (out.empty()) {
        out.push_back("Nothing moves. Add a motor, or release a joint in the settings of the study.");
    }
    return out;
}

} // namespace spark3d::motion
