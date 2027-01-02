#pragma once

#include "feature_list.hpp"
#include "spark3d/recognition/feature_recognition.hpp"
#include "steps.hpp"

#include <optional>
#include <vector>

namespace spark3d::recognition {

/// Makes the features of shells, sweeps, lofts and coils.
class FormSteps : public FeatureList {
public:
    using FeatureList::FeatureList;

protected:
    // Each makes the features of one step and counts them. False, without a change, when the body does not get `volume`.
    bool Make(const ShellStep& step, std::optional<double> volume);
    bool Make(const SweepStep& step, std::optional<double> volume);
    bool Make(const LoftStep& step, std::optional<double> volume);
    bool Make(const CoilStep& step, std::optional<double> volume);
    bool Make(const ThreadStep& step, std::optional<double> volume);

    FeatureCounts counts_;

private:
    bool AddOrRestore(const std::vector<document::FeatureNode>& nodes, std::optional<double> volume, const Names& before);
    /// A sketch with the outline of a flat face.
    document::FeatureNode OutlineOf(const TopoDS_Shape& face, const gp_Dir& normal);
};

} // namespace spark3d::recognition
