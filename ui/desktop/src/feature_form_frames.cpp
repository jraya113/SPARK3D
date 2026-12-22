// The inputs of frames: members along lines, trimmed ends, end caps and gussets.
#include "feature_form.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/generators/frames.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QToolButton>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

namespace {

/// True when a frame can follow every curve of the sketch.
bool IsSkeleton(const document::SketchData& sketch) {
    bool any = false;
    for (const auto& curve : sketch.curves) {
        if (curve.construction) {
            continue;
        }
        if (curve.kind != kernel::SketchCurveKind::Line && curve.kind != kernel::SketchCurveKind::Arc) {
            return false;
        }
        any = true;
    }
    return any;
}

} // namespace

void FeatureForm::Frame() {
    using generators::ProfileFamily;
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* source = panel_.AddChoice(QStringLiteral("source"), Tr("Along:"), {Tr("Lines of sketches"), Tr("Edges of a body")});
    auto* sketches = panel_.AddList(QStringLiteral("sketches"), Tr("Sketches:"), false);
    auto* edges = Pick("frameEdges", Tr("Edges:"), Tr("Select straight edges or arcs of one body"), {Kind::Edge}, true);
    Fill(edges, Kind::Edge, start_.toolBodyId, start_.targetEdgeIds);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    std::string newest = workspace_.lastSketchId_;
    const auto features = workspace_.session_.ListFeatures();
    const auto usable = [](const FeatureNode& f) {
        return f.type == FeatureType::Sketch && document::IsActive(f) && f.sketch && IsSkeleton(*f.sketch);
    };
    if (std::none_of(features.begin(), features.end(), [&](const auto& f) { return usable(f) && f.id == newest; })) {
        for (const auto& f : features) {
            newest = usable(f) ? f.id : newest;
        }
    }
    for (const auto& f : features) {
        const bool used = std::find(start_.referenceFeatureIds.begin(), start_.referenceFeatureIds.end(), f.id) !=
                          start_.referenceFeatureIds.end();
        if (!usable(f) && !used) {
            continue;
        }
        auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name));
        item->setData(Qt::UserRole, QString::fromStdString(f.id));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(used || (IsNew() && f.id == newest) ? Qt::Checked : Qt::Unchecked);
        sketches->addItem(item);
    }
    source->setCurrentIndex(!edges->items.empty() || sketches->count() == 0 ? 1 : 0);
    OnRead([source, sketches, edges](FeatureNode& f) {
        f.referenceFeatureIds.clear();
        f.targetEdgeIds.clear();
        f.toolBodyId.clear();
        if (source->currentIndex() == 1) {
            f.toolBodyId = edges->BodyId();
            f.targetEdgeIds = edges->Ids(Kind::Edge);
            return;
        }
        for (int i = 0; i < sketches->count(); ++i) {
            if (sketches->item(i)->checkState() == Qt::Checked) {
                f.referenceFeatureIds.push_back(sketches->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
    });

    QStringList families;
    for (int i = 0; i < generators::kProfileFamilies; ++i) {
        families << Tr(generators::ProfileFamilyName(static_cast<ProfileFamily>(i)).c_str());
    }
    auto* family = Choice(param::kKind, "family", Tr("Section:"), families, static_cast<int>(ProfileFamily::SquareTube));
    auto* size = panel_.AddChoice(QStringLiteral("size"), Tr("Size:"), {});
    const auto list = [family, size]() {
        const QString before = size->currentText();
        size->clear();
        for (const auto& s : generators::ProfileSizes(static_cast<ProfileFamily>(family->currentIndex()))) {
            size->addItem(QString::fromStdString(s.name));
        }
        size->setCurrentIndex(std::max(0, size->findText(before)));
    };
    list();
    size->setCurrentIndex(std::clamp(Whole(param::kSize, 5), 0, size->count() - 1));
    connect(family, &QComboBox::currentIndexChanged, size, list);
    OnRead([size](FeatureNode& f) { f.parameters[param::kSize] = std::max(0, size->currentIndex()); });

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
        const bool alongEdges = source->currentIndex() == 1;
        panel_.SetShown(sketches, !alongEdges);
        panel_.SetShown(edges->button, alongEdges);
        const auto kind = static_cast<ProfileFamily>(family->currentIndex());
        const auto& sizes = generators::ProfileSizes(kind);
        const auto index = static_cast<std::size_t>(std::max(0, size->currentIndex()));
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
