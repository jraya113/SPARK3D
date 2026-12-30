#pragma once

#include "machining_forms.hpp"
#include "machining_panel.hpp"
#include "spark3d/machining/job.hpp"

#include <QObject>
#include <QString>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class QDockWidget;

namespace spark3d::ui::desktop {

struct WatchedPrograms;
class DesktopWorkspace;

/// The CAM tab: setups for milling machines and for machines that cut sheets, their simulator, and their programs.
/// The setups are kept in the document, so that each change is one undo step.
class MachiningController final : public QObject {
    Q_OBJECT

public:
    /// Adds the tab and the panel beside the model. Belongs to the workspace.
    explicit MachiningController(DesktopWorkspace& workspace);
    ~MachiningController() override;

    /// Null while the window is still being built.
    [[nodiscard]] static MachiningController* Of(const DesktopWorkspace& workspace);

    /// Runs a command whose ID begins with "cam."
    void Run(const std::string& id);
    [[nodiscard]] int Index() const { return index_; }
    /// The document has something for this tab.
    [[nodiscard]] bool HasSetups() const;

private:
    /// What came out of a setup, and for which contents of the document
    struct Outcome;

    void BuildTab();
    void BuildPanel();
    void ShowPanel();
    void Refresh();
    [[nodiscard]] machining::MachiningPlan Plan() const;
    bool Store(const machining::MachiningPlan& plan, const QString& message);
    [[nodiscard]] MachiningForms Forms();

    void AddMill();
    void AddFlat();
    void AddOperation(machining::OperationKind kind);
    void EditTools();
    void EditMachine();
    void EditCutting();
    void Edit(const MachiningRow& row);
    void Delete(const MachiningRow& row);
    void Copy(const MachiningRow& row);
    void Move(const MachiningRow& row, int by);
    void SetActive(const MachiningRow& row, bool isActive);

    /// The setup that the panel shows as selected. Its index is -1 without one, and a message has told why.
    [[nodiscard]] MachiningRow ChosenSetup();
    [[nodiscard]] int ChosenMill(const machining::MachiningPlan& plan);
    /// Plans and checks the chosen setup, unless that was done before. Null after a message, or when the user canceled.
    std::shared_ptr<const Outcome> Compute();
    [[nodiscard]] std::shared_ptr<Outcome> MillOutcome(const machining::MachiningPlan& plan, std::size_t setup, bool& isStopped);
    [[nodiscard]] std::shared_ptr<Outcome> FlatOutcome(const machining::FlatSetup& setup, bool& isStopped);
    void Simulate();
    [[nodiscard]] std::vector<WatchedPrograms> Watched(const Outcome& outcome);
    [[nodiscard]] QString Summary(const Outcome& outcome) const;
    void Save(const Outcome& outcome);
    void SaveDxf(const Outcome& outcome);
    /// One file gets a name of the user's choice, and several go into a folder.
    void Write(const std::vector<std::pair<QString, std::string>>& files, const QString& title, const QString& filter);

    DesktopWorkspace& workspace_;
    int index_ = -1;
    QDockWidget* dock_ = nullptr;
    MachiningPanel* panel_ = nullptr;
    std::shared_ptr<const Outcome> last_;
};

} // namespace spark3d::ui::desktop
