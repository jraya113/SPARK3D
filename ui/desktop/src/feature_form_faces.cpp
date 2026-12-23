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

namespace spark3d::ui::desktop {

using document::FaceEdit;
using document::FeatureNode;
using kernel::Vec3;
namespace param = document::param;

void FeatureForm::EditFaces() {
    auto* faces = TargetFaces(Tr("Faces:"), Tr("Select the faces to change"));
    const auto diameterNow = [this, faces]() {
        if (faces->items.empty()) {
            return -1.0;
        }
        const auto body = workspace_.session_.GetBodyShape(faces->BodyId());
        const auto index = workspace_.session_.ResolveFaceIndex(faces->BodyId(), faces->FirstId());
        return body && index ? 2.0 * kernel::RadiusOfFace(body.value, *index) : -1.0;
    };
    auto* kind = Choice(param::kKind, "kind", Tr("Change:"),
                        {Tr("Offset"), Tr("Move"), Tr("Turn"), Tr("Diameter"), Tr("Align with a face"), Tr("Copy")},
                        static_cast<int>(diameterNow() > 0.0 ? FaceEdit::Diameter : FaceEdit::Offset));
    const auto is = [kind](FaceEdit edit) { return kind->currentIndex() == static_cast<int>(edit); };

    auto* target = Pick("alignFace", Tr("Align with:"), Tr("Select a flat face, or a round one"), {Kind::Face});
    if (is(FaceEdit::Align) && !start_.toolFaceId.empty()) {
        Fill(target, Kind::Face, start_.toolBodyId, {start_.toolFaceId});
    }
    auto* offset = Length(param::kOffset, "offset", Tr("Distance (negative goes in):"), IsNew() && !is(FaceEdit::Align) ? 5.0 : 0.0);
    auto* diameter = Positive(param::kDiameter, "diameter", Tr("Diameter:"), std::max(diameterNow(), 1.0));
    auto* x = Length(param::kDx, "x", Tr("X:"), 0.0);
    auto* y = Length(param::kDy, "y", Tr("Y:"), 0.0);
    auto* z = Length(param::kDz, "z", Tr("Z:"), 0.0);
    auto* count = Count(param::kCount, "count", Tr("Copies:"), 1);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle:"), 0.0);
    auto* axis = AxisInputs("axis", Tr("Around:"), true);
    if (!is(FaceEdit::Turn) && axis->currentIndex() > 2) {
        axis->setCurrentIndex(2); // The other face is one to align with
    }
    auto* axisFace = panel_.findChild<QToolButton*>(QStringLiteral("axisFace"));

    auto* plane = Check(param::kFollowPlane, "followPlane", Tr("Also faces in the same plane"), true);
    auto* around = Check(param::kFollowAxis, "followAxis", Tr("Also faces around the same axis"), true);
    auto* parallel = Check(param::kFollowParallel, "followParallel", Tr("Also parallel faces"));
    Check(param::kFollowSize, "followSize", Tr("Also round faces of the same size"));
    Check(param::kFollowSmooth, "followSmooth", Tr("Also faces that go on smoothly"));
    auto* mirrored = Choice(param::kMirrored, "mirrored", Tr("Keep symmetric:"), {Tr("No"), Tr("Left and right (X)"), Tr("Front and back (Y)"), Tr("Top and bottom (Z)")}, 0);
    auto* note = panel_.AddNote(QStringLiteral("facts"));

    // What the chosen change does not use is not stored either.
    OnRead([=](FeatureNode& f) {
        const auto drop = [&f](std::initializer_list<const char*> names) {
            for (const char* name : names) {
                f.parameters.erase(name);
                f.formulas.erase(name);
            }
        };
        const bool moves = is(FaceEdit::Move) || is(FaceEdit::Copy);
        if (!moves) {
            drop({param::kDx, param::kDy, param::kDz});
        }
        if (!is(FaceEdit::Copy)) {
            drop({param::kCount});
        } else {
            drop({param::kMirrored});
        }
        if (!is(FaceEdit::Offset) && !is(FaceEdit::Align)) {
            drop({param::kOffset});
        }
        if (!is(FaceEdit::Diameter)) {
            drop({param::kDiameter});
        } else {
            drop({param::kFollowPlane, param::kFollowAxis});
        }
        if (is(FaceEdit::Offset)) {
            drop({param::kFollowAxis});
        }
        if (!is(FaceEdit::Turn)) {
            drop({param::kAngleDeg, param::kAxis, param::kFollowParallel});
            f.referenceFeatureId.clear();
            const bool aligns = is(FaceEdit::Align) && !target->items.empty();
            f.toolBodyId = aligns ? target->BodyId() : std::string();
            f.toolFaceId = aligns ? target->FirstId() : std::string();
        }
    });

    // Another face shows the diameter that it has.
    const auto known = std::make_shared<std::string>(faces->items.empty() ? std::string() : faces->FirstId());
    OnChange([=, this]() {
        const std::string first = faces->items.empty() ? std::string() : faces->FirstId();
        if (first != *known) {
            *known = first;
            if (const double now = diameterNow(); now > 0.0) {
                diameter->setValue(now);
            }
        }
        const bool moves = is(FaceEdit::Move) || is(FaceEdit::Copy);
        const bool turns = is(FaceEdit::Turn);
        panel_.SetShown(target->button, is(FaceEdit::Align));
        target->shown = is(FaceEdit::Align);
        panel_.SetShown(offset, is(FaceEdit::Offset) || is(FaceEdit::Align));
        panel_.SetShown(diameter, is(FaceEdit::Diameter));
        for (auto* box : {x, y, z}) {
            panel_.SetShown(box, moves);
        }
        panel_.SetShown(count, is(FaceEdit::Copy));
        panel_.SetShown(angle, turns);
        panel_.SetShown(axis, turns);
        if (!turns && axisFace) {
            panel_.SetShown(axisFace, false);
        }
        panel_.SetShown(plane, !is(FaceEdit::Diameter));
        panel_.SetShown(around, !is(FaceEdit::Diameter) && !is(FaceEdit::Offset));
        panel_.SetShown(parallel, turns);
        panel_.SetShown(mirrored, !is(FaceEdit::Copy));

        FeatureNode f = start_;
        for (const auto& write : writers_) {
            write(f);
        }
        note->clear();
        if (f.targetFaceIds.empty()) {
            return;
        }
        const auto all = document::FacesOfEdit(workspace_.session_, f);
        if (!all) {
            note->setText(QString::fromStdString(all.error));
        } else if (const auto more = all.value.size() - std::min(all.value.size(), f.targetFaceIds.size()); more > 0) {
            note->setText(more == 1 ? Tr("1 more face changes with them.") : Tr("%1 more faces change with them.").arg(more));
        }
    });
    connect(kind, &QComboBox::currentIndexChanged, &panel_, [=](int index) {
        // An aligned face goes right to the other one, unless a distance is typed afterwards.
        if (index == static_cast<int>(FaceEdit::Align)) {
            offset->setValue(0.0);
        }
        if (index != static_cast<int>(FaceEdit::Turn)) {
            axis->setCurrentIndex(2); // Asks for no face of an axis
        }
    });

    ArrowOnFace("offset", offset, faces);
    ArrowsAlongAxes({x, y, z}, [this, faces]() -> std::optional<Vec3> {
        const auto info = InfoOf(faces);
        return info ? std::optional(info->centroid) : std::nullopt;
    });
}

} // namespace spark3d::ui::desktop
