#include "spark3d/flight/flight_engine.hpp"

#include <FGFDMExec.h>
#include <initialization/FGInitialCondition.h>
#include <input_output/FGLog.h>
#include <input_output/FGPropertyManager.h>
#include <models/FGAuxiliary.h>
#include <models/FGMassBalance.h>
#include <models/FGPropagate.h>
#include <models/atmosphere/FGWinds.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <locale>
#include <numbers>
#include <random>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace spark3d::flight {

namespace {

namespace fs = std::filesystem;
using kernel::Result;
using kernel::Vec3;

constexpr double kMetersPerFoot = 0.3048;
constexpr double kMetersPerInch = 0.0254;
constexpr double kNewtonsPerPound = 4.4482216152605;
constexpr double kKilogramsPerPound = 0.45359237;
constexpr double kKilogramsPerSlug = kNewtonsPerPound / kMetersPerFoot;
constexpr const char* kForce = "external_reactions/outside-force/";
constexpr const char* kMoment = "external_reactions/outside-moment/";

/// Keeps JSBSim from writing to the console, and collects what went wrong.
class Listener : public JSBSim::FGLogger {
public:
    void Message(const std::string& message) override {
        if (log_level >= JSBSim::LogLevel::ERROR && log_level != JSBSim::LogLevel::STDOUT) {
            problems += message;
        }
    }
    std::string problems;
};

/// JSBSim has one listener per thread, so it is only replaced while SPARK3D calls JSBSim.
class Listening {
public:
    explicit Listening(std::shared_ptr<Listener> listener) : before_(JSBSim::GetLogger()) {
        listener->problems.clear();
        JSBSim::SetLogger(std::move(listener));
    }
    ~Listening() { JSBSim::SetLogger(before_); }
    Listening(const Listening&) = delete;
    Listening& operator=(const Listening&) = delete;

private:
    JSBSim::FGLogger_ptr before_;
};

/// JSBSim only reads files, so the description goes through a folder that is deleted right after.
class TemporaryFolder {
public:
    TemporaryFolder() {
        static std::atomic<unsigned> count{0};
        std::random_device random;
        std::error_code error;
        const fs::path parent = fs::temp_directory_path(error);
        for (int i = 0; i < 10 && !error && path.empty(); ++i) {
            const fs::path folder =
                parent / ("spark3d-flight-" + std::to_string(random()) + "-" + std::to_string(count++));
            if (fs::create_directory(folder, error)) {
                path = folder;
            }
        }
    }
    ~TemporaryFolder() {
        if (!path.empty()) {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;

    bool Write(const std::string& name, const std::string& text) const {
        std::ofstream file(path / (name + ".xml"), std::ios::binary);
        file << text;
        file.close();
        return !file.fail();
    }
    fs::path path;
};

SGPath ToJsbsim(const fs::path& path) {
    const std::u8string text = path.generic_u8string();
    return SGPath::fromUtf8(std::string(text.begin(), text.end()));
}

bool IsFinite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

/// JSBSim's structural axes point backwards, right and up.
std::string Location(const char* tag, const std::string& name, const Vec3& at) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    out << '<' << tag << " name=\"" << name << "\" unit=\"M\"><x>" << -at.x << "</x><y>" << -at.y << "</y><z>" << at.z
        << "</z></" << tag << '>';
    return out.str();
}

std::string Describe(const Vehicle& vehicle) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    out << "<?xml version=\"1.0\"?>\n<fdm_config name=\"vehicle\" version=\"2.0\" release=\"ALPHA\">\n"
        << "<metrics><wingarea unit=\"M2\">" << vehicle.wingAreaM2 << "</wingarea><wingspan unit=\"M\">"
        << vehicle.wingSpanM << "</wingspan><chord unit=\"M\">" << vehicle.chordM << "</chord>"
        << Location("location", "AERORP", vehicle.aerodynamicCenter)
        << Location("location", "EYEPOINT", vehicle.centerOfGravity) << Location("location", "VRP", {})
        << "</metrics>\n"
        << "<mass_balance negated_crossproduct_inertia=\"true\"><ixx unit=\"KG*M2\">" << vehicle.inertia.xx
        << "</ixx><iyy unit=\"KG*M2\">" << vehicle.inertia.yy << "</iyy><izz unit=\"KG*M2\">" << vehicle.inertia.zz
        << "</izz><ixz unit=\"KG*M2\">" << vehicle.inertia.xz << "</ixz><emptywt unit=\"KG\">" << vehicle.massKg
        << "</emptywt>" << Location("location", "CG", vehicle.centerOfGravity);
    for (std::size_t i = 0; i < vehicle.pointMasses.size(); ++i) {
        const std::string name = "mass-" + std::to_string(i);
        out << "<pointmass name=\"" << name << "\"><weight unit=\"KG\">" << vehicle.pointMasses[i].massKg << "</weight>"
            << Location("location", name, vehicle.pointMasses[i].at) << "</pointmass>";
    }
    out << "</mass_balance>\n<ground_reactions>" << vehicle.groundReactions << "</ground_reactions>\n"
        << "<external_reactions><force name=\"outside-force\" frame=\"BODY\">"
        << Location("location", "outside-force", vehicle.centerOfGravity)
        << "<direction><x>1</x><y>0</y><z>0</z></direction></force><moment name=\"outside-moment\" frame=\"BODY\">"
        << "<direction><x>1</x><y>0</y><z>0</z></direction></moment></external_reactions>\n";
    if (!vehicle.propulsion.empty()) {
        out << "<propulsion>" << vehicle.propulsion << "</propulsion>\n";
    }
    if (!vehicle.flightControl.empty()) {
        out << "<flight_control name=\"controls\">" << vehicle.flightControl << "</flight_control>\n";
    }
    out << "<aerodynamics>" << vehicle.aerodynamics << "</aerodynamics>\n</fdm_config>\n";
    return out.str();
}

std::string Problem(const Vehicle& vehicle, double stepSeconds) {
    const auto positive = [](double value) { return value > 0.0 && std::isfinite(value); };
    if (!(stepSeconds >= 1.0e-5 && stepSeconds <= 0.1)) {
        return "A step of the flight must be between 0.00001 and 0.1 seconds";
    }
    if (!positive(vehicle.wingAreaM2) || !positive(vehicle.wingSpanM) || !positive(vehicle.chordM)) {
        return "The vehicle needs a reference area, span and chord";
    }
    if (!positive(vehicle.massKg)) {
        return "The vehicle needs a mass";
    }
    const Inertia& i = vehicle.inertia;
    if (!positive(i.xx) || !positive(i.yy) || !positive(i.zz) || !(i.xx * i.zz > i.xz * i.xz)) {
        return "The vehicle needs moments of inertia larger than 0";
    }
    if (!IsFinite(vehicle.centerOfGravity) || !IsFinite(vehicle.aerodynamicCenter)) {
        return "The vehicle has an invalid position";
    }
    for (const PointMass& mass : vehicle.pointMasses) {
        if (!(mass.massKg >= 0.0) || !std::isfinite(mass.massKg) || !IsFinite(mass.at)) {
            return "A mass in the vehicle is invalid";
        }
    }
    for (const auto& [name, text] : vehicle.engineFiles) {
        if (name.empty() || name.find_first_of("/\\:.") != std::string::npos) {
            return "The engine file name \"" + name + "\" is invalid";
        }
    }
    return {};
}

using Matrix = std::array<std::array<double, 3>, 3>;

/// JSBSim's body axes point forward, right and down, and its world axes north, east and down. Turning
/// both to left/west and up changes the sign of every element that mixes X with Y or Z.
Matrix ToVehicleAxes(const JSBSim::FGMatrix33& m) {
    Matrix out{};
    for (unsigned r = 0; r < 3; ++r) {
        for (unsigned c = 0; c < 3; ++c) {
            out[r][c] = ((r == 0) == (c == 0) ? 1.0 : -1.0) * m(r + 1, c + 1);
        }
    }
    return out;
}

Vec3 Flip(const JSBSim::FGColumnVector3& v, double scale) { return {scale * v(1), -scale * v(2), -scale * v(3)}; }

Quaternion ToQuaternion(const Matrix& m) {
    Quaternion q;
    const double trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0.0) {
        const double s = 2.0 * std::sqrt(1.0 + trace);
        q = {0.25 * s, (m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s};
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const double s = 2.0 * std::sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]);
        q = {(m[2][1] - m[1][2]) / s, 0.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s};
    } else if (m[1][1] > m[2][2]) {
        const double s = 2.0 * std::sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]);
        q = {(m[0][2] - m[2][0]) / s, (m[0][1] + m[1][0]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s};
    } else {
        const double s = 2.0 * std::sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]);
        q = {(m[1][0] - m[0][1]) / s, (m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s};
    }
    return q;
}

} // namespace

struct FlightEngine::Impl {
    std::shared_ptr<Listener> listener = std::make_shared<Listener>();
    std::unique_ptr<JSBSim::FGFDMExec> jsbsim;
    std::size_t pointMasses = 0;
    double stepSeconds = 0.0;
    bool started = false;
    // The world stays where the flight started, although the earth is round and turns.
    JSBSim::FGMatrix33 earthToWorld;
    JSBSim::FGColumnVector3 origin;

    ~Impl() {
        const Listening quiet(listener);
        jsbsim.reset();
    }

    /// Runs a call into JSBSim. Returns what went wrong, or nothing.
    template <typename Action>
    std::string Try(std::string_view what, Action&& action) {
        const Listening listening(listener);
        std::string problem;
        try {
            if (action()) {
                return {};
            }
        } catch (const std::exception& ex) {
            problem = ex.what();
        } catch (...) {
            // JSBSim also throws other types
        }
        if (problem.empty()) {
            problem = listener->problems;
        }
        const auto first = problem.find_first_not_of(" \n\t");
        const auto last = problem.find_last_not_of(" \n\t");
        return std::string(what) + (first == std::string::npos ? "" : ": " + problem.substr(first, last - first + 1));
    }

    SGPropertyNode* Node(const std::string& name) const { return jsbsim->GetPropertyManager()->GetNode(name, false); }

    JSBSim::FGColumnVector3 Location() const {
        const auto& at = jsbsim->GetPropagate()->GetLocation();
        return {at(1), at(2), at(3)};
    }

    FlightSample Sample() const {
        const auto propagate = jsbsim->GetPropagate();
        const auto air = jsbsim->GetAuxiliary();
        FlightSample out;
        out.time = jsbsim->GetSimTime();
        out.position = Flip(earthToWorld * (Location() - origin), kMetersPerFoot);
        out.attitude = ToQuaternion(ToVehicleAxes(earthToWorld * propagate->GetTb2ec()));
        out.velocity = Flip(earthToWorld * (propagate->GetTl2ec() * propagate->GetVel()), kMetersPerFoot);
        out.turnRate = Flip(propagate->GetPQR(), 1.0);
        out.heightAboveGround = propagate->GetDistanceAGL() * kMetersPerFoot;
        out.airspeed = air->GetVt() * kMetersPerFoot;
        out.angleOfAttack = air->Getalpha();
        out.sideslip = air->Getbeta();
        out.massKg = jsbsim->GetMassBalance()->GetMass() * kKilogramsPerSlug;
        return out;
    }

    static bool IsMeaningful(const FlightSample& sample) {
        return IsFinite(sample.position) && IsFinite(sample.velocity) && IsFinite(sample.turnRate) &&
               std::isfinite(sample.attitude.w);
    }
};

FlightEngine::FlightEngine() = default;
FlightEngine::~FlightEngine() = default;
FlightEngine::FlightEngine(FlightEngine&&) noexcept = default;
FlightEngine& FlightEngine::operator=(FlightEngine&&) noexcept = default;

Result<FlightEngine> FlightEngine::Load(const Vehicle& vehicle, double stepSeconds) {
    using Out = Result<FlightEngine>;
    if (const auto problem = Problem(vehicle, stepSeconds); !problem.empty()) {
        return Out::Failure(problem);
    }
    const TemporaryFolder folder;
    bool written = !folder.path.empty() && folder.Write("vehicle", Describe(vehicle));
    for (const auto& [name, text] : vehicle.engineFiles) {
        written = written && name != "vehicle" && folder.Write(name, text);
    }
    if (!written) {
        return Out::Failure("The description of the vehicle could not be written to the temporary folder");
    }

    FlightEngine engine;
    engine.impl_ = std::make_unique<Impl>();
    Impl& impl = *engine.impl_;
    impl.stepSeconds = stepSeconds;
    impl.pointMasses = vehicle.pointMasses.size();
    const auto problem = impl.Try("JSBSim can't use \"" + vehicle.name + "\"", [&] {
        impl.jsbsim = std::make_unique<JSBSim::FGFDMExec>();
        impl.jsbsim->SetDebugLevel(0);
        impl.jsbsim->Setdt(stepSeconds);
        const SGPath path = ToJsbsim(folder.path);
        if (!impl.jsbsim->LoadModel(path, path, path, "vehicle", false)) {
            return false;
        }
        impl.jsbsim->SetPropertyValue(std::string(kForce) + "magnitude", 1.0);
        impl.jsbsim->SetPropertyValue(std::string(kMoment) + "magnitude-lbsft", 1.0);
        return true;
    });
    if (!problem.empty()) {
        return Out::Failure(problem);
    }
    engine.SetOutsideForce({}, vehicle.centerOfGravity);
    return Out::Success(std::move(engine));
}

Result<FlightSample> FlightEngine::Start(const FlightStart& start) {
    using Out = Result<FlightSample>;
    if (!impl_) {
        return Out::Failure("No vehicle is loaded");
    }
    if (!IsFinite(start.velocity) || !IsFinite(start.turnRate) || !IsFinite(start.wind) ||
        !IsFinite({start.headingDeg, start.pitchDeg, start.rollDeg}) || !std::isfinite(start.groundHeightM)) {
        return Out::Failure("The start of the flight has an invalid value");
    }
    if (!(start.heightM >= 0.0) || !std::isfinite(start.heightM)) {
        return Out::Failure("The flight can't start below the ground");
    }
    if (!(std::abs(start.pitchDeg) <= 90.0) || !(std::abs(start.latitudeDeg) <= 90.0)) {
        return Out::Failure("The pitch and the latitude go from -90 to 90 degrees");
    }
    Impl& impl = *impl_;
    impl.started = false;
    const auto problem = impl.Try("The flight can't start", [&] {
        JSBSim::FGFDMExec& jsbsim = *impl.jsbsim;
        jsbsim.ResetToInitialConditions(JSBSim::FGFDMExec::DONT_EXECUTE_RUN_IC);
        jsbsim.Setdt(impl.stepSeconds);
        const auto ic = jsbsim.GetIC();
        ic->InitializeIC();
        ic->SetGeodLatitudeDegIC(start.latitudeDeg);
        ic->SetTerrainElevationFtIC(start.groundHeightM / kMetersPerFoot);
        ic->SetAltitudeAGLFtIC(start.heightM / kMetersPerFoot);
        // The pitch goes last: at 90 degrees, heading and roll can't be told apart any more.
        ic->SetPhiDegIC(start.rollDeg);
        ic->SetPsiDegIC(start.headingDeg);
        ic->SetThetaDegIC(start.pitchDeg);
        ic->SetVNorthFpsIC(start.velocity.x / kMetersPerFoot);
        ic->SetVEastFpsIC(-start.velocity.y / kMetersPerFoot);
        ic->SetVDownFpsIC(-start.velocity.z / kMetersPerFoot);
        ic->SetWindNEDFpsIC(start.wind.x / kMetersPerFoot, -start.wind.y / kMetersPerFoot,
                            -start.wind.z / kMetersPerFoot);
        ic->SetPRadpsIC(start.turnRate.x);
        ic->SetQRadpsIC(-start.turnRate.y);
        ic->SetRRadpsIC(-start.turnRate.z);
        return jsbsim.RunIC();
    });
    if (!problem.empty()) {
        return Out::Failure(problem);
    }
    const auto& place = impl.jsbsim->GetPropagate()->GetLocation();
    impl.earthToWorld = place.GetTec2l();
    impl.origin = {0.0, 0.0, 0.0};
    impl.origin =
        impl.Location() + place.GetTl2ec() * JSBSim::FGColumnVector3(0.0, 0.0, start.heightM / kMetersPerFoot);
    impl.started = true;
    return Out::Success(impl.Sample());
}

Result<FlightSample> FlightEngine::Step() {
    using Out = Result<FlightSample>;
    if (!impl_ || !impl_->started) {
        return Out::Failure("The flight has not started");
    }
    const auto problem = impl_->Try("The flight can't go on", [&] { return impl_->jsbsim->Run(); });
    if (!problem.empty()) {
        return Out::Failure(problem);
    }
    const FlightSample sample = impl_->Sample();
    if (!Impl::IsMeaningful(sample)) {
        return Out::Failure("The flight went out of control, and its results have no meaning any more");
    }
    return Out::Success(sample);
}

double FlightEngine::StepSeconds() const { return impl_ ? impl_->stepSeconds : 0.0; }

void FlightEngine::SetOutsideForce(const Vec3& force, const Vec3& at, const Vec3& moment) {
    if (!impl_) {
        return;
    }
    const auto set = [&](const char* group, const char* name, double value) {
        impl_->jsbsim->SetPropertyValue(std::string(group) + name, value);
    };
    set(kForce, "x", force.x / kNewtonsPerPound);
    set(kForce, "y", -force.y / kNewtonsPerPound);
    set(kForce, "z", -force.z / kNewtonsPerPound);
    set(kForce, "location-x-in", -at.x / kMetersPerInch);
    set(kForce, "location-y-in", -at.y / kMetersPerInch);
    set(kForce, "location-z-in", at.z / kMetersPerInch);
    constexpr double perPoundFoot = kNewtonsPerPound * kMetersPerFoot;
    set(kMoment, "l", moment.x / perPoundFoot);
    set(kMoment, "m", -moment.y / perPoundFoot);
    set(kMoment, "n", -moment.z / perPoundFoot);
}

void FlightEngine::SetWind(const Vec3& wind) {
    if (impl_) {
        impl_->jsbsim->GetWinds()->SetWindNED(wind.x / kMetersPerFoot, -wind.y / kMetersPerFoot,
                                              -wind.z / kMetersPerFoot);
    }
}

bool FlightEngine::SetPointMass(std::size_t index, const PointMass& mass) {
    if (!impl_ || index >= impl_->pointMasses) {
        return false;
    }
    const std::string at = "[" + std::to_string(index) + "]";
    impl_->jsbsim->SetPropertyValue("inertia/pointmass-weight-lbs" + at, mass.massKg / kKilogramsPerPound);
    impl_->jsbsim->SetPropertyValue("inertia/pointmass-location-X-inches" + at, -mass.at.x / kMetersPerInch);
    impl_->jsbsim->SetPropertyValue("inertia/pointmass-location-Y-inches" + at, -mass.at.y / kMetersPerInch);
    impl_->jsbsim->SetPropertyValue("inertia/pointmass-location-Z-inches" + at, mass.at.z / kMetersPerInch);
    return true;
}

bool FlightEngine::SetProperty(const std::string& name, double value) {
    SGPropertyNode* node = impl_ ? impl_->Node(name) : nullptr;
    return node != nullptr && node->setDoubleValue(value);
}

Result<double> FlightEngine::Property(const std::string& name) const {
    const SGPropertyNode* node = impl_ ? impl_->Node(name) : nullptr;
    if (node == nullptr) {
        return Result<double>::Failure("JSBSim has no property \"" + name + "\"");
    }
    return Result<double>::Success(node->getDoubleValue());
}

Result<Flight> Fly(FlightEngine& engine, const FlightStart& start, double seconds, double sampleSeconds,
                   const std::function<bool(FlightEngine&, const FlightSample&)>& control) {
    using Out = Result<Flight>;
    if (!(seconds > 0.0 && seconds <= 86400.0) || !(sampleSeconds > 0.0)) {
        return Out::Failure("A flight must last between 0 seconds and a day");
    }
    const auto first = engine.Start(start);
    if (!first) {
        return Out::Failure(first.error);
    }
    Flight flight;
    flight.record.push_back(first.value);
    const double step = engine.StepSeconds();
    const auto steps = static_cast<long long>(std::llround(seconds / step));
    const auto stepsPerSample = std::max(1LL, std::llround(sampleSeconds / step));
    FlightSample now = first.value;
    for (long long i = 1; i <= steps; ++i) {
        if (control && !control(engine, now)) {
            break;
        }
        const auto next = engine.Step();
        if (!next) {
            flight.problem = next.error;
            break;
        }
        now = next.value;
        if (i % stepsPerSample == 0) {
            flight.record.push_back(now);
        }
    }
    if (now.time > flight.record.back().time) {
        flight.record.push_back(now);
    }
    return Out::Success(std::move(flight));
}

} // namespace spark3d::flight
