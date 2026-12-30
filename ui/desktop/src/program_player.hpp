#pragma once

#include "machining_view.hpp"
#include "spark3d/machining/job.hpp"
#include "spark3d/machining/replay.hpp"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include <memory>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QLabel;
class QListWidget;
class QSlider;
class QToolButton;

namespace spark3d::ui::desktop {

/// One finished program or several that follow each other, ready to be watched
struct WatchedPrograms {
    QString title;
    std::vector<machining::ProgramFile> files;
    std::vector<machining::Issue> issues;
    std::vector<int> fileOfIssue; // Empty when all belong to the first
    std::vector<machining::Tool> tools;
    std::unique_ptr<machining::ProgramTimes> times;
    std::unique_ptr<machining::BlockReplay> block; // Milling only. It uses `times`
    machining::Stock before;
};

/// Plays programs in the 3D view: a slider for the time, the line that runs, and what the check has found.
class ProgramPlayer final : public QWidget {
    Q_OBJECT

public:
    /// Without a view, only the texts are shown.
    ProgramPlayer(std::vector<WatchedPrograms> programs, MachiningView* view, QWidget* parent);

private:
    void Choose(int index);
    void ShowIssues();
    void GoToIssue(int row);
    void Play(bool on);
    void Step();
    void ShowAt(double seconds);
    [[nodiscard]] const WatchedPrograms& Now() const { return programs_[current_]; }
    [[nodiscard]] double Seconds() const;

    std::vector<WatchedPrograms> programs_;
    std::size_t current_ = 0;
    std::vector<std::size_t> rows_; // The issue that each row of the list stands for
    MachiningView* view_;
    QToolButton* play_ = nullptr;
    QSlider* slider_ = nullptr;
    QCheckBox* paths_ = nullptr;
    QLabel* where_ = nullptr;
    QListWidget* issues_ = nullptr;
    QTimer timer_;
    QElapsedTimer since_; // The last picture
};

} // namespace spark3d::ui::desktop
