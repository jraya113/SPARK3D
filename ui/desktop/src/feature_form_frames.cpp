// The inputs of frames: members along lines, trimmed ends, end caps and gussets.
#include "feature_form.hpp"
#include "spark3d/generators/frames.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

void FeatureForm::Frame() {
    using generators::ProfileFamily;
    RouteInputs();
    QStringList families;
    for (int i = 0; i < generators::kProfileFamilies; ++i) {
        families << Tr(generators::ProfileFamilyName(static_cast<ProfileFamily>(i)).c_str());
    }
    auto* family = Choice(param::kKind, "family", Tr("Section:"), families, static_cast<int>(ProfileFamily::SquareTube));
    auto* size = panel_.AddChoice(QStringLiteral("memberSize"), Tr("Size:"), {});
    /// Saved steps hold the place of a size in the list of the library, and not in the one on the screen.
    const auto places = [family]() { return generators::SizesInOrder(static_cast<ProfileFamily>(family->currentIndex())); };
    const auto list = [family, size, places]() {
        const QString before = size->currentText();
        size->clear();
        for (const std::size_t place : places()) {
            size->addItem(QString::fromStdString(generators::ProfileSizes(static_cast<ProfileFamily>(family->currentIndex()))[place].name));
        }
        size->setCurrentIndex(std::max(0, size->findText(before)));
    };
    list();
    const auto order = places();
    const auto shown = std::find(order.begin(), order.end(), static_cast<std::size_t>(std::max(0, Whole(param::kSize, 5))));
    size->setCurrentIndex(shown == order.end() ? 0 : static_cast<int>(shown - order.begin()));
    connect(family, &QComboBox::currentIndexChanged, size, list);
    const auto chosen = [size, places]() { return places().at(static_cast<std::size_t>(std::max(0, size->currentIndex()))); };
    OnRead([chosen](FeatureNode& f) { f.parameters[param::kSize] = static_cast<double>(chosen()); });

    Choice(param::kCorner, "corner", Tr("Corners:"),
           {Tr("Mitered"), Tr("First member runs through"), Tr("Second member runs through"), Tr("Not joined")}, 0);
    Angle(param::kTurnDeg, "turn", Tr("Turn section by:"), 0.0);
    // By rows from the top left, seen along the member
    auto* place = panel_.AddChoice(QStringLiteral("align"), Tr("Line runs through:"),
                                   {Tr("Top left"), Tr("Top"), Tr("Top right"), Tr("Left"), Tr("Middle"), Tr("Right"),
                                    Tr("Bottom left"), Tr("Bottom"), Tr("Bottom right")});
    place->setCurrentIndex((1 - std::clamp(Whole(param::kAlignV, 0), -1, 1)) * 3 +
                           std::clamp(Whole(param::kAlignU, 0), -1, 1) + 1);
    OnRead([place](FeatureNode& f) {
        f.parameters[param::kAlignU] = place->currentIndex() % 3 - 1;
        f.parameters[param::kAlignV] = 1 - place->currentIndex() / 3;
    });
    Length(param::kGap, "gap", Tr("Gap for the weld:"), 0.0, 0.0, 50.0);
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnChange([=, this]() {
        const auto kind = static_cast<ProfileFamily>(family->currentIndex());
        const auto& sizes = generators::ProfileSizes(kind);
        const std::size_t index = chosen();
        if (index < sizes.size()) {
            const double area = generators::SectionArea(kind, sizes[index]);
            note->setText(Tr("Section area %1 cm², %2 kg per meter in %3.")
                              .arg(area / 100.0, 0, 'f', 2)
                              .arg(area * 1.0e-3 * workspace_.activeMaterialDensityKgM3_ * 1.0e-3, 0, 'f', 2)
                              .arg(workspace_.activeMaterialName_));
        }
    });
}

void FeatureForm::TrimMember() {
    auto* member = TargetBody(Tr("Select the member to trim"));
    auto* kind = Choice(param::kKind, "kind", Tr("Trim:"), {Tr("To a face"), Tr("Around another body")}, 0);
    PickField field;
    field.request = Tr("Select the flat face where the member ends");
    field.kinds = {Kind::Face};
    auto* face = panel_.AddPickField(QStringLiteral("toolFace"), Tr("End at:"), field);
    field.request = Tr("Select the body to fit around");
    field.kinds = {Kind::Body};
    auto* body = panel_.AddPickField(QStringLiteral("toolBody"), Tr("Body:"), field);
    if (!start_.toolFaceId.empty()) {
        Fill(face, Kind::Face, start_.toolBodyId, {start_.toolFaceId});
    } else if (!start_.toolBodyId.empty()) {
        Fill(body, Kind::Body, {}, {start_.toolBodyId});
    }
    auto* gap = Length(param::kGap, "gap", Tr("Gap for the weld:"), 0.0, 0.0, 50.0);
    OnRead([kind, face, body](FeatureNode& f) {
        const bool toFace = kind->currentIndex() == static_cast<int>(document::TrimKind::ToFace);
        f.toolBodyId = toFace ? face->BodyId() : body->BodyId();
        f.toolFaceId = toFace ? face->FirstId() : std::string();
    });
    OnChange([=, this]() {
        const bool toFace = kind->currentIndex() == static_cast<int>(document::TrimKind::ToFace);
        panel_.SetShown(face->button, toFace);
        panel_.SetShown(body->button, !toFace);
        panel_.SetShown(gap, toFace);
    });
    if (member->items.empty()) {
        panel_.Activate(member);
    }
}

void FeatureForm::EndCap() {
    TargetFaces(Tr("Ends:"), Tr("Select the flat ends of one member"));
    auto* kind = Choice(param::kKind, "kind", Tr("Shape:"), {Tr("Like the section"), Tr("Rectangle")}, 0);
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 5.0);
    auto* margin = Length(param::kMargin, "margin", Tr("Larger on all sides by:"), 0.0, -100.0, 500.0);
    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 100.0);
    auto* height = Positive(param::kHeight, "height", Tr("Height:"), 100.0);
    width->setToolTip(Tr("Along the longest edge of the end. On a beam with flanges that is usually up along the web"));
    height->setToolTip(Tr("Across the longest edge of the end"));
    Check(param::kShorten, "shorten", Tr("Shorten the member by the thickness"));
    OnChange([=, this]() {
        const bool rectangle = kind->currentIndex() == static_cast<int>(document::CapShape::Rectangle);
        panel_.SetShown(margin, !rectangle);
        panel_.SetShown(width, rectangle);
        panel_.SetShown(height, rectangle);
    });
}

void FeatureForm::Gusset() {
    TargetFace(Tr("Select the first flat face"));
    ToolFace("toolFace", Tr("Second face:"), Tr("Select the flat face that stands on the first one"));
    Positive(param::kLeg, "leg", Tr("Length on the first face:"), 50.0);
    Positive(param::kLeg2, "leg2", Tr("Length on the second face:"), 50.0);
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 5.0);
    Length(param::kNotch, "notch", Tr("Cut off the inner corner:"), 0.0, 0.0, 1000.0);
    Length(param::kChamfer, "blunt", Tr("Height of the blunt tips:"), 0.0, 0.0, 1000.0);
    Count(param::kCount, "count", Tr("Number:"), 1);
    Length(param::kOffset, "offset", Tr("Offset from the middle:"), 0.0);
}

} // namespace spark3d::ui::desktop
