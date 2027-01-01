#pragma once

#include "spark3d/document/component.hpp"
#include "spark3d/document/custom_parts.hpp"
#include "spark3d/generators/library.hpp"

#include <QCoreApplication>
#include <QObject>
#include <QString>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// The inputs of the Content Center that say which part it is. Where the part goes belongs to FeatureForm.
class LibraryPicker final : public QObject {
    Q_DECLARE_TR_FUNCTIONS(LibraryPicker)

public:
    /// Where the part sits now
    struct Place {
        std::optional<document::Seat> seat; // With several, the narrowest one
        std::string at;   // Changes when the user picks another place
        std::string hole; // Changes when that place may need another size
    };
    /// The length that the parts under the head of a screw need, if that can be said
    using LengthFor = std::function<std::optional<double>(const generators::LibraryItem&)>;

    /// The user's own parts. Leave them out for a part that is there already.
    struct Custom {
        std::vector<document::CustomPart> parts;
        std::vector<std::string> files; // Where each of them is, as in FeatureNode::componentFile
        std::string start;              // The one to begin with, or empty
    };

    LibraryPicker(ParameterDialog& panel, const generators::LibraryItem& start, Custom custom, QObject* parent);
    /// The input that follows the place in the panel
    void AddThread(bool isCut);

    /// Fits every list to what is chosen and to the place. `lengthFor` is empty for a part that is there already.
    void Refresh(const Place& place, const LengthFor& lengthFor);
    /// As in FeatureNode::componentFile
    [[nodiscard]] std::string File() const;
    /// Tells what the chosen part is made of.
    void ShowFacts(const document::ComponentPart& part);

private:
    [[nodiscard]] bool IsCustom() const;
    [[nodiscard]] const generators::LibraryFamily* Family() const;
    void AddFind();
    /// Chooses an entry of the search: first the kinds of the library, then the custom parts.
    void Find(std::size_t at);
    void FillGroups();
    void FillFamilies();
    void FillSizes(const generators::LibraryFamily& now);
    void FillMaterials(const generators::LibraryFamily& now);
    void FillLengths(const generators::LibraryFamily& now, const generators::LibrarySize& row);
    void ShowCustom();

    ParameterDialog& panel_;
    generators::LibraryItem start_;
    Custom custom_;
    QLineEdit* find_ = nullptr;
    QComboBox* units_ = nullptr;
    QComboBox* group_ = nullptr;
    QComboBox* family_ = nullptr;
    QComboBox* size_ = nullptr;
    QComboBox* length_ = nullptr;
    QDoubleSpinBox* cut_ = nullptr;
    QComboBox* material_ = nullptr;
    QLabel* facts_ = nullptr;
    QCheckBox* modeled_ = nullptr;

    // What the lists are filled for
    int shownUnits_ = -1;
    int shownGroup_ = -1;
    std::string shownFamily_;
    std::string shownSize_;
    std::string shownPlace_;
    std::string shownHole_;
    std::string shownProcess_;
    bool lengthChosen_ = false; // By the user
};

} // namespace spark3d::ui::desktop
