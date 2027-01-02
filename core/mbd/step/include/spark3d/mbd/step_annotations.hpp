#pragma once

#include "spark3d/io/io_types.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/component_annotations.hpp"

#include <functional>
#include <map>
#include <vector>

namespace spark3d::mbd {

/// The lines of a text whose base line starts at (0, 0), with capital letters of this height.
using TextLines = std::function<std::vector<std::vector<Vec2>>(const std::string& text, double height, bool bold)>;

/// Puts the annotations into a file. The parts of `file` must be the bodies of the session of `part`.
/// Without `textLines` other programs see the frames and arrows, but not the texts.
/// Returns the places of the annotations in the file, by their IDs.
std::map<int, std::size_t> AddToFile(const AnnotationSet& set, const PartFeatures& part, const TextLines& textLines, io::AssemblyDocument& file);

/// Adds what the files of placed parts say about them. `bodies` are those of the parts of `file`, in the same order. Returns
/// the places in the file.
std::vector<std::size_t> AddPartsToFile(const std::vector<PartAnnotations>& all, const PartFeatures& part, const std::vector<std::string>& bodies,
                                        const TextLines& textLines, io::AssemblyDocument& file);

struct FromFile {
    AnnotationSet set;
    int added = 0;
    std::vector<int> ids; // Of each annotation of the file, or 0
    int asNotes = 0; // Of those: sizes that the model does not have between their faces, which are kept as texts
    int leftOut = 0; // On faces that are gone, or of a kind that SPARK3D does not have
};
/// Adds the annotations of a file to `set`. `bodies` are those that the parts of the file have become,
/// in the same order. A datum letter that `set` already has is replaced with a free one.
[[nodiscard]] FromFile ReadFromFile(const io::AssemblyDocument& file, const std::vector<std::string>& bodies,
                                    const document::ICommandSession& session, AnnotationSet set);

} // namespace spark3d::mbd
