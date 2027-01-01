#pragma once

#include "library_picker.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/generators/library.hpp"

#include <QCoreApplication>
#include <QString>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

[[nodiscard]] inline kernel::Vec3 Opposite(const kernel::Vec3& v) {
    return {-v.x, -v.y, -v.z};
}

/// Where the parts sit that one panel of the Content Center places. The model stays as it is meanwhile, so
/// that each place is measured once.
class SeatPlaces final {
    Q_DECLARE_TR_FUNCTIONS(SeatPlaces)

public:
    struct Place {
        std::string item; // The ID of the edge or face
        document::Seat seat;
    };

    explicit SeatPlaces(const document::ICommandSession& session) : session_(session) {}

    /// The places in the field, each once. Turned over, the parts go in from the other side.
    [[nodiscard]] std::vector<Place> Of(const PickField& field, bool isTurned);
    /// What the lists of the Content Center go by: the narrowest hole. While `isNew`, more holes of its size change nothing there.
    [[nodiscard]] static LibraryPicker::Place Decisive(const std::vector<Place>& places, bool isNew);
    /// The length of this screw that is enough at all places, if that can be said.
    [[nodiscard]] std::optional<double> LongestFor(const generators::LibraryItem& screw, const std::vector<Place>& places);
    /// A hint when the places need different lengths, or nothing.
    [[nodiscard]] QString Advice(const std::string& file, const std::vector<Place>& places);

private:
    const std::vector<double>& LengthsFor(const generators::LibraryItem& screw, const std::vector<Place>& places);

    const document::ICommandSession& session_;
    std::map<std::string, std::optional<document::Seat>> known_;
    std::string measured_;        // The screw and places of `lengths_`
    std::vector<double> lengths_; // Those that can be said, from short to long
};

} // namespace spark3d::ui::desktop
