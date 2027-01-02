#pragma once

#include "building_coordination.hpp"
#include "building_forms.hpp"
#include "building_picture.hpp"
#include "building_record.hpp"
#include "building_view.hpp"
#include "spark_programs.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/drawing/drawing.hpp"
#include "spark3d/services/mcp/mcp_server.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class QDockWidget;
class QJsonObject;
class QWidget;

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::bim {
struct BuildingIssue;
struct Schedule;
struct SizePlan;
struct StructureLoads;
}

namespace spark3d::bim_engines {
struct RequirementResult;
}

namespace spark3d::ui::desktop {

class BuildingPanel;
class BuildingTeam;
class DesktopWorkspace;
class FileLimits;
class ParameterDialog;
struct RenderBuilding;

/// The Building tab. The building is kept in the document, so that each change is one undo step, and it is drawn
/// beside the bodies. What is hidden belongs to the window and is not saved.
class BuildingController final : public QObject {
    Q_OBJECT

public:
    /// Adds the tab and the panel beside the model. Belongs to the workspace.
    explicit BuildingController(DesktopWorkspace& workspace);
    ~BuildingController() override;

    /// Null while the window is still being built.
    [[nodiscard]] static BuildingController* Of(const DesktopWorkspace& workspace);

    /// True while the view shows a floor plan, which has no perspective
    [[nodiscard]] bool IsPlanShown() const;

    /// Runs a command whose ID begins with "bim."
    void Run(const std::string& id);
    [[nodiscard]] int Index() const { return index_; }
    [[nodiscard]] bool IsTabOpen() const;
    /// Null when the document has none.
    [[nodiscard]] const bim::IfcDocument* Building();
    /// The last one of the selected parts, or the selected level
    [[nodiscard]] std::string SelectedPart() const { return selected_.empty() ? std::string() : selected_.back(); }
    [[nodiscard]] const std::vector<std::string>& SelectedParts() const { return selected_; }
    /// A part or a level. Empty selects nothing.
    void Select(const std::string& id) { SelectAll(id.empty() ? std::vector<std::string>{} : std::vector{id}); }
    /// Parts, or one level
    void SelectAll(std::vector<std::string> ids);
    /// Reads the building of the document again and draws it.
    void Refresh();
    /// For photorealistic pictures, with what the view shows of the building. Null without one.
    [[nodiscard]] std::shared_ptr<const RenderBuilding> ForPictures();

    // --- Documents and other programs, in building_start.cpp ---
    /// Asks for a new building, in a document of its own.
    void StartInNewDocument();
    /// Makes the shown document one with the building of an IFC file. False, with a message, when that is not possible.
    bool OpenFile(const QString& file);
    /// Runs a program with a file. Tests give their own.
    using Starter = std::function<bool(const QString& program, const QString& file)>;
    void SetStarter(Starter starter) { starter_ = std::move(starter); }

    // --- Drawings, in building_drawings.cpp ---
    /// Puts a plan, a section or an elevation on the open sheet.
    void AddDrawnView();
    void EditDrawnView(int id);

    /// A tool for AI assistants. It runs in the thread of the document.
    struct Tool {
        std::string name;
        std::string description;
        std::string schema;
        bool changes = false;
        std::function<services::mcp::ToolAnswer(const QJsonObject& input)> run;
    };
    /// `limits` decides which files they may write.
    [[nodiscard]] std::vector<Tool> Tools(std::shared_ptr<FileLimits> limits);

private:
    void BuildTab();
    void BuildPanel();
    void ShowPanel();
    void Read();
    void Draw();
    void ShowInView();
    /// Without the parts of hidden levels, trades and phases
    [[nodiscard]] std::vector<std::string> ShownSelection() const;
    /// Puts another building into the document and shows the whole of it.
    bool Replace(bim::IfcDocument building, const QString& message);
    void ConnectView();
    void ClickedInView(const std::string& id, bool add);
    void DraggedWindow(const std::vector<std::string>& ids, bool add);
    void BodySelected(const viewport::SelectionInfo& item);
    /// Joins the walls and gives the document this building, as one undo step.
    bool Store(bim::IfcDocument building, const QString& message);
    /// The same without a look at who has taken the changed parts
    bool StoreFreely(bim::IfcDocument building, const QString& message);
    [[nodiscard]] BuildingForms Forms();
    /// The level that new parts go to: the selected one, or that of the selected part
    [[nodiscard]] std::string LevelInUse() const;

    void New();
    void Open();
    // These are in building_start.cpp.
    bool Take(const QString& file); // Puts the building of a file into this document
    [[nodiscard]] static programs::Program OtherProgram(); // SPARK3D in Spark Build, and the other way round
    [[nodiscard]] QWidget* MakeProgramButtons();
    void OpenInOther();
    void OpenInInstructor();
    void Hand(programs::Program program, const QString& file);
    void Save();
    void Add(const std::string& command);
    /// The selected parts. Tells the user when there are none.
    [[nodiscard]] std::vector<std::string> PartsToChange();
    void Edit();
    void Move();
    void Copy();
    void Delete();
    void ShowWhat();
    [[nodiscard]] BuildingCoordination::Host CoordinationHost();
    /// What the view shows of a building, without colliding parts in red
    void ShowTrial(const bim::IfcDocument& building, std::optional<std::map<std::string, bim::PartColor>> colors);
    void ShowPlan();
    void EditLocation();
    void WorkTogether();
    // These are in building_results.cpp.
    void ShowChecks();
    void EditTypes(); // Starts with the type of the selected part
    void CalculateStress();
    // These are in building_structure.cpp.
    [[nodiscard]] bool AskFrameLoads(bim::StructureLoads& loads);
    void CheckFrame();
    void EditReinforcement();
    void EditJoint();
    // These are in building_services.cpp.
    void SizeRuns();
    void ListSizes(QTreeWidget* table, const bim::SizePlan& plan);
    void MakeCircuits();
    void ShowEnergy(); // In building_energy.cpp
    // These are in building_issue_panels.cpp.
    enum class IssueStep { Close, New, Edit };
    void ShowIssues();
    /// Shows the list. `current` is the ID of the issue that is chosen in it.
    [[nodiscard]] IssueStep ListIssues(std::string& current);
    [[nodiscard]] bool AskIssue(bim::BuildingIssue& issue);
    void GoToIssue(const bim::BuildingIssue& issue);
    void OpenIssueFile(ParameterDialog& panel);
    void SaveIssueFile(ParameterDialog& panel);
    [[nodiscard]] std::vector<bim::BuildingIssue> Issues() const;
    bool StoreIssues(const std::vector<bim::BuildingIssue>& issues, const QString& message);
    /// With what the view shows now
    [[nodiscard]] bim::BuildingIssue NewIssue(const QString& title, const std::string& kind, std::vector<std::string> parts) const;
    bool AddIssue(const QString& title, const std::string& kind, const QString& description, std::vector<std::string> parts);
    void CheckRequirements();
    void ShowRequirements(const std::vector<bim_engines::RequirementResult>& results);
    // These are in building_schedules.cpp.
    void ShowSchedules();
    void SaveSchedule(const bim::Schedule& list, const QString& name, ParameterDialog& panel);
    // These are in building_drawings.cpp.
    void MakeDrawing();
    void ShowDrawing(drawing::Drawing made);
    /// The building that a view shows, or the first one of the drawing, with the ID of its file there. Tells the user when there is none.
    std::optional<std::pair<int, bim::IfcDocument>> DrawnBuilding(std::optional<int> source);

    DesktopWorkspace& workspace_;
    int index_ = -1;
    QDockWidget* dock_ = nullptr;
    BuildingPanel* panel_ = nullptr;
    QPointer<viewport::ViewportWidget> view_; // That is connected
    BuildingRecord record_;
    bool isShown_ = true; // False when the panel and the picture are behind
    BuildingPicture picture_;
    std::shared_ptr<const viewport::ColoredPartList> parts_;
    std::shared_ptr<const RenderBuilding> forPictures_;
    std::shared_ptr<const viewport::ColoredPartList> picturedParts_; // Those that belong to forPictures_
    bool showsTrial_ = false; // The picture is of a building that a panel tries out.
    std::vector<std::string> selected_;
    BuildingDrag* drag_ = nullptr;
    BuildingCoordination* coordination_ = nullptr;
    BuildingTeam* team_ = nullptr; // Null without Spark Vault
    BuildingPlan plan_;
    std::set<std::string> hiddenLevels_;
    std::set<bim::IfcDiscipline> hiddenTrades_;
    bool showsCollisions_ = true;
    Starter starter_ = &programs::StartProgram;
};

} // namespace spark3d::ui::desktop
