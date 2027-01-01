#include "annotation_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/mbd/advice.hpp"
#include "spark3d/mbd/sketch_sizes.hpp"

#include "annotation_model.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "sign_form.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/mbd/welds.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using mbd::Annotation;
using mbd::AnnotationSet;
using mbd::SizeKind;
using mbd::SizeTolerance;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

QString NameOf(SizeKind kind) {
    switch (kind) {
    case SizeKind::Distance: return DesktopWorkspace::tr("Length or distance");
    case SizeKind::Diameter: return DesktopWorkspace::tr("Diameter");
    case SizeKind::Radius: return DesktopWorkspace::tr("Radius");
    case SizeKind::Angle: return DesktopWorkspace::tr("Angle");
    }
    return {};
}

mbd::Sight SightOf(const viewport::CameraState& camera) {
    const auto minus = [](const std::array<double, 3>& a, const std::array<double, 3>& b) {
        return kernel::Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    };
    const auto unit = [](const kernel::Vec3& v) {
        const double length = std::hypot(v.x, v.y, v.z);
        return length > 0.0 ? kernel::Vec3{v.x / length, v.y / length, v.z / length} : kernel::Vec3{0.0, 0.0, 1.0};
    };
    return {unit(minus(camera.position, camera.focalPoint)), unit({camera.viewUp[0], camera.viewUp[1], camera.viewUp[2]})};
}

std::vector<mbd::Reference> ReferencesOf(const std::vector<SelectionInfo>& items) {
    std::vector<mbd::Reference> out;
    for (const auto& item : items) {
        out.push_back({item.bodyId, item.subId, item.kind == SelectionKind::Edge});
    }
    return out;
}

/// What a weld comes to, or why there is none.
QString WeldText(const drawing::ModelWeld& weld, int places, double density, document::LengthUnit unit) {
    const QString problem = QString::fromStdString(weld.problem);
    if (weld.length <= 0.0) {
        return problem + QStringLiteral(".");
    }
    const double grams = weld.volume * density * 1.0e-6;
    QString text = DesktopWorkspace::tr("Length: %1").arg(viewport::LengthText(weld.length, unit, 1));
    if (grams > 0.0) {
        text += QStringLiteral("\n") + DesktopWorkspace::tr("Weight: %1 g").arg(QString::number(grams, 'f', 1));
    }
    if (places > 1) {
        text += QStringLiteral("\n") + DesktopWorkspace::tr("In all %1 places: %2").arg(QString::number(places), viewport::LengthText(places * weld.length, unit, 1));
        text += grams > 0.0 ? QStringLiteral(", %1 g").arg(QString::number(places * grams, 'f', 1)) : QString();
    }
    return problem.isEmpty() ? text : text + QStringLiteral("\n") + problem + QStringLiteral(".");
}

/// The inputs of a size.
struct SizeForm {
    QComboBox* kind = nullptr;
    QComboBox* tolerance = nullptr;
    ValueBox* upper = nullptr;
    ValueBox* lower = nullptr;
    QLineEdit* fit = nullptr;
    QLabel* limits = nullptr;
    QSpinBox* decimals = nullptr;
    QLineEdit* prefix = nullptr;
    QLineEdit* suffix = nullptr;

    void AddTo(ParameterDialog& panel, const mbd::Size& size) {
        const auto tr = [](const char* text) { return DesktopWorkspace::tr(text); };
        kind = panel.AddChoice(QStringLiteral("kind"), tr("Size:"), {});
        tolerance = panel.AddChoice(QStringLiteral("tolerance"), tr("Tolerance:"),
                                    {tr("General"), tr("Symmetric (±)"), tr("Upper and lower"), tr("Limits"), tr("Fit, such as H7"),
                                     tr("Exact, in a box"), tr("Reference, in brackets")});
        tolerance->setCurrentIndex(static_cast<int>(size.tolerance));
        upper = panel.AddLength(QStringLiteral("upper"), tr("Upper:"), size.upper, -1000.0, 1000.0);
        lower = panel.AddLength(QStringLiteral("lower"), tr("Lower:"), size.lower, -1000.0, 1000.0);
        fit = panel.AddText(QStringLiteral("fit"), tr("Fit:"), QString::fromStdString(size.fit));
        limits = panel.AddNote(QStringLiteral("limits"));
        decimals = panel.AddCount(QStringLiteral("decimals"), tr("Decimals:"), size.decimals, 0, 6);
        prefix = panel.AddText(QStringLiteral("prefix"), tr("Text before:"), QString::fromStdString(size.prefix));
        suffix = panel.AddText(QStringLiteral("suffix"), tr("Text after:"), QString::fromStdString(size.suffix));
    }
    /// Offers the sizes that the picked items have. Keeps the chosen one if it is among them.
    void Offer(const std::vector<SizeKind>& kinds, SizeKind wanted) const {
        const QSignalBlocker quiet(kind);
        kind->clear();
        for (const auto each : kinds) {
            kind->addItem(NameOf(each), static_cast<int>(each));
        }
        kind->setCurrentIndex(std::max(0, kind->findData(static_cast<int>(wanted))));
    }
    [[nodiscard]] SizeTolerance Tolerance() const { return static_cast<SizeTolerance>(tolerance->currentIndex()); }
    [[nodiscard]] mbd::Size Read(SizeKind before) const {
        mbd::Size size;
        size.kind = kind->currentIndex() < 0 ? before : static_cast<SizeKind>(kind->currentData().toInt());
        size.tolerance = Tolerance();
        size.upper = upper->value();
        size.lower = lower->value();
        size.fit = fit->text().trimmed().toStdString();
        size.decimals = decimals->value();
        size.prefix = prefix->text().toStdString();
        size.suffix = suffix->text().toStdString();
        return size;
    }
    void Show(ParameterDialog& panel, std::optional<double> nominal, const mbd::AnnotationSet& set) const {
        const auto now = Tolerance();
        const bool isAngle = kind->currentIndex() >= 0 && kind->currentData().toInt() == static_cast<int>(SizeKind::Angle);
        const bool hasBoth = now == SizeTolerance::Deviation || now == SizeTolerance::Limits;
        for (auto* box : {upper, lower}) {
            const QSignalBlocker quiet(box);
            isAngle ? box->ShowAsNumber(QStringLiteral("°")) : box->ShowAsLength(panel.Unit());
        }
        panel.SetShown(upper, hasBoth || now == SizeTolerance::Symmetric);
        panel.SetShown(lower, hasBoth);
        panel.SetShown(fit, now == SizeTolerance::Fit);
        QString text;
        if (nominal && (now == SizeTolerance::General || now == SizeTolerance::Fit)) {
            const auto size = Read(SizeKind::Distance);
            const auto found = mbd::LimitsOf(size, *nominal, set, document::MillimetersIn(panel.Unit()));
            const auto number = [&](double value) {
                return QString::number(isAngle ? value : value / document::MillimetersIn(panel.Unit()), 'f',
                                       isAngle || panel.Unit() == document::LengthUnit::Millimeter ? 3 : 4);
            };
            if (found) {
                text = DesktopWorkspace::tr("From %1 to %2").arg(number(*nominal + found->lower), number(*nominal + found->upper));
            } else if (now == SizeTolerance::General) {
                text = set.general == mbd::GeneralTolerance::None
                           ? DesktopWorkspace::tr("The part has no general tolerance yet. Choose one under Annotate > Settings.")
                           : DesktopWorkspace::tr("The general tolerance does not cover this size.");
            }
        }
        limits->setText(text);
        panel.SetShown(limits, !text.isEmpty());
    }
    [[nodiscard]] QString Problem(double nominal) const {
        const auto now = Tolerance();
        if ((now == SizeTolerance::Deviation || now == SizeTolerance::Limits) && lower->value() > upper->value()) {
            return DesktopWorkspace::tr("The upper value must not be below the lower one.");
        }
        if (now == SizeTolerance::Symmetric && upper->value() < 0.0) {
            return DesktopWorkspace::tr("The tolerance must not be negative.");
        }
        if (now == SizeTolerance::Fit) {
            return QString::fromStdString(mbd::FitLimits(fit->text().trimmed().toStdString(), nominal).error);
        }
        return {};
    }
};

} // namespace

AnnotationModel& AnnotationCommands::Annotations() {
    if (!annotations_ || annotations_->contentId != workspace_.session_.ContentId()) {
        annotations_ = std::make_shared<AnnotationModel>(workspace_.session_);
    }
    return *annotations_;
}

std::vector<drawing::ModelAnnotation> AnnotationCommands::ShownAnnotations() {
    const auto& model = Annotations();
    return mbd::Shown(model.set, model.part);
}

std::vector<AnnotationCommands::AnnotationRow> AnnotationCommands::AnnotationRows() {
    std::vector<AnnotationRow> rows;
    const auto& model = Annotations();
    for (const auto& item : model.set.items) {
        AnnotationRow row;
        row.id = item.id;
        row.text = QString::fromStdString(mbd::Describe(item, model.part, model.set.standard)).simplified();
        row.hidden = item.hidden;
        row.lost = std::any_of(item.on.begin(), item.on.end(), [&](const auto& on) { return !model.part.Find(on); });
        if (const auto* sign = std::get_if<drawing::Sign>(&item.content)) {
            row.kind = SignTitle(*sign);
            row.icon = std::holds_alternative<drawing::Datum>(*sign)                ? QStringLiteral("model-datum")
                       : std::holds_alternative<drawing::SurfaceTexture>(*sign)     ? QStringLiteral("model-surface")
                       : std::holds_alternative<drawing::GeometricTolerance>(*sign) ? QStringLiteral("model-tolerance")
                                                                                    : QStringLiteral("model-weld");
        } else {
            const bool isNote = std::holds_alternative<mbd::Note>(item.content);
            row.kind = isNote ? tr("Note") : tr("Size");
            row.icon = isNote ? QStringLiteral("model-note") : QStringLiteral("model-size");
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

bool AnnotationCommands::StoreAnnotations(const AnnotationSet& set, const QString& success) {
    return workspace_.Report(workspace_.session_.SetRecord(mbd::kAnnotationsRecord, mbd::Serialize(set)), success);
}

/// The annotations, and the sizes of sketches that show theirs.
void AnnotationCommands::ShowOnModel(std::vector<drawing::ModelAnnotation> annotations, int selected) {
    const auto sizes = mbd::SketchSizes(workspace_.session_);
    annotations.insert(annotations.end(), sizes.begin(), sizes.end());
    workspace_.viewport_->ShowAnnotations(annotations, selected);
}

/// Shows what the document holds again, after a preview.
void AnnotationCommands::RefreshAnnotations() {
    if (workspace_.viewport_) {
        const auto& model = Annotations();
        ShowOnModel(model.set.shown ? ShownAnnotations() : std::vector<drawing::ModelAnnotation>{}, selectedAnnotation_);
    }
}

SelectionInfo AnnotationCommands::ItemOf(const mbd::Reference& reference) const {
    SelectionInfo item;
    const auto find = [&](SelectionKind kind, const auto& all) {
        for (const auto& each : all) {
            if (each.id == reference.item) {
                item = {kind, reference.body, reference.item, each.currentIndex, reference.item};
            }
        }
    };
    if (reference.edge) {
        find(SelectionKind::Edge, workspace_.session_.ListEdges(reference.body));
    } else {
        find(SelectionKind::Face, workspace_.session_.ListFaces(reference.body));
    }
    return item;
}

void AnnotationCommands::SelectAnnotation(int id) {
    const auto* item = Annotations().set.Find(id);
    std::vector<SelectionInfo> items;
    if (item) {
        for (const auto& reference : item->on) {
            if (auto each = ItemOf(reference); each.kind != SelectionKind::None) {
                items.push_back(std::move(each));
            }
        }
    }
    if (workspace_.viewport_) {
        workspace_.pickedByMouse_ = false;
        workspace_.viewport_->SetSelectedItems(items); // Clears the selected annotation
    }
    selectedAnnotation_ = item ? id : 0;
    RefreshAnnotations();
    if (item) {
        emit workspace_.StatusMessage(QString::fromStdString(mbd::Describe(*item, Annotations().part, Annotations().set.standard)).simplified());
    }
}

void AnnotationCommands::DragAnnotation(int id, const kernel::Vec3& by, bool done) {
    if (ParameterDialog::Current()) {
        return;
    }
    auto set = Annotations().set;
    auto* item = set.Find(id);
    if (!item) {
        return;
    }
    item->offset = {item->offset.x + by.x, item->offset.y + by.y, item->offset.z + by.z};
    selectedAnnotation_ = id;
    if (done) {
        StoreAnnotations(set, tr("Moved the annotation."));
    } else if (workspace_.viewport_) {
        ShowOnModel(mbd::Shown(set, Annotations().part), id);
    }
}

bool AnnotationCommands::MayAnnotate() {
    if (const auto& error = Annotations().error; !error.empty()) {
        workspace_.Refuse(tr("The annotations of this document cannot be read: %1").arg(QString::fromStdString(error)));
        return false;
    }
    return workspace_.RequireBodies();
}

void AnnotationCommands::EditAnnotation(int id) {
    if (const auto* item = Annotations().set.Find(id)) {
        if (!item->weld.empty()) { // The symbol says what the weld is.
            workspace_.EditFeature(QString::fromStdString(item->weld));
            return;
        }
        EditAnnotation(Annotation(*item));
    }
}

void AnnotationCommands::OnAnnotationActivated(int id) {
    // The view must be done with the mouse before the panel opens.
    QMetaObject::invokeMethod(this, [this, id]() { ParameterDialog::RunCommand(&workspace_, [this, id]() { EditAnnotation(id); }); }, Qt::QueuedConnection);
}

void AnnotationCommands::DeleteAnnotation(int id) {
    auto set = Annotations().set;
    if (const auto* item = set.Find(id); item && !item->weld.empty()) {
        HideAnnotation(id, true); // It belongs to the weld.
        return;
    }
    if (std::erase_if(set.items, [id](const auto& item) { return item.id == id; }) > 0) {
        selectedAnnotation_ = 0;
        StoreAnnotations(set, tr("Deleted the annotation."));
    }
}

void AnnotationCommands::HideAnnotation(int id, bool hide) {
    auto set = Annotations().set;
    if (auto* item = set.Find(id)) {
        item->hidden = hide;
        StoreAnnotations(set, hide ? tr("The annotation is hidden, also on drawings.") : tr("The annotation is shown again."));
    }
}

/// The panel of an annotation in the 3D view
class AnnotationEditing {
public:
    AnnotationEditing(AnnotationCommands& workspace, Annotation item, const std::shared_ptr<AnnotationModel>& model,
                      const mbd::PartFeatures& part, bool isNew, mbd::AnnotationSet& set,
                      std::variant<drawing::Balloon, drawing::Datum, drawing::SurfaceTexture, drawing::GeometricTolerance,
                                   drawing::Weld, drawing::OwnSign> const* sign,
                      mbd::Size const* size, const QString& title, bool isWeld, bool takesTwo)
        : workspace_(workspace),
          item_(std::move(item)),
          model_(model),
          part_(part),
          isNew_(isNew),
          set_(set),
          sign_(sign),
          size_(size),
          title_(title),
          isWeld_(isWeld),
          takesTwo_(takesTwo) {}

    void Run();

private:
    void BuildPanel();
    void Place();
    void Update();
    void ShowSizes(bool isMoved);
    void ShowPreview(bool isMoved);
    void Finish();

    AnnotationCommands& workspace_;
    Annotation item_;
    const std::shared_ptr<AnnotationModel>& model_;
    const mbd::PartFeatures& part_;
    bool isNew_;
    mbd::AnnotationSet& set_;
    std::variant<drawing::Balloon, drawing::Datum, drawing::SurfaceTexture, drawing::GeometricTolerance, drawing::Weld,
                 drawing::OwnSign> const* sign_;
    mbd::Size const* size_;
    const QString& title_;
    bool isWeld_;
    bool takesTwo_;
    ParameterDialog panel_{title_, &workspace_.workspace_};
    PickField* field_ = nullptr;
    SizeForm sizes_;
    SignForm signs_;
    QPlainTextEdit* text_ = nullptr;
    QLabel* made_ = nullptr;
    QCheckBox* turn_ = nullptr;
    Annotation before_;
    bool isPlaced_ = false;
    bool isOffered_ = false;
    std::vector<SelectionInfo> items_;
};

void AnnotationEditing::Run() {
    BuildPanel();

    before_ = item_;
    isPlaced_ = !isNew_;
    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Update(); });
    QObject::connect(&panel_, &ParameterDialog::FieldActivated, &workspace_,
                     [this]() { workspace_.workspace_.ShowPickField(*panel_.ActiveField()); });
    panel_.SetCheck([&]() {
        Update();
        if (size_) {
            const auto nominal = mbd::Nominal(item_, part_);
            return !nominal
                       ? AnnotationCommands::tr(
                             "These have no size in common. Pick a round face or edge, a straight edge, or two flat or round ones.")
                       : sizes_.Problem(*nominal);
        }
        return sign_ ? signs_.check() : std::get<mbd::Note>(item_.content).text.empty() ? AnnotationCommands::tr("Write the text first.")
                                                                                        : QString();
    });
    if (isNew_) {
        for (const auto& each : workspace_.workspace_.selectedItems_) {
            if (each.kind == SelectionKind::Face || each.kind == SelectionKind::Edge) {
                items_.push_back(each);
            }
        }
    } else {
        for (const auto& reference : item_.on) {
            if (auto each = workspace_.ItemOf(reference); each.kind != SelectionKind::None) {
                items_.push_back(std::move(each));
            }
        }
    }
    Finish();
}

void AnnotationEditing::BuildPanel() {
    PickField wanted;
    wanted.request = isWeld_     ? AnnotationCommands::tr("Select the two faces that are welded together, or one face or edge")
                     : takesTwo_ ? AnnotationCommands::tr("Select one or two faces or edges")
                                 : AnnotationCommands::tr("Select a face or an edge");
    wanted.kinds = {SelectionKind::Face, SelectionKind::Edge};
    wanted.many = wanted.manyBodies = wanted.mixed = true;
    field_ = panel_.AddPickField(QStringLiteral("items"), AnnotationCommands::tr("On:"), wanted);
    if (size_) {
        sizes_.AddTo(panel_, *size_);
    } else if (sign_) {
        signs_ = AddSignFields(panel_, *sign_, set_.standard);
    } else {
        text_ = panel_.AddLines(QStringLiteral("text"), AnnotationCommands::tr("Text:"),
                                QString::fromStdString(std::get<mbd::Note>(item_.content).text));
    }
    made_ = isWeld_ ? panel_.AddNote(QStringLiteral("weldResult")) : nullptr;
    turn_ = isNew_ ? nullptr : panel_.AddCheck(QStringLiteral("turn"), AnnotationCommands::tr("Place it again for this view"), false);
}

void AnnotationEditing::Place() {
    const auto camera = workspace_.workspace_.viewport_ ? SightOf(workspace_.workspace_.viewport_->CaptureCameraState()) : mbd::Sight{};
    mbd::Place(item_, part_, camera, set_.textHeight, mbd::Shown(model_->set, part_));
    isPlaced_ = true;
}

void AnnotationEditing::Update() {
    const std::size_t most = takesTwo_ ? 2 : 1;
    if (field_->items.size() > most) {
        // The oldest makes room for the newest.
        const std::vector<SelectionInfo> newest(field_->items.end() - static_cast<std::ptrdiff_t>(most), field_->items.end());
        if (workspace_.workspace_.viewport_) {
            workspace_.workspace_.viewport_->SetSelectedItems(newest);
            return; // Comes back here
        }
        panel_.SetItems(field_, newest);
    }
    const auto on = ReferencesOf(field_->items);
    const bool isMoved = on != item_.on;
    item_.on = on;
    ShowSizes(isMoved);
    ShowPreview(isMoved);
}

void AnnotationEditing::ShowSizes(bool isMoved) {
    if (size_) {
        const auto old = std::get<mbd::Size>(item_.content).kind;
        if (isMoved || !isOffered_) {
            sizes_.Offer(mbd::PossibleSizes(item_.on, part_), old);
            isOffered_ = true;
        }
        const auto now = sizes_.Read(old);
        isPlaced_ = isPlaced_ && now.kind == old;
        item_.content = now;
    } else if (sign_) {
        item_.content = signs_.read();
        signs_.show();
    } else {
        item_.content = mbd::Note{text_->toPlainText().trimmed().toStdString()};
    }
}

void AnnotationEditing::ShowPreview(bool isMoved) {
    if (!item_.on.empty() && (isMoved || !isPlaced_)) {
        Place();
    } else if (turn_ && turn_->isChecked()) {
        Place();
    } else if (turn_ && item_.on == before_.on) {
        item_.frame = before_.frame;
        item_.tip = before_.tip;
        item_.offset = before_.offset;
    }
    if (size_) {
        sizes_.Show(panel_, mbd::Nominal(item_, part_), set_);
    }
    if (made_) {
        const auto& weldSign = std::get<drawing::Weld>(std::get<drawing::Sign>(item_.content));
        made_->setText(item_.on.size() == 2
                           ? WeldText(mbd::WeldOf(weldSign, item_.on, part_), drawing::SplitTail(weldSign.tail).places,
                                      workspace_.workspace_.activeMaterialDensityKgM3_, workspace_.workspace_.Unit())
                           : AnnotationCommands::tr("Pick both faces of the joint to see the weld with its length and weight."));
    }
    auto shown = set_;
    *shown.Find(item_.id) = item_;
    if (item_.on.empty()) {
        std::erase_if(shown.items, [&](const auto& each) { return each.id == item_.id; });
    }
    if (workspace_.workspace_.viewport_) {
        workspace_.ShowOnModel(mbd::Shown(shown, part_), item_.id);
    }
}

void AnnotationEditing::Finish() {
    if (items_.size() > (takesTwo_ ? 2U : 1U)) {
        items_.erase(items_.begin(), items_.end() - (takesTwo_ ? 2 : 1));
    }
    panel_.SetItems(field_, items_);
    panel_.Activate(field_);
    if (text_) {
        text_->setFocus();
    }
    Update();
    const bool accepted = panel_.Run();
    workspace_.workspace_.ResetPicking();
    if (accepted) {
        *set_.Find(item_.id) = item_;
        workspace_.selectedAnnotation_ = item_.id;
        workspace_.StoreAnnotations(set_,
                                    AnnotationCommands::tr("%1: %2").arg(
                                        title_, QString::fromStdString(mbd::Describe(item_, part_, set_.standard)).simplified()));
    }
    workspace_.RefreshAnnotations();
}

void AnnotationCommands::EditAnnotation(Annotation item) {
    if (!MayAnnotate()) {
        return;
    }
    const auto model = annotations_; // Stays while the panel is open.
    const auto& part = model->part;
    const bool isNew = item.id == 0;
    auto set = model->set;
    if (set.items.empty()) {
        set.textHeight = mbd::SuggestTextHeight(part.Box());
    }
    if (isNew) {
        item.id = set.nextId++;
        set.items.push_back(item);
    }
    set.shown = true;
    set.Find(item.id)->hidden = false;
    item.hidden = false;

    const auto* sign = std::get_if<drawing::Sign>(&item.content);
    const auto* size = std::get_if<mbd::Size>(&item.content);
    const QString title = sign ? SignTitle(*sign) : size ? tr("Size") : tr("Note");
    const bool isWeld = sign && std::holds_alternative<drawing::Weld>(*sign);
    const bool takesTwo = size || isWeld || (sign && (std::holds_alternative<drawing::Datum>(*sign) || std::holds_alternative<drawing::GeometricTolerance>(*sign)));
    AnnotationEditing(*this, std::move(item), model, part, isNew, set, sign, size, title, isWeld, takesTwo).Run();
}

void AnnotationCommands::OnAnnotationSettings() {
    if (!MayAnnotate()) {
        return;
    }
    auto set = Annotations().set;
    if (set.items.empty()) {
        set.textHeight = mbd::SuggestTextHeight(Annotations().part.Box());
    }
    ParameterDialog panel(tr("Annotation Settings"), &workspace_);
    auto* standard = panel.AddChoice(QStringLiteral("standard"), tr("Standard:"), {QStringLiteral("ASME Y14.5-2018"), QStringLiteral("ISO")});
    standard->setCurrentIndex(static_cast<int>(set.standard));
    QStringList names;
    for (const auto value : mbd::kGeneralTolerances) {
        names << (value == mbd::GeneralTolerance::None         ? tr("None")
                  : value == mbd::GeneralTolerance::ByDecimals ? tr("By the number of decimals")
                                                              : QString::fromUtf8(mbd::GeneralToleranceText(value)));
    }
    auto* general = panel.AddChoice(QStringLiteral("general"), tr("General tolerance:"), names);
    general->setCurrentIndex(static_cast<int>(std::find(mbd::kGeneralTolerances.begin(), mbd::kGeneralTolerances.end(), set.general) -
                                              mbd::kGeneralTolerances.begin()));
    panel.AddNote(QStringLiteral("generalHelp"))
        ->setText(tr("It applies to every size without a tolerance of its own. ISO 13920 is for welded parts. "
                     "With a tolerance by the number of decimals, 5.25 has the one for X.XX. A 0 means none."));
    std::array<ValueBox*, 4> lengths{};
    const std::array labels{tr("X ±"), tr("X.X ±"), tr("X.XX ±"), tr("X.XXX ±")};
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        lengths[i] = panel.AddLength(QStringLiteral("decimals%1").arg(i), labels[i], set.byDecimals.lengths[i], 0.0, 1000.0);
    }
    auto* angle = panel.AddAngle(QStringLiteral("angleTolerance"), tr("Angles ±"), set.byDecimals.angle, 0.0, 90.0);
    const auto show = [&]() {
        const bool isShown = mbd::kGeneralTolerances[static_cast<std::size_t>(general->currentIndex())] == mbd::GeneralTolerance::ByDecimals;
        for (auto* box : lengths) {
            panel.SetShown(box, isShown);
        }
        panel.SetShown(angle, isShown);
    };
    show();
    auto* height = panel.AddLength(QStringLiteral("textHeight"), tr("Letter height:"), set.textHeight, 0.01, 10000.0);
    const auto read = [&]() {
        set.general = mbd::kGeneralTolerances[static_cast<std::size_t>(general->currentIndex())];
        for (std::size_t i = 0; i < lengths.size(); ++i) {
            set.byDecimals.lengths[i] = lengths[i]->value();
        }
        set.byDecimals.angle = angle->value();
        set.standard = static_cast<drawing::DimensionStandard>(standard->currentIndex());
        set.textHeight = height->value();
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        read();
        show();
        if (workspace_.viewport_ && set.shown) {
            ShowOnModel(mbd::Shown(set, Annotations().part), selectedAnnotation_);
        }
    });
    if (panel.Run()) {
        read();
        StoreAnnotations(set, tr("Changed the settings of the annotations."));
    }
    RefreshAnnotations();
}

void AnnotationCommands::OnCheckAnnotations() {
    if (!MayAnnotate()) {
        return;
    }
    const auto model = annotations_; // Stays while the panel is open.
    const auto findings = mbd::Check(model->set, model->part);
    if (findings.empty()) {
        emit workspace_.StatusMessage(tr("The annotations are complete and agree with each other."));
        return;
    }
    using Level = mbd::Finding::Level;
    const auto count = [&](Level level) {
        return static_cast<int>(std::count_if(findings.begin(), findings.end(), [level](const auto& each) { return each.level == level; }));
    };
    ParameterDialog panel(tr("Check Annotations"), &workspace_);
    panel.SetSection(ParameterDialog::Section::Output);
    panel.AddNote(QStringLiteral("summary"))
        ->setText(tr("Errors: %1. Warnings: %2. Hints: %3.").arg(count(Level::Error)).arg(count(Level::Warning)).arg(count(Level::Hint)));
    auto* list = panel.AddList(QStringLiteral("findings"), tr("Click one to see where it is:"), false);
    list->setWordWrap(true);
    list->setFixedHeight(260);
    {
        const QSignalBlocker quiet(list);
        for (const auto& finding : findings) {
            const QString level = finding.level == Level::Error ? tr("Error") : finding.level == Level::Warning ? tr("Warning") : tr("Hint");
            list->addItem(tr("%1: %2").arg(level, QString::fromStdString(finding.text)));
        }
    }
    connect(list, &QListWidget::currentRowChanged, &panel, [&](int row) {
        if (row < 0 || row >= static_cast<int>(findings.size())) {
            return;
        }
        const auto& finding = findings[static_cast<std::size_t>(row)];
        if (finding.annotation != 0) {
            SelectAnnotation(finding.annotation);
        } else if (workspace_.viewport_) {
            std::vector<SelectionInfo> items;
            for (const auto& face : finding.faces) {
                items.push_back(ItemOf(face));
            }
            workspace_.viewport_->SetSelectedItems(items);
        }
    });
    static_cast<void>(panel.Run());
}

void AnnotationCommands::OnSuggestTolerances() {
    if (!MayAnnotate() || !workspace_.RequireBodies()) {
        return;
    }
    const auto model = annotations_; // Stays while the panel is open.
    auto set = model->set;
    if (set.items.empty()) {
        set.textHeight = mbd::SuggestTextHeight(model->part.Box());
    }
    set.shown = true;
    ParameterDialog panel(tr("Suggest Tolerances"), &workspace_);
    auto* body = workspace_.AddCheckedBody(panel);
    auto* accuracy = panel.AddChoice(QStringLiteral("accuracy"), tr("How exact:"), {tr("Fine"), tr("Medium"), tr("Coarse")});
    accuracy->setCurrentIndex(1);
    auto* datums = panel.AddCheck(QStringLiteral("datums"), tr("Datums to measure from"), true);
    auto* holes = panel.AddCheck(QStringLiteral("holes"), tr("Where the holes are"), true);
    auto* faces = panel.AddCheck(QStringLiteral("faces"), tr("Form and direction of the main faces"), true);
    auto* list = panel.AddList(QStringLiteral("suggestions"), tr("Suggestions:"), false);
    list->setWordWrap(true);
    list->setFixedHeight(260);
    const auto sight = workspace_.viewport_ ? SightOf(workspace_.viewport_->CaptureCameraState()) : mbd::Sight{};
    std::vector<mbd::Advice> advice;
    // The set with what is checked in the list
    const auto chosen = [&]() {
        auto out = set;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked) {
                auto item = advice[static_cast<std::size_t>(i)].item;
                item.id = out.nextId++;
                out.items.push_back(std::move(item));
            }
        }
        return out;
    };
    const auto show = [&]() {
        if (workspace_.viewport_) {
            ShowOnModel(mbd::Shown(chosen(), model->part), 0);
        }
    };
    const auto suggest = [&]() {
        mbd::AdviceOptions options;
        options.accuracy = static_cast<mbd::AdviceOptions::Accuracy>(std::max(0, accuracy->currentIndex()));
        options.datums = datums->isChecked();
        options.holes = holes->isChecked();
        options.faces = faces->isChecked();
        options.sight = sight;
        advice = body->items.empty() ? std::vector<mbd::Advice>{} : mbd::SuggestTolerances(set, model->part, body->BodyId(), options);
        {
            const QSignalBlocker quiet(list);
            list->clear();
            for (const auto& each : advice) {
                const auto& sign = std::get<drawing::Sign>(each.item.content);
                const auto* tolerance = std::get_if<drawing::GeometricTolerance>(&sign);
                const QString kind = tolerance ? CharacteristicTitle(tolerance->characteristic, set.standard) : SignTitle(sign);
                auto* row = new QListWidgetItem(tr("%1 %2. %3").arg(kind, QString::fromStdString(mbd::Describe(each.item, model->part, set.standard)).simplified(), QString::fromStdString(each.reason)), list);
                row->setCheckState(Qt::Checked);
            }
        }
        panel.SetMessage(advice.empty() && !body->items.empty() ? tr("Nothing to add here.") : QString());
        show();
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, suggest);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    connect(list, &QListWidget::itemChanged, &panel, show);
    suggest();
    const bool accepted = panel.Run();
    workspace_.ResetPicking();
    if (const auto result = chosen(); accepted && result.items.size() > set.items.size()) {
        const auto count = static_cast<int>(result.items.size() - set.items.size());
        StoreAnnotations(result, count == 1 ? tr("Added one annotation.") : tr("Added %1 annotations.").arg(count));
    }
    RefreshAnnotations();
}

void AnnotationCommands::OnShowAnnotations() {
    if (!MayAnnotate()) {
        return;
    }
    auto set = Annotations().set;
    if (set.items.empty()) {
        emit workspace_.StatusMessage(tr("The model has no annotations yet."));
        return;
    }
    set.shown = !set.shown;
    StoreAnnotations(set, set.shown ? tr("The annotations are shown.") : tr("The annotations are hidden in the 3D view. Drawings still show them."));
}

void AnnotationCommands::BuildAnnotateTab() {
    const auto command = [this](const char* name, const QString& text, const char* icon, const QString& tip, auto run) {
        return RibbonItem{QString::fromLatin1(name), text, QString::fromLatin1(icon),
                          [this, run]() { ParameterDialog::RunCommand(&workspace_, run); }, tip};
    };
    const auto add = [this, command](const char* name, const QString& text, const char* icon, const QString& tip, auto content) {
        return command(name, text, icon, tip, [this, content]() {
            Annotation item;
            item.content = content();
            EditAnnotation(std::move(item));
        });
    };
    using drawing::Sign;
    auto* size = MakeLargeButton(&workspace_, add("modelSizeButton", tr("Size"), "model-size", tr("Writes a size with its tolerance on the model"),
                                                  []() { return mbd::Size{}; }));
    auto* note = MakeLargeButton(&workspace_, add("modelNoteButton", tr("Note"), "model-note", tr("Writes a text with an arrow on the model"),
                                                  []() { return mbd::Note{}; }));
    auto* datum = MakeLargeButton(&workspace_, add("modelDatumButton", tr("Datum"), "model-datum", tr("Names a face or a hole that tolerances refer to"),
                                                   [this]() { return Sign(drawing::Datum{mbd::NextDatumLetter(Annotations().set)}); }));
    auto* tolerance = MakeLargeButton(&workspace_, add("modelToleranceButton", tr("Geometric\nTolerance"), "model-tolerance",
                                                       tr("Limits the form, the direction or the place of a face or a hole"),
                                                       []() { return Sign(drawing::GeometricTolerance{}); }));
    auto* surface = MakeLargeButton(&workspace_, add("modelSurfaceButton", tr("Surface\nTexture"), "model-surface", tr("Says how smooth a face has to be"),
                                                     []() { return Sign(drawing::SurfaceTexture{}); }));
    auto* weld = MakeLargeButton(&workspace_, add("modelWeldButton", tr("Weld\nSymbol"), "model-weld", tr("Says how the parts are welded at an edge or a face"),
                                                  []() { return Sign(drawing::Weld{}); }));
    auto* check = MakeLargeButton(&workspace_, command("checkAnnotationsButton", tr("Check"), "annotation-check",
                                                       tr("Looks for annotations that are missing, wrong or in conflict"), [this]() { OnCheckAnnotations(); }));
    auto* stackUp = MakeLargeButton(&workspace_, command("stackUpButton", tr("Tolerance\nStack-up"), "stack-up",
                                                         tr("Works out how far a gap or distance can be off, through all sizes and parts between"), [this]() { OnStackUp(); }));
    auto* others = MakeSmallButtons(
        &workspace_, {command("suggestTolerancesButton", tr("Suggest"), "tolerance-advice", tr("Suggests datums and geometric tolerances for a part"),
                              [this]() { OnSuggestTolerances(); }),
                      command("annotationSettingsButton", tr("Settings"), "annotation-settings", tr("Sets the general tolerance and the size of the letters"),
                              [this]() { OnAnnotationSettings(); }),
                      command("showAnnotationsButton", tr("Show or Hide"), "annotations-show", tr("Shows or hides all annotations in the 3D view"),
                              [this]() { OnShowAnnotations(); })});
    workspace_.modelAnnotateTabIndex_ = workspace_.ribbon_->addTab(MakeRibbonTab(workspace_.ribbon_, {{tr("Sizes"), {size, note}, true},
                                                                                                      {tr("Tolerances"), {datum, tolerance, surface}, true},
                                                                                                      {tr("Welding"), {weld}},
                                                                                                      {tr("Analyze"), {check, stackUp}, true},
                                                                                                      {tr("Manage"), {others}}}),
                                                                   tr("Annotate"));
}

} // namespace spark3d::ui::desktop
