// The questions of a form about repeats, planes, axes and directions.
#include "feature_form.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QListWidget>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

namespace {

/// True for features that change a body by adding or removing a shape, which can be done again.
bool CanRepeat(const FeatureNode& f) {
    using document::FeatureType;
    switch (f.type) {
    case FeatureType::ExtrudeSketch:
    case FeatureType::RevolveSketch:
    case FeatureType::SweepSketch:
    case FeatureType::LoftSketch:
    case FeatureType::Coil:
    case FeatureType::RibSketch:
    case FeatureType::Emboss:
    case FeatureType::SheetMetalFlange:
    case FeatureType::SheetMetalHem:
    case FeatureType::SheetMetalFace:
    case FeatureType::SheetMetalRip:
    case FeatureType::SheetMetalCut:
    case FeatureType::SheetMetalPunch:
    case FeatureType::Slot:
    case FeatureType::Fillet:
    case FeatureType::Chamfer:
    case FeatureType::Hole: return !f.targetBodyId.empty();
    case FeatureType::Thread: return f.parameters.contains(param::kModeled) && f.parameters.at(param::kModeled) != 0.0;
    case FeatureType::PatternRectangular:
    case FeatureType::PatternCircular:
    case FeatureType::PatternSketch:
    case FeatureType::PatternPath:
    case FeatureType::Mirror: return !f.referenceFeatureIds.empty();
    default: return false;
    }
}

} // namespace

// --- Patterns ---

PickField* FeatureForm::RepeatInputs() {
    // A pattern that starts from a selected hole most likely repeats that hole.
    QString wanted = workspace_.FocusedFeature();
    if (IsNew() && wanted.isEmpty() && (offered_.kind == Kind::Face || offered_.kind == Kind::Edge)) {
        wanted = workspace_.FeatureOfSelection();
    }
    auto* body = IsNew() ? TargetBodies(Tr("Select the bodies to repeat")) : TargetBody(Tr("Select a body"));
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* what = panel_.AddChoice(QStringLiteral("repeat"), Tr("Repeat:"), {Tr("The whole body"), Tr("Chosen features")});
    auto* list = panel_.AddList(QStringLiteral("features"), Tr("Features:"), false);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    auto listed = std::make_shared<std::string>();
    const auto chosen = [list]() {
        std::vector<std::string> ids;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked) {
                ids.push_back(list->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
        return ids;
    };
    const auto fill = [this, body, list, listed](const std::vector<std::string>& checked) {
        *listed = body->BodyId();
        list->clear();
        for (const auto& f : workspace_.session_.ListFeatures()) {
            if (!document::IsActive(f) || f.targetBodyId != *listed || !CanRepeat(f)) {
                continue;
            }
            auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name));
            item->setData(Qt::UserRole, QString::fromStdString(f.id));
            item->setCheckState(std::find(checked.begin(), checked.end(), f.id) != checked.end() ? Qt::Checked : Qt::Unchecked);
            list->addItem(item);
        }
    };
    fill(IsNew() ? std::vector<std::string>{wanted.toStdString()} : start_.referenceFeatureIds);
    what->setCurrentIndex(chosen().empty() ? 0 : 1);
    OnChange([this, body, what, list, listed, fill]() {
        if (*listed != body->BodyId()) {
            fill({});
        }
        panel_.SetShown(list, what->currentIndex() == 1);
    });
    OnRead([this, body, what, chosen](FeatureNode& f) {
        f.referenceFeatureIds = what->currentIndex() == 1 ? chosen() : std::vector<std::string>{};
        alsoFor_.clear();
        if (const auto bodies = body->Ids(Kind::Body); IsNew() && what->currentIndex() == 0 && bodies.size() > 1) {
            f.targetBodyId = bodies.front(); // The rest get the same step.
            alsoFor_.assign(bodies.begin() + 1, bodies.end());
        }
    });
    return body;
}

QComboBox* FeatureForm::PlaneInputs(const QString& label, int fallback, bool sketches) {
    auto* plane = panel_.AddChoice(QStringLiteral("plane"), label, {Tr("YZ Plane"), Tr("XZ Plane"), Tr("XY Plane")});
    workspace_.AddReferences(plane, FeatureType::WorkPlane);
    if (sketches) {
        workspace_.AddReferences(plane, FeatureType::Sketch);
    }
    plane->addItem(Tr("A flat face"));
    const int onFace = plane->count() - 1;
    auto* face = ToolFace("planeFace", Tr("Plane face:"), Tr("Select a flat face"));
    if (!start_.toolFaceId.empty() || !face->items.empty()) {
        plane->setCurrentIndex(onFace);
    } else if (!start_.referenceFeatureId.empty()) {
        plane->setCurrentIndex(plane->findData(QString::fromStdString(start_.referenceFeatureId)));
    } else {
        plane->setCurrentIndex(Whole(param::kPlane, fallback));
    }
    OnChange([this, plane, face, onFace]() { panel_.SetShown(face->button, plane->currentIndex() == onFace); });
    OnRead([plane](FeatureNode& f) {
        f.referenceFeatureId = plane->currentData().toString().toStdString();
        if (plane->currentIndex() < 3) {
            f.parameters[param::kPlane] = plane->currentIndex();
        } else {
            f.parameters.erase(param::kPlane);
        }
    });
    return plane;
}

QComboBox* FeatureForm::AxisInputs(const char* name, const QString& label, bool workAxes) {
    auto* axis = panel_.AddChoice(QString::fromLatin1(name), label, {Tr("X Axis"), Tr("Y Axis"), Tr("Z Axis")});
    if (!workAxes) {
        axis->setCurrentIndex(Whole(param::kAxis, 2));
        OnRead([axis](FeatureNode& f) { f.parameters[param::kAxis] = axis->currentIndex(); });
        return axis;
    }
    workspace_.AddReferences(axis, FeatureType::WorkAxis);
    axis->addItem(Tr("The axis of a round face"));
    const int onFace = axis->count() - 1;
    auto* face = ToolFace("axisFace", Tr("Axis face:"), Tr("Select a round face"));
    if (!start_.toolFaceId.empty() || !face->items.empty()) {
        axis->setCurrentIndex(onFace);
    } else if (!start_.referenceFeatureId.empty()) {
        axis->setCurrentIndex(axis->findData(QString::fromStdString(start_.referenceFeatureId)));
    } else {
        axis->setCurrentIndex(Whole(param::kAxis, 2));
    }
    OnChange([this, axis, face, onFace]() { panel_.SetShown(face->button, axis->currentIndex() == onFace); });
    OnRead([axis](FeatureNode& f) {
        f.referenceFeatureId = axis->currentData().toString().toStdString();
        if (axis->currentIndex() < 3) {
            f.parameters[param::kAxis] = axis->currentIndex();
        } else {
            f.parameters.erase(param::kAxis);
        }
    });
    return axis;
}

void FeatureForm::DirectionInputs(int which, int fallbackCount) {
    const bool first = which == 0;
    const char* axisName = first ? param::kAxis : param::kAxis2;
    const auto index = static_cast<std::size_t>(which);
    auto* axis = panel_.AddChoice(QString::fromLatin1(axisName), first ? Tr("1st direction:") : Tr("2nd direction:"),
                                  {Tr("X Axis"), Tr("Y Axis"), Tr("Z Axis"), Tr("Along an edge")});
    auto* edge = Pick(first ? "edge1" : "edge2", first ? Tr("1st edge:") : Tr("2nd edge:"), Tr("Select a straight edge"), {Kind::Edge});
    if (index < start_.targetEdgeIds.size() && !start_.targetEdgeIds[index].empty()) {
        Fill(edge, Kind::Edge, start_.targetBodyId, {start_.targetEdgeIds[index]});
        axis->setCurrentIndex(3);
    } else {
        axis->setCurrentIndex(edge->items.empty() ? Whole(axisName, which) : 3);
    }
    Count(first ? param::kCountX : param::kCountY, first ? "countX" : "countY", Tr("Count:"), fallbackCount);
    Length(first ? param::kSpacingX : param::kSpacingY, first ? "spacingX" : "spacingY", Tr("Distance:"), 50.0);
    AsIcons(Choice(first ? param::kTotal : param::kTotal2, first ? "total" : "total2", Tr("Distance is:"), {Tr("From one copy to the next"), Tr("Over the whole row")}, 0),
            {"spacing-each", "spacing-total"});
    Check(first ? param::kBothSides : param::kBothSides2, first ? "bothSides" : "bothSides2", Tr("To both sides of the original"));
    OnChange([this, axis, edge]() { panel_.SetShown(edge->button, axis->currentIndex() == 3); });
    OnRead([axis, edge, axisName, index](FeatureNode& f) {
        f.targetEdgeIds.resize(2);
        f.targetEdgeIds[index] = edge->shown ? edge->FirstId() : std::string();
        if (axis->currentIndex() < 3) {
            f.parameters[axisName] = axis->currentIndex();
        } else {
            f.parameters.erase(axisName);
        }
    });
}

void FeatureForm::SkipInputs(std::function<std::vector<std::pair<int, QString>>()> copies) {
    constexpr std::size_t kMostRows = 500; // More would take long to fill in, and nobody reads them.
    auto* some = panel_.AddCheck(QStringLiteral("leaveOut"), Tr("Leave out single copies"), !start_.skippedCopies.empty());
    auto* list = panel_.AddList(QStringLiteral("copies"), Tr("Copies to make:"), false);
    auto skipped = std::make_shared<std::vector<int>>(start_.skippedCopies); // Also of copies that are not there now
    OnChange([=, this]() {
        for (int i = 0; i < list->count(); ++i) {
            const int number = list->item(i)->data(Qt::UserRole).toInt();
            std::erase(*skipped, number);
            if (list->item(i)->checkState() != Qt::Checked) {
                skipped->push_back(number);
            }
        }
        auto wanted = some->isChecked() ? copies() : std::vector<std::pair<int, QString>>();
        if (wanted.size() > kMostRows) {
            wanted.resize(kMostRows);
        }
        bool same = wanted.size() == static_cast<std::size_t>(list->count());
        for (std::size_t i = 0; same && i < wanted.size(); ++i) {
            same = list->item(static_cast<int>(i))->data(Qt::UserRole).toInt() == wanted[i].first;
        }
        if (!same && some->isChecked()) {
            list->clear();
            for (const auto& [number, name] : wanted) {
                auto* item = new QListWidgetItem(name);
                item->setData(Qt::UserRole, number);
                const bool isOut = std::find(skipped->begin(), skipped->end(), number) != skipped->end();
                item->setCheckState(isOut ? Qt::Unchecked : Qt::Checked);
                list->addItem(item);
            }
        }
        panel_.SetShown(list, some->isChecked());
    });
    OnRead([some, skipped](FeatureNode& f) {
        f.skippedCopies = some->isChecked() ? *skipped : std::vector<int>();
        std::sort(f.skippedCopies.begin(), f.skippedCopies.end());
    });
}

void FeatureForm::SkipInputs(const ValueBox* count) {
    SkipInputs([this, count]() {
        std::vector<std::pair<int, QString>> copies;
        for (int i = 1; i < static_cast<int>(std::lround(count->value())); ++i) {
            copies.push_back({document::PatternCopy(i), Tr("Copy %1").arg(i)});
        }
        return copies;
    });
}

} // namespace spark3d::ui::desktop
