#pragma once

#include "spark3d/document/welds.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <optional>

namespace spark3d::mbd {

/// What a weld symbol says about a Weld feature. `unit` is that of the document, in mm.
[[nodiscard]] drawing::Weld SignOf(const document::FeatureNode& weld, double unit);

/// The annotations of a document, with those of its solid welds up to date. The record of a session keeps where the
/// symbol of a weld is and whether it is hidden, and the weld itself says the rest. A weld without a symbol gets one,
/// which is hidden when the weld says so.
[[nodiscard]] kernel::Result<AnnotationSet> AnnotationsOf(const document::ICommandSession& session, const PartFeatures& part);

/// The solid weld that a symbol between two faces stands for. Nothing when it does not say enough for one.
[[nodiscard]] std::optional<document::FeatureNode> SolidWeldOf(const Annotation& symbol, const PartFeatures& part);

/// A weld to add, and the symbol that it takes the place of. 0 when no symbol asked for it.
struct ProposedWeld {
    document::FeatureNode weld;
    int symbol = 0;
};
/// First the welds that symbols of the document ask for, at all of their places, and then those of document::ProposeWelds.
[[nodiscard]] kernel::Result<std::vector<ProposedWeld>> ProposeSolidWelds(const document::ICommandSession& session, const std::vector<std::string>& bodyIds,
                                                                          const document::WeldRule& rule);
/// Takes the symbols away that solid welds have replaced.
[[nodiscard]] AnnotationSet WithoutSymbols(AnnotationSet set, const std::vector<int>& symbols);

} // namespace spark3d::mbd
