#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/trade/part_maker.hpp"

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Builders of things that a trade makes again and again. Each one takes the answers to the questions of a command, see
/// services/plugins, and gives a design. That becomes bodies of a part, or parts of an assembly.
namespace spark3d::trade {

/// One kind of part. Equal ones are listed once.
struct Part {
    std::string name;
    std::string material;   // A name of the materials library, or empty for that of the document
    std::string appearance; // The ID of a finish, or empty
    std::array<double, 3> color{0.72, 0.76, 0.81}; // For bodies of a part, which have no finish of their own
    std::function<void(PartMaker&)> make;
};

struct Placed {
    std::size_t part = 0; // In Design::parts
    std::string name;
    kernel::Plane3 place{};
};

struct Design {
    std::string name;
    std::vector<Part> parts;
    std::vector<Placed> placed; // In the order in which someone would put it together
    std::string note;           // For the person, once it is there. One or two sentences
    /// The places count from the origin of the document, because the parts sit on what is there.
    bool isInPlace = false;
    /// The last step in a part: changes what the document has, with the new bodies in the order of `placed`
    std::function<void(PartMaker&, const std::vector<std::string>& bodies)> change;
};

/// More would take minutes to show.
inline constexpr std::size_t kMostPlaced = 400;

/// The names of all builders, such as "cabinet.kitchen".
[[nodiscard]] std::vector<std::string> BuilderIds();
[[nodiscard]] bool HasBuilder(std::string_view id);
/// `answers` is a JSON object as services::plugins::CompleteAnswers gives it. The session is only looked at.
[[nodiscard]] kernel::Result<Design> Plan(std::string_view builder, const std::string& answers, const document::ICommandSession& session);

/// Asked between the parts. True ends the work.
using ShouldStop = std::function<bool()>;

/// Makes the design in a part, beside what is there. Fails with the reason, and then the session is half changed, so give
/// it a copy.
[[nodiscard]] kernel::Result<bool> BuildInPart(const Design& design, document::ICommandSession& session, const ShouldStop& stop = {});

/// A part of the design as a document of its own, with its material and appearance.
[[nodiscard]] kernel::Result<document::DocumentState> BuildAlone(const Part& part);

/// Components for all that is placed, beside what the assembly has already. `files` are the documents of the parts, which
/// `library` has to know. They are grounded, because a design has no joints.
[[nodiscard]] kernel::Result<std::vector<document::FeatureNode>> Components(const Design& design, const std::vector<std::string>& files,
                                                                          document::ComponentLibrary& library,
                                                                          const document::ICommandSession& session);

} // namespace spark3d::trade
