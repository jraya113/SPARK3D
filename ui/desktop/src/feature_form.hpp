#pragma once

#include "parameter_dialog.hpp"
#include "spark3d/document/sheet_metal_style.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/rocketry/parts_catalog.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/handle.hpp"

#include <QPointer>
#include <QTimer>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QListWidget;

namespace spark3d::ui::desktop {

class SweepTable;

/// The inputs of one feature in a command panel. The same form makes a new feature and edits an
/// existing one, and shows the result in the 3D view while the user changes it.
class FeatureForm final : public QObject {
public:
    /// `start` is the feature to edit, or a new one without an ID.
    FeatureForm(DesktopWorkspace& workspace, ParameterDialog& panel, document::FeatureNode start);
    ~FeatureForm() override;

    /// The command Press Pull: pulls a face, rounds an edge.
    static void RunPressPull(DesktopWorkspace& workspace);

    /// Adds the inputs that the type of the feature needs. False when it has none.
    bool Build();
    /// True when the user accepted. The feature worked in the last preview then.
    [[nodiscard]] bool Run();
    /// The feature as the user has filled it in.
    [[nodiscard]] document::FeatureNode Read() const;
    /// Lets the arrows of a placed part jump by a length and an angle that the user can type.
    void MoveInSteps(bool on) { inSteps_ = on; }
    /// The body that the new one takes the place of in the view, or nothing.
    [[nodiscard]] const std::string& HideAfter() const { return hideAfter_; }
    /// More bodies that get a feature like this one, or nothing.
    [[nodiscard]] const std::vector<std::string>& AlsoFor() const { return alsoFor_; }
    /// More features that are made in the same step, such as the same screw in other holes, or nothing.
    [[nodiscard]] const std::vector<document::FeatureNode>& AlsoMake() const { return alsoMake_; }
    /// The edges or faces that were picked for a standard part to sit on: one for the feature, and one for each of AlsoMake.
    [[nodiscard]] const std::vector<std::string>& SeatItems() const { return seatItems_; }
    /// The standard part goes in from the other side than before.
    [[nodiscard]] bool IsTurnedOver() const { return isTurnedOver_; }
    /// The user touched an input.
    [[nodiscard]] bool WasChanged() const { return changed_; }

private:
    friend class HolePlacing; // Places a hole by clicks
    friend class HoleForm; // The questions of a Hole
    friend class FormEditing; // The questions of a change to a freeform body
    friend class FormStarting; // The questions of a new freeform body
    friend class LayupForm; // The questions of a composite layup
    friend class HarnessForm; // The questions of a wire harness
    friend class LoftForm; // The questions of a Loft
    friend class FaceForm; // The questions of a change to faces
    friend class FilletForm; // The questions of a Fillet
    friend class LatticeForm; // The questions of a Lattice
    friend class DecalForm; // The questions of a Decal
    friend class BridgeForm; // The questions of a curve between two others
    friend class ExtrudeForm; // The questions of an Extrude
    friend class AreaPicks; // The choice of the areas of a sketch
    friend class EdgeFoldForm; // The questions of a flange or hem at an edge

    /// Asks between which connectors or along which lines
    void AskRouteSource(bool connects, QComboBox* source, PickField*& places);
    /// The sketches that a route can follow
    void AddRouteSketches(const std::vector<document::FeatureNode>& features, const std::string& newest, QListWidget* sketches);

    using Kind = viewport::SelectionKind;
    using FeatureType = document::FeatureType;
    enum class Shape { Any, Closed, Open, Lines, Points, Outline }; // Which sketches to offer first
    enum class Unit { Length, Angle, Ratio, Count };

    [[nodiscard]] bool IsNew() const { return start_.id.empty(); }
    /// Changes the offsets of a feature from an older document so that they no longer depend on earlier holes.
    /// It stays where it is.
    void CountFromBorder();
    /// The flat face in `field`, with its origin where the offsets of this feature count from.
    /// For a hole, a round face also has one, which touches it at the angle in `aroundAxis_`.
    [[nodiscard]] kernel::Result<kernel::Plane3> PlacePlane(const PickField* field) const;
    /// The index of the face in `field` when it is round, or -1.
    [[nodiscard]] int RoundFaceIn(const PickField* field) const;
    /// Turns `aroundAxis_` to where the user has clicked on the round face in `field`.
    /// Where the 3D view was clicked last
    [[nodiscard]] std::optional<kernel::Vec3> ClickedPoint() const;
    void TurnToClick(const PickField* field);
    [[nodiscard]] double Value(const char* param, double fallback) const;
    [[nodiscard]] int Whole(const char* param, int fallback) const;
    [[nodiscard]] QString Tr(const char* text) const { return DesktopWorkspace::tr(text); }

    /// A number that is stored as `param`, with its formula. `name` is the object name.
    ValueBox* Number(const char* param, const char* name, const QString& label, Unit unit, double fallback,
                     double min, double max);
    ValueBox* Length(const char* param, const char* name, const QString& label, double fallback,
                     double min = -kReach, double max = kReach);
    ValueBox* Positive(const char* param, const char* name, const QString& label, double fallback);
    ValueBox* Angle(const char* param, const char* name, const QString& label, double fallback,
                    double min = -360.0, double max = 360.0);
    ValueBox* Count(const char* param, const char* name, const QString& label, int fallback);
    QComboBox* Choice(const char* param, const char* name, const QString& label, const QStringList& items,
                      int fallback);
    QCheckBox* Check(const char* param, const char* name, const QString& label, bool fallback = false);

    /// A field for one item, or many. The current selection goes into the first field that takes it.
    PickField* Pick(const char* name, const QString& label, const QString& request, std::vector<Kind> kinds,
                    bool many = false, bool optional = false);
    /// Puts items of the feature that is being edited into a field.
    void Fill(PickField* field, Kind kind, const std::string& bodyId, const std::vector<std::string>& ids);
    /// A button that adds the holes which are like those in the field.
    void AddEqualHoles(PickField* field, std::function<bool()> isUsed);
    PickField* TargetFace(const QString& request);
    PickField* TargetFaces(const QString& label, const QString& request);
    PickField* TargetBody(const QString& request);
    /// The same for a new feature that can be made for several bodies at once. See AlsoFor.
    PickField* TargetBodies(const QString& request);
    /// A face that is stored as toolBodyId and toolFaceId.
    PickField* ToolFace(const char* name, const QString& label, const QString& request, bool optional = false);

    /// With `inSpace`, 3D sketches are offered too.
    QComboBox* SketchChoice(const char* name, const QString& label, Shape shape, const std::string& current, bool inSpace = false);
    /// The sketch that is stored as referenceFeatureId.
    QComboBox* Profile(Shape shape = Shape::Closed);
    QComboBox* AxisLine(QComboBox* sketch);
    /// The areas of the sketch to use, which the user clicks in the view. A single area needs no
    /// click. Null on the tablet, where the feature uses the whole sketch.
    PickField* Areas(QComboBox* sketch);
    /// A point in the largest area that is used, in space.
    [[nodiscard]] std::optional<kernel::Vec3> MiddleOfAreas(const QComboBox* sketch, const PickField* areas) const;

    /// Draws an arrow in the view that sets `box` when it is dragged, with a copy of the box beside
    /// it. `place` tells where it goes, or nothing while it makes no sense. Without `set`, the size of
    /// the new number goes into the box.
    void AddArrow(const char* id, ValueBox* box, std::function<std::optional<viewport::Handle>()> place,
                  std::function<void(double)> set = {});
    /// An arrow out of the middle of a face. `turn` is -1 for one that goes into the body.
    void ArrowOnFace(const char* id, ValueBox* box, const PickField* face, double turn = 1.0);
    /// The same when the side can change. 0 hides the arrow.
    void ArrowOnFace(const char* id, ValueBox* box, const PickField* face, const std::function<double()>& turnNow);
    /// Arrows along X, Y and Z from a point.
    void ArrowsAlongAxes(const std::array<ValueBox*, 3>& boxes, const std::function<std::optional<kernel::Vec3>()>& from);
    /// An arrow away from the body in the middle of the first edge, for its radius or distance.
    void ArrowAtEdge(const char* id, ValueBox* box, const PickField* edges);
    /// The arrows of a flange or hem: its height, its angle and how much of the edge it takes.
    void FoldArrows(ValueBox* length, ValueBox* angle, const QCheckBox* upright, ValueBox* width, ValueBox* start, ValueBox* end);
    /// An arrow that turns around an axis, starting at `from`.
    [[nodiscard]] static std::optional<viewport::Handle> AroundAxis(const kernel::Axis3& axis, const kernel::Vec3& from, double degrees);
    /// An arrow at a place on a plane: along its first or second direction for 0 and 1, or down for -1.
    [[nodiscard]] static viewport::Handle OnPlane(const kernel::Plane3& plane, double u, double v, int along);
    [[nodiscard]] std::optional<kernel::Vec3> MiddleOfBody(const PickField* body) const;
    /// Shows a choice as icons, except on the tablet.
    void AsIcons(QComboBox* choice, const QStringList& icons);
    /// `lift` is how far in front of the sketch the extrusion starts.
    void ExtrudeArrows(QComboBox* sketch, const PickField* areas, QComboBox* side, QComboBox* result,
                       ValueBox* distance, ValueBox* second, const std::function<double()>& lift);
    [[nodiscard]] std::optional<kernel::FaceInfo> InfoOf(const PickField* face) const;
    void PlaceArrows();
    void DragArrow(const std::string& id, double value, double pixel, bool done);
    /// Starts to type into the box beside the arrow. False when the key does not begin a number.
    bool TypeValue(const QKeyEvent& key);
    bool eventFilter(QObject* watched, QEvent* event) override;
    /// The interface with a mouse, and not the tablet's
    [[nodiscard]] bool OnDesktop() const;
    /// Whether the arrows of AddArrow are shown. On the tablet only where its own arrows cannot do the same.
    [[nodiscard]] bool HasArrows() const;
    /// Whether the body has something behind the plane of the sketch, and before it.
    [[nodiscard]] std::pair<bool, bool> SidesOfSketch(const QComboBox* sketch, const std::string& bodyId) const;
    /// Returns the choice of what the feature makes. With `surfaces`, its last item is a surface.
    QComboBox* ResultInputs(QComboBox* sketch, QComboBox* side = nullptr, bool surfaces = false);
    [[nodiscard]] bool IsOpenSketch(const QComboBox* sketch) const;
    /// What a pattern or mirror repeats: the whole body, or features of it.
    PickField* RepeatInputs();
    /// A plane or an axis: a standard one, a work feature, a face, or a sketch when `sketches` is set.
    QComboBox* PlaneInputs(const QString& label, int fallback, bool sketches = false);
    QComboBox* AxisInputs(const char* name, const QString& label, bool workAxes);
    void DirectionInputs(int which, int fallbackCount);
    /// Which copies a pattern leaves out. `copies` lists the numbers and names of all copies now.
    void SkipInputs(std::function<std::vector<std::pair<int, QString>>()> copies);
    /// The same for a pattern whose copies lie in one row.
    void SkipInputs(const ValueBox* count);

    void Extrude();
    void Revolve();
    void Sweep();
    void Loft();
    void Rib();
    void Coil();
    void Emboss();
    void Hole();
    struct HolePlaceInputs {
        PickField* face = nullptr;
        PickField* edges = nullptr;
        ValueBox* u = nullptr;
        ValueBox* v = nullptr;
        std::array<ValueBox*, 2> distances{};
        std::function<bool()> onFace; // False while something else says where the holes go
        std::function<bool()> needsFace{}; // True while the face is asked for. Without it, as `onFace`
    };
    /// The fields for a place on a flat face. Set `onFace` before anything else is done with them.
    [[nodiscard]] HolePlaceInputs AddHolePlace(const QString& request);
    void ShowHolePlace(const HolePlaceInputs& in);
    static void ReadHolePlace(const HolePlaceInputs& in, document::FeatureNode& f);
    /// Where the hole starts, and which way it goes.
    [[nodiscard]] std::optional<kernel::Axis3> HoleAt(const HolePlaceInputs& in) const;
    /// The questions of Press/Pull and of an offset face
    void FaceOffsetInputs();
    /// The questions of a moved face
    void MoveFaceInputs();
    /// The questions of a rib with plain sizes
    void PlainRib();
    /// The questions of a pattern in rows
    void RowsInputs();
    /// The questions of a pattern around an axis
    void CircleInputs();
    /// The questions of a pattern at the points of a sketch
    void PointsInputs();
    /// The questions of parts that follow a pattern inside another part; false when there is none
    [[nodiscard]] bool FollowInputs();
    /// The questions of a pattern along a path
    void PathInputs();
    /// The questions of a moved body
    void MoveBodyInputs();
    /// The questions of a scaled body
    void ScaleInputs();
    /// Lists the patterns inside placed parts
    void ListPatternsInParts(QComboBox* pattern);
    /// A field that takes the pattern of a clicked part
    void PickFollowedPart(QComboBox* pattern);
    /// Lets clicks on the face and on edges place the hole, with arrows for its distances.
    void PlaceByClicks(const HolePlaceInputs& in);
    /// The edges of the model that a field holds.
    [[nodiscard]] std::vector<kernel::EdgeInfo> EdgesIn(const PickField* field) const;
    PickField* RoundedEdges();
    void Fillet();
    void Chamfer();
    void Draft();
    void Align();
    void Boss();
    void SnapFit();
    void Lip();
    void Rest();
    /// The features for 3D-printed parts. False for any other type.
    bool PrintInputs();
    /// Which axis of the model stands upright in the printer.
    QComboBox* UprightAxis();
    void Teardrop();
    void Knurl();
    void Lightening();
    void BoltPocket();
    void TwistLock();
    void EdgeJoint();
    void BodyJoint();
    void PrintHinge();
    void SplitForBed();
    void FitCoupon();
    void MoldedPart();
    void MoldedElement();
    void EditFaces();
    /// EditFaces for one distance, which goes to the feature that made the face when it can.
    void PressPullInputs();
    void SpaceSketchInputs();
    void HelixInputs();
    void ProjectedInputs();
    void CrossingInputs();
    void BridgeInputs();
    /// A whole body or some of its faces, stored as targetBodyId and targetFaceIds. Returns the inputs, with
    /// the choice between the two first.
    std::vector<QWidget*> BodyOrFaces(const QString& label);
    /// Lets a new feature follow a value of the plastic rule, when the document has one.
    void UseRule(ValueBox* box, const char* parameter, double factor = 1.0);
    /// A second body, stored as toolBodyId, which may stay empty.
    PickField* MatingBody(const PickField* body, const QString& label, const QString& request);
    void Slot();
    void Grill();
    void RuleFillet();
    void Sculpt();
    /// Whether the feature works on a whole body or on faces of it. The entries of `items` in this order.
    QComboBox* BodyOrFaces(const QString& label, const QStringList& items);
    void CopyObject();
    void BendPart();
    void Unwrap();
    void Mark();
    void Finish();
    void GlueJoint();
    void Weld();
    void CompositeLayup();
    void Decal();
    void Shell();
    void Thread();
    void Combine();
    void Split();
    void SplitFaces();
    void WorkPlane();
    void WorkAxis();
    void WorkPoint();
    /// Edges of one body, stored as targetEdgeIds.
    PickField* WorkEdges(const char* name, const QString& label, const QString& request, bool many);
    /// Lists with the work points and the center point, stored as referenceFeatureIds.
    std::vector<QComboBox*> WorkPoints(int count);
    void SheetFace();
    void EdgeFold(bool hem);
    /// The face that the sketch was drawn on, until the user picks another one.
    PickField* FaceUnderSketch(QComboBox* sketch, const QString& request);
    void SheetContour();
    void SheetFold();
    void SheetRip();
    void SheetJoin();
    void SheetCut();
    void SheetCorner();
    void SheetConvert();
    void SheetUnfold();
    void SheetRefold();
    void SheetPunch();
    void SheetSideFace();
    void SheetMark();
    void SheetRoll();
    void SheetLoft();
    void Patch();
    void Stitch();
    void Heal();
    void ControlPoints();
    /// All changes of a mesh. The parameter "kind" says which.
    void ChangeMesh();
    void MeshCombine(const std::string& first);
    void MeshTexture(PickField* body);
    void Thicken();
    void EditFitted();
    void EditFreeform();
    void EditScanSolid();
    void OffsetSurfaces();
    void ExtendSurfaceEdges();
    void UndoTrim();
    void TakeApart();
    void TurnOver();
    void Ruled();
    void Trim();
    void ReplaceFaces();
    void Blend();
    void Match();
    /// One edge for each field, when two were selected before the command.
    void FillTwoEdges(PickField* first, PickField* second);
    QComboBox* SmoothnessInput(const char* param, const char* name, const QString& label);
    [[nodiscard]] std::vector<std::string> SurfaceBodies() const;
    /// A body that is stored as toolBodyId.
    PickField* ToolBody(const char* name, const QString& label, const QString& request);
    PickField* SurfaceFaces(const QString& request);
    PickField* SurfaceEdges(const QString& request);
    /// Lets a new value follow a parameter of the sheet metal rule, when this sheet does so too. The
    /// newest sheet counts when `bodyId` is empty.
    void FollowRule(const std::string& bodyId, std::initializer_list<std::pair<ValueBox*, const char*>> values);
    /// The same for a new sheet.
    void NewSheetFollowsRule(std::initializer_list<std::pair<ValueBox*, const char*>> values);
    /// Lets the values of a sheet change with its thickness, until the user types one of them.
    void SheetFollowsThickness(ValueBox* thickness, std::vector<std::pair<ValueBox*, const char*>> values);
    [[nodiscard]] document::FormulaValue SheetFormulas() const;
    /// The values of the sheet with this body, or of the newest sheet.
    [[nodiscard]] sheetmetal::SheetMetalRule RuleOfSheet(const std::string& bodyId) const;
    /// Which part of the library a component is, and what it sits on.
    void StandardPart();
    /// Name and place of a part that is made in the assembly.
    void NewPart();
    /// Which version of its file a part is. Null when the file has only one.
    QComboBox* Version();
    /// Something that comes from another file.
    void Derived();
    /// Where a component lies. Returns the fields of the place and the turns.
    std::array<QDoubleSpinBox*, 6> Placement();
    /// Arrows for these fields: the place, and the turns around X, Y and Z.
    void PlacementArrows(const std::array<ValueBox*, 6>& boxes);
    /// Where a generated part stands. `reach` is about half its size. Returns the field of the face.
    PickField* Stand(double reach);
    /// Of a round face in the field. 0 when it holds none.
    [[nodiscard]] double FaceDiameter(const PickField* face) const;
    /// The feature as the panel describes it now.
    [[nodiscard]] document::FeatureNode Now() const;
    /// The round face in the field is the wall of a hole.
    [[nodiscard]] bool IsHoleFace(const PickField* face) const;
    void GearPair();
    void BeltDrive();
    void Track();
    void Cam();
    void SplineCut();
    void SealRing();
    void CutParts();
    void Lattice();
    void FacePattern();
    void ConnectFaces();
    void Shaft();
    void Spring();
    void Bearing();
    void BoltedJoint();
    /// The holes that get the bolts, on any face and any body.
    PickField* BoltHoles(const std::function<bool()>& inHoles);
    PickField* BoltBodies(const PickField* face);
    void TakeFaceOfSketch(PickField* face, const QComboBox* sketch);
    void FindBodiesBehind(PickField* bodies, const HolePlaceInputs& at, const std::function<bool()>& inHoles);
    /// Turns the choices of the panel into one joint for each face with heads, while `inHoles` says so.
    void ReadBoltHoles(const PickField* holes, const PickField* face, std::function<bool()> inHoles);
    /// Chooses the size that fits the holes, until the user chooses one.
    void FitBoltToHoles(QComboBox* size, const PickField* holes, std::function<bool()> inHoles);
    void Frame();
    void TrimMember();
    void EndCap();
    void Gusset();
    /// The sketches or edges that a frame, pipe or cable follows, or the places that a pipe or cable connects.
    void RouteInputs();
    void Pipe();
    void Harness();
    void MoldSplit();
    void MoldCooling();
    void EjectorPins();
    void MoldBase();
    /// Fills in the cavity when `core` is the core of a mold that was made here.
    void FindOtherHalf(PickField* core, PickField* cavity);
    /// The way a piece of a mold faces the part, for `axis` and `flipped`. It follows the mold that the piece is from.
    void FollowMold(PickField* piece, QComboBox* axis, QCheckBox* flipped);
    /// How two components are held together.
    void Hold();
    /// The parts of a rigid group or a contact set.
    void PartSet();
    void JointOrigin();
    /// A place on a part: a face or an edge, or one of the joint origins when there are any.
    struct Place {
        PickField* pick = nullptr;
        QComboBox* origin = nullptr; // Null without joint origins. Its first entry stands for `pick`

        [[nodiscard]] std::string BodyId() const;
        [[nodiscard]] std::string ItemId() const;
    };
    Place PlaceOnPart(const char* name, const QString& label, const QString& request, const std::string& bodyId,
                      const std::string& itemId, PickField::Points points);
    /// How joints are linked, or how a part follows a cam or a slot.
    void Motion();
    /// The form that a freeform body starts with.
    void NewForm();
    /// Pulls a freeform body into shape.
    void EditForm();
    /// One of the two places that a constraint holds on to.
    /// With `points`, it also takes planes, axes and points of the origin and work features.
    PickField* Side(const char* name, const QString& label, const QString& request, const std::string& bodyId,
                    const std::string& itemId, PickField::Points points = PickField::Points::None);
    /// The plane of a symmetry.
    PickField* PickMiddlePlane();
    /// The lower and the upper end of a motion.
    void Limits(const char* limited, const char* min, const char* max, const QString& label, Unit unit,
                const std::function<bool()>& applies);
    /// The rocket part that this one follows or sits on. Starts with the last one that fits.
    PickField* Joins(const QString& label, const QString& request, bool onTube, bool onRocketOnly = false);
    [[nodiscard]] std::optional<document::RocketJoint> JointOf(const PickField* field) const;
    void RocketMaterial(const char* param, const char* name, const QString& label, int fallback);
    /// `ownDensity` for parts that can come from the list of ready parts.
    void RocketWeight(bool ownDensity = false);
    /// A button that fills in the values of a part that is sold.
    void ReadyPart(rocketry::CatalogKind kind);
    void FillFrom(const rocketry::CatalogPart& part);
    void RocketProfile(rocketry::NoseShape fallback);
    void RocketNose();
    /// Where side boosters stand, on top of what any nose cone needs.
    void SidePlace(PickField* tube);
    void RocketTube();
    void RocketTransition();
    void RocketFins();
    /// A table with the corners of a fin, which is stored as `polygon`.
    QWidget* FinCorners(const std::vector<kernel::Vec2>& corners);
    void RocketMotorMount();
    void RocketLug();
    void RailButtons();
    void RocketLoad();
    ValueBox* OpenHeight();
    /// All numbers of the feature, for types without inputs of their own.
    bool Values();

    [[nodiscard]] bool AddInputs();
    void OnRead(std::function<void(document::FeatureNode&)> write) { writers_.push_back(std::move(write)); }
    /// Runs `update` now and after every change.
    void OnChange(std::function<void()> update);
    void Changed();
    void ShowPreview();
    /// Shows the whole part when another one was chosen from the Content Center and does not fit in the view.
    void FitNewPart(const document::FeatureNode& feature, const document::FeaturePreview& preview);
    [[nodiscard]] QString Problem();

    static constexpr double kReach = 100000.0; // Farther than any part is large

    DesktopWorkspace& workspace_;
    ParameterDialog& panel_;
    document::FeatureNode start_;
    std::vector<std::function<void(document::FeatureNode&)>> writers_;
    std::vector<std::function<void()>> updates_;
    viewport::SelectionInfo offered_; // What was selected when the command started
    std::vector<viewport::SelectionInfo> offeredItems_;
    PickField before_; // The same, to select it again when the panel closes
    QTimer timer_;
    int previewMs_ = 0; // How long the last preview took
    int slowPreviewMs_ = 3000; // After a slower one, the result only comes when the user presses OK
    std::function<void(document::FeatureNode&)> forPreview_; // Makes the preview faster than the result
    bool fresh_ = false; // `problem_` belongs to the current inputs
    QString problem_;
    std::function<QString()> problemOfInputs_; // Why Read() could not use the inputs, or nothing
    mutable std::string hideAfter_; // Set by Read()
    mutable std::vector<std::string> alsoFor_; // Set by Read()
    mutable std::vector<document::FeatureNode> alsoMake_; // Set by Read()
    mutable std::vector<std::string> seatItems_; // Set by Read()
    mutable bool isTurnedOver_ = false;        // Set by Read()
    std::string partInPreview_;                // Type and size from the Content Center
    ValueBox* aroundAxis_ = nullptr;           // Where a hole is on a round face
    bool dragging_ = false; // The mouse sets the inputs, so the preview keeps up with it
    bool changed_ = false;
    struct Arrow {
        std::string id;
        ValueBox* box = nullptr;
        QPointer<ValueBox> beside; // In the view
        std::function<std::optional<viewport::Handle>()> place;
        std::function<void(double)> set;
    };
    std::vector<Arrow> arrows_;
    std::string shownArrow_; // The one with its box in the view
    bool inSteps_ = false;
    ValueBox* lengthStep_ = nullptr; // Only while the arrows jump
    ValueBox* angleStep_ = nullptr;
    bool copying_ = false;   // From one box to the other
    std::map<std::string, std::vector<document::SketchArea>> areas_; // By sketch
    bool updating_ = false;
    std::function<kernel::Result<document::FeaturePreview>(const document::FeatureNode&)> previewWith_; // In place of the usual one
    struct Pull;
    std::shared_ptr<Pull> pull_; // Only of Press Pull
    class SpaceDrawing;
    std::shared_ptr<SpaceDrawing> drawing_; // While the user draws a 3D sketch
    class PointNetEditing;
    std::shared_ptr<SweepTable> sweepTable_;     // Size and twist of a sweep
    class LoftPoints;
    std::shared_ptr<LoftPoints> loftPoints_;     // Points of a loft that belong together
    std::shared_ptr<const meshedit::HeightMap> heights_; // Of a texture
    class MeshPlaces;
    std::shared_ptr<MeshPlaces> meshPlaces_; // Where the user clicked on a mesh
    std::shared_ptr<PointNetEditing> pointNet_; // While the user moves control points
};

} // namespace spark3d::ui::desktop
