#pragma once

#include "spark3d/electronics/device.hpp"
#include "spark3d/electronics/heat.hpp"
#include "spark3d/simulation/optimize_shape.hpp"
#include "spark3d/simulation/results.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/simulation/study.hpp"
#include "spark3d/simulation/study_steps.hpp"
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
class StudyGuide;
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
    /// All that belongs to one document.
    struct Content {
        simulation::StudyEditor editor;
        simulation::StudyBook saved;
        std::map<int, Solved> results; // By study ID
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
    [[nodiscard]] const simulation::StudyBook& Book() const { return editor_.Get(); }
    /// Replaces all studies as one undo step.
    void SetBook(simulation::StudyBook book);
    /// Everything that solving the study needs, or why its bodies cannot be used. See also simulation::MissingInput.
    [[nodiscard]] kernel::Result<simulation::RunRequest> Prepare(const simulation::Study& study) const;
    /// Solves it in the thread that calls. The shapes are still missing in the answer.
    [[nodiscard]] static kernel::Result<Solved> Solve(const simulation::RunRequest& request);
    /// Shows these results of a study.
    void Keep(int studyId, Solved solved);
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
    bool DeleteBrowserItem(const QTreeWidgetItem* item);

private:
    friend class LoadForm; // The panel of one load of a study
    friend class BoardHeatPanel; // The panel that makes a study from the heat of a board
    friend class PrintingPanel; // The panel for how a part is printed
    friend class MaterialPanel; // The panel for the material of a study
    friend class SymbolDrawing; // The signs of loads and supports in the 3D view
    friend class StudyComparison; // The window that shows two studies side by side
    friend class ContactPanel; // The panel for what happens where parts touch
    friend class ShapeWindow; // The window with the lighter shapes that were found
    friend class StudyQuestions; // The panel for a new or changed study
    friend class SimulationRibbon; // Builds the buttons of the Simulate tab
    bool Lost(const simulation::Study& study, const std::vector<std::string>& faces);
    /// The rows below a study
    void AddStudyItems(const simulation::Study& study, QTreeWidgetItem* top, bool isNew,
                       const std::map<int, Solved>::const_iterator& solved, const QString& gone,
                       const std::function<QTreeWidgetItem*(QTreeWidgetItem*, const QString&, const QString&)>& add);
    /// The rows of the loads and of the finer places of a study
    void AddLoadItems(const simulation::Study& study, bool isNew, const std::map<int, Solved>::const_iterator& solved,
                      QTreeWidgetItem* top, const QString& gone,
                      const std::function<QTreeWidgetItem*(QTreeWidgetItem*, const QString&, const QString&)>& add);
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
    void OnRefine();
    void OnSolve();
    /// Chooses the view of a flow that does not hide a rocket.
    void ShowBehind(const Study& study, const Solved& solved);
    /// Says in the status bar what the results mean.
    void Tell(const Study& study, const simulation::StudyResult& solved);
    void BuildGuide(QToolButton& toggle);
    void UpdateGuide();
    void FollowGuide(simulation::StudyStepKind step);
    void OnReport();
    void OnCompare();
    void OnLighterShapes();
    void OnForceCurve();
    void OnWeldStrength();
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

    /// The same as Prepare. Says why and returns nothing when it cannot be solved.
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

    DesktopWorkspace& workspace_;
    simulation::StudyEditor editor_;
    simulation::StudyBook saved_;
    std::map<int, Solved> results_; // By study ID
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
    QWidget* welds_ = nullptr; // The button for the strength of welds
    QComboBox* scale_ = nullptr;
    QComboBox* flowView_ = nullptr;
    QSlider* cut_ = nullptr;
    QToolButton* materialButton_ = nullptr;
    QToolButton* contactsButton_ = nullptr;
    QToolButton* printingButton_ = nullptr;
    std::vector<QToolButton*> printTools_;
    QToolButton* fluidButton_ = nullptr;
    QToolButton* localSize_ = nullptr;
    QToolButton* refine_ = nullptr;
    StudyGuide* guide_ = nullptr;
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
