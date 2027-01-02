#pragma once

#include "feature_schema.hpp"

#include "spark3d/document/command_session.hpp"

#include <string>
#include <string_view>
#include <vector>

// What a request has to say, so that nothing is made with a size that nobody chose.
namespace spark3d::services::automation {

/// What happens when a parameter is left out, such as "360 when left out". Empty when its description says nothing about that.
[[nodiscard]] std::string UsualValue(document::FeatureType type, std::string_view parameter);

/// Throws when a new feature lacks a size that only the caller can know.
void CheckSizes(const document::FeatureNode& feature);
/// Gives such a size the value that the document uses when it is missing, so that a script can name it.
void FillSizes(document::FeatureNode& feature);

/// A joint only stays at an angle or offset when it is held there. Holds it when the request asks for such a place and
/// says nothing about that. Returns what the caller should know.
std::vector<std::string> HoldWhereAsked(document::FeatureNode& feature, const json& request, bool isNew);

/// Throws when a shape of a sketch has a field that its kind does not know.
void CheckShapeFields(const json& shape);

/// The name itself, or with a number behind it when another feature has it.
[[nodiscard]] std::string FreeName(const std::string& name, const document::ICommandSession& session);

/// An error of the document with the field that puts it right, where there is one.
[[nodiscard]] std::string WithRemedy(const std::string& error, const document::FeatureNode& feature);

} // namespace spark3d::services::automation
