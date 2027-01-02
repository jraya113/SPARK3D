#include "annotation_editing.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "annotation_commands.hpp"
#include "annotation_model.hpp"
#include "parameter_dialog.hpp"
#include "sign_form.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/mbd/hole_callout.hpp"
#include "spark3d/mbd/welds.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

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
    QCheckBox* wholeHole = nullptr;
    bool isHole = false;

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
        wholeHole = panel.AddCheck(QStringLiteral("wholeHole"), tr("With depth, counterbore, countersink and thread"), size.wholeHole);
    }
    [[nodiscard]] bool IsDiameter() const { return kind->currentIndex() >= 0 && kind->currentData().toInt() == static_cast<int>(SizeKind::Diameter); }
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
        size.wholeHole = isHole && size.kind == SizeKind::Diameter && wholeHole->isChecked();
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
    void CountEqualHoles(bool isMoved);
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
    QCheckBox* allEqual_ = nullptr;     // Says "4X" for the holes that are like this one. Sizes and tolerances have it
    std::vector<mbd::Reference> equal_; // The other holes that are like the picked one
    SignForm signs_;
    QPlainTextEdit* text_ = nullptr;
    QLabel* made_ = nullptr;
    QCheckBox* turn_ = nullptr;
    Annotation before_;
    bool isPlaced_ = false;
    bool isOffered_ = false;
    bool isCounted_ = false;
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
            if (size_->wholeHole && isNew_ && !sizes_.isHole) {
                return AnnotationCommands::tr("Pick the wall of a hole. With a counterbore or a countersink, pick the narrow wall.");
            }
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
    if (size_ || (sign_ && std::holds_alternative<drawing::GeometricTolerance>(*sign_))) {
        allEqual_ = panel_.AddCheck(QStringLiteral("allEqual"), AnnotationCommands::tr("For all equal holes"), isNew_ ? size_ && size_->wholeHole : !item_.also.empty());
    }
    made_ = isWeld_ ? panel_.AddNote(QStringLiteral("weldResult")) : nullptr;
    turn_ = isNew_ ? nullptr : panel_.AddCheck(QStringLiteral("turn"), AnnotationCommands::tr("Place it again for this view"), false);
}

void AnnotationEditing::Place() {
    const auto camera = workspace_.workspace_.viewport_ ? SightOf(workspace_.workspace_.viewport_->CaptureCameraState()) : mbd::Sight{};
    mbd::Place(item_, part_, camera, set_.textHeight, mbd::Shown(model_->InView(model_->set), part_));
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
            sizes_.isHole = item_.on.size() == 1 && part_.HoleAt(item_.on.front());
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
    if (allEqual_) {
        CountEqualHoles(isMoved);
    }
}

void AnnotationEditing::CountEqualHoles(bool isMoved) {
    if (isMoved || !isCounted_) {
        equal_ = item_.on.size() == 1 ? mbd::EqualHoles(item_.on.front(), part_) : std::vector<mbd::Reference>{};
        isCounted_ = true;
        if (isNew_ && sign_) { // A tolerance below "4X" is about all four holes, as the size is.
            const QSignalBlocker quiet(allEqual_);
            allEqual_->setChecked(std::any_of(set_.items.begin(), set_.items.end(), [this](const auto& other) {
                return other.id != item_.id && std::holds_alternative<mbd::Size>(other.content) && !other.also.empty() && other.on == item_.on;
            }));
        }
    }
    if (size_) {
        panel_.SetShown(sizes_.wholeHole, sizes_.isHole && sizes_.IsDiameter());
    }
    panel_.SetShown(allEqual_, !equal_.empty() && (sign_ || sizes_.IsDiameter()));
    allEqual_->setText(AnnotationCommands::tr("For all %1 equal holes").arg(equal_.size() + 1));
    const bool isSame = item_.on == before_.on;
    const bool wasAll = !before_.also.empty();
    if (isMoved && isSame && !isNew_) {
        const QSignalBlocker quiet(allEqual_);
        allEqual_->setChecked(wasAll);
    }
    if (isSame && (equal_.empty() || allEqual_->isChecked() == wasAll)) {
        item_.also = before_.also; // A file can name others than those that are found here.
    } else {
        item_.also = allEqual_->isChecked() ? equal_ : std::vector<mbd::Reference>{};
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
    auto shown = model_->InView(set_);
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
        if (isNew_) { // Or the next one would be about the same face too.
            if (auto* view = workspace_.workspace_.viewport_) {
                view->ClearSelection();
            }
            workspace_.workspace_.OnSelectionChanged({});
        }
        if (!isNew_ && !mbd::SayTheSame(*model_->set.Find(item_.id), item_)) {
            item_.byRule.clear(); // The rules leave it alone from now on.
        }
        *set_.Find(item_.id) = item_;
        workspace_.selectedAnnotation_ = item_.id;
        workspace_.StoreAnnotations(set_,
                                    AnnotationCommands::tr("%1: %2").arg(
                                        title_, QString::fromStdString(mbd::Describe(item_, part_, set_.standard)).simplified()));
    }
    workspace_.RefreshAnnotations();
}

void RunAnnotationPanel(AnnotationCommands& commands, Annotation item, const std::shared_ptr<AnnotationModel>& model, mbd::AnnotationSet& set, bool isNew) {
    const auto* sign = std::get_if<drawing::Sign>(&item.content);
    const auto* size = std::get_if<mbd::Size>(&item.content);
    const QString title = sign ? SignTitle(*sign) : size ? (size->wholeHole ? AnnotationCommands::tr("Hole Callout") : AnnotationCommands::tr("Size"))
                                                         : AnnotationCommands::tr("Note");
    const bool isWeld = sign && std::holds_alternative<drawing::Weld>(*sign);
    const bool takesTwo = size || isWeld || (sign && (std::holds_alternative<drawing::Datum>(*sign) || std::holds_alternative<drawing::GeometricTolerance>(*sign)));
    AnnotationEditing(commands, item, model, model->part, isNew, set, sign, size, title, isWeld, takesTwo).Run();
}

} // namespace spark3d::ui::desktop
