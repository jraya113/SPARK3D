#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/motion/motion_study.hpp"
#include "spark3d/viewport/viewport_types.hpp"
#include "value_box.hpp"

#include <QString>

#include <functional>
#include <vector>

class QComboBox;
class QWidget;

namespace spark3d::ui::desktop {

class ParameterDialog;
struct PickField;

/// The panels of the Motion tab. Each one changes what it is given, and returns false when the user cancels.
class MotionForms {
public:
    /// What the panels need from the window
    struct Host {
        QWidget& window;
        const document::ICommandSession& session;
        ValueBox::Evaluator evaluate;
        std::function<void(ParameterDialog&)> connectPicks;
        std::function<void()> endPicks;
        std::vector<viewport::SelectionInfo> selected;
        std::string selectedJoint; // ID of its feature
    };
    explicit MotionForms(Host host) : host_(std::move(host)) {}

    [[nodiscard]] bool Ask(motion::MotionStudy& study);
    [[nodiscard]] bool Ask(motion::Driver& driver);

    /// The directions along the axes of the model, down first. Returns -1 for another one.
    [[nodiscard]] static QStringList Directions();
    [[nodiscard]] static kernel::Vec3 DirectionAt(int index);
    [[nodiscard]] static int IndexOf(const kernel::Vec3& direction);

private:
    [[nodiscard]] bool AskMotor(motion::Driver& driver);
    [[nodiscard]] bool AskSpring(motion::Driver& driver);
    [[nodiscard]] bool AskForce(motion::Driver& driver);
    [[nodiscard]] bool Finish(ParameterDialog& panel);
    PickField* AddPlace(ParameterDialog& panel, const char* name, const QString& label, const std::string& bodyId, const std::string& itemId,
                        bool isOptional) const;
    /// From and until. Returns what puts them into the driver.
    [[nodiscard]] static std::function<void()> AddTimes(ParameterDialog& panel, motion::Driver& driver);

    Host host_;
};

} // namespace spark3d::ui::desktop
