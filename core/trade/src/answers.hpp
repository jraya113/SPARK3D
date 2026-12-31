#pragma once

#include "spark3d/trade/builders.hpp"

#include <nlohmann/json.hpp>

#include <string>

namespace spark3d::trade {

/// The answers of a command. A missing or wrong one is a TradeError.
class Answers {
public:
    explicit Answers(const std::string& text);

    [[nodiscard]] double Number(const char* name) const;
    [[nodiscard]] int Count(const char* name) const;
    [[nodiscard]] bool Yes(const char* name) const;
    [[nodiscard]] std::string Text(const char* name) const;
    [[nodiscard]] std::string Face(const char* name) const; // Its ID

private:
    [[nodiscard]] const nlohmann::json& Get(const char* name) const;

    nlohmann::json all_;
};

using document::ICommandSession;

[[nodiscard]] Design Cabinet(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design Kitchen(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design GridBin(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design GridBaseplate(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design Brick(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design BrickModel(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design FanGuard(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design FanOpening(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design FanWheel(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design BasePlate(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design EndPlates(const Answers& answers, const ICommandSession& session);
[[nodiscard]] Design FinPlate(const Answers& answers, const ICommandSession& session);

/// "600" or "12.5"
[[nodiscard]] std::string Mm(double value);

/// Puts parts into a design and lists equal ones once. Two parts are equal when they have the same name.
class DesignMaker {
public:
    explicit DesignMaker(std::string name) { design_.name = std::move(name); }

    void Place(Part part, std::string name, const kernel::Plane3& place);
    [[nodiscard]] Design Take(std::string note);

private:
    Design design_;
};

/// A flat face of the document, seen from outside, with its middle as the origin.
struct FlatFace {
    std::string body;
    kernel::Plane3 plane;
    double width = 0.0;  // Along the first direction, which follows its longest straight edge
    double height = 0.0; // Across it
};
[[nodiscard]] FlatFace FlatFaceOf(const ICommandSession& session, const std::string& face);

} // namespace spark3d::trade
