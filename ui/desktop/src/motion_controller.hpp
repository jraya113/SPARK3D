#pragma once

#include "motion_forms.hpp"
#include "motion_panel.hpp"
#include "spark3d/motion/run_motion.hpp"

#include <QObject>
#include <QString>

#include <cstdint>
#include <memory>
#include <string>

class QDockWidget;

namespace spark3d::ui::desktop {

class DesktopWorkspace;
class MotionGraph;

/// The Motion tab: studies that let an assembly move under motors, springs and forces. The studies are kept in the
/// document, so that each change is one undo step. The document itself never moves with them.
class MotionController final : public QObject {
    Q_OBJECT

public:
    /// Adds the tab and its panels. Belongs to the workspace.
    explicit MotionController(DesktopWorkspace& workspace);
    ~MotionController() override;

    /// Null while the window is still being built.
    [[nodiscard]] static MotionController* Of(const DesktopWorkspace& workspace);

    /// Runs a command whose ID begins with "motion."
    void Run(const std::string& id);
    [[nodiscard]] int Index() const { return index_; }
    /// The document has something for this tab.
    [[nodiscard]] bool HasStudies() const;
    /// Puts the parts back that the player has moved.
    void Rest();

private:
    /// What came out of a study, and for which contents of the document
    struct Outcome {
        std::uint64_t contents = 0;
        motion::MotionStudy study;
        motion::MotionResult result;
        std::vector<motion::Curve> curves;
    };

    void BuildTab();
    void BuildPanel();
    void ShowPanel();
    void Refresh();
    void ShowOutcome();
    void ShowMoment(double seconds);
    void MarkDriver();
    [[nodiscard]] motion::MotionBook Book() const;
    bool Store(const motion::MotionBook& book, const QString& message);
    [[nodiscard]] MotionForms Forms();
    [[nodiscard]] std::vector<MotionPanel::Joint> Joints() const;
    /// The chosen study of a book. Null without one, and then a message has told why.
    [[nodiscard]] motion::MotionStudy* Chosen(motion::MotionBook& book);
    [[nodiscard]] const Outcome* ResultOf(int study) const;
    /// The result of the chosen study, worked out if it is not there yet. Null after a message or a cancel.
    const Outcome* Compute();

    void AddStudy();
    void AddDriver(motion::Driver::Kind kind);
    void Edit(const MotionRow& row);
    void Delete(const MotionRow& row);
    void Copy(const MotionRow& row);
    void SetActive(const MotionRow& row, bool isActive);
    void KeepPosition();
    void SaveTable();
    void SaveVideo();

    DesktopWorkspace& workspace_;
    int index_ = -1;
    QDockWidget* dock_ = nullptr;
    MotionPanel* panel_ = nullptr;
    QDockWidget* graphDock_ = nullptr;
    MotionGraph* graph_ = nullptr;
    std::unique_ptr<const Outcome> last_;
    std::vector<document::ComponentPlace> shown_; // The parts that are away from their places now
};

} // namespace spark3d::ui::desktop
