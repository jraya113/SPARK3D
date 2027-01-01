// The questions of a form about sketches and the result.
#include "feature_form.hpp"

#include <QComboBox>

#include <algorithm>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

namespace {

/// Whether the whole profile lies on one side of the vertical or the horizontal axis of its sketch.
bool StaysBeside(const document::SketchData& sketch, bool vertical) {
    constexpr double kNear = 1.0e-6;
    double low = 0.0;
    double high = 0.0;
    for (const auto& curve : document::ProfileOf(sketch)) {
        for (const auto& at : kernel::SampleCurve(curve, 24)) {
            low = std::min(low, vertical ? at.u : at.v);
            high = std::max(high, vertical ? at.u : at.v);
        }
    }
    return low > -kNear || high < kNear;
}

} // namespace

// --- Sketches ---

QComboBox* FeatureForm::SketchChoice(const char* name, const QString& label, Shape shape, const std::string& current,
                                     bool inSpace) {
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* choice = panel_.AddChoice(QString::fromLatin1(name), label, {});
    panel_.SetSection(ParameterDialog::Section::Behavior);
    workspace_.AddReferences(choice, FeatureType::Sketch);
    if (inSpace) {
        workspace_.AddReferences(choice, FeatureType::Sketch3D);
    }
    const auto fits = [&](const std::string& id) {
        const auto f = workspace_.session_.GetFeature(id);
        if (f && f->type == FeatureType::Sketch3D) {
            return !f->curves.IsNull();
        }
        if (!f || !f->sketch) {
            return false;
        }
        switch (shape) {
        case Shape::Any: break;
        case Shape::Closed: return document::IsClosedProfile(*f->sketch);
        case Shape::Open: return !document::ProfileOf(*f->sketch).empty() && !document::IsClosedProfile(*f->sketch);
        case Shape::Lines: return !document::ProfileOf(*f->sketch).empty();
        case Shape::Points: return !document::LoosePointsOf(*f->sketch).empty();
        case Shape::Outline: // Closed, or the lines that were drawn just now
            return document::IsClosedProfile(*f->sketch) ||
                   (id == workspace_.lastSketchId_ && !document::ProfileOf(*f->sketch).empty());
        }
        return true;
    };
    std::string best = current;
    for (int i = choice->count() - 1; best.empty() && i >= 0; --i) {
        if (const auto id = choice->itemData(i).toString().toStdString(); fits(id)) {
            best = fits(workspace_.lastSketchId_) ? workspace_.lastSketchId_ : id;
        }
    }
    // A sketch that nothing was made from yet is more likely meant than one that is used up.
    if (current.empty() && (shape == Shape::Closed || shape == Shape::Lines || shape == Shape::Outline) && workspace_.IsSketchUsed(best) &&
        workspace_.FocusedFeature().toStdString() != best) {
        for (int i = choice->count() - 1; i >= 0; --i) {
            if (const auto id = choice->itemData(i).toString().toStdString(); fits(id) && !workspace_.IsSketchUsed(id)) {
                best = id;
                break;
            }
        }
    }
    const int index = choice->findData(QString::fromStdString(best));
    choice->setCurrentIndex(index >= 0 ? index : choice->count() - 1);
    return choice;
}

QComboBox* FeatureForm::Profile(Shape shape) {
    auto* sketch = SketchChoice("sketch", Tr("Sketch:"), shape, start_.referenceFeatureId);
    OnRead([sketch](FeatureNode& f) { f.referenceFeatureId = sketch->currentData().toString().toStdString(); });
    return sketch;
}

QComboBox* FeatureForm::AxisLine(QComboBox* sketch) {
    auto* axis = panel_.AddChoice(QStringLiteral("axis"), Tr("Around:"), {});
    const auto list = [this, sketch, axis]() {
        axis->clear();
        axis->addItem(Tr("Vertical axis of the sketch"), document::kSketchAxisV);
        axis->addItem(Tr("Horizontal axis of the sketch"), document::kSketchAxisU);
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        if (!f || !f->sketch) {
            return;
        }
        int number = 0;
        bool hasCenterline = false;
        for (const auto& curve : f->sketch->curves) {
            if (curve.kind != kernel::SketchCurveKind::Line) {
                continue;
            }
            const auto ends = document::GeometryOf(*f->sketch, curve).points;
            axis->addItem((curve.centerline     ? Tr("Centerline %1 (%2, %3) to (%4, %5)")
                           : curve.construction ? Tr("Construction line %1 (%2, %3) to (%4, %5)")
                                              : Tr("Line %1 (%2, %3) to (%4, %5)"))
                              .arg(++number)
                              .arg(ends[0].u, 0, 'f', 1)
                              .arg(ends[0].v, 0, 'f', 1)
                              .arg(ends[1].u, 0, 'f', 1)
                              .arg(ends[1].v, 0, 'f', 1),
                          curve.id);
            if (curve.construction && !curve.fixed && axis->currentIndex() == 0) {
                axis->setCurrentIndex(axis->count() - 1); // Most likely drawn to be the axis
            }
            if (curve.centerline && !hasCenterline) {
                hasCenterline = true;
                axis->setCurrentIndex(axis->count() - 1); // Surely drawn to be the axis
            }
        }
        if (axis->currentData().toInt() == document::kSketchAxisV && !StaysBeside(*f->sketch, true) && StaysBeside(*f->sketch, false)) {
            axis->setCurrentIndex(axis->findData(document::kSketchAxisU));
        }
    };
    list();
    if (!IsNew()) {
        axis->setCurrentIndex(axis->findData(Whole(param::kAxisLine, document::kSketchAxisV)));
    }
    connect(sketch, &QComboBox::currentIndexChanged, axis, list);
    OnRead([axis](FeatureNode& f) { f.parameters[param::kAxisLine] = axis->currentData().toDouble(); });
    return axis;
}

bool FeatureForm::IsOpenSketch(const QComboBox* sketch) const {
    const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
    return f && f->sketch && !document::ProfileOf(*f->sketch).empty() && !document::IsClosedProfile(*f->sketch);
}

std::pair<bool, bool> FeatureForm::SidesOfSketch(const QComboBox* sketch, const std::string& bodyId) const {
    constexpr double kNear = 1.0e-3;
    const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
    const auto bodies = workspace_.session_.ListBodies();
    const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& each) { return each.id == bodyId; });
    std::pair<bool, bool> sides{false, false};
    for (int i = 0; f && body != bodies.end() && i < 8; ++i) {
        const auto& [low, high] = std::pair(body->bounds.min, body->bounds.max);
        const auto& [at, n, x] = f->plane;
        const double height = ((i & 1 ? high.x : low.x) - at.x) * n.x + ((i & 2 ? high.y : low.y) - at.y) * n.y + ((i & 4 ? high.z : low.z) - at.z) * n.z;
        sides.first = sides.first || height < -kNear;
        sides.second = sides.second || height > kNear;
    }
    return sides;
}

QComboBox* FeatureForm::ResultInputs(QComboBox* sketch, QComboBox* side, bool surfaces) {
    panel_.SetSection(ParameterDialog::Section::Output);
    auto* operation = panel_.AddChoice(QStringLiteral("operation"), Tr("Result:"), {Tr("New Solid: a body of its own")});
    const auto bodies = workspace_.session_.ListBodies();
    const auto offerSurface = [this, operation, sketch, surfaces]() {
        if (!surfaces) {
            return;
        }
        operation->addItem(Tr("New surface"));
        const int last = operation->count() - 1;
        // Open lines have no area, so they can only make a surface.
        const auto choose = [this, operation, sketch, last]() {
            if (IsOpenSketch(sketch)) {
                operation->setCurrentIndex(last);
            }
        };
        if (IsNew()) {
            choose();
        } else if (Whole(param::kSurface, 0) != 0) {
            operation->setCurrentIndex(last);
        }
        connect(sketch, &QComboBox::currentIndexChanged, operation, choose);
        OnRead([operation, last](FeatureNode& f) {
            if (operation->currentIndex() == last) {
                f.parameters[param::kSurface] = 1.0;
                f.targetBodyId.clear();
            } else {
                f.parameters.erase(param::kSurface);
            }
        });
    };
    if (bodies.empty()) {
        panel_.SetSection(ParameterDialog::Section::Behavior);
        OnRead([](FeatureNode& f) { f.targetBodyId.clear(); });
        offerSurface();
        AsIcons(operation, {"output-new-solid", "output-surface"});
        return operation;
    }
    operation->addItems({Tr("Join: add to a body"), Tr("Cut: take away from a body"), Tr("Intersect: keep the overlap with a body")});
    auto* body = panel_.AddChoice(QStringLiteral("body"), Tr("Body:"), {});
    for (const auto& each : bodies) {
        body->addItem(workspace_.NameOfPart(each.id), QString::fromStdString(each.id));
    }
    panel_.SetSection(ParameterDialog::Section::Behavior);
    if (IsNew()) {
        const auto place = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        if (const int on = place ? body->findData(QString::fromStdString(place->targetBodyId)) : -1; on >= 0) {
            body->setCurrentIndex(on);
            operation->setCurrentIndex(1); // A sketch on a face usually adds to that body.
        }
        if (side) {
            // A cut goes into the face that the sketch lies on. The direction stays when the body is there already.
            connect(operation, &QComboBox::currentIndexChanged, side, [this, sketch, body, side, turned = false](int index) mutable {
                if (side->currentIndex() > 1) {
                    return;
                }
                const bool takesAway = index == 2 || index == 3;
                const int now = side->currentIndex();
                const auto [behind, before] = SidesOfSketch(sketch, body->currentData().toString().toStdString());
                if (takesAway ? (now == 0 ? !before && behind : before && !behind) : std::exchange(turned, false)) {
                    side->setCurrentIndex(1 - now);
                    turned = takesAway;
                }
            });
        }
    } else if (!start_.targetBodyId.empty()) {
        body->setCurrentIndex(body->findData(QString::fromStdString(start_.targetBodyId)));
        operation->setCurrentIndex(start_.booleanOp == kernel::BooleanOp::Fuse  ? 1
                                   : start_.booleanOp == kernel::BooleanOp::Cut ? 2
                                                                                : 3);
    }
    OnChange([this, operation, body]() {
        panel_.SetShown(body, operation->currentIndex() > 0 && operation->currentIndex() <= 3);
    });
    OnRead([operation, body](FeatureNode& f) {
        const int index = operation->currentIndex();
        f.targetBodyId = index == 0 ? std::string() : body->currentData().toString().toStdString();
        f.booleanOp = index == 2   ? kernel::BooleanOp::Cut
                      : index == 3 ? kernel::BooleanOp::Common
                                   : kernel::BooleanOp::Fuse;
    });
    offerSurface();
    AsIcons(operation, {"output-new-solid", "union", "subtract", "intersect", "output-surface"});
    return operation;
}

} // namespace spark3d::ui::desktop
