#pragma once

#include "spark3d/document/component.hpp"

#include <QString>

#include <string>
#include <tuple>
#include <vector>

namespace spark3d::ui::desktop {

/// A part inside a body of the document. A placed assembly is one body, but each of its parts can
/// have a material of its own in a photorealistic picture.
struct RenderPart {
    std::string path; // The IDs of the bodies that lead to it, one for each file, with "/" between them
    QString name;
    int depth = 0;     // 0 for the parts of the placed file itself
    int firstFace = 0; // Its faces follow each other in the shape of the body
    int endFace = 0;   // One after the last
    std::string kind;  // The same for all copies of a part. Empty when nothing can be a copy of it
};

/// The parts inside a placed assembly, the outer ones before those that they contain. `faces` are the
/// IDs of the faces of the body in the order of its shape. Empty for a single part, and when the
/// assembly around it has changed the faces.
[[nodiscard]] std::vector<RenderPart> PartsWithin(const document::ComponentPart& placed, const std::vector<std::string>& faces);

/// The same for all copies of a placed file.
[[nodiscard]] std::string KindOf(const document::ComponentPart& part);

/// What gets a material: a body, a part inside it, or one of its faces.
struct RenderTarget {
    std::string body;
    std::string part{}; // As in RenderPart. Empty for the whole body
    std::string face{}; // Its ID. `part` is empty then

    friend bool operator==(const RenderTarget&, const RenderTarget&) = default;
    friend bool operator<(const RenderTarget& a, const RenderTarget& b) {
        return std::tie(a.body, a.part, a.face) < std::tie(b.body, b.part, b.face);
    }
};

/// True when `path` is `outer` or a part inside it.
[[nodiscard]] bool IsWithin(const std::string& path, const std::string& outer);

} // namespace spark3d::ui::desktop
