#include "answers.hpp"

#include "vectors.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace spark3d::trade {

Answers::Answers(const std::string& text)
    : all_(nlohmann::json::parse(text, nullptr, false)) {
    if (!all_.is_object()) {
        throw TradeError("The answers have to be a JSON object");
    }
}

const nlohmann::json& Answers::Get(const char* name) const {
    const auto found = all_.find(name);
    if (found == all_.end()) {
        throw TradeError(std::string("\"") + name + "\" needs an answer");
    }
    return *found;
}

double Answers::Number(const char* name) const {
    const auto& answer = Get(name);
    if (!answer.is_number()) {
        throw TradeError(std::string("\"") + name + "\" has to be a number");
    }
    return answer.get<double>();
}

int Answers::Count(const char* name) const {
    return static_cast<int>(std::lround(std::clamp(Number(name), -1.0e6, 1.0e6)));
}

bool Answers::Yes(const char* name) const {
    const auto& answer = Get(name);
    if (!answer.is_boolean()) {
        throw TradeError(std::string("\"") + name + "\" has to be true or false");
    }
    return answer.get<bool>();
}

std::string Answers::Text(const char* name) const {
    const auto& answer = Get(name);
    if (!answer.is_string()) {
        throw TradeError(std::string("\"") + name + "\" has to be a text");
    }
    return answer.get<std::string>();
}

std::string Answers::Face(const char* name) const {
    const auto& answer = Get(name);
    if (!answer.is_object() || !answer.contains("face") || !answer["face"].is_string()) {
        throw TradeError(std::string("\"") + name + "\" has to be a face");
    }
    return answer["face"].get<std::string>();
}

std::string Mm(double value) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f", value);
    std::string out = text;
    return out.ends_with(".0") ? out.substr(0, out.size() - 2) : out;
}

void DesignMaker::Place(Part part, std::string name, const kernel::Plane3& place) {
    auto& parts = design_.parts;
    const auto same = std::find_if(parts.begin(), parts.end(), [&](const auto& other) { return other.name == part.name; });
    const auto index = static_cast<std::size_t>(same - parts.begin());
    if (same == parts.end()) {
        parts.push_back(std::move(part));
    }
    design_.placed.push_back({index, std::move(name), place});
    if (design_.placed.size() > kMostPlaced) {
        throw TradeError("This would have more than " + std::to_string(kMostPlaced) + " parts");
    }
}

Design DesignMaker::Take(std::string note) {
    design_.note = std::move(note);
    return std::move(design_);
}

FlatFace FlatFaceOf(const ICommandSession& session, const std::string& face) {
    for (const auto& body : session.ListBodies()) {
        const auto faces = session.ListFaces(body.id);
        const auto found = std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return f.id == face; });
        if (found == faces.end()) {
            continue;
        }
        if (found->info.surfaceType != kernel::FaceSurfaceType::Plane) {
            throw TradeError("Pick a flat face");
        }
        FlatFace out{body.id, {found->info.center, found->info.normal, {}}};
        const Vec3 normal = out.plane.normal;
        const auto isOn = [&](const Vec3& p) { return std::abs(Dot(p - out.plane.origin, normal)) < 1.0e-4; };
        std::vector<Vec3> corners;
        double longest = 0.0;
        for (const auto& edge : session.ListEdges(body.id)) {
            // Of a whole circle, only the rim tells how large it is.
            if (!isOn(edge.info.start) || !isOn(edge.info.end) || !isOn(edge.info.midpoint)) {
                continue;
            }
            corners.insert(corners.end(), {edge.info.start, edge.info.end, edge.info.midpoint});
            if (edge.info.curveType == kernel::EdgeCurveType::Circle) {
                corners.push_back(edge.info.center * 2.0 - edge.info.midpoint);
            } else if (edge.info.curveType == kernel::EdgeCurveType::Line && edge.info.length > longest + 1.0e-6) {
                longest = edge.info.length;
                out.plane.xDir = (edge.info.end - edge.info.start) * (1.0 / edge.info.length);
            }
        }
        if (longest == 0.0) {
            const Vec3 across = Cross(std::abs(normal.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, normal);
            out.plane.xDir = across * (1.0 / Length(across));
        }
        const Vec3 up = Cross(normal, out.plane.xDir);
        for (const auto& corner : corners) {
            out.width = std::max(out.width, 2.0 * std::abs(Dot(corner - out.plane.origin, out.plane.xDir)));
            out.height = std::max(out.height, 2.0 * std::abs(Dot(corner - out.plane.origin, up)));
        }
        return out;
    }
    throw TradeError("The picked face is no longer there");
}

} // namespace spark3d::trade
