#include "spark3d/document/body_materials.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/kernel/measure.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::document {

namespace {

constexpr const char* kRecord = "bodyMaterials";
constexpr double kCubicMetersPerCubicMillimeter = 1.0e-9;

using Matrix = std::array<std::array<double, 3>, 3>;

/// The eigenvalues of a symmetric matrix, the smallest one first.
std::array<double, 3> Eigenvalues(const Matrix& m) {
    const double off = m[0][1] * m[0][1] + m[0][2] * m[0][2] + m[1][2] * m[1][2];
    std::array<double, 3> out{m[0][0], m[1][1], m[2][2]};
    const double mean = (out[0] + out[1] + out[2]) / 3.0;
    if (off > 1.0e-24 * mean * mean) {
        double spread = 2.0 * off;
        for (const double each : out) {
            spread += (each - mean) * (each - mean);
        }
        const double p = std::sqrt(spread / 6.0);
        Matrix b = m;
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) {
                b[i][j] = (m[i][j] - (i == j ? mean : 0.0)) / p;
            }
        }
        const double half = 0.5 * (b[0][0] * (b[1][1] * b[2][2] - b[1][2] * b[2][1]) - b[0][1] * (b[1][0] * b[2][2] - b[1][2] * b[2][0]) +
                                   b[0][2] * (b[1][0] * b[2][1] - b[1][1] * b[2][0]));
        const double angle = std::acos(std::clamp(half, -1.0, 1.0)) / 3.0;
        out[2] = mean + 2.0 * p * std::cos(angle);
        out[0] = mean + 2.0 * p * std::cos(angle + 2.0 * std::numbers::pi / 3.0);
        out[1] = 3.0 * mean - out[0] - out[2];
    }
    std::sort(out.begin(), out.end());
    return out;
}

/// Without those that follow from what a body is.
std::map<std::string, std::string> OwnMaterials(const ICommandSession& session) {
    return BodyMaterials({{kRecord, session.Record(kRecord)}});
}

/// The metal of a weld is taken to be that of the first part, unless the user has said something else.
void AddWelds(const ICommandSession& session, std::map<std::string, std::string>& all) {
    const auto features = session.ListFeatures();
    for (const auto& f : features) {
        if (f.type != FeatureType::Weld || f.outputBodyId.empty()) {
            continue;
        }
        if (const auto own = all.find(f.targetBodyId); own != all.end()) {
            all.try_emplace(f.outputBodyId, own->second);
        } else if (const auto placed = ComponentOfBody(features, f.targetBodyId); placed.component && placed.component->component) {
            const auto& properties = placed.component->component->properties;
            if (const auto material = properties.find("material"); material != properties.end() && !material->second.empty()) {
                all.try_emplace(f.outputBodyId, material->second);
            }
        }
    }
}

} // namespace

std::map<std::string, std::string> BodyMaterials(const std::map<std::string, std::string>& records) {
    std::map<std::string, std::string> out;
    const auto record = records.find(kRecord);
    if (record == records.end()) {
        return out;
    }
    const auto j = nlohmann::json::parse(record->second, nullptr, false);
    if (j.is_object()) {
        for (const auto& [body, name] : j.items()) {
            if (name.is_string() && !name.get_ref<const std::string&>().empty()) {
                out[body] = name.get<std::string>();
            }
        }
    }
    return out;
}

std::map<std::string, std::string> BodyMaterials(const ICommandSession& session) {
    auto all = OwnMaterials(session);
    for (const auto& body : FastenerBodies(session)) {
        all.try_emplace(body, kStandardPartMaterial);
    }
    AddWelds(session, all);
    return all;
}

std::set<std::string> FastenerBodies(const ICommandSession& session) {
    std::set<std::string> out;
    const auto bodies = session.ListBodies();
    for (const auto& f : session.ListFeatures()) {
        if ((f.type != FeatureType::BoltedJoint && f.type != FeatureType::Fastener) || !IsActive(f) || f.outputBodyId.empty()) {
            continue;
        }
        for (const auto& body : bodies) {
            if (body.id == f.outputBodyId || body.id.starts_with(f.outputBodyId + ".")) {
                out.insert(body.id);
            }
        }
    }
    return out;
}

CommandResult SetBodyMaterials(ICommandSession& session, const std::vector<std::string>& bodyIds, const std::string& material) {
    auto all = OwnMaterials(session);
    const auto features = session.ListFeatures();
    for (const auto& body : bodyIds) {
        if (const auto placed = ComponentOfBody(features, body); placed.component) {
            return CommandResult::Failure("Material", placed.component->name + " is a placed part. Open its file to change its material");
        }
        if (material.empty()) {
            all.erase(body);
        } else {
            all[body] = material;
        }
    }
    return session.SetRecord(kRecord, all.empty() ? std::string() : nlohmann::json(all).dump());
}

void SetBodyMaterials(std::map<std::string, std::string>& records, const std::map<std::string, std::string>& materials) {
    auto all = BodyMaterials(records);
    for (const auto& [body, name] : materials) {
        all[body] = name;
    }
    if (!all.empty()) {
        records[kRecord] = nlohmann::json(all).dump();
    }
}

kernel::Result<MassReport> MassOf(const ICommandSession& session, const std::vector<std::string>& bodyIds,
                                  const std::function<double(const std::string& bodyId)>& densityOf) {
    using Out = kernel::Result<MassReport>;
    std::vector<std::pair<double, kernel::BodyMass>> bodies; // With the mass of each
    MassReport out;
    for (const auto& id : bodyIds) {
        const auto shape = session.GetBodyShape(id);
        if (!shape) {
            return Out::Failure(shape.error);
        }
        const auto body = kernel::MeasureMass(shape.value);
        if (!body) {
            out.withoutMass.push_back(id);
            continue;
        }
        const double kg = body.value.volume * kCubicMetersPerCubicMillimeter * densityOf(id);
        out.kg += kg;
        out.volume += body.value.volume;
        out.area += body.value.area;
        out.center.x += kg * body.value.center.x;
        out.center.y += kg * body.value.center.y;
        out.center.z += kg * body.value.center.z;
        bodies.emplace_back(kg, body.value);
    }
    if (out.kg <= 0.0) {
        return Out::Failure("There is nothing with a mass");
    }
    out.center = {out.center.x / out.kg, out.center.y / out.kg, out.center.z / out.kg};
    Matrix sum{};
    for (const auto& [kg, body] : bodies) {
        const std::array<double, 3> away{body.center.x - out.center.x, body.center.y - out.center.y, body.center.z - out.center.z};
        const double square = away[0] * away[0] + away[1] * away[1] + away[2] * away[2];
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) {
                sum[i][j] += kg * (body.inertia[i][j] / body.volume + (i == j ? square : 0.0) - away[i] * away[j]);
            }
        }
    }
    out.inertia = {sum[0][0], sum[1][1], sum[2][2]};
    out.principal = Eigenvalues(sum);
    return Out::Success(out);
}

} // namespace spark3d::document
