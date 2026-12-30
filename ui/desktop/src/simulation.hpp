#pragma once

#include "spark3d/electronics/device.hpp"
#include "spark3d/electronics/heat.hpp"
#include "spark3d/simulation/optimize_shape.hpp"
#include "spark3d/simulation/readiness.hpp"
#include "spark3d/simulation/results.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/simulation/study.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QObject>
#include <QStringList>
#include <QTimer>

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QSlider;
class QToolButton;
class QTreeWidgetItem;
class QWidget;

namespace spark3d::ui::desktop {

struct PickField;
class ParameterDialog;
class ResultLegend;
class ResultProbes;
class SimulationBrowser;
class SolverLog;
struct RibbonGroup;

/// The Simulate tab: the studies of the document, their loads and supports on the model, solving
/// them, and the results in the 3D view.
class Simulation final : public QObject {
public:
    explicit Simulation(DesktopWorkspace& workspace);

    /// The panels of the ribbon tab.
    [[nodiscard]] std::vector<RibbonGroup> BuildRibbon(QWidget* parent);

    /// Adds a finished study as one undo step and shows it. Gives the study and what it holds their IDs.
    void Add(simulation::Study study, const QString& message);

    // --- The document ---
    struct Solved {
        simulation::StudyResult result;
        std::vector<std::shared_ptr<const kernel::ShapeImpl>> shapes; // Of the bodies when they were solved
        std::vector<simulation::FlowLine> lines;        // Of a flow study
        std::vector<simulation::AirLine> airLines;      // Of a cooling study
    };
    /// The last calculation of a study, when it failed.
    struct Failure {
        simulation::Study study; // As it was then
        std::vector<std::shared_ptr<const kernel::ShapeImpl>> shapes;
        std::string reason;
    };
    /// All that belongs to one document.
    struct Content {
        simulation::StudyEditor editor;
        simulation::StudyBook saved;
        std::map<int, Solved> results; // By study ID
        std::map<int, Failure> failures; // The same
    };
    /// Continues with this content, and puts there what was shown before.
    void Exchange(Content& with);
    void Reset();
    /// Empty when the document has no study.
    [[nodiscard]] std::string Save() const;
    /// The reason when the text cannot be read. The document has no studies then.
    [[nodiscard]] std::string Load(const std::string& text);
    [[nodiscard]] bool IsModified() const;
    void MarkSaved();
    /// The model may have changed. The browser calls this whenever it is filled again.
    void ModelChanged();

    /// Asks how a circuit board is cooled and adds a study of its temperature.
    void AddBoardHeat(const electronics::Device& device, const electronics::DeviceHeat& heat);

    // --- The view ---
    /// Loads, supports and results are only shown while the tab is open.
    void ShowTab(bool open);
    void Undo(bool redo);
    /// Adds the studies to the model browser.
    void AddToBrowser(QTreeWidgetItem* root,
                      const std::function<QTreeWidgetItem*(QTreeWidgetItem*, const QString&, const QString&)>& add);
    /// Runs what a double-click on a row of the browser does. False for other rows.
    bool OpenBrowserItem(const QTreeWidgetItem* item);
    bool ShowBrowserMenu(const QTreeWidgetItem* item, const QPoint& at);
    /// True while the browser shows the page of the studies instead of the model.
    [[nodiscard]] bool HasBrowserPage();
    /// The commands around the pointer after a right-click on a face, while the tab is open.
    [[nodiscard]] std::optional<std::array<QString, 8>> FaceMenu() const;
    bool DeleteBrowserItem(const QTreeWidgetItem* item);

private:
    friend class ResultProbes;
    friend class SimulationBrowser;
    using Study = simulation::Study;

    void OnNewStudy();
    void OnEditStudy();
    void OnCopyStudy();
    void OnDeleteStudy(int id);
    /// `part` is the place of the body in the study.
    void OnMaterial(int part = 0);
    /// `contactId` is the pair that the panel shows first, or 0 for all of them.
    void OnContacts(int contactId = 0);
    void OnPrinting();
    void OnPrintDirection();
    void OnReinforce();
    void OnSaveForSlicer();
    void OnFluid();
    void OnSurroundings();
    void OnSupport(simulation::SupportKind kind);
    void OnLoad(simulation::LoadKind kind);
    void OnMeshSettings();
    void OnLocalSize();
    void OnSolve();
    void OnReport();
    void OnCompare();
    void OnLighterShapes();
    void OnForceCurve();
    /// Shows the shapes side by side and adds those that the user picks.
    void ShowLighterShapes(const Study& study, const simulation::LighterShapes& found);

    /// Asks for the study's name, kind and body. False when the user cancels.
    bool StudyPanel(Study& study, bool isNew);
    bool SupportPanel(const Study& study, simulation::Support& support, bool isNew);
    bool LoadPanel(const Study& study, simulation::Load& load, bool isNew);
    /// Around all bodies of a study.
    [[nodiscard]] std::optional<kernel::BoundingBox> BoxOf(const Study& study) const;
    /// Puts a fan into a round hole or on a flat wall.
    void PlaceFan(const viewport::SelectionInfo& item, QDoubleSpinBox& diameter, const std::array<QDoubleSpinBox*, 3>& middle, QComboBox& direction) const;
    bool LocalSizePanel(const Study& study, simulation::LocalSize& size, bool isNew);
    /// A field for faces of the study's bodies, with the ones that are given.
    PickField* AddFaces(ParameterDialog& panel, const Study& study, const std::vector<std::string>& ids, bool isNew, bool isOptional = false);
    [[nodiscard]] QString FacesProblem(const Study& study, const PickField& faces) const;
    /// How the study names the faces in the field.
    [[nodiscard]] static std::vector<std::string> FaceKeys(const Study& study, const PickField& faces);
    [[nodiscard]] std::optional<int> FaceIndex(const Study& study, const std::string& key) const;
    /// Shows the study as the panel has it while it is open.
    void Follow(ParameterDialog& panel, std::function<Study()> current);
    void EndPanel();

    /// Everything that solving the study needs. Says why and returns nothing when it cannot be solved.
    [[nodiscard]] std::optional<simulation::RunRequest> RequestFor(const Study& study);
    /// Keeps the window busy until the work in another thread is done.
    /// With `enough`, a second button ends the work early and keeps its results.
    void ShowProgress(const QString& title, std::atomic<bool>& cancelled, const std::function<bool()>& isDone,
                      const std::function<QString()>& text, std::atomic<bool>* enough = nullptr);

    /// The study that is shown. Asks for a new one when there is none.
    [[nodiscard]] std::optional<Study> CurrentStudy();
    /// Replaces the study with the same ID, or adds it, as one undo step.
    void Store(Study study, int nextId, const QString& message);
    void SetActive(int id);
    void SelectTab();
    /// What the document and the last calculation say about a study.
    [[nodiscard]] simulation::StudySurroundings AroundOf(const Study& study) const;
    [[nodiscard]] simulation::Readiness ReadinessOf(const Study& study) const;
    /// True when both have the same results.
    [[nodiscard]] static bool SameCalculation(const Study& a, const Study& b);
    void UpdateSolveButton();
    void DeleteResults(int studyId);
    /// Leaves a support or a load out of the calculation, or takes it back in.
    void SuppressItem(int studyId, int itemId, bool on);
    void OnSaveInput();
    void EditItem(int studyId, int itemId);
    void DeleteItem(int studyId, int itemId);
    [[nodiscard]] const Study* Find(int id) const;

    /// What the study is about: a body, or the closed outside of a whole rocket.
    [[nodiscard]] kernel::Result<kernel::Shape> ShapeOf(const Study& study) const;
    /// The shapes of all bodies of the study, the main one first. Empty when one is missing.
    [[nodiscard]] std::vector<std::shared_ptr<const kernel::ShapeImpl>> ShapesOf(const Study& study) const;
    [[nodiscard]] kernel::Result<kernel::Shape> ShapeOfPart(const Study& study, const std::string& bodyId) const;
    /// "A, B and 3 more"
    [[nodiscard]] QString NamesOf(const Study& study) const;
    /// The same question without making the shape.
    [[nodiscard]] bool HasShape(const Study& study) const;
    /// The bodies of the rocket that the study is about. Empty for other studies.
    [[nodiscard]] std::vector<std::string> RocketBodies(const Study& study) const;
    void Changed();

    [[nodiscard]] const Solved* CurrentResult() const;
    [[nodiscard]] bool IsOutOfDate(int studyId) const;
    [[nodiscard]] static QString IconOf(simulation::SupportKind kind);
    [[nodiscard]] static QString IconOf(simulation::LoadKind kind);
    void UpdateRibbon();
    void UpdateView();
    void ShowSymbols(const Study* study);
    void ShowResult();
    void ClearResult();
    /// The panel over the view, made when it is first needed.
    ResultLegend& Legend();
    /// The bodies of a result as the legend wants them: whole or cut, and with the probes.
    [[nodiscard]] viewport::ResultSurface ShownSurface(const Solved& solved, std::size_t step, simulation::Quantity quantity, double scale);
    void ZoomToItem(int studyId, int itemId);
    [[nodiscard]] viewport::ResultSurface Surface(const Solved& solved, std::size_t step, simulation::Quantity quantity,
                                                 double scale) const;
    /// `place` says how far a cut lies from one side of the region to the other, from 0 to 1.
    [[nodiscard]] viewport::ResultSurface FlowSurface(const Solved& solved, simulation::Quantity quantity, int view,
                                                     double place) const;
    /// The air of a cooling study, in the colors of the parts or beside plain ones.
    [[nodiscard]] viewport::ResultSurface AirSurface(const Solved& solved, simulation::Quantity quantity, int view, double place) const;
    [[nodiscard]] kernel::BoundingBox AirRegion(const Solved& solved) const;
    [[nodiscard]] static QString CoolingMessage(const simulation::CoolingResult& cooling);
    /// The directions along the axes, for the choice of the one that is upward.
    [[nodiscard]] static QStringList UpwardNames();
    [[nodiscard]] static int UpwardIndex(const kernel::Vec3& up);
    [[nodiscard]] static kernel::Vec3 UpwardAt(int index);
    /// The space around the body that the view of a flow shows.
    [[nodiscard]] kernel::BoundingBox FlowRegion(const Solved& solved) const;
    [[nodiscard]] std::vector<kernel::Vec3> MovedPoints(double scale) const;
    [[nodiscard]] double Scale(const Solved& solved, std::size_t step) const;
    void NextFrame();
    [[nodiscard]] std::string ReportText();
    /// A PNG picture in base 64.
    [[nodiscard]] std::string CurvePicture(const simulation::ImpactResult& impact) const;

    // For the helpers below, which the workspace does not know
    [[nodiscard]] viewport::ViewportWidget* View() const { return workspace_.viewport_; }
    [[nodiscard]] QWidget* ViewHost() const { return workspace_.viewportHost_; }
    [[nodiscard]] QTreeWidget* BrowserTree() const { return workspace_.modelBrowser_; }
    void RefreshRows() { workspace_.RefreshBrowser(); }

    DesktopWorkspace& workspace_;
    SimulationBrowser* browser_ = nullptr; // A child of this
    SolverLog* log_ = nullptr;             // A child of the workspace
    ResultProbes* probes_ = nullptr;       // A child of this
    ResultLegend* legend_ = nullptr;       // Over the 3D view, with the first result
    simulation::StudyEditor editor_;
    simulation::StudyBook saved_;
    std::map<int, Solved> results_; // By study ID
    std::map<int, Failure> failures_; // By study ID
    int solving_ = 0;               // The study that is being calculated, or 0
    /// The outside of a rocket, for as long as its bodies stay the same.
    struct Outside {
        std::vector<std::shared_ptr<const kernel::ShapeImpl>> bodies;
        kernel::Result<kernel::Shape> shape;
    };
    mutable std::map<std::string, Outside> outsides_; // By rocket ID
    bool open_ = false;
    bool updating_ = false;

    QComboBox* studies_ = nullptr;
    QComboBox* quantity_ = nullptr;
    QComboBox* step_ = nullptr;
    QComboBox* part_ = nullptr; // Which of several parts is shown
    QWidget* partColumn_ = nullptr;
    QWidget* curve_ = nullptr; // The button for the force of an impact
    QComboBox* scale_ = nullptr;
    QComboBox* flowView_ = nullptr;
    QSlider* cut_ = nullptr;
    QToolButton* materialButton_ = nullptr;
    QToolButton* contactsButton_ = nullptr;
    QToolButton* printingButton_ = nullptr;
    std::vector<QToolButton*> printTools_;
    QToolButton* fluidButton_ = nullptr;
    QToolButton* localSize_ = nullptr;
    QToolButton* solve_ = nullptr;
    QToolButton* probe_ = nullptr;
    QToolButton* showLegend_ = nullptr;
    QString solveTip_; // Without what is missing
    QToolButton* show_ = nullptr;
    QToolButton* animate_ = nullptr;
    QToolButton* extremes_ = nullptr;
    QToolButton* mesh_ = nullptr;
    QToolButton* report_ = nullptr;
    std::vector<std::pair<simulation::SupportKind, QToolButton*>> supportButtons_;
    std::vector<std::pair<simulation::LoadKind, QToolButton*>> loadButtons_;

    // What the view shows
    std::vector<kernel::Vec3> restPoints_;
    std::vector<kernel::Vec3> movement_;
    double shownScale_ = 0.0;
    QTimer animation_;
    double phase_ = 0.0;
    int phaseFrames_ = 0; // Since the last moment of an impact
};

} // namespace spark3d::ui::desktop
