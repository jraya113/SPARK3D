#pragma once

#include "feature_form.hpp"
#include "spark3d/kernel/section_match.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// Sets of points in the Loft panel, one point on each section, that the loft joins with each other.
class FeatureForm::LoftPoints final : public QObject {
public:
    /// `sections` is the list of the panel. `allowed` says whether the loft can take points at all.
    LoftPoints(FeatureForm& form, QListWidget* sections, std::function<bool()> allowed, std::function<bool()> forSurface);
    ~LoftPoints() override;

private:
    struct Outline {
        std::string id{};
        QString name{};
        kernel::Shape shape{};
        std::vector<kernel::OutlinePoint> points{};
        bool isPoint = false;
    };
    [[nodiscard]] QString Tr(const char* text) const;
    [[nodiscard]] viewport::ViewportWidget* View() const;
    [[nodiscard]] double PlaceIn(const std::map<std::string, double>& set, const Outline& outline) const;
    [[nodiscard]] std::optional<kernel::Vec3> PointOf(const std::map<std::string, double>& set, const Outline& outline) const;
    [[nodiscard]] double Likely(const std::map<std::string, double>& set, const Outline& outline) const;
    void Follow();
    void Add();
    void Refresh();
    void Click(double x, double y);

    FeatureForm& form_;
    QListWidget* sections_ = nullptr;
    std::function<bool()> allowed_;
    std::function<bool()> forSurface_;
    QListWidget* list_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* remove_ = nullptr;
    QComboBox* section_ = nullptr;
    ValueBox* place_ = nullptr;

    std::vector<Outline> outlines_;
    std::vector<std::string> shownIds_;
    bool shownForSurface_ = false;
    std::vector<std::map<std::string, double>> sets_; // Places by the ID of the sketch
    std::size_t chosen_ = 0;
    bool filling_ = false; // The inputs follow the sets, and not the other way round
};

} // namespace spark3d::ui::desktop
