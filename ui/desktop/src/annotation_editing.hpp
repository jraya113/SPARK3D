#pragma once

#include "spark3d/mbd/annotations.hpp"

#include <memory>

namespace spark3d::ui::desktop {

class AnnotationCommands;
struct AnnotationModel;

/// The panel of an annotation in the 3D view: a size, a sign, or a note. `set` has `item` already, and is stored with what the
/// user chose when the panel is accepted. `model` is what the document shows now.
void RunAnnotationPanel(AnnotationCommands& commands, mbd::Annotation item, const std::shared_ptr<AnnotationModel>& model, mbd::AnnotationSet& set, bool isNew);

} // namespace spark3d::ui::desktop
