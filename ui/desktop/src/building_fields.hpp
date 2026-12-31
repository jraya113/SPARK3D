// Fields that several panels of the Building tab have
#pragma once

#include "parameter_dialog.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "value_box.hpp"

#include <QComboBox>
#include <QLineEdit>

#include <algorithm>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

inline constexpr double kFar = 1.0e7; // 10 km in mm
inline constexpr double kMm = 1000.0; // In a meter

/// A choice of the levels, with `chosen` or else the lowest one at first
class LevelChoice {
public:
    LevelChoice(ParameterDialog& panel, const char* name, const QString& label, const bim::IfcDocument& building, const std::string& chosen) {
        QStringList names;
        int at = 0;
        for (const auto& level : building.Levels()) {
            if (level.globalId == chosen) {
                at = static_cast<int>(ids_.size());
            }
            ids_.push_back(level.globalId);
            names << QString::fromStdString(level.name);
        }
        box_ = panel.AddChoice(QString::fromLatin1(name), label, names);
        box_->setCurrentIndex(at);
    }
    [[nodiscard]] std::string Id() const {
        const int at = box_->currentIndex();
        return at >= 0 && at < static_cast<int>(ids_.size()) ? ids_[static_cast<std::size_t>(at)] : std::string();
    }
    void Select(int index) { box_->setCurrentIndex(std::min(index, box_->count() - 1)); }
    [[nodiscard]] QComboBox* Box() const { return box_; }

private:
    std::vector<std::string> ids_;
    QComboBox* box_ = nullptr;
};

/// Two fields for a place seen from above
struct PlaceFields {
    PlaceFields(ParameterDialog& panel, const QString& name, const QString& labelX, const QString& labelY, const bim::Vec3& at)
        : x(panel.AddLength(name + QLatin1Char('X'), labelX, at.x * kMm, -kFar, kFar)), y(panel.AddLength(name + QLatin1Char('Y'), labelY, at.y * kMm, -kFar, kFar)) {}
    [[nodiscard]] bim::Vec3 At() const { return {x->value() / kMm, y->value() / kMm, 0.0}; }
    void SetShown(ParameterDialog& panel, bool shown) const {
        panel.SetShown(x, shown);
        panel.SetShown(y, shown);
    }

    ValueBox* x;
    ValueBox* y;
};

/// Whether the top of a wall has a height of its own, follows a level or goes up to a sloped roof. Comes after the field "height" of the panel.
class TopFields {
public:
    TopFields(ParameterDialog& panel, const bim::IfcDocument& building, const bim::IfcElement& old);
    /// Gives the wall the height that is chosen.
    bim::Result<std::string> Apply(bim::IfcDocument& made, const std::string& id) const;

private:
    std::vector<bim::IfcLevel> levels_;
    std::vector<std::string> roofs_;
    QComboBox* upTo_ = nullptr;
    ValueBox* gap_ = nullptr;
};

inline double Meters(const ValueBox* box) {
    return box->value() / kMm;
}

inline std::string TextOf(const QLineEdit* box) {
    return box->text().trimmed().toStdString();
}

} // namespace spark3d::ui::desktop
