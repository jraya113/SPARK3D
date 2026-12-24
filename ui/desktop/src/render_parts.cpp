#include "render_parts.hpp"

#include <map>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMostDepth = 32;

void AddParts(const document::ComponentPart& file, const std::string& path, int first, int depth, std::vector<RenderPart>& out) {
    if (depth > kMostDepth) {
        return;
    }
    const bool single = file.bodies.size() == 1; // Then it is the part around it.
    std::map<QString, int> names;
    for (const auto& body : file.bodies) {
        const bool isPart = body.child >= 0 && static_cast<std::size_t>(body.child) < file.children.size();
        const auto* child = isPart ? &file.children[static_cast<std::size_t>(body.child)] : nullptr;
        const std::string own = path.empty() ? body.id : path + "/" + body.id;
        const int end = first + static_cast<int>(body.faceIds.size());
        if (!single) {
            QString name = QString::fromStdString(child ? child->name : body.shownName);
            if (const int count = ++names[name]; count > 1) { // Patterns give all copies one name.
                name += QStringLiteral(" (%1)").arg(count);
            }
            out.push_back({own, name, depth, first, end, child && child->part ? KindOf(*child->part) : KindOf(file) + "\n" + body.id});
        }
        if (child && child->part && child->part->faceIds.size() == body.faceIds.size()) {
            AddParts(*child->part, own, first, single ? depth : depth + 1, out);
        }
        first = end;
    }
}

} // namespace

std::string KindOf(const document::ComponentPart& part) {
    return part.file + "\n" + part.configuration;
}

std::vector<RenderPart> PartsWithin(const document::ComponentPart& placed, const std::vector<std::string>& faces) {
    // A cut in the assembly around it gives faces new IDs, and then nobody knows whose they are.
    if (faces.empty() || faces.size() != placed.faceIds.size()) {
        return {};
    }
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (!faces[i].ends_with("/face/" + placed.faceIds[i])) {
            return {};
        }
    }
    std::vector<RenderPart> out;
    AddParts(placed, {}, 0, 0, out);
    return out;
}

bool IsWithin(const std::string& path, const std::string& outer) {
    return path == outer || (path.size() > outer.size() && path.starts_with(outer) && path[outer.size()] == '/');
}

} // namespace spark3d::ui::desktop
