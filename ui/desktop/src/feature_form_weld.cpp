// The inputs of the command Weld. See feature_form.hpp.
#include "feature_form.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "weld_commands.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <initializer_list>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::WeldKind;
namespace param = document::param;

namespace {

bool IsOneOf(WeldKind kind, std::initializer_list<WeldKind> kinds) {
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

/// The gap between the parts that a weld of this kind usually bridges.
double UsualGap(WeldKind kind) {
    if (IsOneOf(kind, {WeldKind::Square, WeldKind::V, WeldKind::Bevel, WeldKind::U, WeldKind::J})) {
        return 5.0;
    }
    return IsOneOf(kind, {WeldKind::FlareV, WeldKind::FlareBevel, WeldKind::Spot, WeldKind::Seam}) ? 0.5 : 2.0;
}

} // namespace

QStringList WeldKindNames() {
    const auto tr = [](const char* text) { return DesktopWorkspace::tr(text); };
    return {tr("Fillet"), tr("Square groove"), tr("V groove"), tr("Bevel groove"), tr("U groove"), tr("J groove"), tr("Flare V"),
            tr("Flare bevel"), tr("Plug or slot"), tr("Spot"), tr("Seam"), tr("Back or backing"), tr("Surfacing"), tr("Edge")};
}

void FeatureForm::Weld() {
    auto* kind = Choice(param::kKind, "kind", Tr("Weld:"), WeldKindNames(), 0);
    auto* faces = TargetFaces(Tr("First part:"), Tr("Select a face of the first part, beside the weld"));
    auto* other = ToolFace("otherFace", Tr("Second part:"), Tr("Select the face of the second part, beside the weld"));
    auto* sketch = Profile(Shape::Points);
    struct Row {
        QWidget* input;
        std::initializer_list<WeldKind> kinds;
    };
    using K = WeldKind;
    auto* leg = Positive(param::kLeg, "leg", Tr("Leg:"), 6.0);
    auto* leg2 = Length(param::kLeg2, "leg2", Tr("Leg on the second part (0 is the same):"), 0.0, 0.0);
    auto* throat = Check(param::kThroat, "throat", Tr("The size is the throat (a), not the leg (z)"));
    auto* depth = Length(param::kDepth, "depth", Tr("Depth (0 is through):"), 0.0, 0.0);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle of the groove:"), 60.0, 1.0, 150.0);
    auto* rootGap = Length(param::kRootGap, "rootGap", Tr("Root gap:"), 2.0, 0.0);
    auto* rootFace = Length(param::kRootFace, "rootFace", Tr("Root face:"), 0.0, 0.0);
    auto* rootRadius = Positive(param::kRootRadius, "rootRadius", Tr("Radius at the root:"), 6.0);
    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 6.0);
    auto* height = Positive(param::kHeight, "height", Tr("Height:"), 2.0);
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Thickness of the layer:"), 3.0);
    auto* bulge = Length(param::kBulge, "bulge", Tr("Outward curve (negative is hollow):"), 0.0);
    auto* corner = Choice(param::kCorner, "corner", Tr("At corners:"), {Tr("Mitered"), Tr("Rounded")}, 0);
    auto* around = Check(param::kAllAround, "allAround", Tr("All around"));
    auto* both = Check(param::kBothSides, "bothSides", Tr("On both sides"));
    auto* cuts = Check(param::kCutsParts, "cutsParts", Tr("Cut the groove into the parts"), true);
    auto* piece = Length(param::kPieceLength, "pieceLength", Tr("Length of a piece (0 is all along):"), 0.0, 0.0);
    auto* pitch = Length(param::kPitch, "pitch", Tr("From middle to middle:"), 0.0, 0.0);
    auto* count = Count(param::kCount, "count", Tr("Pieces (0 is as many as fit):"), 0);
    count->setRange(0, 10000);
    auto* staggered = Check(param::kStaggered, "staggered", Tr("Staggered from side to side"));
    auto* gap = Length(param::kMostGap, "mostGap", Tr("Largest gap between the parts:"), UsualGap(static_cast<WeldKind>(kind->currentIndex())), 0.0);
    panel_.FoldRareInputs({"leg2", "rootRadius", "corner", "mostGap", "count"});
    auto* text = panel_.AddText(QStringLiteral("text"), Tr("Filler:"), QString::fromStdString(start_.text));
    text->setPlaceholderText(Tr("Such as ER70S-6"));
    Check(param::kSymbol, "symbol", Tr("Show the weld symbol"), true);
    auto* note = panel_.AddNote(QStringLiteral("facts"));

    const std::vector<Row> rows{
        {leg, {K::Fillet}},
        {leg2, {K::Fillet}},
        {throat, {K::Fillet}},
        {corner, {K::Fillet}},
        {depth, {K::Square, K::V, K::Bevel, K::U, K::J, K::FlareV, K::FlareBevel, K::Plug, K::Spot, K::Seam}},
        {angle, {K::V, K::Bevel, K::U, K::J}},
        {rootGap, {K::Square, K::V, K::Bevel, K::U, K::J}},
        {rootFace, {K::V, K::Bevel, K::U, K::J}},
        {rootRadius, {K::U, K::J}},
        {cuts, {K::Square, K::V, K::Bevel, K::U, K::J}},
        {width, {K::Spot, K::Seam, K::Back, K::Edge}},
        {height, {K::Back, K::Edge}},
        {thickness, {K::Surfacing}},
        {bulge, {K::Fillet, K::Square, K::V, K::Bevel, K::U, K::J}},
        {around, {K::Fillet, K::Square, K::V, K::Bevel, K::U, K::J, K::Back, K::Edge}},
        {both, {K::Fillet, K::Square, K::V, K::Bevel, K::U, K::J, K::FlareV, K::FlareBevel}},
        {piece, {K::Fillet, K::Square, K::V, K::Bevel, K::U, K::J, K::Back, K::Edge}},
        {sketch, {K::Spot, K::Seam}},
    };
    OnRead([=](FeatureNode& f) {
        f.text = text->text().trimmed().toStdString();
        if (!IsOneOf(static_cast<K>(kind->currentIndex()), {K::Spot, K::Seam})) {
            f.referenceFeatureId.clear();
        }
    });
    connect(kind, &QComboBox::currentIndexChanged, &panel_, [=](int index) { gap->setValue(UsualGap(static_cast<K>(index))); });
    OnChange([=, this]() {
        const auto now = static_cast<K>(kind->currentIndex());
        for (const auto& row : rows) {
            panel_.SetShown(row.input, IsOneOf(now, row.kinds));
        }
        const bool inPieces = panel_.IsRowShown(piece).value_or(false) && piece->value() > 0.0;
        panel_.SetShown(pitch, inPieces);
        panel_.SetShown(count, inPieces);
        panel_.SetShown(staggered, inPieces && both->isChecked() && now == K::Fillet);
        panel_.SetShown(gap, now != K::Surfacing);
        panel_.SetShown(text, document::TakesFiller(now));
        panel_.SetShown(other->button, now != K::Surfacing);
        panel_.SetLabel(depth, now == K::Plug ? Tr("Depth (0 is full):") : Tr("Depth (0 is through):"));
        note->clear();
        const FeatureNode f = Now();
        if (f.targetFaceIds.empty() || (f.toolFaceId.empty() && now != K::Surfacing) || !faces->shown) {
            return;
        }
        // The parts are as they were before a weld that is being edited only when it has not cut them.
        FeatureNode looked = f;
        if (document::TakesFiller(now)) {
            looked.id.clear();
        }
        if (const auto facts = document::DescribeWeld(workspace_.session_, looked)) {
            note->setText(WeldText(facts.value, panel_.Unit()));
        }
    });
}

} // namespace spark3d::ui::desktop
