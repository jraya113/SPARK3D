#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/io/io_types.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/presentation/presentation_types.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// Every body of the document as one shape, each at its own place.
[[nodiscard]] kernel::Result<kernel::Shape> AllBodies(const document::ICommandSession& session);

using MaterialByBody = std::function<materials::Material(const std::string& bodyId)>;

/// Every body of the document as its own part, or only `bodies` when there are any. They have the
/// colors that the user gave them, and their materials when `materialOf` knows them.
[[nodiscard]] io::AssemblyDocument AssemblyOf(
    const document::ICommandSession& session, const std::string& name, const std::vector<std::string>& bodies = {}, const MaterialByBody& materialOf = {});

/// The same with the sizes, tolerances and other annotations of the model, for a STEP file.
[[nodiscard]] io::AssemblyDocument AnnotatedAssemblyOf(
    const document::ICommandSession& session, const std::string& name, const std::vector<std::string>& bodies = {}, const MaterialByBody& materialOf = {});

/// Adds the annotations of a file to those of the document, where the parts of the file have become
/// `bodies`. Returns how many it had to leave out.
int TakeAnnotations(const io::AssemblyDocument& file, const std::vector<std::string>& bodies, document::ICommandSession& session);

/// One build step per body, and a parts list that states `material`.
[[nodiscard]] presentation::PresentationDocument WorkInstructions(
    const document::ICommandSession& session, const std::string& title, const std::string& material);

} // namespace spark3d::ui::desktop
