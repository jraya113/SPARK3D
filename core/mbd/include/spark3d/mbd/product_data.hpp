#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

// What a model says about itself besides its shape: the data that a title block and the notes of a drawing have. ASME Y14.41
// and ISO 16792 ask for it on a model that takes the place of a drawing.
namespace spark3d::mbd {

/// Texts by their names, in the order in which people read them. Empty ones are left out.
using ProductData = std::vector<std::pair<std::string, std::string>>;

inline constexpr std::string_view kStandardName = "Dimensioning Standard";
inline constexpr std::string_view kGeneralToleranceName = "General tolerance";
inline constexpr std::string_view kNotesName = "General Notes";

/// Number, revision, title, and so on, the standard of the annotations, the general tolerance, and the general notes. Who
/// drew, checked, and approved the part, what it costs, and properties that the user named are left out, because these data
/// go to other companies.
[[nodiscard]] ProductData ProductDataOf(const document::ICommandSession& session, const AnnotationSet& set);
/// Of this body. One that is a placed part has the data of that part, without the texts of the annotations.
[[nodiscard]] ProductData ProductDataOf(const document::ICommandSession& session, const AnnotationSet& set, const std::string& body);

[[nodiscard]] std::string TextOf(const ProductData& data, std::string_view name);

/// Such as "ASME Y14.5-2018"
[[nodiscard]] const char* StandardText(drawing::DimensionStandard standard);

} // namespace spark3d::mbd
