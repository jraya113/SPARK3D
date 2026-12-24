#pragma once

#include <nlohmann/json.hpp>

#include <string>
#include <utility>
#include <vector>

namespace spark3d::tests {

/// Builds the design history of a part as cadmpeg writes it.
class CadirPart {
public:
    using Json = nlohmann::json;

    static Json Literal(double value) { return {{"kind", "literal"}, {"value", value}}; }
    static Json Xyz(double x, double y, double z) { return {{"x", x}, {"y", y}, {"z", z}}; }

    /// A sketch in the plane z = `height`, seen from above.
    std::string Sketch(double height) {
        const std::string id = "sketch-" + std::to_string(sketches_.size());
        sketches_.push_back({{"id", id},
                             {"plane", {{"resolved", {{"origin", Xyz(0, 0, height)}, {"x_axis", Xyz(1, 0, 0)}, {"y_axis", Xyz(0, 1, 0)}, {"z_axis", Xyz(0, 0, 1)}}}}}});
        return id;
    }
    void Line(const std::string& sketch, double u1, double v1, double u2, double v2) {
        Curve(sketch, "line", {{"start", {{"u", u1}, {"v", v1}}}, {"end", {{"u", u2}, {"v", v2}}}});
    }
    void Circle(const std::string& sketch, double u, double v, double radius) {
        Curve(sketch, "circle", {{"center", {{"u", u}, {"v", v}}}, {"radius", radius}});
    }
    void Point(const std::string& sketch, double u, double v) { Curve(sketch, "point", {{"u", u}, {"v", v}}); }
    void Rectangle(const std::string& sketch, double u1, double v1, double u2, double v2) {
        Line(sketch, u1, v1, u2, v1);
        Line(sketch, u2, v1, u2, v2);
        Line(sketch, u2, v2, u1, v2);
        Line(sketch, u1, v2, u1, v1);
    }

    static Json Picks(Json items) { return {{"picks", {{"kind", "named"}, {"value", std::move(items)}}}}; }
    static Json PickSketch(const std::string& sketch) { return Picks(Json::array({{{"target", {{"kind", "sketch"}, {"value", sketch}}}}})); }
    static Json PickEdge(const Json& from, const Json& to) {
        const auto middle = [&](const char* axis) { return 0.5 * (from[axis].get<double>() + to[axis].get<double>()); };
        return {{"target", {{"kind", "native"}, {"value", Json::object()}}},
                {"witness", {{"point", Xyz(middle("x"), middle("y"), middle("z"))}, {"endpoints", Json::array({from, to})}, {"curves", Json::array()}}}};
    }

    Json& Step(const std::string& name, const std::string& kind, Json value) {
        const std::string id = "feature-" + std::to_string(features_.size());
        features_.push_back({{"id", id}, {"name", name}, {"suppressed", {{"kind", "literal"}, {"value", false}}}, {"definition", {{"operation", {{"kind", kind}, {"value", std::move(value)}}}}}});
        members_.push_back({{"kind", "feature"}, {"value", id}});
        return features_.back();
    }
    /// `end` is how far it goes along +z from the sketch.
    Json& Extrude(const std::string& name, const std::string& sketch, const char* operation, const Json& end, bool reversed = false) {
        return Step(name, "extrude",
                    {{"profile", PickSketch(sketch)},
                     {"direction", {{"kind", "profile_normal"}, {"reversed", {{"kind", "literal"}, {"value", reversed}}}}},
                     {"origin", {{"kind", "profile_plane"}}},
                     {"span", {{"kind", "between"}, {"start", {{"kind", "at_origin"}}}, {"end", end}}},
                     {"output", {{"body", {{"kind", "solid"}}}, {"boolean", Boolean(operation)}}}});
    }
    static Json Amount(double length) { return {{"kind", "amount"}, {"value", Literal(length)}}; }
    Json& Hole(const std::string& name, const std::string& sketch, double diameter, const Json& extent) {
        return Step(name, "hole",
                    {{"positions", {{"kind", "points"}, {"value", {{"points", PickSketch(sketch)}, {"centers", Json::array({"points"})}}}}},
                     {"shape", {{"kind", "bore"}, {"diameter", Literal(diameter)}, {"head", {{"kind", "plain"}}}, {"bottom", {{"kind", "flat"}}}}},
                     {"extent", extent}});
    }
    Json& Fillet(const std::string& name, double radius, Json edges) {
        return Step(name, "fillet",
                    {{"sets", Json::array({{{"kind", "edges"}, {"edges", Picks(std::move(edges))}, {"section", {{"size", {{"kind", "radius"}, {"value", Literal(radius)}}}}}}})}});
    }

    [[nodiscard]] std::string Text() const {
        return Json{{"design",
                     {{"features", features_}, {"sketches", sketches_}, {"sketch_entities", entities_}, {"parameters", Json::array()},
                      {"containers", Json::array({{{"kind", "ordered"}, {"value", {{"members", members_}}}}})}}}}
            .dump();
    }

private:
    static Json Boolean(const std::string& operation) {
        return operation == "new" ? Json{{"kind", "new_body"}} : Json{{"kind", "apply"}, {"op", {{"kind", operation}}}};
    }
    void Curve(const std::string& sketch, const char* kind, Json value) {
        entities_.push_back({{"id", "curve-" + std::to_string(entities_.size())},
                             {"sketch", sketch},
                             {"construction", false},
                             {"definition", {{"kind", "free"}, {"value", {{"kind", kind}, {"value", std::move(value)}}}}}});
    }

    std::vector<Json> features_;
    std::vector<Json> sketches_;
    std::vector<Json> entities_;
    std::vector<Json> members_;
};

} // namespace spark3d::tests
