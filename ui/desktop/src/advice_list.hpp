#pragma once

#include "spark3d/mbd/advice.hpp"

#include <QString>

#include <functional>
#include <vector>

class QListWidget;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// Annotations that a command proposes, each with its reason and a check mark. Suggest and Annotate by Rules have one.
class AdviceList {
public:
    /// `changed` is called when the user sets or takes a check mark.
    AdviceList(ParameterDialog& panel, const QString& label, int height, std::function<void()> changed);

    /// Shows others. All have a check mark, except those that would change what a person wrote.
    void Fill(std::vector<mbd::Advice> advice, const mbd::PartFeatures& part, drawing::DimensionStandard standard);
    [[nodiscard]] bool IsEmpty() const { return advice_.empty(); }
    /// How many have a check mark
    [[nodiscard]] int Count() const;
    [[nodiscard]] bool HasOnlyByHand() const;
    /// The set after those that have a check mark
    [[nodiscard]] mbd::AnnotationSet With(mbd::AnnotationSet set) const;

private:
    QListWidget* list_;
    std::vector<mbd::Advice> advice_;
};

} // namespace spark3d::ui::desktop
