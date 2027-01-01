// The inputs of Direct, which changes faces of a finished body.
#include "feature_form.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/face_edits.hpp"
#include "spark3d/kernel/edit_faces.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>

#include <algorithm>
#include <memory>
#include <optional>

namespace spark3d::ui::desktop {

using document::FaceEdit;
using document::FeatureNode;
using kernel::Vec3;
namespace param = document::param;

/// The questions of a change to faces
class FaceForm final : public QObject {
public:
    explicit FaceForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    double DiameterNow();
    bool Is(FaceEdit edit);
    void AskTarget();
    void ReadEdit(FeatureNode& f);
    void OnInput();
    void OnKind(int index);

    FeatureForm& form_;
    PickField* faces_ = nullptr;
    QComboBox* kind_ = nullptr;
    PickField* target_ = nullptr;
    ValueBox* offset_ = nullptr;
    ValueBox* diameter_ = nullptr;
    ValueBox* x_ = nullptr;
    ValueBox* y_ = nullptr;
    ValueBox* z_ = nullptr;
    ValueBox* count_ = nullptr;
    ValueBox* angle_ = nullptr;
    QComboBox* axis_ = nullptr;
    QToolButton* axisFace_ = nullptr;
    QCheckBox* plane_ = nullptr;
    QCheckBox* around_ = nullptr;
    QCheckBox* parallel_ = nullptr;
    QComboBox* mirrored_ = nullptr;
    QLabel* note_ = nullptr;
    std::shared_ptr<std::string> known_;
};

void FaceForm::Run() {
    faces_ = form_.TargetFaces(form_.Tr("Faces:"), form_.Tr("Select the faces to change"));
    kind_ = form_.Choice(param::kKind, "kind", form_.Tr("Change:"),
                         {form_.Tr("Offset"), form_.Tr("Move"), form_.Tr("Turn"), form_.Tr("Diameter"),
                          form_.Tr("Align with a face"), form_.Tr("Copy")},
                         static_cast<int>(DiameterNow() > 0.0 ? FaceEdit::Diameter : FaceEdit::Offset));

    AskTarget();

    // What the chosen change does not use is not stored either.
    form_.OnRead([this](FeatureNode& f) { ReadEdit(f); });

    // Another face shows the diameter that it has.
    known_ = std::make_shared<std::string>(faces_->items.empty() ? std::string() : faces_->FirstId());
    form_.OnChange([this] { OnInput(); });
    QObject::connect(kind_, &QComboBox::currentIndexChanged, &form_.panel_, [this](int index) { OnKind(index); });

    form_.ArrowOnFace("offset", offset_, faces_);
    form_.ArrowsAlongAxes({x_, y_, z_}, [this, faces = faces_]() -> std::optional<Vec3> {
        const auto info = form_.InfoOf(faces);
        return info ? std::optional(info->centroid) : std::nullopt;
    });
}

double FaceForm::DiameterNow() {
    if (faces_->items.empty()) {
        return -1.0;
    }
    const auto body = form_.workspace_.session_.GetBodyShape(faces_->BodyId());
    const auto index = form_.workspace_.session_.ResolveFaceIndex(faces_->BodyId(), faces_->FirstId());
    return body && index ? 2.0 * kernel::RadiusOfFace(body.value, *index) : -1.0;
}

bool FaceForm::Is(FaceEdit edit) {
    return kind_->currentIndex() == static_cast<int>(edit);
}

void FaceForm::AskTarget() {
    target_ = form_.Pick("alignFace", form_.Tr("Align with:"), form_.Tr("Select a flat face, or a round one"), {FeatureForm::Kind::Face});
    if (Is(FaceEdit::Align) && !form_.start_.toolFaceId.empty()) {
        form_.Fill(target_, FeatureForm::Kind::Face, form_.start_.toolBodyId, {form_.start_.toolFaceId});
    }
    offset_ = form_.Length(param::kOffset, "offset", form_.Tr("Distance (negative goes in):"), form_.IsNew() && !Is(FaceEdit::Align) ? 5.0 : 0.0);
    diameter_ = form_.Positive(param::kDiameter, "diameter", form_.Tr("Diameter:"), std::max(DiameterNow(), 1.0));
    x_ = form_.Length(param::kDx, "x", form_.Tr("X:"), 0.0);
    y_ = form_.Length(param::kDy, "y", form_.Tr("Y:"), 0.0);
    z_ = form_.Length(param::kDz, "z", form_.Tr("Z:"), 0.0);
    count_ = form_.Count(param::kCount, "count", form_.Tr("Copies:"), 1);
    angle_ = form_.Angle(param::kAngleDeg, "angle", form_.Tr("Angle:"), 0.0);
    axis_ = form_.AxisInputs("axis", form_.Tr("Around:"), true);
    if (!Is(FaceEdit::Turn) && axis_->currentIndex() > 2) {
        axis_->setCurrentIndex(2); // The other face is one to align with
    }
    axisFace_ = form_.panel_.findChild<QToolButton*>(QStringLiteral("axisFace"));

    plane_ = form_.Check(param::kFollowPlane, "followPlane", form_.Tr("Also faces in the same plane"), true);
    around_ = form_.Check(param::kFollowAxis, "followAxis", form_.Tr("Also faces around the same axis"), true);
    parallel_ = form_.Check(param::kFollowParallel, "followParallel", form_.Tr("Also parallel faces"));
    form_.Check(param::kFollowSize, "followSize", form_.Tr("Also round faces of the same size"));
    form_.Check(param::kFollowSmooth, "followSmooth", form_.Tr("Also faces that go on smoothly"));
    mirrored_ = form_.Choice(
        param::kMirrored, "mirrored", form_.Tr("Keep symmetric:"),
        {form_.Tr("No"), form_.Tr("Left and right (X)"), form_.Tr("Front and back (Y)"), form_.Tr("Top and bottom (Z)")}, 0);
    note_ = form_.panel_.AddNote(QStringLiteral("facts"));
}

void FaceForm::ReadEdit(FeatureNode& f) {
    const auto drop = [&f](std::initializer_list<const char*> names) {
        for (const char* name : names) {
            f.parameters.erase(name);
            f.formulas.erase(name);
        }
    };
    const bool moves = Is(FaceEdit::Move) || Is(FaceEdit::Copy);
    if (!moves) {
        drop({param::kDx, param::kDy, param::kDz});
    }
    if (!Is(FaceEdit::Copy)) {
        drop({param::kCount});
    } else {
        drop({param::kMirrored});
    }
    if (!Is(FaceEdit::Offset) && !Is(FaceEdit::Align)) {
        drop({param::kOffset});
    }
    if (!Is(FaceEdit::Diameter)) {
        drop({param::kDiameter});
    } else {
        drop({param::kFollowPlane, param::kFollowAxis});
    }
    if (Is(FaceEdit::Offset)) {
        drop({param::kFollowAxis});
    }
    if (!Is(FaceEdit::Turn)) {
        drop({param::kAngleDeg, param::kAxis, param::kFollowParallel});
        f.referenceFeatureId.clear();
        const bool aligns = Is(FaceEdit::Align) && !target_->items.empty();
        f.toolBodyId = aligns ? target_->BodyId() : std::string();
        f.toolFaceId = aligns ? target_->FirstId() : std::string();
    }
}

void FaceForm::OnInput() {
    const std::string first = faces_->items.empty() ? std::string() : faces_->FirstId();
    if (first != *known_) {
        *known_ = first;
        if (const double now = DiameterNow(); now > 0.0) {
            diameter_->setValue(now);
        }
    }
    const bool moves = Is(FaceEdit::Move) || Is(FaceEdit::Copy);
    const bool turns = Is(FaceEdit::Turn);
    form_.panel_.SetShown(target_->button, Is(FaceEdit::Align));
    target_->shown = Is(FaceEdit::Align);
    form_.panel_.SetShown(offset_, Is(FaceEdit::Offset) || Is(FaceEdit::Align));
    form_.panel_.SetShown(diameter_, Is(FaceEdit::Diameter));
    for (auto* box : {x_, y_, z_}) {
        form_.panel_.SetShown(box, moves);
    }
    form_.panel_.SetShown(count_, Is(FaceEdit::Copy));
    form_.panel_.SetShown(angle_, turns);
    form_.panel_.SetShown(axis_, turns);
    if (!turns && axisFace_) {
        form_.panel_.SetShown(axisFace_, false);
    }
    form_.panel_.SetShown(plane_, !Is(FaceEdit::Diameter));
    form_.panel_.SetShown(around_, !Is(FaceEdit::Diameter) && !Is(FaceEdit::Offset));
    form_.panel_.SetShown(parallel_, turns);
    form_.panel_.SetShown(mirrored_, !Is(FaceEdit::Copy));

    FeatureNode f = form_.start_;
    for (const auto& write : form_.writers_) {
        write(f);
    }
    note_->clear();
    if (f.targetFaceIds.empty()) {
        return;
    }
    const auto all = document::FacesOfEdit(form_.workspace_.session_, f);
    if (!all) {
        note_->setText(QString::fromStdString(all.error));
    } else if (const auto more = all.value.size() - std::min(all.value.size(), f.targetFaceIds.size()); more > 0) {
        note_->setText(more == 1 ? form_.Tr("1 more face changes with them.") : form_.Tr("%1 more faces change with them.").arg(more));
    }
}

void FaceForm::OnKind(int index) {
    // An aligned face goes right to the other one, unless a distance is typed afterwards.
    if (index == static_cast<int>(FaceEdit::Align)) {
        offset_->setValue(0.0);
    }
    if (index != static_cast<int>(FaceEdit::Turn)) {
        axis_->setCurrentIndex(2); // Asks for no face of an axis
    }
}

void FeatureForm::EditFaces() {
    (new FaceForm(*this))->Run();
}

} // namespace spark3d::ui::desktop
